#include "live_sector.hpp"

#include "../game/data.hpp"
#include "live_fields.hpp"

#include <algorithm>
#include <unordered_map>

namespace x3fl::save {
namespace {

using LiveObject = sector::SectorObject;
using types::MainType;
using LiveInstance = engine3d::SceneInstance;
using Scene = engine3d::JobScene;

template <bool loading> struct WorldFields : detail::LiveFields<loading> {
    using detail::LiveFields<loading>::field;
    sector::SectorWorld& world;

    explicit WorldFields(sector::SectorWorld& sector) : world(sector) {}

    void field(ObjectRef& ref, LiveObject*& object) {
        if constexpr (loading) {
            object = ref.id ? world.find(ref.id) : nullptr;
        } else {
            ref.id = object ? object->id : 0;
        }
    }

    void field(InstanceRef& ref, LiveInstance*& node) {
        if constexpr (loading) {
            node = ref.id ? world.data.graph.find(ref.id) : nullptr;
        } else {
            ref = node ? InstanceRef{node->id, node->flags2} : InstanceRef{};
        }
    }

    void field(SceneRef& ref, Scene*& scene) {
        if constexpr (loading) {
            scene = ref.id ? world.data.graph.findScene(ref.id) : nullptr;
        } else {
            ref.id = scene ? scene->id : 0;
        }
    }

    template <typename A, typename B, std::size_t N>
    void field(std::array<A, N>& saved, std::array<B, N>& nodes) {
        for (std::size_t i = 0; i < N; ++i) {
            field(saved[i], nodes[i]);
        }
    }

    // O_LoadSaveBaseFields. Linux 0x081335d0 | Windows 0x00433410
    void base(SectorObject& saved, LiveObject& live) {
        auto& baseFields = saved.fields;
        auto& motion = live.flight;
        if constexpr (loading) {
            live.name = saved.name;
        } else {
            saved.name = live.name;
        }
        field(baseFields.speed, motion.speed);
        field(baseFields.desiredSpeed, motion.desiredSpeed);
        field(baseFields.rotation, motion.angles);
        field(baseFields.rotationSpeed, motion.rotationSpeed);
        field(baseFields.rotationRemaining, motion.rotationRemaining);
        field(baseFields.group, live.group);
        field(baseFields.flags, live.flags);
        field(baseFields.flags2, live.flags2);
        // Restoring container lists is a separate pass over X_TableNext order.
        if constexpr (!loading) {
            field(baseFields.container, live.parent);
        }
        field(baseFields.parent, live.creationParent);
        field(baseFields.glide, motion.glide);
        field(baseFields.instance, live.instance);
        field(baseFields.callbackGroup, live.replyGroup);
        field(baseFields.callbackCookie, live.replyCookie);
        field(baseFields.eventObjectId, live.eventObjectId);
        field(baseFields.cutId, live.cutId);
        field(baseFields.mass, live.mass);
        field(baseFields.radius, live.radius);
        field(baseFields.lastUpdateTime, motion.lastUpdateTime);
        field(baseFields.previousPosition, live.previousPosition);
        field(baseFields.previousAngles, live.previousAngles);
        field(baseFields.previousRotationSpeed, motion.previousRotationSpeed);
        field(baseFields.previousSpeed, motion.previousSpeed);
        field(baseFields.hull, live.hull);
        field(baseFields.attachmentOwner, live.attachmentOwner);
        field(baseFields.attachmentInstance, live.attachedInstance);
        field(baseFields.tractorBeam, live.tractorBeam);
        field(baseFields.tractorLocalPosition, live.tractorLocalPosition);
        field(baseFields.tractorLinkDistance, live.tractorLinkDistance);
        field(baseFields.tractorTarget, live.tractorTarget);
        field(baseFields.tractorSource, live.tractorSource);
        if constexpr (loading) {
            live.originalInstance = live.instance;
            live.hasInstance = live.instance != nullptr;
            live.hasTractorBeam = baseFields.tractorBeam.id != 0;
            if (auto* instance = live.instance) {
                live.instancePosition = instance->position;
                live.worldPosition = instance->worldPosition;
                motion.orientation = instance->rotation;
                live.worldRotation = instance->worldRotation;
                live.instanceFlags = instance->flags;
                live.instanceFlags2 = instance->flags2;
                live.bodyId = instance->bodyId;
                live.instanceSize = instance->size;
                live.instanceScale = instance->scale;
                live.inRenderScene = instance->scene != nullptr;
                live.bodySound = instance->soundId;
                live.soundFlags = instance->soundFlags;
                live.alphaOverride = instance->alphaOverride;
                live.skin = instance->skin;
            }
        }
    }

    // O_LoadSaveDockPorts. Linux 0x080fcce0 | Windows 0x0044bcf0
    void station(StationData& record, LiveObject& object) {
        field(record.motion.lastUpdateTime, object.dockUpdateTime);
        field(record.motion.dockPosition, object.dockPosition);
        field(record.motion.dockingApproach, object.dockingApproach);
        field(record.motion.lightStep, object.gateLightStep);
        field(record.motion.nextLightTime, object.gateLightNext);
        field(record.motion.dockState, object.factoryConnectionState);
        field(record.friendlyGroups, object.friendlyGroups);
        field(record.hostileGroups, object.hostileGroups);
        field(record.checkOtherRelation, object.adoptOtherHostility);
        if constexpr (loading) {
            object.dockPorts.resize(record.ports.size());
        } else {
            const auto* defs = world.data.scenes.dockPorts(object.type, object.subtype);
            record.ports.resize(defs ? defs->animatedDummies.size() : 0);
            record.savedPortCount = static_cast<int>(record.ports.size());
        }
        for (std::size_t i = 0; i < std::min(record.ports.size(), object.dockPorts.size()); ++i) {
            auto& savedPort = record.ports[i];
            auto& d = object.dockPorts[i];
            if constexpr (loading) {
                d.definition = static_cast<int>(i);
            }
            field(savedPort.animated, d.animated);
            field(savedPort.animatedCount, d.animatedCount);
            field(savedPort.paths, d.path);
            field(savedPort.pathCount, d.pathCount);
            field(savedPort.animationFlags, d.flags);
            field(savedPort.stage, d.stage);
            field(savedPort.updateTime, d.updateTime);
            field(savedPort.guideUntil, d.guideUntil);
        }
    }

    // O_LoadSaveShipData, O_LoadSaveTurretData. Linux 0x08134420, within 0x080fa530/0x080fb700 | Windows 0x00437670, 0x00436ae0
    void ship(ShipData& record, LiveObject& object) {
        station(record.station, object);
        field(record.collisionCount, object.closeObjectCount);
        field(record.collisions, object.closeObjects);
        field(record.courseInterval, object.courseInterval);
        field(record.courseStageTime, object.courseStageTime);
        field(record.courseStage, object.flight.courseStage);
        field(record.hue, object.hue);
        field(record.saturation, object.saturation);
        field(record.playerLight, object.light);
        field(record.dockPathIndex, object.dockPathIndex);
        field(record.courseParameters, object.courseParameters);
        field(record.avoidanceManeuver, object.avoidanceManeuver);
        field(record.courseEarliest, object.courseEarliest);
        field(record.courseUpdateTime, object.courseUpdateTime);
        field(record.courseDestination, object.courseTarget);
        field(record.avoidancePosition, object.avoidancePosition);
        field(record.coursePosition, object.coursePosition);
        field(record.dockPortIndex, object.dockPortIndex);
        field(record.courseType, object.flight.course);
        field(record.maxAvoidShield, object.maxAvoidShield);
        field(record.rotationScale, object.flight.rudderTuning);
        field(record.engineTuningFactor, object.flight.engineTuning);
        field(record.speedLimit, object.flight.speedLimit);
        field(record.maxSpeedOverride, object.flight.maxSpeedOverride);
        field(record.maxStrafeSpeedOverride, object.flight.maxStrafeOverride);
        field(record.courseHasTimeout, object.courseHasTimeout);
        field(record.courseTimeoutTime, object.courseTimeout);
        field(record.rotationAcceleration, object.flight.rotationAcceleration);
        field(record.laserEnergyTimes1000, object.laserEnergyTimes1000);
        field(record.launchReleaseTime, object.launchReleaseTime);
        field(record.launchRelativeRotation, object.launchRelativeRotation);
        field(record.launchRelativePosition, object.launchRelativePosition);
        field(record.flightMode, object.flight.profileMode);
        field(record.speedReductionFactor, object.slowdownFactor);
        field(record.speedReductionEndTime, object.slowdownUntil);
        field(record.damagePerSecond, object.ongoingDamagePerSecond);
        field(record.damageRemaining, object.ongoingDamageRemaining);
        if constexpr (!loading) {
            const auto* row = world.data.objects.find(object.type, object.subtype);
            record.turrets.resize(row ? std::get<types::Ship>(row->data).turrets.size() : 0);
            // O_Save clears the unused collision pointers in the live object as well as in its file image.
            for (int i = std::max(0, object.closeObjectCount);
                 i < static_cast<int>(object.closeObjects.size()); ++i) {
                object.closeObjects[i] = nullptr;
            }
        } else {
            // ORIGINAL_BEHAVIOR: Turrets added to TShips after the save retain the zeroed load-time basis.
            for (std::size_t i = record.turrets.size(); i < object.turrets.size(); ++i) {
                object.turrets[i].localOrientation = {};
            }
        }
        for (std::size_t i = 0; i < std::min(record.turrets.size(), object.turrets.size()); ++i) {
            auto& savedTurret = record.turrets[i];
            auto& live = object.turrets[i];
            field(savedTurret.angleX, live.alpha);
            field(savedTurret.angleY, live.beta);
            field(savedTurret.desiredX, live.desiredAlpha);
            field(savedTurret.desiredY, live.desiredBeta);
            field(savedTurret.localPosition, live.localPosition);
            field(savedTurret.localOrientation, live.localOrientation);
            field(savedTurret.recenterTime, live.recenterTime);
            field(savedTurret.callbackGroup, live.replyGroup);
            field(savedTurret.callbackCookie, live.replyCookie);
            field(savedTurret.earliestCompletion, live.earliestCompletion);
            field(savedTurret.timeout, live.timeout);
            field(savedTurret.aimObject, live.target);
        }
    }

    template <typename T> T& data(SectorObject& saved) {
        if (!std::holds_alternative<T>(saved.payload)) {
            saved.payload.emplace<T>();
        }
        return std::get<T>(saved.payload);
    }

    // O_Save, O_Load. Linux 0x080fa530, 0x080fb700 | Windows 0x0044b2e0, 0x0044b6b0
    void object(SectorObject& saved, LiveObject& object) {
        base(saved, object);
        switch (object.type) {
        case MainType::Ship:
            ship(data<ShipData>(saved), object);
            break;
        case MainType::Dock:
            station(data<StationData>(saved), object);
            break;

        case MainType::Factory: {
            auto& record = data<FactoryData>(saved);
            station(record.station, object);
            field(record.connectionParent, object.factoryHub);
            break;
        }

        case MainType::WarpGate: {
            auto& record = data<GateData>(saved);
            field(record.motion.lastUpdateTime, object.dockUpdateTime);
            field(record.motion.dockPosition, object.dockPosition);
            field(record.motion.dockingApproach, object.dockingApproach);
            field(record.motion.lightStep, object.gateLightStep);
            field(record.motion.nextLightTime, object.gateLightNext);
            field(record.motion.dockState, object.factoryConnectionState);
            field(record.expiry, object.gateExpiry);
            field(record.passages, object.gatePassages);
            break;
        }

        case MainType::Space: {
            auto& record = data<SpaceData>(saved);
            field(record.primary, object.primaryScene);
            field(record.galaxy, object.galaxyScene);
            field(record.dust, object.dustScene);
            field(record.background, object.backgroundType);
            field(record.stars, object.starsIndex);
            field(record.nebulas, object.nebulaIndex);
            field(record.flags, object.spaceFlags);
            field(record.size, object.sectorSize);
            field(record.videoPaused, object.videoPaused);
            field(record.videoIndex, object.videoIndex);
            field(record.spaceFields130, object.spaceFields130);
            field(record.backgroundAngles[0], object.backgroundAlpha);
            field(record.backgroundAngles[1], object.backgroundBeta);
            field(record.backgroundAngles[2], object.backgroundGamma);
            field(record.backgroundRotationRate, object.backgroundRotationRate);
            field(record.backgroundRotationTime, object.backgroundRotationTime);
            break;
        }

        case MainType::Sun: {
            auto& record = data<SunData>(saved);
            field(record.light, object.light);
            field(record.secondaryLight, object.ambientLight);
            break;
        }

        case MainType::Planet: {
            auto& planet = data<PlanetData>(saved);
            field(planet.light, object.light);
            field(planet.fog, object.planetFog);
            field(planet.color, object.planetLightColor);
            break;
        }

        case MainType::Bullet: {
            auto& record = data<BulletData>(saved);
            field(record.previousPosition, object.bullet.previousPosition);
            field(record.expiryTime, object.bulletExpires);
            field(record.firingObject, object.bulletSource);
            field(record.creationTime, object.bullet.created);
            field(record.light, object.light);
            field(record.localAnchor, object.bullet.localAnchor);
            field(record.localOrientation, object.bullet.localOrientation);
            field(record.localAim, object.bullet.localAim);
            field(record.localScatter, object.bullet.localScatter);
            field(record.laser, object.bullet.laser);
            field(record.flags, object.bullet.flags);
            field(record.longitudinalScale, object.bullet.longitudinalScale);
            field(record.lastHit, object.bullet.lastHit);
            field(record.chargeDeadline, object.bullet.chargeDeadline);
            field(record.chargedDamage, object.bullet.chargedDamage);
            break;
        }

        case MainType::Laser: {
            auto& record = data<LaserData>(saved);
            field(record.amount, object.wareCount);
            field(record.slot, object.laser.slot);
            field(record.nextShotTime, object.laser.nextShotTime);
            field(record.projectile, object.laser.projectile);
            break;
        }

        case MainType::Shield: {
            auto& record = data<ShieldData>(saved);
            field(record.amount, object.wareCount);
            field(record.charge, object.shieldCharge);
            field(record.rechargeResumeTime, object.shieldRechargeAfter);
            break;
        }

        case MainType::Missile: {
            auto& record = data<MissileData>(saved);
            field(record.amount, object.wareCount);
            field(record.launchIndex, object.missileLaunchIndex);
            field(record.field04, object.missileField04);
            field(record.field2c, object.missileField2c);
            field(record.hasAimPoint, object.missileHasAimPoint);
            field(record.aimPoint, object.missileAimPoint);
            field(record.steeringResumeTime, object.missileSteerResume);
            field(record.steeringHeld, object.missileSteerHold);
            field(record.launchTime, object.missileLaunchTime);
            field(record.launcher, object.missileLauncher);
            field(record.target, object.missileTarget);
            break;
        }

        case MainType::Energy:
        case MainType::Natural:
        case MainType::Bio:
        case MainType::Food:
        case MainType::Minerals:
        case MainType::Tech:
            field(data<WareData>(saved).amount, object.wareCount);
            break;
        case MainType::Debris:
            field(data<DebrisData>(saved).density, object.density);
            break;
        case MainType::ShipWreck:
        case MainType::FactoryWreck:
        case MainType::DockWreck:
            field(data<WreckData>(saved).density, object.density);
            break;
        case MainType::Nebula:
            field(data<NebulaData>(saved).parameters, object.nebulaParameters);
            break;

        case MainType::Camera: {
            auto& record = data<CameraData>(saved);
            field(record.source, object.cameraSource);
            field(record.destination, object.cameraTarget);
            field(record.desiredDistance, object.cameraDistance);
            field(record.wareCount, object.cameraWareCount);
            field(record.connectMode, object.cameraConnectMode);
            if constexpr (loading) {
                object.externalCamera = world.data.graph.find(record.camera.id);
            } else {
                record.camera.id = object.externalCamera ? object.externalCamera->id : 0;
            }
            break;
        }

        case MainType::Special: {
            auto& special = data<SpecialData>(saved);
            field(special.mapColorMode, object.specialMapColorMode);
            field(special.videoChannel, object.videoChannel);
            field(special.videoAssignment, object.videoAssignment);
            break;
        }

        default:
            break;
        }
    }

    void globals(SectorState& record) {
        field(record.mode, world.mode);
        field(record.simulationEnabled, world.simulationEnabled);
        field(record.clientDataFlags, world.clientDataFlags);
        field(record.sectorField1c, world.sectorField1c);
        field(record.sectorField20, world.sectorField20);
        field(record.sectorField34, world.sectorField34);
        field(record.inStoryCall, world.inStoryCall);
        field(record.laserShots, world.weapons.countedLaserShots);
        field(record.missilesFired, world.weapons.countedLaunches);
        field(record.laserHits, world.laserHits);
        field(record.missileHits, world.missileHits);
        field(record.distanceRemainder, world.flight.distanceRemainder);
        field(record.totalDistance, world.flight.totalDistance);
    }
};
} // namespace

// SA_Save. Linux 0x080f5ab0 | Windows 0x00446ed0
void captureSectorWorld(sector::SectorWorld& world, SectorState& image) {
    WorldFields<false> fields{world};
    fields.globals(image);
    image.takes = world.takes.saveState();
    image.player = {world.combat.player ? world.combat.player->id : 0};
    image.objects.clear();
    for (auto* object : world.objects()) {
        auto& saved = image.objects.emplace_back();
        saved.id = object->id;
        saved.type = object->type;
        saved.subtype = object->subtype;
        fields.object(saved, *object);
    }
}

// SA_Load, O_LinkIntoObjectList, SA_CleanUpObjects. Linux 0x080f7740, 0x080fd2e0, 0x080f1560 | Windows 0x00448bb0, 0x0044be70, 0x00443cd0
bool restoreSectorWorld(sector::SectorWorld& world, SectorState& image) {
    if (!world.objects().empty()) {
        return false;
    }
    std::unordered_map<int, int> containerIds;
    for (const auto& saved : image.objects) {
        containerIds.emplace(saved.id, saved.fields.container.id);
        if (!world.allocateForLoad(saved.type, saved.subtype, saved.id)) {
            world.reset();
            return false;
        }
    }
    WorldFields<true> fields{world};
    fields.globals(image);
    for (auto& saved : image.objects) {
        fields.object(saved, *world.find(saved.id));
    }
    for (auto* object : world.objects()) {
        world.linkLoadedObject(*object, world.find(containerIds.at(object->id)));
        if (object->type != MainType::Ship) {
            continue;
        }
        for (int i = 0; i < std::min<int>(object->closeObjectCount, object->closeObjects.size()); ++i) {
            const auto* other = object->closeObjects[i];
            auto delta = object->instance && other && other->instance
                             ? object->instance->position - other->instance->position
                             : engine3d::Vec3{};
            object->closeDistances[i] = engine3d::length(delta);
        }
        sector::setFlightMode(world.data.objects, *object, object->flight.profileMode, true, true);
    }
    for (auto* object : world.unlinked()) {
        if (object->type == MainType::Space) {
            continue;
        }
        object->flags |= sector::SectorObject::PendingRemoval;
        world.dropReferences(*object, false);
    }
    world.combat.player = world.find(image.player.id);
    return world.takes.restoreState(image.takes);
}
} // namespace x3fl::save
