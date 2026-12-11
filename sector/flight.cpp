#include "flight.hpp"

#include "../engine3d/scene_jobs.hpp"
#include "../system/settings_flags.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace x3fl::sector {
using namespace engine3d;

namespace {

const types::ObjectType& record(const types::ObjectDatabase& database, MainType kind, int subtype) {
    const auto* typeRecord = database.find(kind, subtype);
    if (!typeRecord) {
        throw std::out_of_range("motion references an absent object definition");
    }
    return *typeRecord;
}

int tuned(int base, int bonus) {
    return bonus ? fixedMul(base, add(kFixedOne, bonus)) : base;
}

bool any(Vec3 v) {
    return v.x || v.y || v.z;
}

Basis matrix(Vec3 angles) {
    Basis result{};
    fromEuler(result, {angles.x, angles.y, angles.z});
    return result;
}

} // namespace

// Linux 0x080f18f0 | Windows 0x00443ee0
int typeMaxSpeed(const types::ObjectDatabase& database, MainType kind, int subtype) {
    switch (kind) {
    case MainType::Bullet:
        return std::get<types::Bullet>(record(database, kind, subtype).data).speed;
    case MainType::Ship:
        return std::get<types::Ship>(record(database, kind, subtype).data).maxSpeed;
    case MainType::Missile:
        return std::get<types::Missile>(record(database, kind, subtype).data).speed;
    case MainType::Camera:
        return 1000000;
    default:
        return 0;
    }
}

// Linux 0x080f1970 | Windows 0x00443f60
int typeAcceleration(const types::ObjectDatabase& database, MainType kind, int subtype) {
    if (kind == MainType::Ship) {
        return std::get<types::Ship>(record(database, kind, subtype).data).acceleration;
    }
    if (kind == MainType::Missile) {
        return std::get<types::Missile>(record(database, kind, subtype).data).acceleration;
    }
    return 0;
}

// Linux 0x0810f840 | Windows 0x0045a5c0
int tunedTopSpeed(const types::ObjectDatabase& database, const SectorObject& object) {
    int base = typeMaxSpeed(database, object.type, object.subtype);
    return object.type == MainType::Ship ? tuned(base, object.flight.engineTuning) : base;
}

// Linux 0x0810f8a0 | Windows 0x0045a610
int acceleration(const types::ObjectDatabase& database, const SectorObject& object) {
    if (object.type == MainType::Camera) {
        return 1000000;
    }
    int base = typeAcceleration(database, object.type, object.subtype);
    return object.type == MainType::Ship ? tuned(base, object.flight.engineTuning) : base;
}

// Linux 0x0810f640 | Windows 0x0045a450
int maxSpeed(const SectorCombat& combat, SectorObject& object, int now) {
    auto& flightState = object.flight;
    if (object.type == MainType::Ship && flightState.maxSpeedOverride >= 0) {
        return flightState.maxSpeedOverride;
    }
    int speed = tunedTopSpeed(combat.database, object);
    if (object.type == MainType::Ship) {
        int hull = combat.maxHull(object);
        if (hull > 0) {
            int low = hull / 10;
            int high = engine3d::wrappingProduct(90, hull) / 100;
#ifdef _WIN32
            low = engine3d::wrappingProduct(10, hull) / 100;
#endif
            int crawl = engine3d::wrappingProduct(30, speed) / 100;
            int mean = add(crawl, speed) / 2;
            if (low == high) {
                speed = mean;
            } else if (object.hull <= low) {
                speed = crawl;
            } else if (object.hull < high) {
                int width = sub(high, low);
                int slope = sub(speed, crawl);
                int center = add(high, low);
                if (object.hull <= 65535 && width <= 65535) {
                    speed = add(mean, mulDiv(slope, sub(engine3d::wrappingProduct(2, object.hull), center),
                                             engine3d::wrappingProduct(2, width)));
                } else {
                    speed = add(mean, mulDiv(slope, sub(object.hull, center / 2), width));
                }
            }
        }
        if (object.slowdownFactor) {
            // ORIGINAL_BEHAVIOR: A speed query clears expired bullet slowdown. At the exact
            // deadline slowdown still applies, and a nonnegative override bypasses expiry.
            if (sub(now, object.slowdownUntil) <= 0) {
                speed = fixedMul(speed, sub(kFixedOne, object.slowdownFactor));
            } else {
                object.slowdownUntil = object.slowdownFactor = 0;
            }
        }
        if (object.group == 10 && flightState.speedLimit >= 0) {
            speed = std::min(speed, flightState.speedLimit);
        }
    }
    if (object.parent && (object.parent->flags2 & 0x8000u)) {
        speed = std::min(speed, 20000);
    }
    return speed;
}

