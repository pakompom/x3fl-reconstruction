#include "game/data.hpp"
#include "sector/sector_world.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::sector {
using namespace engine3d;

namespace {
int moveAngle(int current, int desired, int step) {
    if (desired > current) {
        return std::min(desired, add(current, step));
    }
    if (desired < current) {
        return std::max(desired, sub(current, step));
    }
    return current;
}

// Linux 0x081037d0 | Windows 0x00450800 (cockpit-relative desired barrel direction)
std::optional<Vec3> aimDirection(const SectorObject& ship, const TurretState& turret) {
    if (turret.aimMode == 2) {
        // ORIGINAL_BEHAVIOR: The position-native passes a direction expressed in ship coordinates.
        return transformByRows(turret.aimPosition, turret.localOrientation);
    }
    if ((!turret.target && !turret.aimMode) || !ship.instance ||
        (turret.target && !turret.target->instance)) {
        return {};
    }
    const auto& root = *ship.instance;
    Vec3 origin = root.position + transformByColumns(turret.localPosition, root.rotation);
    auto aim = turret.target ? turret.target->instance->position : turret.aimPosition;
    Basis mounting;
    multiply(turret.localOrientation, root.rotation, mounting);
    return transformByRows(aim - origin, mounting);
}

// Linux 0x081037d0 | Windows 0x00450800 (rotate animated dummy part about the selected axes)
Basis gunPartRotation(int flags, Vec3 local) {
    Basis result;
    if (flags & 4) {
        int roll = 0;
        int tilt = 0;
        if (std::abs(std::int64_t(local.z)) <= 65470) {
            tilt = acosFromTable(local.z);
            auto xy = normalize({local.x, local.y, 0});
            roll = atan2Angle(xy.y, sub(0, xy.x));
            if (xy.y < 0) {
                tilt = sub(0, tilt);
                roll = add(roll, 32768);
            }
            tilt = std::clamp(tilt, -16384, 16384);
        }
        fromEuler(result, {0, 0, roll});
        if ((flags & 2) && tilt) {
            Basis pitch;
            Basis composed;
            fromEuler(pitch, {0, tilt, 0});
            multiply(pitch, result, composed);
            result = composed;
        }
    } else {
        auto e = directionAngles(local);
        int x = std::clamp(signedTurn(e.alpha), -16384, 16384);
        int y = std::clamp(signedTurn(e.beta), -16384, 16384);
        fromEuler(result, {flags & 1 ? x : 0, flags & 2 ? y : 0, 0});
    }
    return result;
}

// Linux 0x081037d0 | Windows 0x00450800 (TDummies category 3 and turret cut gun-part animation)
void orientModel(SectorWorld& world, const types::Gun& gun, SceneInstance& mount, Vec3 direction) {
    int secondary = world.bodyId(gun.secondaryBody);
    if (secondary <= 0 || !mount.parent || !mount.parent->parent || !world.data.bodies.load(secondary)) {
        return;
    }
    int primary = world.bodyId(gun.primaryBody);
    Vec3 local = transformByRows(direction, mount.parent->rotation);
    for (const auto& dummy : world.data.objects.dummies[3]) {
        if (!(dummy.flags & 2) || world.bodyId(dummy.body) != primary) {
            continue;
        }
        auto* cut = world.weapons.lasers.loadCut ? world.weapons.lasers.loadCut(dummy.states[0]) : nullptr;
        if (!cut) {
            continue;
        }
        for (auto it = cut->paths.rbegin(); it != cut->paths.rend(); ++it) {
            if (it->bodyOrCutId == primary && !it->position.empty()) {
                setCutPosition(*cut, Vec3{} - it->position.front().position);
            }
            for (unsigned i = 0; i < std::min<std::size_t>(3, dummy.gunParts.size()); ++i) {
                const auto& [part, flags] = dummy.gunParts[i];
                if (!(flags & 7) || world.bodyId(part) != it->bodyOrCutId) {
                    continue;
                }
                auto found =
                    std::ranges::find(mount.parent->children, it->bodyOrCutId, &SceneInstance::bodyId);
                if (found == mount.parent->children.end() || it->rotation.empty()) {
                    continue;
                }
                auto& instance = **found;
                auto& a = instance.jobOrientation;
                Basis rest;
                if (it->rotation.front().flags & 2) {
                    fromQuaternion(rest, {a[0], a[1], a[2], a[3]});
                } else {
                    fromEuler(rest, {a[0], a[1], a[2]});
                }
                auto offset = gunPartRotation(flags, local);
                multiply(rest, offset, instance.rotation);
            }
        }
    }
}
}

