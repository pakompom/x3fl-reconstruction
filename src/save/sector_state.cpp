#include "sector_state.hpp"

#include "field_codec.hpp"

#include <algorithm>
#include <unordered_map>

namespace x3fl::save {
namespace {
constexpr std::uint32_t kSectorSectionVersion = 2;
constexpr std::uint32_t kTakeHeaderBytes = 5 * sizeof(std::uint32_t);
using detail::Fields;
using detail::ObjectIndex;

// Linux 0x081335d0 | Windows 0x00433410 (O_LoadSaveBaseFields)
void base(Fields& io, ObjectFields& baseFields) {
    io.fields(baseFields.speed, baseFields.desiredSpeed, baseFields.rotation, baseFields.rotationSpeed,
              baseFields.rotationRemaining);
    std::int32_t group = baseFields.group;
    io.field(group);
    if (io.in) {
        baseFields.group = static_cast<std::int16_t>(group);
    }
    io.fields(baseFields.flags, baseFields.flags2, baseFields.container, baseFields.parent, baseFields.glide,
              baseFields.instance, baseFields.callbackGroup, baseFields.callbackCookie,
              baseFields.eventObjectId, baseFields.cutId, baseFields.mass, baseFields.radius,
              baseFields.lastUpdateTime, baseFields.previousPosition, baseFields.previousAngles,
              baseFields.previousRotationSpeed, baseFields.previousSpeed, baseFields.hull,
              baseFields.attachmentOwner, baseFields.attachmentInstance, baseFields.tractorTarget,
              baseFields.tractorSource, baseFields.tractorLinkDistance, baseFields.tractorLocalPosition,
              baseFields.tractorBeam);
}

// Linux 0x080fcce0 | Windows 0x0044bcf0 (O_LoadSaveDockPorts)
bool ports(Fields& io, StationData& station, const SectorObject& object) {
    int count = io.host.dockPortCount(object.type, object.subtype);
    // ORIGINAL_BEHAVIOR: The saved count remains in the object, but the live
    // type definition determines how many records are actually consumed.
    if (io.in) {
        station.savedPortCount = static_cast<std::int32_t>(io.in->u32());
    } else {
        io.out->u32(count);
    }
    if (io.in) {
        station.ports.clear();
    }
    for (int i = 0; i < count; ++i) {
        if (!io.objectVersion()) {
            return false;
        }
        if (io.in) {
            station.ports.emplace_back();
        }
        if (static_cast<std::size_t>(i) >= station.ports.size()) {
            return false;
        }
        auto& port = station.ports[i];
        io.fields(port.animated, port.animatedCount, port.paths, port.pathCount, port.stage, port.updateTime,
                  port.animationFlags, port.guideUntil);
    }
    return io.good();
}

// A mismatched base record consumes its version word and leaves the derived record to be read.
void motionFields(Fields& io, ContainerMotion& motion) {
    io.versionedFields(motion.lastUpdateTime, motion.dockPosition, motion.dockingApproach, motion.lightStep,
                       motion.nextLightTime, motion.dockState);
}

// Linux 0x080fa898 / 0x080fbf10 (inlined) | Windows 0x00436880
void stationFields(Fields& io, StationData& station, const SectorObject& object) {
    motionFields(io, station.motion);
    if (io.objectVersion() && ports(io, station, object)) {
        io.fields(station.friendlyGroups, station.hostileGroups, station.checkOtherRelation);
    }
}

// Linux 0x08134420 | Windows 0x00437670 (O_LoadSaveShipData)
void shipFields(Fields& io, ShipData& ship) {
    io.fields(ship.collisionCount, ship.collisions, ship.courseInterval, ship.courseUpdateTime,
              ship.courseStageTime, ship.courseStage, ship.hue, ship.saturation, ship.courseDestination,
              ship.avoidancePosition, ship.coursePosition, ship.dockPortIndex, ship.dockPathIndex,
              ship.courseType, ship.courseParameters, ship.playerLight, ship.maxAvoidShield,
              ship.rotationScale, ship.engineTuningFactor, ship.speedLimit, ship.maxSpeedOverride,
              ship.maxStrafeSpeedOverride, ship.avoidanceManeuver, ship.courseEarliest, ship.courseHasTimeout,
              ship.courseTimeoutTime, ship.rotationAcceleration, ship.laserEnergyTimes1000, ship.flightMode,
              ship.launchRelativeRotation, ship.launchRelativePosition, ship.launchReleaseTime,
              ship.speedReductionFactor, ship.speedReductionEndTime, ship.damagePerSecond,
              ship.damageRemaining);
}

// Linux in O_Save 0x080fa530 / O_Load 0x080fb700 | Windows 0x00436ae0 (O_LoadSaveTurretData)
bool turrets(Fields& io, ShipData& ship, const SectorObject& object) {
    int count = io.in ? static_cast<std::int32_t>(io.in->u32()) : io.host.turretCount(object);
    if (io.out) {
        io.out->u32(count);
    }
    for (int i = 0; i < count; ++i) {
        if (!io.objectVersion()) {
            return false;
        }
        if (io.in) {
            ship.turrets.emplace_back();
        }
        if (static_cast<std::size_t>(i) >= ship.turrets.size()) {
            return false;
        }
        auto& turret = ship.turrets[i];
        io.fields(turret.angleX, turret.angleY, turret.desiredX, turret.desiredY, turret.localPosition,
                  turret.localOrientation, turret.recenterTime, turret.callbackGroup, turret.callbackCookie,
                  turret.earliestCompletion, turret.timeout, turret.aimObject);
    }
    return io.good();
}

template <class T, class Fn> bool payload(Fields& io, SectorObject& object, Fn transfer) {
    if (io.in) {
        object.payload.emplace<T>();
    }
    auto* data = std::get_if<T>(&object.payload);
    return data && transfer(*data) && io.good();
}

template <class T, class... Members>
bool versionedPayload(Fields& io, SectorObject& object, Members T::*... members) {
    if (!io.objectVersion()) {
        return false;
    }
    return payload<T>(io, object, [&](T& data) {
        io.fields(data.*members...);
        return true;
    });
}

// Linux 0x080fa530 / 0x080fb700 | Windows 0x0044b2e0 / 0x0044b6b0 (O_Save / O_Load)
bool objectFields(Fields& io, SectorObject& object) {
    if (!io.objectVersion()) {
        return false;
    }
    base(io, object.fields);
    if (!io.text(object.name)) {
        return false;
    }
    switch (object.type) {
    case ObjectType::Ship:
        return payload<ShipData>(io, object, [&](auto& ship) {
            // ORIGINAL_BEHAVIOR: Saving clears unused collision references in the live ship.
            if (io.out && ship.collisionCount < 5) {
                std::fill(ship.collisions.begin() + std::max(0, ship.collisionCount), ship.collisions.end(),
                          ObjectRef{});
            }
            stationFields(io, ship.station, object);
            if (!io.objectVersion()) {
                return false;
            }
            shipFields(io, ship);
            return turrets(io, ship, object);
        });
    // Linux 0x080fa898 / 0x080fbf10 (inlined) | Windows 0x00436880
    case ObjectType::Dock:
        return payload<StationData>(io, object, [&](auto& station) {
            stationFields(io, station, object);
            return io.objectVersion();
        });
    // Linux 0x080fad08 / 0x080fbaa8 (inlined) | Windows 0x004369b0
    case ObjectType::Factory:
        return payload<FactoryData>(io, object, [&](auto& factory) {
            stationFields(io, factory.station, object);
            return io.versionedFields(factory.connectionParent);
        });
    // Linux 0x080fb278 / 0x080fc060 (inlined) | Windows 0x0043b910
    case ObjectType::WarpGate:
        return payload<GateData>(io, object, [&](auto& gate) {
            motionFields(io, gate.motion);
            return io.versionedFields(gate.expiry, gate.passages);
        });
    // Linux 0x080fab08 / 0x080fbc78 (inlined) | Windows 0x00439690
    case ObjectType::Laser:
        return payload<LaserData>(io, object, [&](auto& laser) {
            io.versionedFields(laser.amount);
            return io.versionedFields(laser.slot, laser.nextShotTime, laser.projectile);
        });
    // Linux 0x080fa9f8 / 0x080fba50 (inlined) | Windows 0x00439880
    case ObjectType::Missile:
        return payload<MissileData>(io, object, [&](auto& missile) {
            io.versionedFields(missile.amount);
            return io.versionedFields(missile.field04, missile.launchTime, missile.launcher, missile.target,
                                      missile.hasAimPoint, missile.aimPoint, missile.launchIndex,
                                      missile.field2c, missile.steeringResumeTime, missile.steeringHeld);
        });
    // Linux 0x080fb230 / 0x080fbcd0 (inlined) | Windows 0x00439e70
    case ObjectType::Shield:
        return payload<ShieldData>(io, object, [&](auto& shield) {
            io.versionedFields(shield.amount);
            return io.versionedFields(shield.charge, shield.rechargeResumeTime);
        });

    case ObjectType::Asteroid:
        return io.objectVersion();
    // Linux 0x080fa620 / 0x080fb9d0 (inlined) | Windows 0x00439ff0
    case ObjectType::Bullet:
        return versionedPayload(
            io, object, &BulletData::expiryTime, &BulletData::firingObject, &BulletData::creationTime,
            &BulletData::light, &BulletData::localAnchor, &BulletData::localOrientation,
            &BulletData::localAim, &BulletData::localScatter, &BulletData::laser, &BulletData::flags,
            &BulletData::longitudinalScale, &BulletData::lastHit, &BulletData::previousPosition,
            &BulletData::chargeDeadline, &BulletData::chargedDamage);
    // Linux 0x080faf18 / 0x080fba10 (inlined) | Windows 0x00434d60
    case ObjectType::Space:
        return versionedPayload(
            io, object, &SpaceData::primary, &SpaceData::galaxy, &SpaceData::dust, &SpaceData::background,
            &SpaceData::stars, &SpaceData::nebulas, &SpaceData::flags, &SpaceData::size,
            &SpaceData::spaceFields130, &SpaceData::backgroundAngles, &SpaceData::backgroundRotationRate,
            &SpaceData::backgroundRotationTime, &SpaceData::videoPaused, &SpaceData::videoIndex);
    // Linux 0x080faed8 / 0x080fbd68 (inlined) | Windows 0x0043b050
    case ObjectType::Sun:
        return versionedPayload(io, object, &SunData::light, &SunData::secondaryLight);
    // Linux 0x080fae60 / 0x080fbbf8 (inlined) | Windows 0x0043b220
    case ObjectType::Planet:
        return versionedPayload(io, object, &PlanetData::color, &PlanetData::fog, &PlanetData::light);
    case ObjectType::Energy:
    case ObjectType::Natural:
    case ObjectType::Bio:
    case ObjectType::Food:
    case ObjectType::Minerals:
    case ObjectType::Tech:
        return versionedPayload(io, object, &WareData::amount);
    case ObjectType::Debris:
        return versionedPayload(io, object, &DebrisData::density);
    case ObjectType::DockWreck:
    case ObjectType::FactoryWreck:
    case ObjectType::ShipWreck:
        return versionedPayload(io, object, &WreckData::density);
    // Linux 0x080fb0a0 / 0x080fbbb8 (inlined) | Windows 0x0043b540
    case ObjectType::Camera:
        return versionedPayload(io, object, &CameraData::source, &CameraData::destination,
                                &CameraData::desiredDistance, &CameraData::wareCount,
                                &CameraData::connectMode, &CameraData::camera);
    // Linux 0x080fb490 / 0x080fc020 (inlined) | Windows 0x0043c1b0
    case ObjectType::Special:
        return versionedPayload(io, object, &SpecialData::mapColorMode, &SpecialData::videoChannel,
                                &SpecialData::videoAssignment);
    // Linux 0x080fb128 / 0x080fbd28 (inlined) | Windows 0x0043c3b0
    case ObjectType::Nebula:
        return versionedPayload(io, object, &NebulaData::parameters);
    default:
        return true;
    }
}

// Linux within SA_Save 0x080f5ab0 / SA_Load 0x080f7740 | Windows 0x00432d80
void globals(Fields& io, SectorState& state) {
    io.fields(state.mode, state.simulationEnabled, state.sectorField1c, state.sectorField20,
              state.sectorField34, state.clientDataFlags, state.laserShots, state.missilesFired,
              state.laserHits, state.missileHits, state.distanceRemainder, state.totalDistance,
              state.inStoryCall);
}

// Linux 0x08123aa0 | Windows 0x00469fa0 (ST_SaveTake)
bool writeTake(Fields& io, CutsceneTake& take) {
    auto& out = *io.out;
    out.cookie("STAK");
    out.u32(kTakeHeaderBytes);
    int paths = take.renderTake.id ? io.host.cutPathCount(take.renderTake) : 0;
    io.fields(take.id, take.renderTake.id, take.space, take.takeField10, paths);
    if (paths > 0 && static_cast<std::size_t>(paths) > take.pathObjects.size()) {
        return false;
    }
    for (int i = 0; i < paths; ++i) {
        io.field(take.pathObjects[i]);
    }
    return out.good();
}

// Linux 0x08123bb0 | Windows 0x0046a0f0 (ST_LoadTake)
bool readTake(Fields& io, CutsceneTake& take, const SectorState& state) {
    auto& in = *io.in;
    // The native implementation reads the caller's byte count into five words.
    // Only its 20-byte record is defined.
    if (!in.cookie("STAK") || in.u32() != kTakeHeaderBytes) {
        return false;
    }
    io.field(take.id);
    auto renderId = static_cast<std::int32_t>(in.u32());
    if (renderId) {
        take.renderTake = io.scene->restoreTake(renderId);
    }
    io.fields(take.space, take.takeField10);
    if (take.space.id && state.objects[io.ids.at(take.space.id)].type != ObjectType::Space) {
        take.space = {};
    }
    auto paths = static_cast<std::int32_t>(in.u32());
    for (int i = 0; i < paths && in.good(); ++i) {
        ObjectRef obj;
        io.field(obj);
        take.pathObjects.push_back(obj);
    }
    return in.good();
}
}

// Linux 0x080f5ab0 | Windows 0x00446ed0 (SA_Save)
bool writeSectors(Writer& out, SectorState& state, SectorSaveHost& host) {
    host.captureSectorState(state);
    ObjectIndex ids;
    Fields io{nullptr, &out, host, ids};
    out.cookie("SECT");
    out.u32(kSectorSectionVersion);
    globals(io, state);
    out.u32(state.player.id);
    out.u32(out.checkedCount(state.objects.size()));
    for (auto& object : state.objects) {
        out.u32(object.id);
        // ORIGINAL_BEHAVIOR: Subtype is sign-extended before OR with the high word.
        out.u32((std::uint32_t(object.type) << 16) | static_cast<std::uint32_t>(object.subtype));
    }
    for (auto& object : state.objects) {
        out.cookie("SOBJ");
        out.u32(object.id);
        // ORIGINAL_BUG: SA_Save ignores both O_Save and ST_SaveTake failures.
        objectFields(io, object);
    }
    out.u32(out.checkedCount(state.takes.size()));
    for (auto& take : state.takes) {
        writeTake(io, take);
    }
    out.cookie("/SEC");
    return out.good();
}

// Linux 0x080f7740 | Windows 0x00448bb0 (SA_Load)
bool readSectors(Reader& in, SectorState& state, SceneState& scene, SectorSaveHost& host) {
    host.reloadTypes();
    if (!in.cookie("SECT") || in.u32() != kSectorSectionVersion) {
        return false;
    }
    ObjectIndex ids;
    Fields io{&in, nullptr, host, ids, &scene};
    state = {};
    globals(io, state);
    auto playerId = static_cast<std::int32_t>(in.u32());
    int count = static_cast<std::int32_t>(in.u32());
    for (int i = 0; i < count && in.good(); ++i) {
        SectorObject object;
        object.id = static_cast<std::int32_t>(in.u32());
        auto type = in.u32();
        object.type = static_cast<ObjectType>((type >> 16) & 0xff);
        object.subtype = static_cast<std::int16_t>(type);
        ids[object.id] = state.objects.size();
        state.objects.push_back(std::move(object));
    }
    for (int i = 0; i < count; ++i) {
        if (!in.cookie("SOBJ")) {
            return false;
        }
        auto it = ids.find(static_cast<std::int32_t>(in.u32()));
        if (it == ids.end() || !objectFields(io, state.objects[it->second])) {
            return false;
        }
    }
    int takeCount = static_cast<std::int32_t>(in.u32());
    for (int i = 0; i < takeCount; ++i) {
        CutsceneTake take;
        if (!readTake(io, take, state)) {
            return false;
        }
        state.takes.push_back(std::move(take));
    }
    host.linkObjectsAndCleanUp(state);
    state.player.id =
        playerId && std::any_of(state.objects.begin(), state.objects.end(),
                                [playerId](const auto& object) { return object.id == playerId; })
            ? playerId
            : 0;
    return in.cookie("/SEC");
}

} // namespace x3fl::save
