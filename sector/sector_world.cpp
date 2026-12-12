#include "sector_world.hpp"

#include "../game_data.hpp"
#include "../game_profile.hpp"

#include <algorithm>
#include <cstdlib>

namespace x3fl::sector {
using namespace engine3d;

namespace {
bool hasChildLists(const SectorObject& object) {
    return object.type == MainType::Space || object.type == MainType::Ship ||
           object.type == MainType::WarpGate || object.type == MainType::Dock ||
           object.type == MainType::Factory || (object.flags & SectorObject::DockingFacilities);
}
}

// Linux 0x080e7c20 | Windows 0x0043dc30
SectorWorld::SectorWorld(GameData& game, std::uint32_t& inputFlags)
    : data(game), combat(data.objects, *this), weapons{combat, *this, 0, 0, 0, 0, 0, {}},
      throttle{inputFlags}, natives{weapons,
                                    throttle,
                                    flight,
                                    [this](int id) { return SA_FindObjectByID(id); },
                                    [this](std::string_view name, int id, int value) {
                                        if (services.report) {
                                            services.report(std::string(name) + "(" + std::to_string(id) +
                                                            ", " + std::to_string(value) + ")");
                                        }
                                    },
                                    this} {
    weapons.lasers.storyFiringMask = [this](const SectorObject& object, int turret) {
        std::array<int, 1> args{turret};
        return services.callStory ? services.callStory(object, "GetTurretFiringMask", args).value_or(0) : -1;
    };
    weapons.lasers.hasAmmunitionReload = [this](const SectorObject& object, int main, int sub) {
        std::array<int, 2> args{main, sub};
        return services.callStory &&
               services.callStory(object, "GetAmmunitionCountReload", args).value_or(0) != 0;
    };
    flight.updateTractorLink = [this](SectorObject& source) { updateTractorLink(source); };
    weapons.lasers.removeTractorBeam = [this](SectorObject& source) {
        if (source.tractorBeam) {
            data.graph.destroy(*source.tractorBeam);
        }
        source.tractorBeam = nullptr;
    };
    weapons.lasers.testObjectTreeForCollisions = [this](SectorObject& o) {
        return testBulletTree(o) != nullptr;
    };
    weapons.lasers.loadCut = [this](const types::Cut& cut) {
        return data.scenes.loadCut(cut.id ? *cut.id : data.models.cutId(cut.name));
    };
    weapons.lasers.startGunJob = [this](const TurretGun& gun, const Cut* cut, int path) {
        if (gun.gun && cut) {
            data.graph.jobs.start(*const_cast<SceneInstance*>(gun.gun), *cut, path);
        }
    };
}

// Linux 0x080f14e0 | Windows 0x00443b90
SectorWorld::~SectorWorld() {
    reset();
}

void SectorWorld::setClock(int now, int duration) {
    now_ = now;
    frameTime_ = duration;
}

// Linux 0x080e86d0 | Windows 0x0043e710
void SectorWorld::configure() {
    dockTunnelBody_ = data.registerDockTunnelBody();
    combat.loadGlobalParameters();
    // SA_ApplyGlobalParameters. TC 0x00434a40 uses IDs 120–123, AP 0x004333a0 and FL use 122–125.
    const int tractorOffset = gameEdition() == GameEdition::TC ? -2 : 0;
    tractorBreak_ = wrap(500ll * data.objects.global(types::SG_TRACTOR_BREAK_DIST + tractorOffset, 1332));
    tractorSpring_ = wrap(500ll * data.objects.global(types::SG_TRACTOR_SPRING_DIST + tractorOffset, 777));
    tractorSpeed_ = wrap(500ll * data.objects.global(types::SG_TRACTOR_SPEED_LIMIT + tractorOffset, 80));
    tractorStiffness_ = data.objects.global(types::SG_TRACTOR_SPRING_CONST + tractorOffset, 4369);
    // TC 0x00454006–0x004540c9 uses constants. AP moved them into Globals.
    if (gameEdition() == GameEdition::TC) {
        swarmCount_ = 8;
        swarmRotationTime_ = 5000;
        swarmWiggle_ = 8192;
    } else {
        swarmCount_ = data.objects.global(types::SG_MISSILE_SWARM_COUNT, 8);
        swarmRotationTime_ = data.objects.global(types::SG_MISSILE_SWARM_ROT_TIME, 15000);
        swarmWiggle_ = data.objects.global(types::SG_MISSILE_SWARM_WIGGLE_FACTOR, 8192);
    }
    int degrees = std::clamp(data.objects.global(types::SG_CURSORSTEERING_MAXFIREANGLE, 30), 0, 89);
    auto angle = Angle(degrees * kFixedOne / 360);
    weapons.lasers.maxFireAngleCos = cosine(angle);
    weapons.lasers.maxFireAngleTan = fixedDiv(sine(angle), weapons.lasers.maxFireAngleCos);
}

SceneGraph& SectorWorld::sceneGraph() {
    return data.graph;
}

// SA_ConfigureSectorManager. Linux 0x080f1360 | Windows inlined in CL_GameLoop 0x00477c60
void SectorWorld::configureSimulation(bool enabled, bool playEffects) {
    sectorField34 = 0;
    mode = playEffects;
    simulationEnabled = enabled;
    combat.player = nullptr;
    weapons.countedLaunches = 0;
    weapons.countedLaserShots = 0;
    missileHits = 0;
    laserHits = 0;
    flight.bankReference = 0;
    flight.totalDistance = 0;
    flight.distanceRemainder = 0;
}

// Linux 0x080f16f0 | Windows 0x00443d70
SectorObject* SectorWorld::SA_TryFindObjectByID(int id) const {
    auto* entry = registry_.find(id);
    return entry ? entry->get() : nullptr;
}

void SectorWorld::reportLookupFailure(std::string_view message) const {
#ifndef _WIN32
    if (services.report) {
        const auto address =
            inStoryCall && services.currentStoryAddress ? services.currentStoryAddress() : "NoStory";
        services.report(std::string(message) + " " + address);
    }
#endif
}

// Linux 0x080f1680 | Windows 0x00443d30
SectorObject* SectorWorld::SA_FindObjectByID(int id) const {
    auto* object = SA_TryFindObjectByID(id);
#ifndef _WIN32
    if (!object) {
        reportLookupFailure("SA_FindObjectByID(" + std::to_string(id) + ") failed!");
    }
#endif
    return object;
}

// Linux 0x080f1740 | Windows 0x00443db0
SectorObject* SectorWorld::findSpace(int id) const {
    auto* object = SA_TryFindObjectByID(id);
    if (object && object->type == MainType::Space) {
        return object;
    }
#ifndef _WIN32
    reportLookupFailure("SA_FindSpaceByID(" + std::to_string(id) +
                        (object ? ") failed, no space!" : ") failed!"));
#endif
    return nullptr;
}

std::vector<SectorObject*> SectorWorld::objects() const {
    std::vector<SectorObject*> result;
    result.reserve(registry_.count());
    for (int id = registry_.nextKey(); id; id = registry_.nextKey(id)) {
        result.push_back(find(id));
    }
    return result;
}

// Linux 0x080f7b80, 0x08111bd0 | Windows 0x00449110, 0x0045c110
SectorObject* SectorWorld::create(MainType type, std::int16_t subtype) {
    if (static_cast<unsigned>(type) >= 32) {
        return nullptr;
    }
    if (type != MainType::Space && type != MainType::ExplosionBody && type != MainType::Camera &&
        type != MainType::Nebula && !data.objects.find(type, subtype)) {
        return nullptr;
    }
    auto owner = std::make_unique<SectorObject>();
    auto* object = owner.get();
    initialize(*object, type, subtype);
    if (type == MainType::Space && !subtype) {
        object->spaceFlags = SectorObject::EffectsInPlayerSectorOnly;
    }
    int id = registry_.allocateKey(std::move(owner));
    if (!id) {
        return nullptr;
    }
    object->id = id;
    roots_.push_back(object);
    return object;
}

// Linux 0x080f7c20, 0x08111cc0 | Windows inlined in SECT reader
SectorObject* SectorWorld::createWithId(MainType type, std::int16_t subtype, int savedId) {
    if (!savedId || registry_.contains(savedId) || static_cast<unsigned>(type) >= 32) {
        return nullptr;
    }
    if (type != MainType::Space && type != MainType::ExplosionBody && type != MainType::Camera &&
        type != MainType::Nebula && !data.objects.find(type, subtype)) {
        return nullptr;
    }
    auto owner = std::make_unique<SectorObject>();
    auto* object = owner.get();
    initialize(*object, type, subtype);
    object->id = savedId;
    object->flags |= 0x200;
    if (type == MainType::Space) {
        object->videoIndex = 0;
    }
    registry_.add(savedId, std::move(owner));
    roots_.push_back(object);
    return object;
}

// Linux 0x080f7740 | Windows 0x00448bb0 (SA_Load allocates shells before recovering links)
SectorObject* SectorWorld::allocateForLoad(MainType type, std::int16_t sub, int savedId) {
    if (!savedId || registry_.contains(savedId) || static_cast<unsigned>(type) >= 32) {
        return nullptr;
    }
    auto owner = std::make_unique<SectorObject>();
    auto* object = owner.get();
    object->id = savedId;
    object->type = type;
    object->subtype = sub;
    registry_.add(savedId, std::move(owner));
    roots_.push_back(object);
    return object;
}

SectorObject* SectorWorld::createAndRegister(MainType type, std::int16_t sub) {
    return create(type, sub);
}

void SectorWorld::unlink(SectorObject& object) {
    if (object.parent) {
        // A debris detail switch can change type while the native list link stays in its original bucket.
        auto& expected = object.parent->children[static_cast<unsigned>(object.type)];
        if (!std::erase(expected, &object)) {
            for (auto& list : object.parent->children) {
                if (std::erase(list, &object)) {
                    break;
                }
            }
        }
    } else {
        std::erase(roots_, &object);
    }
    object.parent = nullptr;
}

void SectorWorld::linkLoadedObject(SectorObject& object, SectorObject* container) {
    for (auto* ancestor = container; ancestor; ancestor = ancestor->parent) {
        if (ancestor == &object) {
            return;
        }
    }
    if (container && !hasChildLists(*container)) {
        return;
    }
    unlink(object);
    (container ? container->children[static_cast<unsigned>(object.type)] : roots_).push_back(&object);
    object.parent = container;
}

// Linux 0x08106350, 0x08106850 | Windows 0x00452b70, 0x00452dd0
void SectorWorld::leaveSpace(SectorObject& object) {
    if (!object.parent || object.parent->type != MainType::Space) {
        return;
    }
    if (object.instance) {
        data.graph.detach(*object.instance);
    }
    if ((object.type == MainType::Sun || object.type == MainType::Planet) && object.light) {
        data.graph.detach(*object.light);
    }
    if (object.type == MainType::Sun && object.ambientLight) {
        data.graph.detach(*object.ambientLight);
    }
    object.inRenderScene = false;
    dropReferences(object, true);
}

// Linux 0x08106850 | Windows 0x00452dd0
bool SectorWorld::moveIntoContainer(SectorObject& object, SectorObject& owner) {
    if (!hasChildLists(owner)) {
        return false;
    }
    for (auto* p = &owner; p; p = p->parent) {
        if (p == &object) {
            return false;
        }
    }
    if (object.type == MainType::Laser && owner.type == MainType::Ship) {
        const auto& list = data.objects.components[0];
        auto set = std::find_if(list.begin(), list.end(),
                                [&](const auto& entry) { return bodyId(entry.body) == owner.bodyId; });
        if (set != list.end() && !set->components.empty() &&
            owner.children[static_cast<unsigned>(MainType::Laser)].size() >= set->components.size()) {
            return false;
        }
    }
    leaveSpace(object);
    linkLoadedObject(object, &owner);
    if (owner.type == MainType::Ship && owner.flight.course == Capture) {
        stopTask(owner, 1);
    }
    return true;
}

// Linux 0x08106350 | Windows 0x00452b70
void SectorWorld::startInSpace(SectorObject& object, SectorObject& space) {
    if (space.type != MainType::Space || object.parent == &space || &object == &space) {
        return;
    }
    leaveSpace(object);
    object.flight.rotationRemaining = {};
    object.flight.lastUpdateTime = now_;
    linkLoadedObject(object, &space);
    bool celestial = object.type == MainType::Sun || object.type == MainType::Planet;
    auto* scene = celestial ? space.galaxyScene : space.primaryScene;
    if (object.instance && scene) {
        data.graph.attach(*object.instance, *scene);
    }
    object.inRenderScene = object.instance && object.instance->scene;
    if (object.type == MainType::Sun || object.type == MainType::Planet) {
        if (object.type == MainType::Planet && object.light) {
            auto pos = object.instancePosition;
            object.light->position =
                maxAbs64(pos) <= 100000000 ? scale(pos, 10 * kFixedOne) : normalizeTo(pos, 1000000000);
        }
        if (object.light && space.primaryScene) {
            data.graph.attach(*object.light, *space.primaryScene);
        }
        if (object.type == MainType::Sun && object.ambientLight && space.galaxyScene) {
            data.graph.attach(*object.ambientLight, *space.galaxyScene);
        }
    } else if ((object.type == MainType::Ship || object.type == MainType::Bullet) && object.light &&
               object.instance) {
        data.graph.attach(*object.light, *object.instance);
    }
    syncWorldTransform(object);
    if (object.flags2 & SectorObject::HasDetailCut) {
        updateDetailLevel(object, true, shouldUseHighDetail(object));
    }
}

// Linux 0x0810f350, 0x0810f2e0 | Windows 0x0045a1d0, 0x0045a180
void SectorWorld::setGroup(SectorObject& object, int value) {
    object.group = static_cast<std::int16_t>(value);
    if (!object.instance) {
        return;
    }
    if (object.group == 10 && object.type == MainType::Factory) {
        const auto& replacements = data.objects.specialBodies[3];
        for (auto* child : object.instance->children) {
            if (std::any_of(replacements.begin(), replacements.end(),
                            [&](const auto& b) { return bodyId(b) == child->bodyId; })) {
                data.graph.setBody(*child, 475);
                data.graph.makeCollisionBox(*child, 0);
            }
        }
    }
    visitInstanceTree(*object.instance, [&](SceneInstance& node) {
        if (object.group == 10) {
            node.flags2 &= ~0x40u;
        } else {
            node.flags2 |= 0x40;
        }
    });
    object.instanceFlags2 = object.instance->flags2;
}

// Linux 0x08107b20 | Windows 0x00453e00
void SectorWorld::clearReferences(SectorObject& object, SectorObject& removed, bool preserve) {
    auto clear = [&](SectorObject*& ref) {
        if (ref == &removed) {
            ref = nullptr;
        }
    };
    if (object.attachmentOwner == &removed) {
        object.attachmentOwner = nullptr;
        object.attachedInstance = nullptr;
        object.flags &= ~SectorObject::AttachedTransform;
    }
    if (object.tractorTarget == &removed || object.tractorSource == &removed) {
        weapons.disconnectTractor(object);
    }
    switch (object.type) {
    case MainType::Bullet:
        if (!preserve) {
            clear(object.bulletSource);
        }
        clear(object.bullet.laser);
        clear(object.bullet.lastHit);
        return;
    case MainType::Missile:
        if (!preserve) {
            clear(object.missileLauncher);
        }
        clear(object.missileTarget);
        return;
    case MainType::Laser:
        clear(object.laser.projectile);
        return;
    case MainType::Camera:
        clear(object.cameraSource);
        clear(object.cameraTarget);
        return;
    case MainType::Factory:
        clear(object.factoryHub);
        break;
    case MainType::Ship:
        clear(object.courseTarget);
        for (int i = 0; i < std::clamp(object.closeObjectCount, 0, int(object.closeObjects.size())); ++i) {
            clear(object.closeObjects[i]);
        }
        for (auto& t : object.turrets) {
            clear(t.target);
        }
        break;
    case MainType::WarpGate:
        for (auto*& ref : object.gatePassages) {
            clear(ref);
        }
        break;
    case MainType::Dock:
    case MainType::Space:
        break;
    default:
        return;
    }
    for (const auto& list : object.children) {
        for (auto* child : list) {
            clearReferences(*child, removed, preserve);
        }
    }
}

// Linux 0x08107e40 | Windows 0x00454190
void SectorWorld::dropReferences(SectorObject& removed, bool preserve) {
    for (auto* root : roots_) {
        clearReferences(*root, removed, preserve);
        if (root->creationParent == &removed) {
            root->creationParent = nullptr;
            if (root->eventObjectId) {
                queueStory(root->eventObjectId, "SelfDestruct", std::array{19, 0});
            } else {
                markForRemoval(*root);
            }
        }
    }
    if (services.removedFromInstruments) {
        services.removedFromInstruments(removed);
    }
    takes.removeObject(removed);
    if (services.removedFromTakes) {
        services.removedFromTakes(removed);
    }
    if (removed.type == MainType::Laser && removed.parent && removed.parent->type == MainType::Ship) {
        setMountedLaserVisibility(*removed.parent, removed.laser.slot, false);
    }
    if (services.removedFromEffects) {
        services.removedFromEffects(removed);
    }
}

// Linux 0x081082e0 | Windows inlined in kill/removal paths, including 0x004542f0
void SectorWorld::markForRemoval(SectorObject& object) {
    object.flags |= SectorObject::PendingRemoval;
    dropReferences(object, false);
}

// Linux inlined in O_Free 0x080f7ce0 | Windows inlined in 0x004491a0
void SectorWorld::stopTask(SectorObject& object, int result) {
    if (!object.replyGroup) {
        return;
    }
    if (services.sendInteger) {
        services.sendInteger(object.replyGroup, object.replyCookie, result);
    }
    object.replyCookie = 0;
    object.replyGroup = 0;
}

// Linux 0x08134390 | Windows inlined in O_Free 0x004491a0
void SectorWorld::stopTurretTask(SectorObject& object, int turret, int result) {
    if (object.type != MainType::Ship || turret < 0 || unsigned(turret) >= object.turrets.size()) {
        return;
    }
    auto& t = object.turrets[turret];
    if (!t.replyGroup) {
        return;
    }
    if (services.sendInteger) {
        services.sendInteger(t.replyGroup, t.replyCookie, result);
    }
    t.replyCookie = 0;
    t.replyGroup = 0;
}

// Linux 0x080f7ce0, 0x08107fb0 | Windows 0x004491a0, 0x00435820
void SectorWorld::destroyRegistered(SectorObject& object) {
    if (combat.player == &object) {
        combat.player = nullptr;
    }
    weapons.disconnectTractor(object);
    if (object.type == MainType::Space && services.releaseSceneEffects) {
        for (auto* scene : {object.primaryScene, object.galaxyScene, object.dustScene}) {
            if (scene) {
                services.releaseSceneEffects(*scene);
            }
        }
    }
    stopTask(object, 8);
    if (object.type == MainType::Ship) {
        for (std::size_t i = 0; i < object.turrets.size(); ++i) {
            stopTurretTask(object, int(i), 8);
        }
    }
    for (auto& list : object.children) {
        while (!list.empty()) {
            destroyRegistered(*list.front());
        }
    }
    if (object.light && (!object.instance || object.light->parent != object.instance)) {
        data.graph.destroy(*object.light);
    }
    if (object.ambientLight) {
        data.graph.destroy(*object.ambientLight);
    }
    if (object.instance) {
        data.graph.destroy(*object.instance);
    }
    object.originalInstance = nullptr;
    object.instance = nullptr;
    object.ambientLight = nullptr;
    object.light = nullptr;
    object.hasInstance = false;
    dropReferences(object, false);
    unlink(object);
    registry_.remove(object.id);
}

// Linux 0x080f1460, 0x0811d9d0 | Windows outer loop inlined, 0x00464fd0
void SectorWorld::purge() {
    for (auto* space : roots_) {
        if (space->type == MainType::Space) {
            for (auto& list : space->children) {
                for (std::size_t i = 0; i < list.size();) {
                    if (list[i]->flags & SectorObject::PendingRemoval) {
                        destroyRegistered(*list[i]);
                    } else {
                        ++i;
                    }
                }
            }
        }
    }
}

// Linux 0x080f14e0 | Windows 0x00443b90
void SectorWorld::reset() {
    while (!roots_.empty()) {
        destroyRegistered(*roots_.front());
    }
    takes.clear();
    combat.player = nullptr;
}

// SA_OnStoryIntegerResult. Linux 0x08123eb0 | Windows 0x0046a4c0
void SectorWorld::onStoryInteger(int objectId, int value) {
    if (!objectId) {
        storyResult = value;
    } else if (auto* object = find(objectId)) {
        object->storyResult = value;
    }
}

int SectorWorld::randomInteger(int limit) {
    return data.random.X_LongRandom(limit);
}

int SectorWorld::scaledRandom(int limit) {
    return data.random.X_ScaleRandomInteger(limit);
}

void SectorWorld::queueStory(int id, std::string_view method, std::span<const int> args) {
    if (services.queueStory) {
        services.queueStory(id, method, args);
    }
}

std::optional<int> SectorWorld::scannerRange(const SectorObject& object) {
    return services.callStory && object.eventObjectId ? services.callStory(object, "GetScannerRange", {})
                                                      : std::nullopt;
}

// O_DoObjectSound. Linux 0x0810ef40 | Windows 0x00459d40
void SectorWorld::playSound(SectorObject& object, int sound) {
    if (services.objectSound && shouldPlaySectorEffects(object, combat.player)) {
        services.objectSound(object, sound);
    }
}

void SectorWorld::updateMissileAlert(SectorObject& object) {
    if (services.missileAlert) {
        services.missileAlert(object);
    }
}

void SectorWorld::cockpitDamageFeedback(SectorObject& object, int level) {
    if (services.damageFeedback) {
        services.damageFeedback(object, level);
    }
}

bool SectorWorld::mainMonitorUsesInternalView(const SectorObject& object) {
    return services.internalView && services.internalView(object);
}

void SectorWorld::collisionImpact(SectorObject& object, const SectorObject& a) {
    if (services.impactVisual) {
        services.impactVisual(object, a);
    }
}

void SectorWorld::impactSound(SectorObject& object, const SectorObject& a) {
    if (services.impactAudio) {
        services.impactAudio(object, a);
    }
}
} // namespace x3fl::sector
