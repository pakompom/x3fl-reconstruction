#include "../client/input.hpp"
#include "../engine3d/scene_flags.hpp"
#include "object_subtypes.hpp"
#include "weapons.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

namespace {

constexpr unsigned kAimAtTarget = 1;
constexpr unsigned kHeldTrigger = 2;
constexpr unsigned kWideAngle = 4;
constexpr unsigned kIntegratedFrame = 8;
constexpr unsigned kCursorAim = 0x20;

Basis aimBasis(Vec3 direction) {
    Basis basis{};
    fromEuler(basis, directionAngles(direction));
    return basis;
}

bool same(Vec3 a, Vec3 b) {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

struct GunAim {
    Vec3 convergence{};
    Vec3 cockpitPoint{};
    bool haveCockpitPoint{};
    bool usingCursor{};
    bool targetWithinAssist{};
};

// Linux 0x080fff80 | Windows 0x0044e310 (the aim point shared by all guns on this trigger pull)
GunAim aimPoints(SectorWeapons& weapons, SectorObject& ship, SectorObject*& target, int turret,
                 unsigned flags, const std::optional<CockpitFiringView>& cockpit, int laserRange) {
    const auto& mount = ship.turrets[turret];
    Basis swivel{};
    fromEuler(swivel, {mount.alpha, mount.beta, 0});
    auto toWorld = [&](Vec3 v) {
        v = transformByColumns(v, swivel);
        v = transformByColumns(v, mount.localOrientation);
        return transformByColumns(v, ship.flight.orientation);
    };
    Vec3 muzzle = ship.instancePosition + transformByColumns(mount.localPosition, ship.flight.orientation);
    Vec3 gunLine = toWorld({0, 0, kFixedOne});
    GunAim aim{muzzle + scale(gunLine, 1000000)};
    if ((flags & (kHeldTrigger | kCursorAim)) == (kHeldTrigger | kCursorAim) &&
        weapons.lasers.cursorSteering && cockpit && cockpit->unproject) {
        target = cockpit->tracked && cockpit->cursorWithinTolerance && cockpit->cursorWithinTolerance()
                     ? cockpit->tracked
                     : (cockpit->objectUnderCursor ? cockpit->objectUnderCursor() : nullptr);
        int depth = laserRange;
        if (target && target->hasInstance) {
            depth = std::min(laserRange,
                             std::max(target->radius / 4, distance(target->instancePosition, muzzle)));
        }
        depth = std::max(depth, 5000);
        Vec3 ray = cockpit->unproject(depth);
        if (!turret) {
            ray = transformByColumns(ray, cockpit->viewRotation);
        }
        if (ray.z < fixedMul(length(ray), weapons.lasers.maxFireAngleCos)) {
            ray.z = depth;
            int z = fixedDiv(ray.z, length(ray));
            int z2 = fixedMul(z, z);
            int radial = int(integerSquareRoot(sub(kFixedOne, z2), static_cast<unsigned>(z2)) << 8);
            int factor = mulDiv(weapons.lasers.maxFireAngleTan, z, radial);
            ray.x = fixedMul(ray.x, factor);
            ray.y = fixedMul(ray.y, factor);
        }
        aim.cockpitPoint = muzzle + toWorld(ray);
        aim.haveCockpitPoint = true;
        aim.usingCursor = true;
    }
    if (target && target->hasInstance && (flags & kHeldTrigger) && !aim.usingCursor) {
        Vec3 offset = target->instancePosition - muzzle;
        if (dot(normalize(offset), gunLine) > 63241) {
            aim.cockpitPoint = muzzle + scale(gunLine, length(offset));
            aim.haveCockpitPoint = true;
        }
        if (flags & kAimAtTarget) {
            int mask = -1;
            if (ship.eventObjectId && weapons.lasers.storyFiringMask) {
                mask = weapons.lasers.storyFiringMask(ship, turret);
            }
            Vec3 direction{};
            aim.targetWithinAssist =
                weapons.turretFiringDirection(ship, turret, *target, muzzle, mask, &direction, nullptr) &&
                dot(direction, gunLine) > 65043;
        }
    }
    return aim;
}

// Linux 0x080fff80 | Windows 0x0044e310 (individual barrel convergence)
std::optional<Vec3> firingDirection(SectorWeapons& w, SectorObject& ship, SectorObject* target,
                                    const Muzzle& muzzle, const GunAim& aim, int turret, unsigned flags,
                                    const types::Bullet& bullet, int range) {
    int threshold = (turret || (flags & kWideAngle)) ? 0 : 52428;
    const bool manual = flags & kHeldTrigger;
    auto accepted = [&](Vec3 direction) { return dot(direction, muzzle.worldDirection) >= threshold; };
    if (target && !aim.usingCursor && (flags & kAimAtTarget) && (!manual || aim.targetWithinAssist)) {
        Vec3 offset = target->instancePosition - muzzle.worldPosition;
        int d = length(offset);
        if (!(bullet.flags & Bullet::Continuous) && d < fixedMul(range, 3 * kFixedOne)) {
            Vec3 lead{};
            bool center = add(add(ship.radius, target->radius), d) < range;
            if (w.calculateAim(ship, *target, muzzle.worldPosition, bullet.speed, &lead, nullptr, center) &&
                accepted(lead)) {
                return lead;
            }
        }
        if ((bullet.flags & Bullet::Continuous) || !manual) {
            auto line = normalize(offset);
            if (accepted(line)) {
                return line;
            }
        }
    }
    if (!manual && turret) {
        return {};
    }
    if (aim.haveCockpitPoint) {
        auto line = normalize(aim.cockpitPoint - muzzle.worldPosition);
        if (aim.usingCursor || accepted(line)) {
            return line;
        }
    }
    auto line = normalize(aim.convergence - muzzle.worldPosition);
    return accepted(line) ? std::optional{line} : std::nullopt;
}

void applyBeamShape(SectorWeapons& w, SectorObject& bullet, const types::Bullet& type, int now,
                    bool testCollision) {
    if (type.flags & Bullet::Beam) {
        w.positionBeam(bullet, now);
        w.host.syncWorldTransform(bullet);
        if (testCollision && w.lasers.testObjectTreeForCollisions &&
            w.lasers.testObjectTreeForCollisions(bullet)) {
            w.positionBeam(bullet, now);
        }
    } else if (type.flags & Bullet::Zigzag) {
        w.updateArcGeometry(bullet);
        w.host.syncWorldTransform(bullet);
    }
}

void animateRecoil(SectorWeapons& w, const types::Gun& gun, const TurretGun& instance) {
    if (w.host.bodyId(gun.secondaryBody) <= 0 || !w.lasers.loadCut || !w.lasers.startGunJob) {
        return;
    }
    int primary = w.host.bodyId(gun.primaryBody);
    for (const auto& dummy : w.combat.database.dummies[3]) {
        if (!(dummy.flags & 1) || w.host.bodyId(dummy.body) != primary) {
            continue;
        }
        auto* cut = w.lasers.loadCut(dummy.states[1]);
        if (cut) {
            for (auto it = cut->paths.rbegin(); it != cut->paths.rend(); ++it) {
                if (it->bodyOrCutId == primary && !it->position.empty()) {
                    setCutPosition(*cut, Vec3{} - it->position.front().position);
                }
            }
        }
        w.lasers.startGunJob(instance, cut, gun.secondaryPath);
    }
}

struct TriggerState {
    bool retainProjectile{};
    bool accepted{};
    int otherLasers{};
};

// Linux 0x080fff80 | Windows 0x0044e310 (energy/deadline handling precedes gun and body lookup)
std::optional<TriggerState> prepareShot(SectorWeapons& w, SectorObject& ship, SectorObject& gun,
                                        const types::Laser& laser, const types::ObjectType& record,
                                        unsigned flags, int now, int frameTime) {
    const auto& b = std::get<types::Bullet>(record.data);
    auto& slot = gun.laser;
    int late = sub(now, slot.nextShotTime);
    if ((flags & kHeldTrigger) && (b.flags & Bullet::Continuous)) {
        int cost = client::CL_MapClampedInputRange(0, laser.reloadTime, 0, b.energyConsumption,
                                                   add(laser.reloadTime, late));
        if (ship.laserEnergyTimes1000 / 1000 < cost) {
            // ORIGINAL_BEHAVIOR: A starved beam can still turn to follow its gun until it expires.
            if (slot.projectile) {
                return TriggerState{true, false};
            }
            return {};
        }
        if (slot.projectile) {
            ship.laserEnergyTimes1000 = sub(ship.laserEnergyTimes1000, engine3d::wrappingProduct(cost, 1000));
            slot.nextShotTime = add(now, laser.reloadTime);
            slot.projectile->bulletExpires = add(now, b.lifetime);
            return TriggerState{true, true};
        }
    } else if ((flags & kHeldTrigger) && (b.flags & Bullet::Charged)) {
        if (slot.projectile && (slot.projectile->bullet.flags & BulletState::ChargeReleased)) {
            slot.projectile = nullptr;
        }
        if (auto* previous = slot.projectile) {
            if (sub(now, previous->bullet.chargeDeadline) >= 0) {
                slot.projectile = nullptr;
                return {};
            }
            int cost = client::CL_MapClampedInputRange(
                0, b.chargeTime, 0, engine3d::wrappingProduct(b.chargedEnergyMultiplier, b.energyConsumption),
                frameTime);
            if (ship.laserEnergyTimes1000 / 1000 < cost) {
                slot.projectile = nullptr;
                return {};
            }
            ship.laserEnergyTimes1000 = sub(ship.laserEnergyTimes1000, engine3d::wrappingProduct(cost, 1000));
            slot.nextShotTime = add(now, laser.reloadTime);
            previous->bulletExpires = add(now, b.lifetime);
            previous->bullet.flags |= BulletState::ChargingAtMuzzle;
            int damage = client::CL_MapClampedInputRange(
                0, b.chargeTime, 0,
                engine3d::wrappingProduct(b.chargedEnergyMultiplier, b.sectorShieldDamage), frameTime);
            previous->bullet.chargedDamage = add(previous->bullet.chargedDamage, damage);
            // ORIGINAL_BEHAVIOR: Holding a charge updates its damage without reporting a new shot.
            return TriggerState{true, false};
        }
    }
    // ORIGINAL_BEHAVIOR: Deadlines at least five minutes ahead count as already elapsed.
    if (late < 0 && late > -300000) {
        return {};
    }
    int active = 0;
    for (auto* other : ship.children[static_cast<unsigned>(MainType::Laser)]) {
        if (other && other->subtype == gun.subtype && (other->flags & SectorObject::EquippedLaser)) {
            ++active;
        }
    }
    if (ship.laserEnergyTimes1000 / 1000 < b.energyConsumption) {
        return {};
    }
    int ware = record.common.volume | 0x100000;
    if ((b.flags & Bullet::UseAmmo) &&
        (!ship.eventObjectId || !w.lasers.hasAmmunitionReload ||
         !w.lasers.hasAmmunitionReload(ship, (static_cast<unsigned>(ware) >> 16) & 255, ware & 65535))) {
        return {};
    }
    return TriggerState{false, false, active};
}

void adjustBeam(SectorWeapons& w, SectorObject& b, const Muzzle& muzzle, Vec3 localAim,
                const types::Bullet& type, int now, unsigned flags) {
    auto& data = b.bullet;
    if (same(data.localAnchor, muzzle.localAnchor) && same(data.localAim, localAim)) {
        return;
    }
    data.localAnchor = muzzle.localAnchor;
    data.localAim = localAim;
    data.localOrientation = aimBasis(localAim + data.localScatter);
    applyBeamShape(w, b, type, now, flags & kIntegratedFrame);
}

void finishProjectile(SectorWeapons& w, SectorObject& bullet, const SectorObject& ship,
                      const types::Bullet& type, int late, int now, int frameTime, unsigned flags) {
    int distanceLate = 0;
    if (late > 0 && late < frameTime) {
        auto movement = scaleRatio(bullet.flight.velocity, late, 1000);
        bullet.instancePosition = bullet.instancePosition + movement;
        distanceLate = length(movement);
    }
    if (distanceLate < bullet.instanceSize) {
        bullet.instanceSize = std::max(1000, distanceLate);
    }
    if (!(flags & kIntegratedFrame)) {
        auto shipVelocity = ship.flight.velocity + ship.flight.glide;
        int elapsed = std::min(1000, sub(now, ship.flight.lastUpdateTime));
        bullet.instancePosition = bullet.instancePosition + scaleRatio(shipVelocity, elapsed, 1000);
    }
    w.host.syncWorldTransform(bullet);
    bullet.bullet.localOrientation = bullet.flight.orientation;
    if (!(type.flags & Bullet::Area)) {
        bullet.radius = bullet.instanceSize;
    }
    if (type.flags & Bullet::Charged) {
        bullet.bullet.chargeDeadline = add(now, type.chargeTime);
        bullet.bullet.flags |= BulletState::ChargingAtMuzzle;
    }
}

void lightAndSound(SectorWeapons& w, SectorObject& bullet, int launchSound) {
    if (w.combat.player) {
        auto d = bullet.instancePosition - w.combat.player->instancePosition;
        if (engine3d::maxAbs(d) < 100000) {
            int slot = w.laserLightCounter;
            int period = add(sub(100, w.adaptiveDetailPercent) / 10, 1);
            w.laserLightCounter = add(slot, 1);
            if (period && !(std::int64_t(slot) % period)) {
                w.host.createBulletLight(bullet);
            }
        }
    }
    if (w.host.sectorMode() && launchSound) {
        w.host.playSound(bullet, launchSound);
    }
}
} // namespace

// Linux 0x08107680 | Windows 0x00453a70
void SectorWeapons::disconnectTractor(SectorObject& source) {
    if (source.hasTractorBeam) {
        if (lasers.removeTractorBeam) {
            lasers.removeTractorBeam(source);
        }
        source.hasTractorBeam = false;
    }
    if (auto* target = source.tractorTarget) {
        target->flight.speedLimit = -1;
        if (!target->flight.courseStage) {
            host.queueStory(target->eventObjectId, "SetTractorTarget", std::array<int, 1>{0});
        }
        source.flight.rotationSpeed = {};
        target->tractorTarget = nullptr;
        target->tractorSource = nullptr;
        source.tractorTarget = nullptr;
    }
    if (auto* previous = source.tractorSource) {
        source.tractorSource = nullptr;
        if (previous != &source) {
            disconnectTractor(*previous);
        }
    }
}

// Linux 0x080fff80 | Windows 0x0044e310
int SectorWeapons::fireLasers(SectorObject& ship, SectorObject* target, int turret, unsigned flags,
                              int slotMask, int now, int frameTime) {
    auto& database = combat.database;
    const auto* definition = turretDefinition(database, ship, turret);
    if (!definition || std::size_t(turret) >= ship.turrets.size() || !ship.hasInstance || !ship.parent ||
        ship.parent->type != MainType::Space || (ship.flags2 & SectorObject::AttachedUntilLaunch)) {
        return 11;
    }
    auto cockpit = lasers.activeCockpit ? lasers.activeCockpit() : std::nullopt;
    if (cockpit && (cockpit->reference != &ship || cockpit->cockpit < 0 ||
                    cockpitTurret(database, ship, cockpit->cockpit) != turret)) {
        cockpit.reset();
    }
    if (!target && cockpit) {
        target = cockpit->tracked;
    }
    bool fired = false;
    bool tractor = false;
    SectorObject* lastLaser = nullptr;
    std::optional<GunAim> aim;
    auto& installed = ship.children[static_cast<unsigned>(MainType::Laser)];
    for (auto* laser : installed) {
        if (!laser || !assignedToTurret(database, ship, turret, *laser) ||
            !(laser->flags & SectorObject::EquippedLaser)) {
            continue;
        }
        int slot = laser->laser.slot;
        unsigned bit = static_cast<unsigned>(sub(slot, definition->firstLaserPosition)) & 31;
        if (!(static_cast<unsigned>(slotMask) & (1u << bit))) {
            continue;
        }
        if (laser->subtype == SS_LASER_TUG &&
            (!(ship.flags & SectorObject::PlayerObject) || !(flags & kHeldTrigger))) {
            continue;
        }
        auto* laserType = database.find(MainType::Laser, laser->subtype);
        if (!laserType) {
            continue;
        }
        const auto& weapon = std::get<types::Laser>(laserType->data);
        int bulletSubtype = static_cast<std::int16_t>(weapon.bulletSubType);
        auto* record = database.find(MainType::Bullet, bulletSubtype);
        if (!record) {
            continue;
        }
        const auto& type = std::get<types::Bullet>(record->data);
        auto action = prepareShot(*this, ship, *laser, weapon, *record, flags, now, frameTime);
        if (!action) {
            continue;
        }
        fired |= action->accepted;
        const auto& guns = definition->guns;
        auto gun = std::find_if(guns.begin(), guns.end(), [&](const auto& g) {
            return slot >= g.index && slot < add(g.index, g.count);
        });
        if (gun == guns.end()) {
            continue;
        }
        auto muzzle = gunMuzzle(ship, turret, int(gun - guns.begin()), *gun, sub(slot, gun->index));
        if (!muzzle) {
            continue;
        }
        int range = combat.projectileRange(*laser);
        if (!aim) {
            aim = aimPoints(*this, ship, target, turret, flags, cockpit, range);
        }
        auto direction = firingDirection(*this, ship, target, *muzzle, *aim, turret, flags, type, range);
        if (!direction) {
            continue;
        }
        Vec3 localAim = transformByRows(*direction, ship.flight.orientation);
        if (action->retainProjectile) {
            if (auto* attached = laser->laser.projectile) {
                adjustBeam(*this, *attached, *muzzle, localAim, type, now, flags);
            }
            continue;
        }
        if (type.launchEffect && lasers.launchEffect) {
            lasers.launchEffect(ship, type.launchEffect, slot, muzzle->localAnchor, aimBasis(localAim));
        }
        animateRecoil(*this, *gun, muzzle->instance);
        tractor = bulletSubtype == SS_BULLET_TUG;
        auto* b = host.createAndRegister(MainType::Bullet, static_cast<std::int16_t>(bulletSubtype));
        if (!b) {
            continue;
        }
        if (flags & kHeldTrigger) {
            countedLaserShots = add(countedLaserShots, 1);
            b->flags2 |= SectorObject::CountedShot;
        }
        b->flags2 |= ship.flags2 & SectorObject::RestrictedSectorCollisions;
        if (type.flags & Bullet::UseAmmo) {
            int ware = record->common.volume | 0x100000;
            host.queueStory(ship.eventObjectId, "UseAmmunition",
                            std::array<int, 3>{int((unsigned(ware) >> 16) & 255), ware & 65535, -1});
        }
        ship.laserEnergyTimes1000 =
            sub(ship.laserEnergyTimes1000, engine3d::wrappingProduct(1000, type.energyConsumption));
        auto scatter = [&] { return sub(host.scaledRandom(1048), 524); };
        Vec3 actual = normalizeTo(*direction + Vec3{scatter(), scatter(), scatter()}, kFixedOne);
        auto& flightState = b->flight;
        flightState.velocity = ship.flight.velocity + ship.flight.glide + scale(actual, type.speed);
        flightState.speed = flightState.desiredSpeed = length(flightState.velocity);
        b->bulletExpires = add(now, type.lifetime);
        b->bulletSource = &ship;
        b->bullet.created = now;
        b->group = ship.group;
        b->bullet.laser = laser;
        int late = sub(now, laser->laser.nextShotTime);
        laser->laser.projectile = b;
        b->instancePosition = muzzle->worldPosition;
        if (type.flags & (Bullet::Charged | Bullet::Continuous)) {
            auto localActual = transformByRows(actual, ship.flight.orientation);
            b->bullet.localAnchor = muzzle->localAnchor;
            b->bullet.localAim = localAim;
            b->bullet.localScatter = localActual - localAim;
            b->bullet.localOrientation = aimBasis(localActual);
            b->instanceFlags |= engine3d::InstanceFlag::IgnoreScaleForChildOffsets;
        }
        if (type.flags & Bullet::Charged) {
            b->bullet.chargedDamage = 0;
        }
        flightState.angles = directionAngles(flightState.velocity);
        fromEuler(flightState.orientation, flightState.angles);
        host.startInSpace(*b, *ship.parent);
        b->flags &= ~4u;
        if (type.flags & Bullet::Continuous) {
            applyBeamShape(*this, *b, type, now, true);
            laser->laser.nextShotTime = add(now, weapon.reloadTime);
        } else {
            finishProjectile(*this, *b, ship, type, late, now, frameTime, flags);
            int jitter = 0;
            // ORIGINAL_BEHAVIOR: The count includes the current laser, so even a lone laser jitters.
            if (action->otherLasers && weapon.reloadTime > 0) {
                jitter = sub(combat.effects.randomInteger(weapon.reloadTime) / 2, weapon.reloadTime / 4);
            }
            int base = late > 0 && late < frameTime ? laser->laser.nextShotTime : now;
            laser->laser.nextShotTime = add(add(base, weapon.reloadTime), jitter);
        }
        lightAndSound(*this, *b, weapon.sound);
        lastLaser = laser;
        fired = true;
    }
    if (lastLaser) {
        auto slot = std::find(installed.begin(), installed.end(), lastLaser);
        if (slot != installed.end()) {
            std::rotate(slot, slot + 1, installed.end());
        }
    }
    if (tractor) {
        disconnectTractor(ship);
    }
    return fired ? 12 : 11;
}
} // namespace x3fl::sector
