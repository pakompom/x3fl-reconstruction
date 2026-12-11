#include "weapons.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

const types::Turret* turretDefinition(const types::ObjectDatabase& database, const SectorObject& ship,
                                      int turret) {
    if (ship.type != MainType::Ship || turret < 0) {
        return nullptr;
    }
    auto type = database.find(MainType::Ship, ship.subtype);
    if (!type) {
        return nullptr;
    }
    const auto& list = std::get<types::Ship>(type->data).turrets;
    return std::size_t(turret) < list.size() ? &list[turret] : nullptr;
}

// Linux 0x0810fc80 | Windows 0x0045a990
int firstLaserPosition(const types::ObjectDatabase& database, const SectorObject& ship, int turret) {
    auto* t = turretDefinition(database, ship, turret);
    return t ? t->firstLaserPosition : 1;
}

// Linux 0x0810fc20 | Windows inlined in O_IsLaserAssignedToTurret 0x0045aa30
int turretLaserCount(const types::ObjectDatabase& database, const SectorObject& ship, int turret) {
    auto* t = turretDefinition(database, ship, turret);
    return t ? t->laserCount : 0;
}

// Linux 0x0810fd40 | Windows 0x0045aa30
bool assignedToTurret(const types::ObjectDatabase& database, const SectorObject& ship, int turret,
                      const SectorObject& laser) {
    auto* t = turretDefinition(database, ship, turret);
    return t && laser.laser.slot >= t->firstLaserPosition &&
           laser.laser.slot < add(t->firstLaserPosition, t->laserCount);
}

// Linux 0x0810fce0 | Windows 0x0045a9e0
int cockpitTurret(const types::ObjectDatabase& database, const SectorObject& ship, int cockpit) {
    if (ship.type != MainType::Ship) {
        return 0;
    }
    auto* type = database.find(MainType::Ship, ship.subtype);
    if (!type || cockpit < 0) {
        return -1;
    }
    const auto& list = std::get<types::Ship>(type->data).cockpits;
    return std::size_t(cockpit) < list.size() ? list[cockpit].turretIndex : -1;
}

// Linux 0x081036f0 | Windows 0x00450750
bool turretRotationLimits(const types::ObjectDatabase& database, const SectorObject& ship, int turret,
                          int& stepX, int& stepY) {
    bool haveLaser = false;
    stepX = stepY = ship.type == MainType::Ship ? 16384 : 0;
    for (const auto* laser : ship.children[static_cast<unsigned>(MainType::Laser)]) {
        if (!laser || !assignedToTurret(database, ship, turret, *laser)) {
            continue;
        }
        auto type = database.find(MainType::Laser, laser->subtype);
        if (!type) {
            continue;
        }
        haveLaser = true;
        stepX = std::min(stepX, type->common.rotationStep[0]);
        stepY = std::min(stepY, type->common.rotationStep[1]);
    }
    return haveLaser;
}

// Linux 0x08103420 | Windows 0x004505a0
bool SectorWeapons::turretFiringDirection(const SectorObject& ship, int turret, const SectorObject& target,
                                          Vec3 origin, int firingMask, Vec3* direction, Vec3* impact) {
    if (ship.type != MainType::Ship || turret < 0) {
        return false;
    }
    int slowest = 0;
    for (auto* laser : ship.children[static_cast<unsigned>(MainType::Laser)]) {
        if (!laser || !(laser->flags & SectorObject::EquippedLaser) ||
            !assignedToTurret(combat.database, ship, turret, *laser)) {
            continue;
        }
        auto slot =
            static_cast<unsigned>(sub(laser->laser.slot, firstLaserPosition(combat.database, ship, turret))) &
            31u;
        if (!(static_cast<unsigned>(firingMask) & (1u << slot))) {
            continue;
        }
        auto* type = combat.database.find(MainType::Laser, laser->subtype);
        if (!type) {
            continue;
        }
        auto* bullet =
            combat.database.find(MainType::Bullet, std::get<types::Laser>(type->data).bulletSubType);
        if (!bullet) {
            continue;
        }
        const auto& b = std::get<types::Bullet>(bullet->data);
        if (!(b.flags & Bullet::Continuous)) {
            slowest = slowest ? std::min(slowest, b.speed) : b.speed;
        }
    }
    if (slowest > 0) {
        return calculateAim(ship, target, origin, slowest, direction, impact, true);
    }
    if (impact) {
        *impact = target.instancePosition;
    }
    if (direction) {
        *direction = normalize(target.instancePosition - origin);
    }
    return true;
}

// O_IsTargetInTurretRange. Linux 0x080ff7d0 | Windows 0x0044ddd0
int SectorWeapons::targetInTurretRange(const SectorObject& ship, const SectorObject& target, int turret,
                                       unsigned flags, const Vec3* aimDirection) {
    auto* definition = turretDefinition(combat.database, ship, turret);
    if (!definition || !definition->laserCount || !ship.instance || !target.instance || !ship.parent ||
        ship.parent != target.parent || ship.parent->type != MainType::Space ||
        std::size_t(turret) >= ship.turrets.size()) {
        return 0;
    }
    auto nativeLength = [](Vec3 v) {
        float x = static_cast<float>(v.x);
        float y = static_cast<float>(v.y);
        float z = static_cast<float>(v.z);
        return truncateToWord(std::sqrt(double(x * x + y * y + z * z)));
    };
    if (nativeLength(target.instance->position - ship.instance->position) > 5000000) {
        return 0;
    }
    bool aligned = false;
    if ((flags & 2) && aimDirection) {
        const auto& mount = ship.turrets[turret];
        Basis swivel;
        fromEuler(swivel, {mount.alpha, mount.beta, 0});
        auto line = transformByColumns({0, 0, kFixedOne}, swivel);
        line = transformByColumns(transformByColumns(line, mount.localOrientation), ship.instance->rotation);
        aligned = dot(*aimDirection, line) > 65108;
    }
    int result = 0;
    for (std::size_t i = 0; i < definition->guns.size(); ++i) {
        auto& gun = definition->guns[i];
        for (int socket = 0;; ++socket) {
            auto muzzle = gunMuzzle(ship, turret, static_cast<int>(i), gun, socket);
            if (!muzzle) {
                break;
            }
            auto& lasers = ship.children[static_cast<unsigned>(MainType::Laser)];
            auto found = std::ranges::find_if(
                lasers, [&](const SectorObject* l) { return l && l->laser.slot == gun.index + socket; });
            if (found == lasers.end()) {
                continue;
            }
            Vec3 delta = (target.instance->position - ship.instance->position) -
                         (muzzle->worldPosition - ship.instancePosition);
            constexpr int kUsableRangeFraction = 64880; // 99% in 16.16.
            if (fixedMul(combat.projectileRange(**found), kUsableRangeFraction) <
                sub(nativeLength(delta), target.radius / 2)) {
                continue;
            }
            if (dot(normalize(delta), muzzle->worldDirection) >= (turret == 0 ? 0xcccc : 0)) {
                return aligned ? 3 : 2;
            }
            if (flags & 0x10) {
                result = 1;
            }
        }
    }
    return result;
}
} // namespace x3fl::sector
