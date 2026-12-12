#include "../audio/sound_flags.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../game/data.hpp"
#include "object_subtypes.hpp"
#include "sector_world.hpp"

#include <algorithm>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

namespace {

Vec3 vector(types::Triple p) {
    return {p[0], p[1], p[2]};
}

std::string fallbackName(MainType kind) {
    switch (kind) {
    case MainType::Camera:
        return "Camera";
    case MainType::Sun:
        return "Sun";
    case MainType::Planet:
        return "Planet";
    case MainType::Asteroid:
        return "Asteroid";
    case MainType::Debris:
        return "Debris";
    case MainType::DockWreck:
    case MainType::FactoryWreck:
    case MainType::ShipWreck:
        return "Wreck";
    default:
        return "Unnamed Object";
    }
}
}

// Linux 0x080f8530 | Windows 0x00449910 (instance and collision setup in O_InitObject)
void SectorWorld::initializeAppearance(SectorObject& object, int flags, int flags2, int sound) {
    if (object.type == MainType::Space) {
        return;
    }
    object.instance = object.originalInstance = data.graph.createInstance();
    auto& node = *object.instance;
    object.hasInstance = true;
    if (object.type != MainType::Nebula) {
        // ORIGINAL_DEVIATION: Retail narrows the initial body ID to signed 16 bits. Keep the
        // full ID here as in O_SetSubType so large mods retain the model and collision shape.
        data.graph.setBody(node, object.bodyId);
        if (object.type != MainType::Bullet) {
            data.graph.makeCollisionBox(node, 0);
        }
    }
    if (object.type == MainType::Bullet) {
        if (node.size <= 0) {
            node.size = 100;
        }
        const auto& b = std::get<types::Bullet>(data.objects.find(MainType::Bullet, object.subtype)->data);
        if (b.flags & Bullet::Beam) {
            object.bullet.longitudinalScale = fixedDiv(combat.projectileRange(object) / 2, node.size);
        } else if (b.flags & (Bullet::Zigzag | Bullet::Area)) {
            object.bullet.longitudinalScale = b.hitBox[2];
        } else {
            object.bullet.longitudinalScale = mulDiv(b.speed, 6553, node.size);
        }
        if (!(b.flags & Bullet::Continuous) && (b.flags & Bullet::Area)) {
            data.graph.makeCollisionBox(node, 0);
        } else {
            buildBulletCollision(node, {b.hitBox[0], b.hitBox[1], object.bullet.longitudinalScale}, 0,
                                 !(b.flags & Bullet::Beam) && (b.flags & Bullet::Zigzag));
        }
        node.flags2 |= flags2;
    }
    node.flags |= flags;
    object.bodyId = node.bodyId;
    if (sound) {
        setBodySound(object, sound);
        if (object.type == MainType::Bullet) {
            if (auto* body = data.bodies.find(object.bodyId)) {
                body->soundRangeMin = 10000;
            }
        }
    }
    object.instanceSize = node.size;
    object.instanceFlags = node.flags;
    object.instanceFlags2 = node.flags2;
}

