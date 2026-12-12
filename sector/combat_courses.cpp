#include "../client/input.hpp"
#include "../game/data.hpp"
#include "sector_world.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

namespace {}

// Linux 0x08112400 | Windows 0x0045c810 (attack, attack-big and capture courses)
void SectorWorld::updateAttackCourse(SectorObject& ship) {
    auto* target = ship.courseTarget;
    auto& flightState = ship.flight;
    if (!target || target == &ship || !target->parent || target->parent->type != MainType::Space) {
        finishCourse(ship, CourseResult::Failed);
        return;
    }
    if (courseDue(ship)) {
        int combinedRadii = add(ship.radius, target->radius);
        auto center = target->instancePosition - ship.instancePosition;
        auto point =
            target->instancePosition + transformByColumns(ship.coursePosition, flightState.orientation);
        int targetAlignment =
            dot(normalize(point - ship.instancePosition), engine3d::forwardAxis(flightState.orientation));
        int headingAlignment = dot(engine3d::forwardAxis(flightOrientation(*target)),
                                   engine3d::forwardAxis(flightState.orientation));
        int range = engine3d::maxAbs(center);
        int topSpeed = maxSpeed(combat, ship, now_);
        flightState.desiredSpeed = topSpeed;
        using client::CL_MapClampedInputRange;
        if (flightState.course == Capture) {
            if (range < add(combinedRadii, combinedRadii)) {
                flightState.desiredSpeed = 0;
                finishCourse(ship, CourseResult::Completed);
                return;
            }
            steerTowardPosition(data.objects, ship, target->instancePosition, flight.report);
            int lower = std::max(5000, std::min(topSpeed, engine3d::wrappingAbs(target->flight.speed)));
            flightState.desiredSpeed = CL_MapClampedInputRange(
                add(combinedRadii, 30000), add(combinedRadii, 100000), lower, topSpeed, range);
        } else if (flightState.course == Attack) {
            steerTowardPosition(data.objects, ship, point, flight.report);
            auto [minRange, maxRange] = combat.equippedLaserRangeLimits(ship);
            int mean = add(minRange, maxRange) / 2;
            constexpr int kAttackAlignmentDot = 53738;  // 0.82 in 16.16.
            constexpr int kAttackRangeFraction = 62259; // 0.95 in 16.16.
            if (targetAlignment > kAttackAlignmentDot &&
                range < add(combinedRadii, fixedMul(mean, kAttackRangeFraction))) {
                int closeSpeed = topSpeed / 2;
                if (target->type == MainType::Ship) {
                    if (headingAlignment > 32768) {
                        closeSpeed = std::min(topSpeed, engine3d::wrappingAbs(target->flight.speed));
                    }
                    int close = std::min(add(combinedRadii, mean / 4),
                                         add(combinedRadii, wrap(10LL * target->radius)));
                    flightState.desiredSpeed = CL_MapClampedInputRange(
                        close, add(combinedRadii, mean / 2), std::max(5000, closeSpeed), topSpeed, range);
                } else {
                    flightState.desiredSpeed = CL_MapClampedInputRange(
                        mean / 4, fixedMul(mean, 45875), std::max(5000, closeSpeed), topSpeed, range);
                }
                if (targetAlignment > 57015 && sub(now_, ship.courseEarliest) >= 0) {
                    finishCourse(ship, CourseResult::Completed);
                    return;
                }
            } else if (targetAlignment < -26214 && headingAlignment <= 52427) {
                flightState.desiredSpeed =
                    CL_MapClampedInputRange(-65536, -39321, topSpeed / 2, topSpeed, targetAlignment);
            }
        } else {
            auto [minRange, maxRange] = combat.equippedLaserRangeLimits(ship);
            int firingRange = wrap(targetAlignment <= 0 ? std::int64_t(maxRange) + 3LL * minRange
                                                        : std::int64_t(minRange) + 3LL * maxRange) /
                              4;
            bool distant = range >= combinedRadii && range >= fixedMul(firingRange, 52428);
            if (distant || targetAlignment <= 26214) {
                steerTowardPosition(data.objects, ship, target->instancePosition, flight.report);
            }
            if (!distant) {
                flightState.desiredSpeed =
                    CL_MapClampedInputRange(add(combinedRadii, 30000), add(combinedRadii, minRange),
                                            std::max(5000, topSpeed / 4), topSpeed, range);
                if (sub(now_, ship.courseEarliest) >= 0) {
                    finishCourse(ship, CourseResult::Completed);
                    return;
                }
            } else if (targetAlignment < 0) {
                flightState.desiredSpeed =
                    CL_MapClampedInputRange(-65536, 0, 5000, std::max(5000, topSpeed), targetAlignment);
            }
        }
    }
    if (ship.courseHasTimeout && sub(now_, ship.courseTimeout) >= 0) {
        finishCourse(ship, CourseResult::TimedOut);
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (escort in a formation slot)
void SectorWorld::updateEscortCourse(SectorObject& ship) {
    auto* leader = ship.courseTarget;
    if (!leader || leader == &ship || !leader->parent || leader->parent->type != MainType::Space) {
        finishCourse(ship, CourseResult::Failed);
        return;
    }
    auto& flightState = ship.flight;
    if (courseDue(ship)) {
        Basis yawPitch;
        fromEuler(yawPitch, {leader->flight.angles.alpha, leader->flight.angles.beta, 0});
        Vec3 slot = leader->instancePosition + transformByColumns(ship.coursePosition, yawPitch);
        Vec3 delta = slot - ship.instancePosition;
        Vec3 ourFace = engine3d::forwardAxis(flightOrientation(ship));
        Vec3 theirFace = engine3d::forwardAxis(flightOrientation(*leader));
        int range = length(delta);
        int alignment = dot(ourFace, theirFace);
        int toward = dot(delta, ourFace);
        int alongLeader = dot(delta, theirFace);
        if (range) {
            toward = fixedDiv(toward, range);
            alongLeader = fixedDiv(alongLeader, range);
        }
        int tolerance = ship.courseParameters.y;
        int topSpeed = maxSpeed(combat, ship, now_);
        int leaderSpeed = leader->flight.speed;
        int speed = engine3d::wrappingAbs(flightState.speed);
        int accelerationRate = acceleration(data.objects, ship);
        int stopping = accelerationRate ? wrap(3LL * (mulDiv(speed, speed, accelerationRate) / 2)) : 0;
        int controlRange = wrap(std::int64_t(stopping) + 2LL * ship.radius);
        int error = sub(range, tolerance);
        bool limitOnApproach = false;
        using client::CL_MapClampedInputRange;
        if (range > wrap(10LL * tolerance)) {
            int outerRange = wrap(std::int64_t(ship.radius) + 20LL * std::min(topSpeed, ship.radius) +
                                  4LL * leader->radius);
            if (range >= outerRange) {
                steerTowardPosition(data.objects, ship, slot, flight.report);
                flightState.desiredSpeed = topSpeed;
            } else if (alongLeader > 0) {
                steerTowardPositionXY(ship, slot, flight.report);
                int maximum = std::min(topSpeed, wrap(13LL * std::max(5000, leaderSpeed)) / 10);
                flightState.desiredSpeed =
                    CL_MapClampedInputRange(0, controlRange, wrap(101LL * leaderSpeed) / 100, maximum, error);
            } else {
                steerTowardPosition(data.objects, ship, slot, flight.report);
                flightState.desiredSpeed =
                    CL_MapClampedInputRange(0, controlRange, wrap(9LL * leaderSpeed) / 10, topSpeed, error);
                limitOnApproach = true;
            }
        } else if (alignment > 58981) {
            steerTowardPositionXY(ship, slot + scale(ourFace, wrap(20LL * ship.radius)), flight.report);
            int outerSpeed = wrap(std::int64_t(toward >= 0 ? 12 : 8) * leaderSpeed) / 10;
            flightState.desiredSpeed =
                CL_MapClampedInputRange(tolerance, wrap(6LL * tolerance), leaderSpeed, outerSpeed, range);
        } else {
            int speedByHeading =
                alignment < 0 ? CL_MapClampedInputRange(0, kFixedOne, leaderSpeed, 5000, sub(0, alignment))
                              : CL_MapClampedInputRange(0, kFixedOne, leaderSpeed,
                                                        wrap(15LL * leaderSpeed) / 10, alignment);
            steerTowardPosition(data.objects, ship, slot, flight.report);
            flightState.desiredSpeed = CL_MapClampedInputRange(0, controlRange, wrap(9LL * leaderSpeed) / 10,
                                                               std::max(5000, speedByHeading), error);
            limitOnApproach = true;
        }
        if (limitOnApproach && flightState.desiredSpeed > 15000) {
            flightState.desiredSpeed =
                CL_MapClampedInputRange(0, kFixedOne, flightState.desiredSpeed, 15000, sub(0, alongLeader));
        }
        flightState.desiredSpeed = std::min(flightState.desiredSpeed, topSpeed);
    }
    if (ship.courseHasTimeout && sub(now_, ship.courseTimeout) >= 0) {
        finishCourse(ship, CourseResult::TimedOut);
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (defensive randomized maneuvers)
void SectorWorld::updateDefensiveCourse(SectorObject& ship) {
    if (courseDue(ship)) {
        int top = maxSpeed(combat, ship, now_);
        if (sub(now_, ship.courseEarliest) >= 0) {
            auto* threat = ship.courseTarget;
            if (threat && threat->parent != ship.parent) {
                threat = nullptr;
            }
            int hold =
                client::CL_MapClampedInputRange(0, 100, 1000, 10000, sub(100, ship.courseParameters.y));
            hold = fixedMul(hold, add(kFixedOne, scaledRandom(19660)));
            ship.courseEarliest = add(now_, hold);
            int range = std::max(wrap(5LL * ship.radius), mulDiv(top, hold, 1000));
            auto away = threat ? normalize(ship.instancePosition - threat->instancePosition) : Vec3{};
            Vec3 direction;
            for (int tries = 0; tries < 11; ++tries) {
                direction = {sub(scaledRandom(131072), kFixedOne), sub(scaledRandom(131072), kFixedOne),
                             sub(scaledRandom(131072), kFixedOne)};
                if (maxAbs(direction) <= 99) {
                    direction.x = randomInteger(2) ? kFixedOne : -kFixedOne;
                }
                direction = normalize(direction);
                if (!threat) {
                    break;
                }
                int projection = dot(direction, away);
                bool fastMissile = threat->type == MainType::Missile && threat->flight.speed > top;
                if (fastMissile ? projection >= -55705 && projection <= -6554
                                : projection >= -32768 && projection <= 55704) {
                    break;
                }
            }
            ship.coursePosition = ship.instancePosition + scale(direction, range);
            int rollMode = randomInteger(100);
            ship.courseParameters.z = rollMode < 70 ? 0 : rollMode < 85 ? 1 : 2;
            ship.avoidanceManeuver = randomInteger(100) < 70 ? sub(scaledRandom(32768), 16384) : 0;
        }
        if (ship.courseParameters.z == 1) {
            steerTowardPositionYZ(ship, ship.coursePosition, flight.report);
        } else if (ship.courseParameters.z == 2) {
            steerTowardPositionXZ(ship, ship.coursePosition, flight.report);
        } else {
            steerTowardPosition(data.objects, ship, ship.coursePosition, flight.report);
        }
        ship.flight.rotationRemaining.z = Angle(add(ship.flight.rotationRemaining.z, ship.avoidanceManeuver));
        ship.flight.desiredSpeed = top;
    }
    if (ship.courseHasTimeout && sub(now_, ship.courseTimeout) >= 0) {
        finishCourse(ship, CourseResult::TimedOut);
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (collect a debris cluster or one released rock)
void SectorWorld::updateCollectCourse(SectorObject& ship) {
    auto* target = ship.courseTarget;
    if (target && target != &ship && target->parent && target->parent->type == MainType::Space &&
        target->type == MainType::Debris && (target->flags2 & SectorObject::HighDetail)) {
        // ORIGINAL_BEHAVIOR: The last collectible with this creation parent wins, regardless of distance.
        for (auto& list : target->parent->children) {
            for (auto* rock : list) {
                if (rock->creationParent == target && isCollectible(*rock)) {
                    ship.courseTarget = rock;
                }
            }
        }
        target = ship.courseTarget;
    }
    if (!target || target == &ship || !target->parent || target->parent->type != MainType::Space) {
        finishCourse(ship, CourseResult::Failed);
        return;
    }
    if (courseDue(ship)) {
        bool cluster = target->type == MainType::Debris;
        Vec3 goal = cluster ? ship.coursePosition : target->instancePosition;
        int radius = add(ship.radius, cluster ? 40000 : target->radius);
        if (!cluster) {
            radius = add(radius, std::min(250000, fixedMul(radius, 98304)));
        }
        int range = distance(goal, ship.instancePosition);
        if (range < radius) {
            ship.flight.desiredSpeed = 0;
            finishCourse(ship, CourseResult::Completed);
            return;
        }
        int topSpeed = maxSpeed(combat, ship, now_);
        int accel = acceleration(data.objects, ship);
        int braking = accel ? mulDiv(topSpeed, topSpeed, accel) : 0;
        steerTowardPosition(data.objects, ship, goal, flight.report);
        int speed =
            client::CL_MapClampedInputRange(add(radius, 30000), wrap(std::int64_t(radius) + 30000 + braking),
                                            std::min(5000, topSpeed), topSpeed, range);
        int facing =
            dot(normalize(goal - ship.instancePosition), engine3d::forwardAxis(flightOrientation(ship)));
        ship.flight.desiredSpeed =
            client::CL_MapClampedInputRange(45875, kFixedOne, std::min(5000, speed), speed, facing);
    }
    if (ship.courseHasTimeout && sub(now_, ship.courseTimeout) >= 0) {
        finishCourse(ship, CourseResult::TimedOut);
    }
}
} // namespace x3fl::sector