// Linux 0x0805d2b0 | Windows 0x004cf5c0
void updateThrottleTarget(const SectorCombat& combat, SectorObject& object, ThrottleInput& input,
                          int direction, int now, int realTime, int frameDeltaMs) {
    int maximum = maxSpeed(combat, object, now);
    int increment = mulDiv(maximum, std::min(frameDeltaMs, 100), 750);
    if (maximum) {
        increment = mulDiv(increment, add(maximum / 4, engine3d::wrappingAbs(object.flight.speed)), maximum);
    }
    if (object.flags & SectorObject::Autopilot) {
        return;
    }
    if (increment > 250) {
        input.accelerationRequested = true;
    }
    input.touched = true;
    input.inputFlags &= ~system::InputFlag::ThrottleActive;
    if (!direction) {
        input.lastDirection = 0;
        input.lastStopTime = 0;
        object.flight.desiredSpeed = 0;
        return;
    }
    int old = object.flight.desiredSpeed;
    // ORIGINAL_BEHAVIOR: Crossing zero latches neutral for up to one real-time second when
    // the player keeps the key held. Changing direction releases the latch immediately.
    if (!old && input.lastStopTime && std::uint32_t(sub(realTime, input.lastStopTime)) < 1000 &&
        ((direction < 0) == (input.lastDirection < 0))) {
        return;
    }
    input.lastStopTime = 0;
    increment = std::max(1, increment);
    int speed = direction < 0 ? std::max(-5000, sub(old, increment)) : std::min(maximum, add(old, increment));
    if (speed == 0 || (old && ((old < 0) != (speed < 0)))) {
        input.lastStopTime = realTime;
        speed = 0;
    }
    object.flight.desiredSpeed = speed;
    input.lastDirection = direction;
}

// Linux 0x0805d450 | Windows inline in CL_ProcessPlayerInput at 0x004d22e6
void increaseThrottle(const SectorCombat& combat, SectorObject& object, ThrottleInput& input, int now,
                      int frameDeltaMs) {
    int maximum = maxSpeed(combat, object, now);
    if (object.flags & SectorObject::Autopilot) {
        return;
    }
    input.inputFlags &= ~system::InputFlag::ThrottleActive;
    int current = object.flight.speed;
    if (current < maximum) {
        int change = mulDiv(acceleration(combat.database, object), frameDeltaMs, 150);
        object.flight.desiredSpeed = maximum;
        object.flight.speed = std::min(maximum, add(current, std::min(change, sub(maximum, current))));
        input.accelerationRequested = true;
        input.boostRequested = true;
    }
}

// Linux 0x0810f920 | Windows 0x0045a680
int maxStrafeSpeed(const types::ObjectDatabase& database, const SectorObject& object) {
    if (object.type == MainType::Ship && object.flight.maxStrafeOverride >= 0) {
        return object.flight.maxStrafeOverride;
    }
    int factor = database.global(isBigShip(object, database) ? types::SG_MAXSTRAFEFACTOR_BIGSHIP
                                                             : types::SG_MAXSTRAFEFACTOR_SMALLSHIP,
                                 0);
    return fixedMul(factor, tunedTopSpeed(database, object));
}

// Linux 0x0810bbe0 | Windows 0x00457280
int dockingSpeed(const SectorCombat& combat, SectorObject& object, int now) {
    int speed = maxSpeed(combat, object, now);
    return speed > 80003 ? speed / 4 : 20000;
}

// Linux 0x0810f9f0 / 0x0810fa60 / 0x0810fad0 | Windows 0x0045a7d0 / 0x0045a830 / 0x0045a890
Vec3 rotationSteps(const types::ObjectDatabase& database, const SectorObject& object) {
    auto& step = record(database, object.type, object.subtype).common.rotationStep;
    int bonus = object.type == MainType::Ship ? object.flight.rudderTuning : 0;
    // ORIGINAL_BEHAVIOR: The exported GetStepX returns column Y and GetStepY returns X. The integrator calls
    // GetStepY for its first angle and GetStepX for its second, restoring this order.
    return {tuned(step[0], bonus), tuned(step[1], bonus), tuned(step[2], bonus)};
}