// Linux 0x080f8530, 0x0810fb40 | Windows 0x00449910, 0x0045a8f0
void SectorWorld::initialize(SectorObject& object, MainType kind, std::int16_t subtype) {
    object.type = kind;
    object.subtype = subtype;
    object.flight.lastUpdateTime = now_;
    const auto* record = data.objects.find(kind, subtype);
    object.bodyId = record ? bodyId(record->common.body) : -1;
    int nativeFlags = 0;
    int nativeFlags2 = 0;
    int sound = 0;
    int modelIndex = 0;
    const types::Cut* scene = nullptr;
    const types::Station* station = nullptr;
    auto cutId = [&](const types::Cut& c) {
        return c.id ? *c.id : c.name.empty() ? 0 : data.models.cutId(c.name);
    };
    switch (kind) {
    case MainType::Bullet: {
        const auto& b = std::get<types::Bullet>(record->data);
        object.bullet.created = now_;
        object.bulletExpires = add(add(now_, b.chargeTime), b.lifetime);
        object.flags = 0x40004801;
        nativeFlags2 = 0x20800000;
        sound = b.ambientSound;
        break;
    }

    case MainType::Space:
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        break;

    case MainType::Sun:
        object.flags = 0x401;
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        if (object.bodyId <= 0) {
            object.bodyId = 31;
            nativeFlags = 0x104000;
        }
        scene = &std::get<types::Sun>(record->data).scene;
        break;

    case MainType::Planet:
        object.flags = subtype == 139 ? 0xc01 : 0x801;
        object.flags2 = subtype == 139 ? 0x88 : 0x80;
        nativeFlags = subtype == 139 ? 0xa000020 : 0x2000020;
        object.flight.rotationSpeed = vector(record->common.rotationStep);
        scene = &std::get<types::Planet>(record->data).scene;
        break;

    case MainType::Dock:
    case MainType::Factory:
        if (kind == MainType::Dock) {
            station = &std::get<types::Dock>(record->data);
        } else {
            station = &std::get<types::Factory>(record->data);
            object.factoryConnectionState = 3;
        }
        object.dockUpdateTime = now_;
        object.dockPosition.z = station->dockingDistance;
        object.dockingApproach.z = station->rendezvousDistance;
        if (object.bodyId >= 0) {
            for (const auto& sockets : data.objects.components[2]) {
                if (bodyId(sockets.body) != object.bodyId || sockets.components.empty()) {
                    continue;
                }
                object.dockPosition = object.dockingApproach = vector(sockets.components.front().position);
                object.dockingApproach.z = sub(object.dockingApproach.z, 2 * kFixedOne);
                break;
            }
        }
        object.flags = SectorObject::DockingFacilities;
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        nativeFlags = 0x20000;
        sound = station->flybySound;
        scene = &station->scene;
        break;

    case MainType::Ship: {
        const auto& ship = std::get<types::Ship>(record->data);
        object.dockUpdateTime = now_;
        object.dockPosition.z = -72089;
        object.dockingApproach.z = -327680;
        object.courseInterval = wrap(std::int64_t(ship.engineEffect) * 50);
        object.courseUpdateTime = add(now_, object.courseInterval);
        object.courseStageTime = add(now_, 900);
        object.laserEnergyTimes1000 = wrap(std::int64_t(ship.laserPowerMax) * 1000);
        if (ship.dockBaySize > 0 && isBigShip(object, data.objects)) {
            object.flags |= SectorObject::DockingFacilities;
        }
        if (object.bodyId == -1) {
            object.bodyId = 0;
        }
        scene = &ship.scene;
        sound = ship.engineSound;
        modelIndex = ship.engineGlow;
        nativeFlags = 0x20000;
        // ORIGINAL_BUG: Both constructors compute flags2 for the spacefly but only OR it into bullet instances.
        nativeFlags2 = subtype == SS_SH_SPACEFLY ? 0x20000000 : 0;
        object.skin = record->common.skin;
        break;
    }

    case MainType::Laser:
        object.flags = 0x01000800;
        object.laser.nextShotTime = now_;
        break;
    case MainType::Shield:
        object.flags = 0x800;
        object.shieldCharge = 65536000;
        break;

    case MainType::Missile: {
        const auto& missile = std::get<types::Missile>(record->data);
        object.flags = 0x4000;
        object.bodyId = 27;
        object.missileLaunchTime = now_;
        sound = missile.ambientSound;
        modelIndex = missile.glowEffect;
        break;
    }

    case MainType::Energy:
    case MainType::Natural:
    case MainType::Bio:
    case MainType::Food:
    case MainType::Minerals:
    case MainType::Tech:
        object.wareCount = 1;
        object.flags = 0x800;
        break;
    case MainType::Asteroid:
        object.flags = 0x20800;
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        scene = &std::get<types::Asteroid>(record->data).scene;
        break;

    case MainType::WarpGate:
        object.flags = 0x100800;
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        object.dockUpdateTime = now_;
        object.dockPosition = {0, subtype >= SS_WG_T_NORTH && subtype <= SS_WG_T_EAST ? -3276 : -36044, -655};
        object.dockingApproach = {0, -52428, -65536};
        scene = &std::get<types::Gate>(record->data).scene;
        break;

    case MainType::Camera:
        object.subtype = 0;
        object.flags = 0xc01;
        object.bodyId = 174;
        object.cameraWareCount = 1;
        break;

    case MainType::Special:
        object.flags = (subtype == SS_SPECIAL_HUB_TOP || subtype == SS_SPECIAL_HUB_BOTTOM) ? 0xc00 : 0x800;
        object.flags2 =
            (subtype == SS_SPECIAL_HUB_TOP || subtype == SS_SPECIAL_HUB_BOTTOM) ? 0x28000000 : 0x08000000;
        scene = &std::get<types::Special>(record->data).scene;
        break;

    case MainType::Nebula:
        object.flags = 0x401;
        object.flags2 = SectorObject::IgnoreImpactImpulse;
        object.bodyId = -1;
        break;

    case MainType::ExplosionBody:
        object.bodyId = subtype;
        object.subtype = 0;
        object.flags = 0xc01;
        object.flags2 = 0x20000000;
        break;

    case MainType::Debris: {
        auto& d = std::get<types::Debris>(record->data);
        scene = &d.scene;
        object.density = d.density;
        object.flags = cutId(*scene) ? 0x20c01 : 0x20800;
        object.flags2 = cutId(*scene) ? 0x20100000 : 0x20000000;
        break;
    }

    case MainType::ShipWreck:
    case MainType::FactoryWreck:
    case MainType::DockWreck: {
        auto& d = std::get<types::Wreck>(record->data);
        scene = &d.scene;
        object.density = d.density;
        object.flags = cutId(*scene) ? 0x20c00 : 0x20800;
        object.flags2 = 0x20000000;
        break;
    }

    default:
        object.bodyId = -1;
        break;
    }
    initializeAppearance(object, nativeFlags, nativeFlags2, sound);
    if (modelIndex && object.instance) {
        object.instance->cutIndex = static_cast<std::int16_t>(modelIndex);
    }
    int text = record ? record->common.textId : kind == MainType::Space ? 882 : 0;
    object.name = text > 0 && services.text ? services.text(text > 999 ? 17 : 35, text) : fallbackName(kind);
    if (scene) {
        object.cutId = cutId(*scene);
    }
    if (kind == MainType::Sun) {
        object.light = data.graph.createLight();
        object.ambientLight = data.graph.createLight();
        object.light->flags |= 0x820000;
        object.ambientLight->flags |= 0x20800000;
        object.ambientLight->lensflareType = std::get<types::Sun>(record->data).lensflareType;
    }
    if (kind == MainType::Planet) {
        object.light = data.graph.createLight();
        object.light->flags |= engine3d::InstanceFlag::PointLight;
        object.light->flags2 |= 0x80000000;
        object.light->lightRange = 2000000000;
        object.light->lightAttenuation = {kFixedOne, 0, 0};
        object.planetLightColor = object.light->lightColor =
            vector(std::get<types::Planet>(record->data).color);
    }
    bool wreck = kind >= MainType::DockWreck && kind <= MainType::ShipWreck;
    if (scene && kind != MainType::Asteroid && kind != MainType::Debris && !wreck) {
        createCutInstances(object);
    }
    if (kind == MainType::Planet) {
        visitInstanceTree(*object.instance, [](SceneInstance& instance) {
            instance.flags |= engine3d::InstanceFlag::IgnoreFog;
        });
        object.instance->renderPass =
            (subtype < 24 || subtype > 133 || (subtype >= 48 && subtype <= 67)) ? 20 : 0;
        if (subtype == 139) {
            object.instance->flags |= engine3d::InstanceFlag::DisableMeshCollision;
        }
    }
    if (station && station->race == 18) {
        object.instance->flags |= engine3d::InstanceFlag::DistanceLod;
    }
    if (kind == MainType::Ship) {
        auto& ship = std::get<types::Ship>(record->data);
        if (object.skin) {
            visitInstanceTree(*object.instance,
                              [&](SceneInstance& instance) { instance.skin = object.skin; });
        }
        configureCockpits(object, ship);
        for (int slot = 1; slot <= ship.maxLasers; ++slot) {
            setMountedLaserVisibility(object, slot, false);
        }
        setFlightMode(data.objects, object, -1, true);
    }
    if (kind >= MainType::Laser && kind <= MainType::Tech) {
        object.flight.rotationSpeed = {scaledRandom(26214) - 13107, scaledRandom(26214) - 13107,
                                       scaledRandom(13107) - 6553};
    }
    if (kind == MainType::Special) {
        setTextureMovieIndex(object, 0);
    }
    if (kind == MainType::Special &&
        (subtype == SS_SPECIAL_SIGN_OLD || (subtype >= SS_SPECIAL_SIGN1 && subtype <= SS_SPECIAL_SIGN4) ||
         subtype == SS_SPECIAL_TORUS || subtype == SS_SPECIAL_GONERSIGN)) {
        object.flags2 |= 0x10000000;
    }
    if (kind == MainType::Asteroid || kind == MainType::Debris) {
        object.instance->detailThreshold = 10;
    }
    if (object.instance &&
        (kind == MainType::Bullet || kind == MainType::Planet ||
         (kind >= MainType::Laser && kind <= MainType::Asteroid) || kind == MainType::Special ||
         kind == MainType::Nebula || kind == MainType::Debris)) {
        object.instance->flags2 |= engine3d::InstanceFlag2::IgnoreColorModifier;
    }
    if (wreck) {
        if (auto* body = data.bodies.load(object.bodyId)) {
            auto name = body->name.substr(0, 255);
            auto at = name.find("_wreck");
            if (at != name.npos) {
                int intact = data.models.bodyId(name.substr(0, at));
                auto* original = intact > 0 ? data.bodies.load(intact) : nullptr;
                if (original && !original->meshes.empty()) {
                    object.instance->size = original->meshes.front().baseSize;
                }
            }
        }
    }
    if (object.instance) {
        if (kind == MainType::Sun && bodyId(record->common.body) <= 0) {
            object.instance->size = 110000000;
        }
        object.instanceSize = object.instance->size;
        object.instanceFlags = object.instance->flags;
        object.instanceFlags2 = object.instance->flags2;
        if (kind == MainType::Bullet) {
            auto& b = std::get<types::Bullet>(record->data);
            int extent = std::max({0, b.hitBox[0], b.hitBox[1], object.bullet.longitudinalScale});
            object.radius = extent ? fixedMul(extent, object.instanceSize) : object.instanceSize;
            if (b.flags & Bullet::Beam) {
                object.soundDistance = 10000;
                object.soundFlags |= audio::SceneSoundFlag::LineSource;
            }
        } else if (kind == MainType::Planet || kind == MainType::Sun) {
            object.radius = object.instanceSize;
        } else if (kind == MainType::Special && subtype == SS_SPECIAL_HUB_EXT) {
            object.radius = 10515000;
        } else {
            object.radius = cachedTotalSize(object);
        }
        if (!(object.soundFlags & audio::SceneSoundFlag::LineSource)) {
            object.soundDistance = object.radius;
        }
        syncWorldTransform(object);
    }
    object.mass = object.radius;
    object.hull = combat.maxHull(object);
    setGroup(object, object.group);
    object.flags |= 0x80000004;
}
} // namespace x3fl::sector
