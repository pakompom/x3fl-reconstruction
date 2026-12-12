#include "../client/input.hpp"
#include "../game/data.hpp"
#include "../types/dock_flags.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace x3fl::sector {
namespace DockPortFlag = types::DockPortFlag;
using namespace engine3d;
using client::CL_MapClampedInputRange;

namespace {
void move(SectorObject& ship, Vec3 pos) {
    ship.instancePosition = pos;
    if (ship.instance) {
        ship.instance->position = pos;
    }
}
}

// Linux 0x080c6f40, 0x080c6fd0 | Windows 0x0050db30
AxisAngle rotationDifference(const Basis& m) {
    auto q = [&](int i, int j) { return float(m.rows[i][j]) / kFixedOne; };
    double cosine = (double(q(0, 0) + q(1, 1) + q(2, 2)) - 1) * 0.5;
    double angle = std::acos(std::clamp(cosine, -1.0, 1.0));
    if (angle < 0.001) {
        return {0, {0, 0, kFixedOne}};
    }
    double scale = -0.5 / std::sin(angle);
    double x = (q(2, 1) - q(1, 2)) * scale;
    double y = (q(0, 2) - q(2, 0)) * scale;
    double z = (q(1, 0) - q(0, 1)) * scale;
    double inv = 1 / std::sqrt(x * x + y * y + z * z);
    return {truncateToWord(angle / 6.283185482025146 * kFixedOne),
            {truncateToWord(x * inv * kFixedOne), truncateToWord(y * inv * kFixedOne),
             truncateToWord(z * inv * kFixedOne)}};
}