// Linux 0x0810f210 | Windows 0x00459fc0
const Basis& flightOrientation(const SectorObject& object) {
    if (object.type == MainType::Ship) {
        return object.flight.flightOrientation;
    }
    return object.instance ? object.instance->rotation : object.flight.orientation;
}

// Linux 0x0810f240 / 0x081341c0 | Windows 0x00459fe0
void setFlightMode(const types::ObjectDatabase& database, SectorObject& object, int mode, bool immediate,
                   bool force) {
    auto& flightState = object.flight;
    if (object.type != MainType::Ship || (mode == flightState.profileMode && !force)) {
        return;
    }
    auto& ship = std::get<types::Ship>(record(database, object.type, object.subtype).data);
    flightState.profileMode = mode;
    object.flags2 &= ~SectorObject::AlternateEngineBank;
    flightState.desiredFlightAngles = {};
    if (mode != -1 && ship.flightProfile != -1) {
        auto& profile = database.flight.at(ship.flightProfile).at(mode);
        if (profile.flags & 1) {
            object.flags2 |= SectorObject::AlternateEngineBank;
        }
        auto& a = profile.angles;
        flightState.desiredFlightAngles = {a[0], a[1], a[2]};
    }
    if (immediate) {
        flightState.flightAngles = flightState.desiredFlightAngles;
        flightState.flightAngularVelocity = {};
        auto offset = matrix(flightState.flightAngles);
        multiply(offset, flightState.orientation, flightState.flightOrientation);
    }
}

// Linux 0x0810e040 | Windows 0x00458f30
void setRotationSpeeds(SectorObject& object, Vec3 rates) {
    object.flight.rotationSpeed = rates;
    if (!any(rates)) {
        object.flight.rotationRemaining = {};
    }
}

// Linux 0x080f1f80 | Windows 0x00444500
AxisMotion integrateRotationAxis(int remaining, int velocity, int maximum, int accel, int frameTime) {
    int frameDeltaMs = fixedDiv(frameTime, 1000);
    if (!maximum) {
        return {};
    }
    accel = std::max(accel, 1);
    int stopTime = fixedDiv(velocity, accel);
    auto speedUp = [&] {
        return AxisMotion{add(velocity, fixedMul(frameDeltaMs, accel)), fixedMul(velocity, frameDeltaMs)};
    };
    if (velocity < 0) {
        int reverseTime = sub(0, stopTime);
        if (frameDeltaMs > reverseTime) {
            return {0, fixedMul(velocity, reverseTime)};
        }
        return speedUp();
    }
    // ORIGINAL_BEHAVIOR: Both the stopping distance and the displacement while accelerating
    // use velocity times time, without the usual half-acceleration term.
    int brakeDistance = fixedMul(velocity, stopTime);
    if (brakeDistance > remaining) {
        if (frameDeltaMs > stopTime) {
            return {0, brakeDistance};
        }
        return {sub(velocity, fixedMul(frameDeltaMs, accel)), fixedMul(velocity, frameDeltaMs)};
    }
    int unreserved = sub(remaining, brakeDistance);
    int runTime = fixedDiv(unreserved, maximum);
    if (frameDeltaMs <= runTime) {
        int ramp = fixedDiv(sub(maximum, velocity), accel);
        if (frameDeltaMs < ramp) {
            return speedUp();
        }
        return {maximum, add(fixedMul(velocity, ramp), fixedMul(maximum, sub(frameDeltaMs, ramp)))};
    }
    int peak = add(velocity, fixedMul(runTime, accel));
    if (peak >= maximum) {
        runTime = fixedDiv(sub(maximum, velocity), accel);
        peak = maximum;
    }
    int rampDistance = fixedMul(velocity, runTime);
    int atPeak = std::max(0, sub(unreserved, rampDistance));
    int coastTime = fixedDiv(atPeak, peak);
    if (frameDeltaMs > add(runTime, coastTime)) {
        int brake = sub(sub(frameDeltaMs, runTime), coastTime);
        return {sub(peak, fixedMul(brake, accel)), add(add(rampDistance, atPeak), fixedMul(peak, brake))};
    }
    return {peak, add(rampDistance, fixedMul(peak, sub(frameDeltaMs, runTime)))};
}

