#include "engine3d/fixed_math.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/sector_world.hpp"

#include <algorithm>
#include <cmath>

namespace x3::sector {
using namespace engine3d;

namespace {
void setHidden(SceneInstance& instance, bool hide) {
    if (hide) {
        instance.flags |= engine3d::InstanceFlag::Invisible;
    } else {
        instance.flags &= ~engine3d::InstanceFlag::Invisible;
    }
}

int angularAcceleration(int current, int previous, int frameTime) {
    int rate = frameTime ? mulDiv(sub(current, previous), 1000, frameTime) : 0;
    return rate >= -3275 && rate <= 3275 ? 0 : rate;
}

int speedChange(int speed, int previous, int frameTime) {
    if (!frameTime) {
        return 0;
    }
    int delta = sub(speed, previous);
    constexpr int kLimit = 2147418112;
    if (std::abs(std::int64_t(delta)) > mulDiv(kLimit, frameTime, 1000)) {
        return speed > previous ? kLimit : -kLimit;
    }
    return mulDiv(delta, 1000, frameTime);
}

void motionAngles(SceneInstance& hull, Vec3 previous) {
    Vec3 delta = hull.position - previous;
    auto& angle = hull.motionAngles;
    angle.gamma = 0;
    if (!(delta.x || delta.y || delta.z)) {
        angle.alpha = 0;
        angle.beta = 0x4000;
        return;
    }
    auto local = transformByRows(delta, hull.rotation);
    angle.alpha = atan2Angle(local.x, local.y);
    float x = float(normalize(local).x) / kFixedOne;
    // ORIGINAL_BUG: The tilt uses normalized X and treats the arccosine in radians as a 16.16 turn.
    // TC 0x0045bcd5 and AP 0x0045b205 keep the x87 result. FL 0x00464b8c calls acosf.
    double tilt = gameEdition() == GameEdition::FL ? std::acos(x) : std::acos(double(x));
    angle.beta = 0x4000 - Angle(truncateToWord(tilt * kFixedOne));
}
}

// Sector_IntegrateObjectMotion. Linux 0x0811b250 | Windows 0x00463000 (engine glow and maneuvering thrusters)
void SectorWorld::updateShipEngines(SectorObject& ship, int top, int frameDeltaMs, int previousSpeed,
                                    Vec3 previousRates) {
    auto& root = *ship.instance;
    int glow = mapClampedRange(0, top, root.size / 4, root.size / 2, ship.flight.speed);
    int thrust = mapClampedRange(0, top, 0x4000, 0x20000, ship.flight.speed);
    int accel = speedChange(ship.flight.speed, previousSpeed, frameDeltaMs);
    auto rates = ship.flight.rotationSpeed;
    int pitch = angularAcceleration(rates.x, previousRates.x, frameDeltaMs);
    int yaw = angularAcceleration(rates.y, previousRates.y, frameDeltaMs);
    int roll = angularAcceleration(rates.z, previousRates.z, frameDeltaMs);
    bool trackDirection = false;
    for (auto* instance : root.children) {
        if (instance->flags & engine3d::InstanceFlag::RollTowardCamera) {
            data.graph.setSize(*instance, glow);
        }
        if (!(instance->flags2 & 1)) {
            continue;
        }
        unsigned mask = instance->cockpit;
        bool main = mask & EngineNozzleFlag::MainEngine;
        bool alternate = mask & EngineNozzleFlag::AlternateEngine;
        bool profile = ship.flags2 & SectorObject::AlternateEngineBank;
        bool maneuver = mask && !main && !alternate;
        if (main || !mask) {
            setHidden(*instance, !(mask & EngineNozzleFlag::ShowEngineBody) || profile);
        }
        if (alternate || !mask) {
            setHidden(*instance, !(mask & EngineNozzleFlag::ShowEngineBody) || !profile);
        }
        int z = maneuver ? 655 : thrust;
        if ((mask & EngineNozzleFlag::BrakingJet) && !alternate && accel < 0) {
            z = add(z, 4 * kFixedOne);
        }
        if ((mask & EngineNozzleFlag::PositivePitchJet)
                ? pitch > 0
                : (mask & EngineNozzleFlag::NegativePitchJet) && pitch < 0) {
            z = add(z, kFixedOne);
        }
        if ((mask & EngineNozzleFlag::PositiveYawJet)
                ? yaw > 0
                : (mask & EngineNozzleFlag::NegativeYawJet) && yaw < 0) {
            z = add(z, kFixedOne);
        }
        if ((mask & EngineNozzleFlag::PositiveRollJet)
                ? roll > 0
                : (mask & EngineNozzleFlag::NegativeRollJet) && roll < 0) {
            z = add(z, kFixedOne);
        }
        int current = instance->scale.z;
        int step = 262 * frameDeltaMs;
        z = std::clamp(z, sub(current, step), add(current, step));
        if (z != current) {
            if (maneuver && ((instance->flags & engine3d::InstanceFlag::Invisible) != 0) != (z <= 655)) {
                setInvisible(*instance, z <= 655);
            }
            // ORIGINAL_BEHAVIOR: A maneuver jet reaching idle is hidden without writing its final scale.
            if (!maneuver || z > 655) {
                data.graph.setScale(*instance, {kFixedOne, kFixedOne, z});
            }
        }
        trackDirection |= !maneuver;
    }
    if (trackDirection) {
        motionAngles(root, ship.previousPosition);
    }
}
} // namespace x3::sector