// Linux 0x08112400 | Windows 0x0045c810 (fly before container)
void SectorWorld::updateContainerApproach(SectorObject& ship, SectorObject& dockOwner) {
    if (!courseDue(ship)) {
        return;
    }
    auto& flightState = ship.flight;
    Vec3 aim = ship.dockPortIndex < 0
                   ? ship.coursePosition
                   : dockOwner.instancePosition +
                         transformByColumns(ship.coursePosition, dockOwner.flight.orientation);
    Vec3 rel = aim - ship.instancePosition;
    int dist = length(rel);
    int radius = 111000;
    if (dockOwner.type == MainType::WarpGate) {
        radius = wrap(3LL * dockOwner.radius) / 4;
    } else if (dockOwner.type != MainType::Ship) {
        radius =
            std::clamp(isBigShip(ship, data.objects) ? ship.radius : wrap(3LL * ship.radius), 22200, 111000);
    }
    if (dist <= radius) {
        ship.dockPortIndex = -1;
        flightState.speed = 0;
        flightState.desiredSpeed = 0;
        finishCourse(ship, CourseResult::Completed);
        return;
    }
    Vec3 direction = normalize(rel);
    auto entry = aim - dockOwner.instancePosition;
    auto center = dockOwner.instancePosition - ship.instancePosition;
    int size = cachedTotalSize(dockOwner);
    int fromCenter = length(center);
    if (dot(entry, direction) > 0 && fixedMul(size, 2 * kFixedOne) > dist &&
        fromCenter > fixedMul(length(entry), 68812) &&
        length(scale(direction, dot(center, direction)) - center) < size && fromCenter > size / 20) {
        auto side = cross(center, normalize(cross(direction, center)));
        side.y /= 2;
        rel = normalizeTo(side, size);
        aim = ship.instancePosition + rel;
        dist = length(rel);
        direction = normalize(rel);
    }
    steerTowardPosition(data.objects, ship, aim, flight.report);
    int top = maxSpeed(combat, ship, now_);
    int accel = acceleration(data.objects, ship);
    int braking = add(radius, accel ? mulDiv(top, top, accel) : 0);
    flightState.desiredSpeed = top;
    if (dist <= braking) {
        flightState.desiredSpeed = CL_MapClampedInputRange(0, braking, 5000, top / 2, dist);
        if (flightState.desiredSpeed < add(dockOwner.flight.speed, 5000)) {
            flightState.desiredSpeed = std::min(top, add(dockOwner.flight.speed, 5000));
        }
        dockOwner.flags |= 0x10000000;
    }
    if (dist <= wrap(std::int64_t(braking) + 3LL * dockOwner.radius + 2LL * ship.radius)) {
        flightState.desiredSpeed =
            CL_MapClampedInputRange(45875, kFixedOne, 500, flightState.desiredSpeed,
                                    dot(direction, engine3d::forwardAxis(flightOrientation(ship))));
        if (isBigShip(ship, data.objects)) {
            flightState.desiredSpeed = std::min(50000, flightState.desiredSpeed);
        }
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (clear hangar)
void SectorWorld::updateHangarClearance(SectorObject& ship, SectorObject& dockOwner) {
    auto& flightState = ship.flight;
    if (dockOwner.type == MainType::WarpGate) {
        Vec3 face = engine3d::forwardAxis(dockOwner.flight.orientation);
        int depth = dot(ship.instancePosition - dockOwner.instancePosition, face);
        bool big = isBigShip(ship, data.objects);
        if (engine3d::wrappingAbs(depth) > (big ? dockOwner.radius : dockOwner.radius / 4)) {
            finishCourse(ship, CourseResult::Completed);
            return;
        }
        int clearance = depth < 0 ? sub(depth, dockOwner.radius) : add(depth, dockOwner.radius);
        ship.coursePosition = ship.instancePosition + scale(face, clearance);
        steerTowardPositionXY(ship, ship.coursePosition, flight.report);
        flightState.desiredSpeed = maxSpeed(combat, ship, now_);
        flightState.speed = big ? 60000 : 120000;
        return;
    }
    auto done = [&] {
        ship.dockPortIndex = -1;
        finishCourse(ship, CourseResult::Completed);
    };
    auto* def = dockDefinition(dockOwner, ship.dockPortIndex);
    auto* row = data.objects.find(MainType::Ship, ship.subtype);
    auto* instance = row ? dockNode(dockOwner, ship.dockPortIndex, row->common.groupSubType) : nullptr;
    if (!def || !instance) {
        done();
        return;
    }
    auto& port = dockOwner.dockPorts[ship.dockPortIndex];
    auto origin = absolutePosition(*instance);
    auto rotation = absoluteRotation(*instance);
    int dist = distance(ship.instancePosition, origin);
    if (!(def->flags & DockPortFlag::QuickLaunch)) {
        port.flags |= (ship.flags & SectorObject::PlayerObject)
                          ? (DockPort::ShipDeparting | DockPort::PlayerDeparting)
                          : DockPort::ShipDeparting;
        if (!(def->flags & DockPortFlag::UndockForward) && dist <= add(ship.radius, ship.radius) &&
            !flightState.speed &&
            dot(engine3d::forwardAxis(flightState.orientation), engine3d::forwardAxis(rotation)) >= -29491) {
            flightState.speed = 0;
            flightState.desiredSpeed = 0;
            flightState.rotationRemaining = {0, -3276, 0};
        } else {
            int top = maxSpeed(combat, ship, now_);
            flightState.desiredSpeed =
                dockOwner.type != MainType::Ship && dist < dockOwner.radius / 2
                    ? CL_MapClampedInputRange(0, dockOwner.radius / 2, std::min(20000, top),
                                              std::min(50000, top), dist)
                    : top;
            steerTowardPositionXY(ship, ship.coursePosition, flight.report);
        }
        if (distance(dockOwner.instancePosition, ship.instancePosition) >= dockOwner.radius) {
            done();
        }
        return;
    }
    int clearance = 25000;
    for (int i = 0; i < std::min(6, port.animatedCount); ++i) {
        if (auto* marker = port.animated[i]) {
            clearance = distance(instance->position, marker->position);
            break;
        }
    }
    bool manual = (ship.flags & SectorObject::PlayerObject) && !(ship.flags & SectorObject::Autopilot);
    clearance = manual ? wrap(std::int64_t(clearance) + ship.radius + 10000)
                       : wrap(std::int64_t(clearance) + 4LL * ship.radius + 45000);
    if (dist > clearance) {
        flightState.speed = 50000;
        flightState.desiredSpeed = std::min(50000, maxSpeed(combat, ship, now_));
        if (dockOwner.type == MainType::Ship || manual ||
            distance(ship.instancePosition, dockOwner.instancePosition) >= dockOwner.radius) {
            flightState.glide = dockOwner.flight.velocity + dockOwner.flight.glide;
            done();
        }
    } else {
        int elapsed = sub(now_, ship.courseUpdateTime);
        if (ship.flags & SectorObject::PlayerObject) {
            elapsed = sub(elapsed, 500);
        }
        flightState.orientation = rotation;
        if (ship.instance) {
            ship.instance->rotation = rotation;
        }
        move(ship, elapsed <= 0
                       ? origin
                       : origin + scaleRatio(scale(engine3d::forwardAxis(rotation), 50000), elapsed, 1000));
        flightState.desiredSpeed = 0;
        flightState.speed = 0;
        flightState.rotationRemaining = {};
        flightState.glide = {};
    }
}

// Linux 0x08112400 | Windows 0x0045c810 (container entry and final dock alignment)
void SectorWorld::updateDockCourse(SectorObject& ship, int frameDeltaMs) {
    auto& flightState = ship.flight;
    auto* target = ship.courseTarget;
    if (flightState.course == ClearHangar && (ship.flags & 0x08000404)) {
        return;
    }
    if (!target) {
        ship.dockPortIndex = -1;
        finishCourse(ship, CourseResult::Failed);
        return;
    }
    auto& dockOwner = *target;
    if (flightState.course == ApproachContainer) {
        updateContainerApproach(ship, dockOwner);
        return;
    }
    if (flightState.course == ClearHangar) {
        updateHangarClearance(ship, dockOwner);
        return;
    }
    auto* type = data.objects.find(MainType::Ship, ship.subtype);
    if (!type) {
        return;
    }
    int cls = type->common.groupSubType;
    auto* def = dockDefinition(dockOwner, ship.dockPortIndex);
    auto* instance = def ? dockNode(dockOwner, ship.dockPortIndex, cls, ship.dockPathIndex) : nullptr;
    if (instance && dockOwner.type == MainType::Ship) {
        ship.coursePosition = absolutePosition(*instance);
        ship.avoidancePosition =
            ship.coursePosition -
            scale(engine3d::forwardAxis(absoluteRotation(*instance)), dockOwner.radius / 2);
    }
    auto delta = ship.coursePosition - ship.instancePosition;
    int dist = length(delta);
    Vec3 aim = ship.coursePosition;
    Vec3 alignmentPoint = aim;
    if (dockOwner.type != MainType::WarpGate) {
        auto approach = ship.coursePosition - ship.avoidancePosition;
        if (dist <= add(ship.radius, length(approach))) {
            aim = aim + scale(normalize(approach), ship.radius);
        } else {
            alignmentPoint = aim = ship.avoidancePosition;
        }
    }
    int top = maxSpeed(combat, ship, now_);
    int slow = std::min(20000, top);
    constexpr auto kHeavyClasses =
        DockPortFlag::BigShip | DockPortFlag::TS | DockPortFlag::TS_P | DockPortFlag::TP;
    bool heavy = types::shipClassBit(static_cast<types::ShipClass>(cls)) & kHeavyClasses;
    int fast = std::min(top, heavy ? 75000 : 50000);
    auto done = [&] {
        flightState.desiredSpeed = 0;
        flightState.speed = 0;
        ship.dockPortIndex = -1;
        finishCourse(ship, CourseResult::Completed);
    };
    if (def && dockOwner.type != MainType::WarpGate) {
        auto& port = dockOwner.dockPorts[ship.dockPortIndex];
        port.flags |= (ship.flags & SectorObject::PlayerObject)
                          ? (DockPort::ShipEntering | DockPort::PlayerEntering)
                          : DockPort::ShipEntering;
        dockOwner.flags |= 0x10000000;
    }
    if (!def || (def->flags & DockPortFlag::Hangar) || dockOwner.type == MainType::WarpGate) {
        int cutoff = add(ship.radius, engine3d::wrappingAbs(flightState.speed) / 10);
        if (dist <= add(cutoff, fixedMul(cutoff, sub(timeScale, kFixedOne) / 4))) {
            done();
            return;
        }
    } else {
        int limit = add(add(ship.radius, ship.radius), 25000);
        if (dist <= limit) {
            flightState.speed = 0;
            flightState.desiredSpeed = 0;
            flightState.glide = {};
            auto& port = dockOwner.dockPorts[ship.dockPortIndex];
            auto open = [&] {
                if (!(port.flags & DockPort::Open)) {
                    startDockAnimation(dockOwner, ship.dockPortIndex, cls, 1);
                }
            };
            if (instance) {
                if (dist > 1500) {
                    if (!(def->flags & (DockPortFlag::Below30 | DockPortFlag::Below60))) {
                        int accel = acceleration(data.objects, ship);
                        accel = add(accel, accel);
                        limit = add(10000, mulDiv(slow, slow, accel ? accel : 1));
                    }
                    int speed = CL_MapClampedInputRange(0, limit, 500, slow, dist);
                    move(ship,
                         ship.instancePosition + scaleRatio(delta, mulDiv(speed, frameDeltaMs, 1000), dist));
                }
                flightState.rotationRemaining = {};
                Basis relative;
                multiplyTransposed(instance->worldRotation, flightState.orientation, relative);
                auto rot = rotationDifference(relative);
                // ORIGINAL_BEHAVIOR: Docking advances when the correction axis reverses, even if the angle is tiny.
                if (dot(rot.axis, ship.finalDockApproach) >= -19659) {
                    Basis step = axisRotation(
                        rot.axis, std::min(rot.angle, mulDiv(heavy ? 910 : 1820, frameDeltaMs, 1000)));
                    Basis result;
                    multiply(step, flightState.orientation, result);
                    orthonormalizeRows(result);
                    flightState.orientation = result;
                    flightState.angles = toEuler(result);
                    if (ship.instance) {
                        ship.instance->rotation = result;
                    }
                    ship.finalDockApproach = rot.axis;
                    orthonormalizeColumns(step);
                    auto e = toEuler(step);
                    flightState.rotationSpeed = {e.alpha, e.beta, e.gamma};
                    return;
                }
                flightState.rotationSpeed = {};
                if (dist <= 8879) {
                    open();
                }
                if (dist > 1500) {
                    return;
                }
            }
            open();
            done();
            return;
        }
    }
    ship.finalDockApproach = {};
    steerTowardPositionXY(ship, aim, flight.report);
    if (instance && dockOwner.type != MainType::WarpGate &&
        engine3d::wrappingAbs(flightState.rotationRemaining.x) <= 1309 &&
        engine3d::wrappingAbs(flightState.rotationRemaining.y) <= 1309 &&
        engine3d::wrappingAbs(flightState.rotationRemaining.z) <= 1309) {
        int roll = sub(toEuler(instance->worldRotation).gamma, flightState.angles.gamma);
        flightState.rotationRemaining.z = roll > 32768    ? sub(roll, 65536)
                                          : roll < -32768 ? add(roll, 65536)
                                                          : roll;
    }
    if (dot(normalize(alignmentPoint - ship.instancePosition),
            engine3d::forwardAxis(flightOrientation(ship))) <= 62258) {
        flightState.desiredSpeed = 500;
    } else if (dockOwner.type == MainType::WarpGate) {
        dockOwner.flags |= SectorObject::GateDeparture;
        flightState.desiredSpeed =
            CL_MapClampedInputRange(dockOwner.radius / 5, dockOwner.radius, top / 2, top, dist);
    } else if (dist < std::min(ship.radius, 25000)) {
        flightState.desiredSpeed = CL_MapClampedInputRange(0, std::min(ship.radius, 25000), 2500, slow, dist);
    } else {
        int outer = std::min(dockOwner.radius, 1000000);
        flightState.desiredSpeed = CL_MapClampedInputRange(outer / 2, outer, slow, fast, dist);
    }
    dockOwner.flags |= 0x10000000;
}
} // namespace x3fl::sector