namespace {
Vec3 position(const SectorObject& object) {
    return object.instance ? object.instance->position : object.instancePosition;
}

double negativeRadians(int a) {
    return double(static_cast<Angle>(-a)) * (2.0 * std::numbers::pi / kFixedOne);
}

int normalizedAngle(int x, int y, Diagnostic report) {
    if (!(x || y)) {
        if (report) {
            report("X_Norm2: Nullvektor!\n");
        }
        return atan2Angle(0, 0);
    }
    double divisor = std::sqrt(double(x) * x + double(y) * y) / kFixedOne;
#ifdef _WIN32
    double reciprocal = 1.0 / divisor;
    return atan2Angle(int(x * reciprocal), int(y * reciprocal));
#else
    return atan2Angle(int(x / divisor), int(y / divisor));
#endif
}

// Linux 0x0810ab20 | Windows 0x00456450
void steerXY(SectorObject& object, Vec3 delta, Diagnostic report) {
    auto& remaining = object.flight.rotationRemaining;
    if (maxAbs(delta) <= 99) {
        remaining = {};
        return;
    }
    auto local = transformByRows(delta, flightOrientation(object));
    if (any(local)) {
        local = normalize(local, report);
    }
    if (!(local.x || local.z)) {
        remaining = {0, local.y > 0 ? 16384 : -16384, 0};
        return;
    }
    int yaw = signedTurn(normalizedAngle(local.z, -local.x, report));
    double a = negativeRadians(yaw);
    int flat = int(local.x * std::sin(a) + local.z * std::cos(a));
    int pitch = signedTurn(normalizedAngle(flat, local.y, report));
    remaining = {yaw, engine3d::wrappingAbs(yaw) > 16384 ? 0 : pitch, 0};
}

// Linux 0x0810a280 (XZ), 0x0810a6d0 (YZ) | Windows 0x00455cd0 (XZ), 0x00456090 (YZ)
void steerWithRoll(SectorObject& object, Vec3 delta, bool yaw, Diagnostic report) {
    // ORIGINAL_BEHAVIOR: XY steering clears an old turn in the 99-unit cube. XZ/YZ leave it pending.
    if (maxAbs(delta) <= 99) {
        return;
    }
    auto p = transformByRows(normalize(delta, report), flightOrientation(object));
    int roll = 0;
    int turn = p.z > 0 ? 0 : 32768;
    if (p.x || p.y) {
        roll = yaw ? normalizedAngle(p.x, p.y, report) : normalizedAngle(p.y, -p.x, report);
        if (roll > 16384 && roll < 49152) {
            roll -= 32768;
        }
        double a = negativeRadians(roll);
        int lateral =
            yaw ? int(p.x * std::cos(a) - p.y * std::sin(a)) : int(p.x * std::sin(a) + p.y * std::cos(a));
        turn = signedTurn(normalizedAngle(p.z, yaw ? -lateral : lateral, report));
        roll = signedTurn(roll);
        if (engine3d::wrappingAbs(roll) > 8192) {
            turn = 0;
        }
    }
    object.flight.rotationRemaining = {yaw ? turn : 0, yaw ? 0 : turn, roll};
}
} // namespace

// Linux 0x0810ab20 | Windows 0x00456450
void steerTowardPositionXY(SectorObject& object, Vec3 target, Diagnostic report) {
    steerXY(object, target - position(object), report);
}

// Linux 0x0810a280 | Windows 0x00455cd0
void steerTowardPositionXZ(SectorObject& object, Vec3 target, Diagnostic report) {
    steerWithRoll(object, target - position(object), true, report);
}

// Linux 0x0810a6d0 | Windows 0x00456090
void steerTowardPositionYZ(SectorObject& object, Vec3 target, Diagnostic report) {
    steerWithRoll(object, target - position(object), false, report);
}

