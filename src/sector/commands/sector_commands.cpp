#include "sector_commands.hpp"

#include "game/data.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "story/runtime.hpp"
#include "system/settings_flags.hpp"
#include "types/type_commands.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
namespace {

int id(const SectorObject* object) {
    return object ? object->id : 0;
}
} // namespace

// Linux 0x08124060 | Windows 0x0046a640 (SA_SysCall, sector actor, equipment, flight and weapon commands)
std::optional<story::NativeResult> SectorNativeCommands::dispatch(std::uint16_t group, std::uint16_t number,
                                                                  std::span<const story::Value> args,
                                                                  int gameTime, int frameDelta, int taskId) {
    if (group != story::NativeGroup::SA) {
        return {};
    }

    const auto integerArg = [&](std::size_t i, int fallback = 0) {
        return story::nativeIntegerOrStringOffset(args, i, fallback);
    };
    if (world) {
        world->setClock(gameTime, frameDelta);
        if ((number >= story::SA_GetGlobalParameter && number <= story::SA_GetTypeSubTypeName) ||
            (number >= story::SA_GetTypeStepX && number <= story::SA_BgTypeFromBody) ||
            (number >= story::SA_ObjectTypeFromBody && number <= story::SA_IsDummyBody) ||
            number == story::SA_GetTypeWreckType || number == story::SA_GetBulletTypeFlyFX ||
            number == story::SA_SaveBackgroundTypes) {
            // ORIGINAL_BEHAVIOR: A nested SA command clears its caller's Story flag before returning to it.
            // Type diagnostics get their Story address directly from the client.
            world->inStoryCall = 0;
            if (!typeCommands || !typeCommands->program) {
                return {};
            }
            auto result = types::dispatchTypeCommand(world->data, *typeCommands->program, number, args,
                                                     typeCommands->report, typeCommands->validationReport);
            if (number == story::SA_ReloadGlobalParameters && result) {
                world->configure();
            }
            return result;
        }
        world->inStoryCall = 1;
    }

    struct ClearStoryCall {
        SectorWorld* world;

        ~ClearStoryCall() {
            if (world) {
                world->inStoryCall = 0;
            }
        }
    } clearStoryCall{world};

    auto command = static_cast<story::SectorCommand>(number);
    auto& combat = weapons.combat;
    if (command == story::SA_IsTargetInFiringRangeOfTurret) {
        auto* ship = lookup(integerArg(0));
        auto* target = lookup(integerArg(1));
        return story::nativeReturn(
            ship && target ? weapons.targetInTurretRange(*ship, *target, integerArg(2), integerArg(3)) : 0);
    }
    if (command == story::SA_GetLaserFired) {
        return story::nativeReturn(weapons.countedLaserShots);
    }
    if (command == story::SA_GetMissileFired) {
        return story::nativeReturn(weapons.countedLaunches);
    }
    if (command == story::SA_GetTotalDistance) {
        return story::nativeReturn(controls.totalDistance);
    }
    if (command >= story::SA_GetTypeMaxSpeed && command <= story::SA_GetTypeMaxHull) {
        int main = integerArg(0);
        int subtype = integerArg(1);
        auto kind = static_cast<MainType>(main);
        auto invalid = [&](std::string_view message) {
            if (world) {
                world->reportLookupFailure(message);
            }
        };
        if (!combat.database.SA_ValidateMainAndSubType(main, subtype, invalid)) {
            return story::nativeReturn(0);
        }
        if (command == story::SA_GetTypeMaxHull) {
            return story::nativeReturn(combat.typeMaxHull(kind, subtype));
        }
        if (command == story::SA_GetTypeMaxSpeed) {
            return story::nativeReturn(typeMaxSpeed(combat.database, kind, subtype));
        }
        // ORIGINAL_BEHAVIOR: The camera has native acceleration 1000000. Its story type query returns zero.
        return story::nativeReturn(kind == MainType::Ship || kind == MainType::Missile
                                       ? typeAcceleration(combat.database, kind, subtype)
                                       : 0);
    }

    const bool actorCommand =
        (command >= story::SA_FindObject && command <= story::SA_GetEventObject) ||
        command == story::SA_DamageObject ||
        (command >= story::SA_GetMainType && command <= story::SA_GetPosZ) ||
        (command >= story::SA_GetRotAlpha && command <= story::SA_GetRotationMatrix) ||
        (command >= story::SA_GetDirX && command <= story::SA_GetDirZ) ||
        (command >= story::SA_GetMass && command <= story::SA_SetCount) ||
        (command >= story::SA_GetShield && command <= story::SA_SetShield) ||
        (command >= story::SA_GetLaser && command <= story::SA_GetStrength) ||
        (command >= story::SA_SetFlags && command <= story::SA_GetFlags2) ||
        command == story::SA_GetCourseType || command == story::SA_GetEnvironment ||
        (command >= story::SA_IsEnemy && command <= story::SA_SetGroupRelation) ||
        command == story::SA_GetGroup ||
        (command >= story::SA_FireOnObject && command <= story::SA_FindNearestEnemyByStrength) ||
        (command >= story::SA_SetSpeedLimit && command <= story::SA_SetMaxStrafeSpeedOverride) ||
        command == story::SA_SetFlightMode;
    if (!actorCommand) {
        return world ? world->dispatch(number, args, taskId) : std::nullopt;
    }
    auto* object = command == story::SA_FindObject && world ? world->SA_TryFindObjectByID(integerArg(0))
                                                            : lookup(integerArg(0));
    const bool ship = object && object->type == MainType::Ship;
    if (command == story::SA_SetExtraSpeed || command == story::SA_SetExtraRotSpeed) {
        bool engine = command == story::SA_SetExtraSpeed;
        int value = integerArg(1);
        // ORIGINAL_BEHAVIOR: Both tuning commands accept negative values and return zero even on success.
        if (ship && value <= (engine ? 999 : 2457)) {
            auto& tuning = engine ? object->flight.engineTuning : object->flight.rudderTuning;
            tuning = engine3d::fixedDiv(value, 10);
        }
#ifndef _WIN32
        else if (report)
            report(engine ? "SA_SetExtraSpeed" : "SA_SetExtraRotSpeed", integerArg(0), value);
#endif
        return story::nativeReturn(0);
    }
    if (command == story::SA_DamageObject) {
        auto* attacker = lookup(integerArg(1));
        if (object && attacker) {
            combat.applyDamage(*object, *attacker, integerArg(2), integerArg(3));
        }
        return story::nativeReturn(0);
    }
    if (!object) {
        return story::nativeReturn(0);
    }
    auto& flightState = object->flight;
    int value = integerArg(1);
    const auto& position = object->instance ? object->instance->position : object->instancePosition;
    const auto& rotation = object->instance ? object->instance->rotation : flightState.orientation;
    switch (command) {
    case story::SA_FindObject:
        return story::nativeReturn(object->flags & SectorObject::PendingRemoval ? 0 : object->id);

    case story::SA_SetEventObject:
        if (args.size() >= 2) {
            if (auto n = args[1].getIf<int>()) {
                object->eventObjectId = *n;
            } else if (auto ref = args[1].getIf<story::ObjectRef>(); ref && ref->target) {
                object->eventObjectId = ref->target->id;
            }
        }
        break;

    case story::SA_GetEventObject:
        return story::nativeReturn(object->eventObjectId);

    case story::SA_GetMainType:
        return story::nativeReturn(static_cast<int>(object->type));

    case story::SA_GetSubType:
        return story::nativeReturn(object->subtype);

    case story::SA_GetType:
        return story::nativeReturn((static_cast<int>(object->type) << 16) | object->subtype);

    case story::SA_GetPosX:
        return story::nativeReturn(position.x);

    case story::SA_GetPosY:
        return story::nativeReturn(position.y);

    case story::SA_GetPosZ:
        return story::nativeReturn(position.z);

    case story::SA_GetRotAlpha:
        return story::nativeReturn(flightState.angles.alpha);

    case story::SA_GetRotBeta:
        return story::nativeReturn(flightState.angles.beta);

    case story::SA_GetRotGamma:
        return story::nativeReturn(flightState.angles.gamma);

    case story::SA_GetRotationMatrix: {
        if (!object->hasInstance) {
            return story::nativeReturn(0);
        }
        auto matrix = story::makeArray();
        for (const auto& row : rotation.rows) {
            auto line = story::makeArray();
            for (int axis = 0; axis < 3; ++axis) {
                line->elements.emplace_back(row[axis]);
            }
            matrix->elements.emplace_back(line);
        }
        return story::NativeResult{story::NativeAction::Return, matrix};
    }

    case story::SA_GetDirX:
    case story::SA_GetDirY:
    case story::SA_GetDirZ:
        return story::nativeReturn(rotation.rows[2][number - static_cast<int>(story::SA_GetDirX)]);

    case story::SA_GetMass:
        return story::nativeReturn(object->mass);

    case story::SA_SetMass:
        object->mass = value;
        return story::nativeReturn(value);

    case story::SA_GetSpeed:
        return story::nativeReturn(flightState.speed);

    case story::SA_GetMaxSpeed:
        return story::nativeReturn(maxSpeed(combat, *object, gameTime));

    case story::SA_GetDockingSpeed:
        return story::nativeReturn(dockingSpeed(combat, *object, gameTime));

    case story::SA_SetSpeed:
        flightState.speed = value;
        return story::nativeReturn(1);

    case story::SA_GetDesiredSpeed:
        return story::nativeReturn(flightState.desiredSpeed);

    case story::SA_SetDesiredSpeed:
        if (object == combat.player) {
            input.inputFlags &= ~system::InputFlag::ThrottleActive;
        }
        flightState.desiredSpeed = value;
        return story::nativeReturn(1);

    case story::SA_GetAcceleration:
        return story::nativeReturn(acceleration(combat.database, *object));

    case story::SA_SetRotSpeed:
        setRotationSpeeds(*object, {value, integerArg(2), integerArg(3)});
        break;

    case story::SA_SetGlide:
        flightState.glide = {value, integerArg(2), integerArg(3)};
        break;

    case story::SA_GetStepX:
        return story::nativeReturn(rotationSteps(combat.database, *object).y);

    case story::SA_GetStepY:
        return story::nativeReturn(rotationSteps(combat.database, *object).x);

    case story::SA_GetStepZ:
        return story::nativeReturn(rotationSteps(combat.database, *object).z);

    case story::SA_GetCount:
        return story::nativeReturn(wareAmount(*object));

    case story::SA_SetCount:
        setWareAmount(*object, value);
        break;

    case story::SA_GetShield:
        return story::nativeReturn(combat.shield(*object));

    case story::SA_GetMaxShield:
        return story::nativeReturn(combat.maxShield(*object));

    case story::SA_SetShield:
        return story::nativeReturn(combat.setShield(*object, value));

    case story::SA_GetLaser:
        return story::nativeReturn(args.size() > 1 && !ship ? 0 : combat.laser(*object));

    case story::SA_GetMaxLaser:
        return story::nativeReturn(args.size() > 1 && !ship ? 0 : combat.maxLaser(*object));

    case story::SA_GetLaserPosition:
        return story::nativeReturn(object->laser.slot);

    case story::SA_SetLaser:
        return story::nativeReturn(args.size() > 2 && !ship ? 0 : combat.setLaser(*object, value));

    case story::SA_GetHull:
        return story::nativeReturn(object->hull);

    case story::SA_GetMaxHull:
        return story::nativeReturn(combat.maxHull(*object));

    case story::SA_SetHull:
        return story::nativeReturn(combat.setHull(*object, value));

    case story::SA_GetStrength:
        return story::nativeReturn(combat.strength(*object));

    case story::SA_SetFlags:
        object->flags = value;
        return story::nativeReturn(value);

    case story::SA_GetFlags:
        return story::nativeReturn(static_cast<int>(object->flags));

    case story::SA_SetFlags2:
        object->flags2 = value;
        return story::nativeReturn(value);

    case story::SA_GetFlags2:
        return story::nativeReturn(static_cast<int>(object->flags2));

    case story::SA_GetCourseType:
        return story::nativeReturn(ship ? static_cast<std::int16_t>(flightState.course) : 0);

    case story::SA_GetEnvironment:
        return story::nativeReturn(id(object->parent));

    case story::SA_IsEnemy:
        return story::nativeReturn(isEnemy(*object, lookup(value)));

    case story::SA_GetRelation:
        return story::nativeReturn(relation(*object, lookup(value)));

    case story::SA_SetRelation:
        // ORIGINAL_BEHAVIOR: SetRelation reads the fourth argument. The third is skipped.
        if (auto* other = lookup(value)) {
            setGroupRelation(*object, other->group, integerArg(3));
        }
        break;

    case story::SA_SetGroupRelation:
        setGroupRelation(*object, value, integerArg(2));
        break;

    case story::SA_GetGroup:
        return story::nativeReturn(object->group);

    case story::SA_FireOnObject:
        return story::nativeReturn(weapons.fireLasers(*object, value ? lookup(value) : nullptr, integerArg(2),
                                                      integerArg(3), integerArg(4, -1), gameTime,
                                                      frameDelta));

    case story::SA_FireAhead: {
        // ORIGINAL_BEHAVIOR: FireAhead ignores its second argument on both retail platforms.
        int mask = args.size() < 4 ? -1 : integerArg(4);
        return story::nativeReturn(
            weapons.fireLasers(*object, nullptr, integerArg(2), integerArg(3), mask, gameTime, frameDelta));
    }

    case story::SA_ShootMissileOnObject:
        return story::nativeReturn(
            id(weapons.shootMissile(*object, lookup(value), 0, static_cast<std::int16_t>(integerArg(2)),
                                    integerArg(3), integerArg(4), gameTime)));

    case story::SA_ShootMissile:
        return story::nativeReturn(id(weapons.shootMissile(*object, lookup(integerArg(2)), value,
                                                           static_cast<std::int16_t>(integerArg(3)),
                                                           integerArg(4), integerArg(5), gameTime)));

    case story::SA_RemoteDetonateMissile:
        return story::nativeReturn(weapons.remoteDetonate(*object));

    case story::SA_FindNearestEnemy:
        return story::nativeReturn(
            id(combat.nearestEnemy(*object, integerArg(1, std::numeric_limits<int>::max()))));

    case story::SA_FindNearestEnemyFromPos:
        if (auto* origin = lookup(value)) {
            return story::nativeReturn(id(
                combat.nearestEnemyFrom(*object, *origin, integerArg(2, std::numeric_limits<int>::max()))));
        }
        break;

    case story::SA_FindNearestEnemyByStrength:
        return story::nativeReturn(id(combat.nearestEnemyByStrength(
            *object, value, integerArg(2), integerArg(3, std::numeric_limits<int>::max()))));

    case story::SA_SetSpeedLimit:
        if (ship) {
            flightState.speedLimit = value;
        }
        break;

    case story::SA_SetMaxSpeedOverride:
        if (ship) {
            flightState.maxSpeedOverride = value;
        }
        break;

    case story::SA_SetMaxStrafeSpeedOverride:
        if (ship) {
            flightState.maxStrafeOverride = value;
        }
        break;

    case story::SA_SetFlightMode:
        if (ship) {
            setFlightMode(combat.database, *object, value, integerArg(2) != 0);
        }
        break;

    default:
        return {};
    }
    return story::nativeReturn(0);
}

} // namespace x3fl::sector
