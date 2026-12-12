#include "../client/input.hpp"
#include "../game/data.hpp"
#include "../story/native_commands.hpp"
#include "command_args.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
using namespace engine3d;

// Linux 0x08124060 | Windows 0x0046a640 (SA_SysCall motion orders)
std::optional<story::NativeResult>
SectorWorld::dispatchCourse(std::uint16_t commandId, std::span<const story::Value> values, int callerTask) {

    using story::NativeAction;
    using story::NativeResult;
    if (!((commandId >= story::SA_FlyObjectIntoContainer && commandId <= story::SA_WarpObjectIn &&
           commandId != 0x19) ||
          commandId == story::SA_SetPlayerLand || commandId == story::SA_RotateTurretToPos ||
          commandId == story::SA_CollectDebris)) {
        return std::nullopt;
    }
    const auto order = commandId;
    detail::Arguments arguments{values};
    auto* ship = SA_FindObjectByID(arguments[0]);
    NativeResult zero{NativeAction::Return, 0};
    NativeResult wait{NativeAction::Wait, 0};
    if (!ship || ship->type != MainType::Ship) {
        return zero;
    }
    auto& s = *ship;
    auto& flightState = s.flight;
    const auto* shipType = data.objects.find(MainType::Ship, s.subtype);
    if (!shipType) {
        return zero;
    }
    const auto* definition = std::get_if<types::Ship>(&shipType->data);
    const int turretCount = definition ? int(std::min(s.turrets.size(), definition->turrets.size())) : 0;
    auto* destination = find(arguments[1]);
    auto timeout = [&](int delay) {
        s.courseHasTimeout = delay > 0;
        if (s.courseHasTimeout) {
            s.courseTimeout = add(now_, delay);
        }
    };
    switch (order) {
    case story::SA_FlyObjectBeforeContainer:
    case story::SA_FlyObjectIntoContainer:
    case story::SA_FlyObjectBeforeContainerPos: {
        if (!destination) {
            return zero;
        }
        bool enter = order == story::SA_FlyObjectIntoContainer;
        s.dockPortIndex = -1;
        if (enter) {
            s.dockPathIndex = -1;
            s.finalDockApproach = {};
        }
        int port = arguments[2];
        int path = values.size() > 3 ? arguments[3] : -1;
        bool hasPort = port >= 0 && !destination->dockPorts.empty() &&
                       (destination->flags & SectorObject::DockingFacilities) &&
                       (!enter || destination->type != MainType::WarpGate);
        if (order == story::SA_FlyObjectBeforeContainerPos) {
            s.coursePosition = {arguments[2], arguments[3], arguments[4]};
        } else if (hasPort) {
            Vec3 entry;
            if (!dockTransform(*destination, port, &s, path, entry)) {
                return zero;
            }
            if (enter) {
                auto* instance = dockNode(*destination, port, shipType->common.groupSubType, path);
                if (!instance) {
                    return zero;
                }
                s.coursePosition = absolutePosition(*instance);
                s.avoidancePosition = s.coursePosition + scale(entry - s.coursePosition, 45875);
            } else {
                s.coursePosition =
                    transformByRows(entry - destination->instancePosition, destination->flight.orientation);
            }
            s.dockPortIndex = port;
            s.dockPathIndex = path;
        } else {
            s.coursePosition = destination->instancePosition;
            if (destination->flags & SectorObject::DockingFacilities) {
                if (!enter || destination->type != MainType::WarpGate) {
                    Vec3 local = enter ? destination->dockPosition : destination->dockingApproach;
                    s.coursePosition =
                        s.coursePosition + scale(transformByColumns(local, destination->flight.orientation),
                                                 destination->radius);
                } else if (!isCapitalShip(s, data.objects)) {
                    Angle turn = Angle(scaledRandom(16384) - 8192);
                    Vec3 local = destination->dockPosition;
                    local.x = sub(0, fixedMul(sine(turn), local.y));
                    local.y = fixedMul(cosine(turn), local.y);
                    s.coursePosition =
                        s.coursePosition + transformByColumns(scale(local, destination->radius),
                                                              destination->flight.orientation);
                }
            }
            if (enter) {
                s.avoidancePosition = s.coursePosition;
            }
        }
        flightState.course = enter ? EnterContainer : ApproachContainer;
        s.courseTarget = destination;
        if (order != story::SA_FlyObjectBeforeContainerPos) {
            s.courseUpdateTime = now_;
        }
        break;
    }

    case story::SA_IsObjectBeforeContainer: {
        if (!destination || !(destination->flags & SectorObject::DockingFacilities)) {
            return zero;
        }
        auto* instance = dockNode(*destination, arguments[2], shipType->common.groupSubType);
        Vec3 approachPoint;
        Vec3 local;
        int clearance = 0;
        if (!instance ||
            !dockTransform(*destination, arguments[2], ship, -1, approachPoint, false, &local, &clearance)) {
            return zero;
        }
        Vec3 offset = absolutePosition(*instance) - s.instancePosition;
        Vec3 dir = forwardAxis(flightState.orientation);
        return NativeResult{NativeAction::Return,
                            int(dot(dir, transformByColumns(local, absoluteRotation(*instance))) < -60292 &&
                                length(offset) <= clearance && dot(normalize(offset), dir) > 60292)};
    }

    case story::SA_ClearObjectFromHangar:
        if (!destination || (!(destination->type >= MainType::Dock && destination->type <= MainType::Ship) &&
                             destination->type != MainType::WarpGate)) {
            return zero;
        }
        flightState.course = ClearHangar;
        s.courseUpdateTime = now_;
        s.courseTarget = destination;
        s.avoidancePosition = s.instancePosition;
        s.dockPortIndex = arguments[2];
        if (arguments[2] >= 0) {
            dockTransform(*destination, arguments[2], ship, -1, s.coursePosition, true, nullptr, nullptr,
                          1110000);
        }
        break;

    case story::SA_WarpObjectIn:
    case story::SA_WarpObjectAway: {
        bool inbound = order == story::SA_WarpObjectIn;
        if (inbound && flightState.course == WarpIn && s.courseTarget == destination) {
            break;
        }
        flightState.course = inbound ? WarpIn : WarpAway;
        flightState.courseStage = inbound ? 1 : -1;
        s.courseStageTime = add(now_, 900);
        s.coursePosition = s.instance ? s.instance->position : s.instancePosition;
        s.courseTarget = destination && destination->type == MainType::WarpGate ? destination : nullptr;
        if (s.courseTarget) {
            s.flags |= 0x400;
            if (inbound) {
                const auto& gate =
                    destination->instance ? destination->instance->rotation : destination->flight.orientation;
                setLocalPosition(s, s.coursePosition + scale(forwardAxis(gate), 1348650));
            } else {
                destination->flags |= SectorObject::GateDeparture;
            }
        }
        break;
    }

    case story::SA_AvoidObjectCollision:
        flightState.course = AvoidCollision;
        s.courseUpdateTime = now_;
        s.courseParameters.z = arguments[2] ? randomInteger(10) + 1 : 0;
        s.avoidancePosition = s.instancePosition;
        s.courseParameters.y = arguments[1] > 0 ? arguments[1] : add(s.radius, 150000);
        s.avoidanceManeuver = 0;
        flightState.speedLimit = -1;
        s.coursePosition = s.instancePosition +
                           scale(forwardAxis(flightState.orientation), wrap(5LL * s.courseParameters.y));
        break;

    case story::SA_CaptureObject:
    case story::SA_AttackObject:
    case story::SA_AttackObjectBig:
        if (!destination) {
            return zero;
        }
        flightState.course = order == story::SA_CaptureObject  ? Capture
                             : order == story::SA_AttackObject ? Attack
                                                               : AttackBig;
        if (flightState.course != Capture) {
            int span = std::min(100000, add(cachedTotalSize(*destination), cachedTotalSize(s)));
            Angle turn = Angle(fixedDiv(data.random.X_RandomBounded(1000), 1000));
            s.coursePosition = {fixedMul(span, cosine(turn)), fixedMul(span, sine(turn)), 0};
            s.courseEarliest = add(now_, arguments[2] > 0 ? arguments[2] : 50);
        }
        s.courseTarget = destination;
        s.courseUpdateTime = now_;
        timeout(arguments[flightState.course == Capture ? 2 : 3]);
        break;

    case story::SA_DefensiveMove:
        flightState.course = DefensiveMove;
        s.courseParameters.y = arguments[2];
        s.courseParameters.z = 0;
        s.courseTarget = find(arguments[4]);
        s.courseEarliest = s.courseUpdateTime = now_;
        timeout(arguments[3] > 0 ? arguments[3] : 300000);
        break;

    case story::SA_EscortObject:
    case story::SA_FollowObject:
        if (!destination) {
            return zero;
        }
        flightState.course = order == story::SA_EscortObject ? Escort : Follow;
        s.courseTarget = destination;
        s.courseUpdateTime = now_;
        if (flightState.course == Escort) {
            s.coursePosition = {arguments[2], arguments[3], arguments[4]};
            s.courseParameters.y = arguments[5];
            timeout(arguments[6]);
        } else {
            s.courseParameters.y = arguments[2];
            timeout(arguments[3]);
        }
        break;

    case story::SA_StopObjectTurret: {
        int slot = arguments[1];
        if (slot > 0 && slot < turretCount) {
            auto& turret = s.turrets[slot];
            turret.target = nullptr;
            turret.timeout = 0;
            turret.earliestCompletion = 0;
            stopTurretTask(s, slot, arguments[2]);
        }
        return zero;
    }

    case story::SA_TurnToObject:
        if (!destination) {
            return zero;
        }
        s.courseParameters.y = values.size() > 2 ? arguments[2] : 400000;
        flightState.course = TurnToObject;
        s.courseTarget = destination;
        break;

    case story::SA_TurretTurnToObject:
    case story::SA_TurretTurnToPosition: {
        int slot = arguments[2];
        if (slot <= 0 || slot >= turretCount || arguments[3] <= 0 || arguments[4] < arguments[3] ||
            (order == story::SA_TurretTurnToObject && !destination)) {
            return zero;
        }
        auto& turret = s.turrets[slot];
        turret.target = order == story::SA_TurretTurnToObject ? destination : nullptr;
        turret.aimMode = turret.target ? 0 : 2;
        if (!turret.target) {
            turret.aimPosition = arguments.triple(1, 0);
        }
        turret.replyGroup = story::NativeGroup::SE;
        turret.replyCookie = callerTask;
        turret.earliestCompletion = add(now_, arguments[3]);
        turret.timeout = add(now_, arguments[4]);
        return wait;
    }

    case story::SA_Idle:
        flightState.course = Idle;
        s.coursePosition = s.instance ? s.instance->position : s.instancePosition;
        s.courseUpdateTime = now_;
        s.courseTimeout = add(now_, arguments[1]);
        break;

    case story::SA_FollowObjectByCut:
        if (!destination) {
            return zero;
        }
        flightState.course = FollowByCut;
        s.courseTarget = destination;
        s.courseParameters.y = arguments[2];
        s.courseParameters.z = arguments[3];
        s.courseUpdateTime = add(now_, randomInteger(1000));
        break;

    case story::SA_RotateToAngles:
        flightState.course = RotateToAngles;
        s.coursePosition = {arguments[1], arguments[2],
                            values.size() > 3 ? int(Angle(arguments[3])) : std::numeric_limits<int>::min()};
        break;

    case story::SA_MovePos:
    case story::SA_MovePosContinue:
    case story::SA_GlidePos:
        flightState.course = order == story::SA_MovePos           ? MoveToPosition
                             : order == story::SA_MovePosContinue ? MoveToPositionContinue
                                                                  : GlideToPosition;
        s.coursePosition = {arguments[1], arguments[2], arguments[3]};
        s.courseParameters.y = arguments[4];
        if (flightState.course == GlideToPosition) {
            flightState.rotationRemaining = {};
            s.courseParameters.y =
                int((std::uint32_t(arguments[5] / 222) << 16) | std::uint16_t(arguments[4] / 222));
        }
        break;

    case story::SA_SetPlayerLand:
        s.courseTarget = destination;
        flightState.course = destination ? PlayerLand : Stopped;
        s.courseUpdateTime = add(now_, destination ? 60000 : 0);
        s.dockPortIndex = destination ? arguments[2] : -1;
        return zero;

    case story::SA_RotateTurretToPos: {
        int slot = arguments[1];
        if (slot < 0 || slot >= turretCount) {
            return zero;
        }
        flightState.course = RotateToAngles;
        auto desired = directionAngles(normalize(arguments.triple(2, 0) - s.instancePosition));
        const auto& mounting = s.turrets[slot].localOrientation;
        auto mounted = directionAngles(forwardAxis(mounting));
        int yaw = signedTurn(desired.alpha);
        int pitch = signedTurn(desired.beta);
        Basis aim;
        Basis relative;
        fromEuler(
            aim,
            {client::CL_MapClampedInputRange(0, 32768, yaw, -yaw, std::abs(signedTurn(mounted.beta))),
             client::CL_MapClampedInputRange(0, 32768, pitch, -pitch, std::abs(signedTurn(mounted.alpha))),
             0});
        multiplyTransposed(aim, mounting, relative);
        auto e = toEuler(relative);
        s.coursePosition = {signedTurn(e.alpha), signedTurn(e.beta), signedTurn(e.gamma)};
        flightState.desiredSpeed = 0;
        break;
    }

    case story::SA_CollectDebris:
        if (!destination ||
            (destination->type != MainType::Debris &&
             !(destination->type == MainType::Asteroid && destination->creationParent &&
               destination->creationParent->type == MainType::Debris && isCollectible(*destination)))) {
            return zero;
        }
        flightState.course = CollectDebris;
        s.courseTarget = destination;
        s.coursePosition = arguments.triple(2, 0);
        s.courseUpdateTime = now_;
        // ORIGINAL_DEVIATION: Both builds read the coordinate array's address as a signed
        // delay (Linux 0x0813173c, Windows SA_SysCall case 375). Use the remaining time
        // that __CaptureObject passes after the coordinates.
        timeout(arguments[3]);
        break;
    }
    s.replyGroup = story::NativeGroup::SE;
    s.replyCookie = callerTask;
    return wait;
}
} // namespace x3fl::sector