// Linux 0x0810af60 | Windows 0x00456810
void steerTowardPosition(const types::ObjectDatabase& database, SectorObject& object, Vec3 target,
                         Diagnostic report) {
    Vec3 delta = target - position(object);
    if (maxAbs(delta) > 100 &&
        dot(normalize(delta, report), engine3d::forwardAxis(flightOrientation(object))) > 65338) {
        steerXY(object, delta, report);
        return;
    }
    auto& step = record(database, object.type, object.subtype).common.rotationStep;
    if (step[0] > step[1]) {
        if (step[1] <= step[2]) {
            steerWithRoll(object, delta, true, report);
        } else {
            steerXY(object, delta, report);
        }
    } else if (step[0] <= step[2]) {
        steerWithRoll(object, delta, false, report);
    } else {
        steerXY(object, delta, report);
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (final speed-update loop in Sector_UpdateObjectCourses)
void approachCommandedSpeed(const SectorCombat& combat, SectorObject& object, int now, int delta) {
    if ((object.type != MainType::Ship && object.type != MainType::Camera &&
         object.type != MainType::Missile) ||
        (object.flags & 0x800200u) || (object.flags2 & SectorObject::AttachedUntilLaunch)) {
        return;
    }
    auto& flightState = object.flight;
    if (object.type != MainType::Missile) {
        flightState.desiredSpeed = std::min(flightState.desiredSpeed, maxSpeed(combat, object, now));
    }
    if (object.type == MainType::Ship) {
        if (flightState.speedLimit >= 0) {
            flightState.desiredSpeed = std::min(flightState.desiredSpeed, flightState.speedLimit);
        }
        if ((object.flags & 0x180000u) == 0x180000u &&
            ((object.flags & 0x10000000u) || sub(now, object.dockUpdateTime) < 0)) {
            flightState.desiredSpeed = 0;
            flightState.rotationRemaining = {};
        }
    }
    if (flightState.speed == flightState.desiredSpeed) {
        return;
    }
    int step = std::min(
        engine3d::wrappingProduct(acceleration(combat.database, object), std::min(delta, 1000)) / 1000,
        engine3d::wrappingAbs(sub(flightState.desiredSpeed, flightState.speed)));
    // ORIGINAL_BUG: Zero acceleration or a zero-length frame still changes speed by one.
    if (!step) {
        step = 1;
    }
    flightState.speed = flightState.speed < flightState.desiredSpeed
                            ? std::min(add(flightState.speed, step), flightState.desiredSpeed)
                            : std::max(sub(flightState.speed, step), flightState.desiredSpeed);
}

namespace {
int advanceAxis(int& remaining, int& velocity, int maximum, int accel, int frameDeltaMs, bool holdOnZero) {
    if (!remaining) {
        velocity = 0;
        return 0;
    }
    if (holdOnZero && !accel) {
        return 0;
    }
    bool negative = remaining < 0;
    auto step = integrateRotationAxis(engine3d::wrappingAbs(remaining),
                                      negative ? sub(0, velocity) : velocity, maximum, accel, frameDeltaMs);
    if (sub(engine3d::wrappingAbs(remaining), step.step) <= 0) {
        int end = remaining;
        velocity = 0;
        remaining = 0;
        return end;
    }
    int signedStep = negative ? sub(0, step.step) : step.step;
    velocity = negative ? sub(0, step.velocity) : step.velocity;
    remaining = sub(remaining, signedStep);
    return signedStep;
}

Vec3 stepAxes(Vec3& remaining, Vec3& velocity, Vec3 maximum, int factor, int frameDeltaMs, bool holdOnZero) {
    return {advanceAxis(remaining.x, velocity.x, maximum.x, fixedMul(maximum.x, factor), frameDeltaMs,
                        holdOnZero),
            advanceAxis(remaining.y, velocity.y, maximum.y, fixedMul(maximum.y, factor), frameDeltaMs,
                        holdOnZero),
            advanceAxis(remaining.z, velocity.z, maximum.z, fixedMul(maximum.z, factor), frameDeltaMs,
                        holdOnZero)};
}

} // namespace

// Linux 0x0811b250 | Windows 0x00463000 (per-object angular and translational integration)
void integrateKinematics(const types::ObjectDatabase& database, SectorObject& object, int now,
                         FlightControls& controls, int clientFlags) {
    if ((object.flags & SectorObject::PendingRemoval) || !object.hasInstance) {
        return;
    }
    auto& flightState = object.flight;
    if (object.instance) {
        object.instancePosition = object.instance->position;
        flightState.orientation = object.instance->rotation;
        flightState.velocity = object.instance->velocity;
    }
    int frameDeltaMs = sub(now, flightState.lastUpdateTime);
    // ORIGINAL_BUG: A clock moving backwards advances movement by a full second.
    if (frameDeltaMs < 0 || frameDeltaMs > 1000) {
        frameDeltaMs = 1000;
    }
    if (object.flags & SectorObject::AttachedTransform) {
        flightState.speed = std::min(length(flightState.velocity),
                                     engine3d::wrappingProduct(10, tunedTopSpeed(database, object)));
    } else {
        if (object.flags2 & SectorObject::AttachedUntilLaunch) {
            return;
        }
        bool ship = object.type == MainType::Ship;
        bool player = ship && (object.flags & SectorObject::PlayerObject);
        const auto* shipType =
            ship ? &std::get<types::Ship>(record(database, object.type, object.subtype).data) : nullptr;
        Vec3 angles{};
        int spinFactor =
            ship ? mulDiv(flightState.rotationAcceleration, shipType->angularAcceleration, 100) : kFixedOne;
        if (!(object.flags & 0x200u) && !object.tractorTarget && (object.flags & SectorObject::Autopilot)) {
            angles = stepAxes(flightState.rotationRemaining, flightState.rotationSpeed,
                              rotationSteps(database, object), spinFactor, frameDeltaMs, true);
        } else {
            angles = scaleRatio(flightState.rotationSpeed, frameDeltaMs, 1000);
            if (!(object.flags & 0x200u) && !object.tractorTarget && player && (clientFlags & 6) == 2 &&
                (flightState.angles.beta < 8192 || flightState.angles.beta > 57344)) {
                flightState.rotationRemaining.z =
                    static_cast<std::int16_t>(sub(controls.bankReference, flightState.angles.gamma));
                int maximum = rotationSteps(database, object).z;
                int accel = fixedMul(maximum, fixedDiv(shipType->angularAcceleration, 100));
                angles.z = advanceAxis(flightState.rotationRemaining.z, flightState.rotationSpeed.z, maximum,
                                       accel, frameDeltaMs, true);
            }
        }
        Vec3 difference = flightState.flightAngles - flightState.desiredFlightAngles;
        if (ship && any(difference)) {
            auto adjustment = stepAxes(difference, flightState.flightAngularVelocity,
                                       rotationSteps(database, object), spinFactor, frameDeltaMs, false);
            flightState.flightAngles = flightState.flightAngles - adjustment;
            angles = angles + adjustment;
        }
        if (any(angles)) {
            auto delta = matrix(angles);
            if (ship && any(flightState.flightAngles)) {
                auto offset = matrix(flightState.flightAngles);
                multiply(offset, flightState.orientation, flightState.orientation);
                multiply(delta, flightState.orientation, flightState.orientation);
                Basis inverse{};
                invert(offset, inverse, controls.report);
                multiply(inverse, flightState.orientation, flightState.orientation);
            } else {
                multiply(delta, flightState.orientation, flightState.orientation);
            }
            orthonormalizeRows(flightState.orientation, controls.report);
            flightState.angles = toEuler(flightState.orientation);
            if (player && (clientFlags & 6) == 6) {
                controls.bankReference = flightState.angles.gamma;
            }
        }
        if (ship) {
            if (any(flightState.flightAngles)) {
                auto offset = matrix(flightState.flightAngles);
                multiply(offset, flightState.orientation, flightState.flightOrientation);
                orthonormalizeRows(flightState.flightOrientation, controls.report);
            } else {
                flightState.flightOrientation = flightState.orientation;
            }
        }
        if (object.type != MainType::Bullet) {
            const auto& basis = ship ? flightState.flightOrientation : flightState.orientation;
            Vec3 previousVelocity = flightState.velocity;
            flightState.velocity = scale(engine3d::forwardAxis(basis), flightState.speed);
            if (ship && flightState.course != EnterContainer && flightState.speed) {
                // Carry the transverse component of the old world velocity into the glide.
                Vec3 transverse = transformByRows(previousVelocity, basis);
                transverse.z = 0;
                flightState.glide = flightState.glide + transformByColumns(transverse, basis);
            }
            if (player) {
                controls.distanceRemainder =
                    add(controls.distanceRemainder,
                        mulDiv(engine3d::wrappingAbs(flightState.speed), frameDeltaMs, 1000));
                if (controls.distanceRemainder >= 500000) {
                    controls.totalDistance = add(controls.totalDistance, controls.distanceRemainder / 500000);
                    controls.distanceRemainder %= 500000;
                }
            }
        }
        object.instancePosition = object.instancePosition +
                                  scaleRatio(flightState.glide + flightState.velocity, frameDeltaMs, 1000);
        flightState.glide = scaleRatio(flightState.glide, 2000 - frameDeltaMs, 2000);
        if (object.instance) {
            object.instance->position = object.instancePosition;
            object.instance->rotation = flightState.orientation;
            object.instance->velocity = flightState.velocity;
        }
        if (object.tractorSource && object.tractorSource->tractorTarget && controls.updateTractorLink) {
            controls.updateTractorLink(*object.tractorSource);
        }
    }
    flightState.lastUpdateTime = now;
    flightState.previousRotationSpeed = flightState.rotationSpeed;
    flightState.previousSpeed = flightState.speed;
}

} // namespace x3fl::sector