// Linux 0x081037d0 | Windows 0x00450800
void SectorWorld::updateTurretAimAndModels(SectorObject& ship) {
    const auto* row = data.objects.find(MainType::Ship, ship.subtype);
    const auto* type = row ? std::get_if<types::Ship>(&row->data) : nullptr;
    if (!type || type->turrets.size() <= 1) {
        return;
    }
    auto cockpit = weapons.lasers.activeCockpit ? weapons.lasers.activeCockpit() : std::nullopt;
    int playerTurret =
        cockpit && cockpit->reference == &ship ? cockpitTurret(data.objects, ship, cockpit->cockpit) : -1;
    for (int slot = 1; unsigned(slot) < std::min(ship.turrets.size(), type->turrets.size()); ++slot) {
        auto& t = ship.turrets[slot];
        if (t.replyGroup) {
            auto local = aimDirection(ship, t);
            if (!local) {
                stopTurretTask(ship, slot, 3);
            } else if (sub(now_, t.timeout) >= 0) {
                stopTurretTask(ship, slot, 13);
            } else if (local->z >= 0) {
                auto e = directionAngles(*local);
                int yaw = signedTurn(e.alpha), pitch = signedTurn(e.beta);
                t.desiredAlpha = yaw >= -16384 && yaw <= 16384 ? yaw : t.alpha;
                t.desiredBeta = pitch >= -16384 && pitch <= 16384 ? pitch : t.beta;
                t.recenterTime = add(now_, 10000);
                if (sub(now_, t.earliestCompletion) >= 0) {
                    Basis current;
                    fromEuler(current, {t.alpha, t.beta, 0});
                    if (dot(engine3d::forwardAxis(current), normalize(*local)) > 65272) {
                        stopTurretTask(ship, slot, 1);
                    }
                }
            }
        }
        bool controlled = slot == playerTurret;
        if (controlled) {
            t.recenterTime = add(now_, 10000);
        }
        if (controlled && cockpit->viewMode == 1 && !t.replyGroup) {
            t.desiredAlpha = t.alpha = cockpit->viewAngles.alpha;
            t.desiredBeta = t.beta = cockpit->viewAngles.beta;
        } else if (!controlled || cockpit->viewMode == 1) {
            if (sub(now_, t.recenterTime) > 0) {
                t.desiredBeta = 0;
                t.desiredAlpha = 0;
                t.recenterTime = add(now_, 10000);
            }
            if (t.alpha != t.desiredAlpha || t.beta != t.desiredBeta) {
                int x = 0, y = 0, dt = std::min(250, frameTime_);
                turretRotationLimits(data.objects, ship, slot, x, y);
                t.alpha = moveAngle(t.alpha, t.desiredAlpha, mulDiv(x, dt, 1000));
                t.beta = moveAngle(t.beta, t.desiredBeta, mulDiv(y, dt, 1000));
            }
            if (controlled && t.replyGroup && cockpit->setTurretView) {
                cockpit->setTurretView(t.alpha, t.beta);
            }
        }
        Basis aim;
        fromEuler(aim, {t.alpha, t.beta, 0});
        auto direction = transformByColumns(engine3d::forwardAxis(aim), t.localOrientation);
        auto& guns = type->turrets[slot].guns;
        for (unsigned i = 0; i < guns.size(); ++i) {
            if (auto gun = findGun(ship, slot, int(i)); gun.gun) {
                orientModel(*this, guns[i], *const_cast<SceneInstance*>(gun.gun), direction);
            }
        }
    }
}
} // namespace x3fl::sector
