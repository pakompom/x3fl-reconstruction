#include "engine3d/fixed_math.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/sector_world.hpp"

#include <algorithm>
#include <limits>

namespace x3::sector {
using namespace engine3d;

namespace {
constexpr int kTurnCompletionDot = 64880;       // 0.99 in 16.16. The two course checks differ at equality.
constexpr int kIdleCourseVerticalLimit = 64224; // 0.98 in 16.16.
}

// Linux 0x08112400 | Windows 0x0045c810 (periodic course decision)
bool SectorWorld::courseDue(SectorObject& ship) {
    if (sub(now_, ship.courseUpdateTime) < 0) {
        return false;
    }
    ship.courseUpdateTime = add(now_, randomInteger(ship.courseInterval));
    return true;
}

// Linux 0x08112400 | Windows 0x0045c810 (course result to suspended story caller)
void SectorWorld::finishCourse(SectorObject& ship, CourseResult result, int nextCourse) {
    ship.flight.course = nextCourse;
    stopTask(ship, static_cast<int>(result));
}

// Arrival and interrupted courses clear the whole instance tree. A completed
// departure leaves the overrides in place for the sector transition.
void SectorWorld::resetWarp(SectorObject& ship) {
    ship.flags &= ~0x400u;
    if (ship.flight.course == WarpAway) {
        return;
    }
    ship.alphaOverride = 0;
    if (ship.instance) {
        visitInstanceTree(*ship.instance, [](SceneInstance& node) {
            node.overrideEffect = 0;
            node.alphaOverride = 0;
        });
    }
    if (ship.flight.course == WarpIn) {
        setLocalPosition(ship, ship.coursePosition);
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (Sector_UpdateObjectCourses ship switch)
void SectorWorld::updateShipCourse(SectorObject& ship, SectorObject& space, int frameDeltaMs) {
    auto& flightState = ship.flight;
    auto* target = ship.courseTarget;
    auto& goal = ship.coursePosition;
    switch (flightState.course) {
    case Spin:
        if (auto* type = data.objects.find(ship.type, ship.subtype)) {
            flightState.rotationSpeed = {0, 0, type->common.rotationStep[2]};
        }
        break;

    case TurnToObject:
        if (!target || target == &ship || !target->parent || target->parent->type != MainType::Space) {
            flightState.rotationRemaining.y = 0;
            flightState.rotationRemaining.x = 0;
            finishCourse(ship, CourseResult::Failed, Spin);
            break;
        }
        if (!courseDue(ship)) {
            break;
        }
        if (maxAbs(ship.instancePosition - target->instancePosition) > ship.courseParameters.y) {
            ship.courseTarget = nullptr;
            finishCourse(ship, CourseResult::Failed, Spin);
            break;
        }
        goal = target->instancePosition;
        steerTowardPositionXY(ship, goal, flight.report);
        if (dot(normalize(goal - ship.instancePosition), engine3d::forwardAxis(flightOrientation(ship))) >
            kTurnCompletionDot) {
            finishCourse(ship, CourseResult::Completed, Spin);
        }
        break;

    case RotateToAngles: {
        bool roll = goal.z != std::numeric_limits<int>::min();
        Basis desired;
        fromEuler(desired, {Angle(goal.x), Angle(goal.y), roll ? int(Angle(goal.z)) : 0});
        bool aligned = dot(engine3d::forwardAxis(desired),
                           normalize(engine3d::forwardAxis(flightOrientation(ship)))) >= kTurnCompletionDot;
        if (!aligned) {
            steerTowardPositionXY(ship, ship.instancePosition + engine3d::forwardAxis(desired),
                                  flight.report);
        }
        if (roll) {
            int remaining = sub(goal.z, flightState.angles.gamma);
            if (remaining > 32768) {
                remaining = sub(remaining, 65536);
            } else if (remaining < -32768) {
                remaining = add(remaining, 65536);
            }
            flightState.rotationRemaining.z = remaining;
            if (aligned) {
                flightState.rotationRemaining.y = 0;
                flightState.rotationRemaining.x = 0;
                if (remaining >= -91 && remaining <= 91) {
                    flightState.rotationRemaining.z = 0;
                    finishCourse(ship, CourseResult::Completed);
                }
            }
        } else if (aligned) {
            flightState.rotationRemaining.z = 0;
            finishCourse(ship, CourseResult::Completed);
        }
        break;
    }

    case Idle: {
        if (sub(now_, ship.courseTimeout) >= 0) {
            finishCourse(ship, CourseResult::Completed);
            break;
        }
        if (!courseDue(ship)) {
            break;
        }
        if (distance(ship.instancePosition, goal) <= ship.radius) {
            auto facing = engine3d::forwardAxis(flightOrientation(ship));
            facing = engine3d::wrappingAbs(facing.y) <= kIdleCourseVerticalLimit
                         ? normalize({facing.x, 0, facing.z})
                         : Vec3{0, 0, kFixedOne};
            int size = space.sectorSize;
            goal = ship.instancePosition + scale(facing, add(randomInteger(size), 1110000));
            goal.y = add(randomInteger(2220000), isCapitalShip(ship, data.objects) ? 3890000 : -1110000);
            auto confine = [&](int n) {
                if (n > size || n < sub(0, size)) {
                    n = sub(randomInteger(add(size, size)), size);
                }
                return std::min(size, std::max(n, sub(0, size)));
            };
            goal.x = confine(goal.x);
            goal.z = confine(goal.z);
        }
        steerTowardPositionXY(ship, goal, flight.report);
        flightState.desiredSpeed = maxSpeed(combat, ship, now_) / 2;
        break;
    }

    case MoveToPosition:
    case MoveToPositionContinue: {
        if (!courseDue(ship)) {
            break;
        }
        // Both move orders test GetStepY, which reads the first rotation column.
        if (rotationSteps(data.objects, ship).x) {
            steerTowardPositionXY(ship, goal, flight.report);
        } else {
            steerTowardPosition(data.objects, ship, goal, flight.report);
        }
        int range = distance(ship.instancePosition, goal);
        int topSpeed = maxSpeed(combat, ship, now_);
        bool stop = flightState.course == MoveToPosition;
        if (stop) {
            int braking = mulDiv(topSpeed, topSpeed, acceleration(data.objects, ship));
            flightState.desiredSpeed = mapClampedRange(0, braking, 5000, topSpeed, range);
        } else {
            Vec3 line = normalize(goal - ship.instancePosition);
            Vec3 face = normalize(engine3d::forwardAxis(flightOrientation(ship)));
            // TC 0x0045715d and AP 0x0045667d compare the x87 sum directly. FL 0x00460216
            // rounds each product and sum to float before testing for full speed.
            double sum;
            if (gameEdition() == GameEdition::FL) {
                sum = float(line.x) * face.x + float(line.y) * face.y + float(line.z) * face.z;
            } else {
                sum = double(line.z) * face.z + double(line.y) * face.y + double(line.x) * face.x;
            }
            double cosAngle = sum / (double(kFixedOne) * kFixedOne);
            flightState.desiredSpeed =
                cosAngle > 0.75 ? topSpeed
                                : truncateToWord(topSpeed * (cosAngle < 0 ? 0.25 : cosAngle * 0.6 + 0.4));
        }
        if (range <= ship.courseParameters.y) {
            if (stop) {
                flightState.desiredSpeed = 0;
            }
            finishCourse(ship, CourseResult::Completed);
        }
        break;
    }

    case GlideToPosition: {
        int packed = ship.courseParameters.y;
        if (maxAbs(goal - ship.instancePosition) > 222 * std::uint16_t(packed)) {
            flightState.glide = scale(normalize(goal - ship.instancePosition), 222 * (packed >> 16));
        } else {
            flightState.glide = {};
            finishCourse(ship, CourseResult::Completed);
        }
        break;
    }

    case WarpAway:
    case WarpIn: {
        int time = sub(now_, ship.courseStageTime);
        bool inbound = flightState.course == WarpIn;
        if (time < 0) {
            if (target) {
                if (!inbound) {
                    target->flags |= SectorObject::GateDeparture;
                    time = add(time, 900);
                }
                ship.flags |= 0x400;
                int offset = mulDiv(1665000, wrap(std::int64_t(time) * time), 1000000);
                setLocalPosition(ship,
                                 goal + scale(engine3d::forwardAxis(target->flight.orientation), offset));
                flightState.desiredSpeed = 0;
                flightState.speed = 0;
            }
        } else {
            resetWarp(ship);
            flightState.courseStage = 0;
            finishCourse(ship, CourseResult::Completed);
        }
        break;
    }

    case PlayerLand: {
        int timeSinceUpdate = sub(now_, ship.courseUpdateTime);
        if (target && relation(*target, &ship) >= 0 &&
            (timeSinceUpdate <= 0 || (maxAbs(ship.instancePosition - target->instancePosition) <=
                                          add(target->radius, target->radius) &&
                                      timeSinceUpdate <= 300000))) {
            target->flags |= 0x10000000;
            if (ship.dockPortIndex >= 0 && unsigned(ship.dockPortIndex) < target->dockPorts.size()) {
                target->dockPorts[ship.dockPortIndex].flags |=
                    DockPort::ShipEntering | DockPort::PlayerEntering;
            }
        } else {
            flightState.course = Stopped;
            ship.dockPortIndex = -1;
            std::array args{ship.id};
            queueStory(150, "NotifyDockingAbort", args);
        }
        break;
    }

    case Follow:
        if (!target || target == &ship || !target->parent || target->parent->type != MainType::Space) {
            finishCourse(ship, CourseResult::Failed);
            break;
        }
        if (courseDue(ship)) {
            auto pos = target->instancePosition;
            int range = maxAbs(ship.instancePosition - pos);
            int requested = ship.courseParameters.y;
            int topSpeed = maxSpeed(combat, ship, now_);
            int braking = add(requested,
                              wrap(3LL * (mulDiv(topSpeed, topSpeed, acceleration(data.objects, ship)) / 2)));
            // ORIGINAL_BEHAVIOR: Both projections use the target's absolute position.
            int theirProjection = dot(pos, engine3d::forwardAxis(flightOrientation(*target)));
            if (range <= braking && theirProjection < -6553 && target->flight.speed > 0) {
                int ownProjection = dot(pos, engine3d::forwardAxis(flightOrientation(ship)));
                int offset = mapClampedRange(127795, 131072, 0, wrap(10LL * ship.radius),
                                             add(ownProjection, theirProjection));
                Basis yawPitch;
                fromEuler(yawPitch, {target->flight.angles.alpha, target->flight.angles.beta, 0});
                pos = pos + normalizeTo(engine3d::forwardAxis(yawPitch), offset);
            }
            steerTowardPosition(data.objects, ship, pos, flight.report);
            int match = std::min(topSpeed, engine3d::wrappingAbs(target->flight.speed));
            int nearRange = fixedMul(58982, requested);
            flightState.desiredSpeed =
                range < nearRange
                    ? mapClampedRange(add(ship.radius, target->radius), nearRange, 0, match, range)
                    : mapClampedRange(nearRange, braking, match, topSpeed, range);
            if (range < requested) {
                finishCourse(ship, CourseResult::Completed);
                break;
            }
        }
        if (ship.courseHasTimeout && sub(now_, ship.courseTimeout) >= 0) {
            finishCourse(ship, CourseResult::TimedOut);
        }
        break;

    case FollowByCut: {
        auto* cut = data.scenes.loadCut(ship.courseParameters.y);
        if (!cut || !target) {
            finishCourse(ship, CourseResult::Failed);
            break;
        }
        setCutPosition(*cut, target->instancePosition);
        setCutRotation(*cut, target->flight.orientation);
        for (int i = int(cut->paths.size()) - 1; i >= 0; --i) {
            if (cut->paths[i].serial != ship.courseParameters.z || !ship.instance) {
                continue;
            }
            data.graph.jobs.start(*ship.instance, *cut, i);
            flightState.orientation = ship.instance->rotation;
            flightState.angles = toEuler(flightState.orientation);
            ship.instancePosition = ship.instance->position;
            break;
        }
        break;
    }

    case ApproachContainer:
    case EnterContainer:
    case ClearHangar:
        updateDockCourse(ship, frameDeltaMs);
        break;

    case Escort:
        updateEscortCourse(ship);
        break;

    case DefensiveMove:
        updateDefensiveCourse(ship);
        break;

    case AvoidCollision:
        updateAvoidCourse(ship);
        break;

    case CollectDebris:
        updateCollectCourse(ship);
        break;

    case Attack:
    case AttackBig:
    case Capture:
        updateAttackCourse(ship);
        break;
    }
}
} // namespace x3::sector
