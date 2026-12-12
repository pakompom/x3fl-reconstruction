#include "weapons.hpp"

#include "game/profile.hpp"
#include "sector/object_subtypes.hpp"

#include <algorithm>
#include <cmath>
#include <type_traits>

namespace x3::sector {
using types::Missile;
using namespace engine3d;

namespace {

Vec3 position(const SectorObject& object) {
    return object.instance ? object.instance->position : object.instancePosition;
}

Vec3 velocity(const SectorObject& object) {
    return (object.instance ? object.instance->velocity : object.flight.velocity) + object.flight.glide;
}

void orient(SectorObject& object, Vec3 direction, int roll = 0) {
    auto& flight = object.flight;
    flight.angles = directionAngles(direction);
    flight.angles.gamma = roll;
    fromEuler(flight.orientation, flight.angles);
}

// Windows TC 0x00447b10, AP 0x00446f20, FL 0x00450303. The x87 builds keep
// intermediates in registers, rounding the squared terms and sqrt argument on the stack.
template <class Real>
bool calculateIntercept(Vec3 point, Vec3 d, Vec3 v, int projectileSpeed, Vec3* direction, Vec3* impact) {
    constexpr bool x87 = std::is_same_v<Real, double>;
    const Real speed = projectileSpeed;
    const float distance2 = float(Real(d.x) * d.x + Real(d.y) * d.y + Real(d.z) * d.z);
    const float speedDifference =
        float(speed * speed - (Real(v.x) * v.x + Real(v.y) * v.y + Real(v.z) * v.z));
    // The x87 dot product reloads X and Y from floats but still has Z on the stack.
    const Real closing = Real(float(d.x)) * v.x + Real(float(d.y)) * v.y + Real(d.z) * v.z;
    Real time;
    const bool quadratic = std::abs(speedDifference) >= 0.0001f;
    if (quadratic) {
        const Real discriminant = closing * closing + Real(distance2) * speedDifference;
        if (discriminant < 0) {
            return false;
        }
        const Real root = std::sqrt(Real(float(discriminant)));
        const Real reciprocal = Real(1) / speedDifference;
        time = (float(closing) + root) * reciprocal;
        if (time < 0) {
            time = (float(closing) - root) * reciprocal;
        }
    } else {
        if (std::abs(closing) < 0.0001f) {
            return false;
        }
        time = x87 ? -distance2 / (closing + closing) : (-0.5f / closing) * distance2;
    }
    if (!(time > 0)) {
        return false;
    }
    // Only the quadratic branch reloads the velocity and speed after calling sqrt.
    auto reload = [&](int value) { return quadratic ? Real(float(value)) : Real(value); };
    if (impact) {
        *impact = {truncateToWord(point.x + time * reload(v.x)), truncateToWord(point.y + time * reload(v.y)),
                   truncateToWord(point.z + time * reload(v.z))};
    }
    if (direction) {
        auto component = [&](Real delta, int velocity) {
            Real lead = delta * (Real(1) / time) + reload(velocity);
            Real unit = x87 ? lead / reload(projectileSpeed) : lead * (Real(1) / speed);
            return truncateToWord(unit * kFixedOne);
        };
        *direction =
            normalize({component(float(d.x), v.x), component(float(d.y), v.y), component(reload(d.z), v.z)});
    }
    return true;
}
} // namespace

const types::Component* SectorWeapons::laserSocket(int body, int component) {
    if (body < 0 || component < 0) {
        return nullptr;
    }
    const auto& sets = combat.database.components[0];
    auto set = std::ranges::find_if(sets, [&](const auto& candidate) {
        return candidate.body.id ? *candidate.body.id == body : host.bodyId(candidate.body) == body;
    });
    return set != sets.end() && std::size_t(component) < set->components.size() ? &set->components[component]
                                                                                : nullptr;
}

// O_GetLocalGunPosition. Linux 0x080fd840 | Windows has no standalone counterpart
bool SectorWeapons::localGunPosition(const SectorObject& ship, int turret, int gun, int component,
                                     Vec3& position) {
    const auto* node = host.findGun(ship, turret, gun).gun;
    const auto* socket = node ? laserSocket(node->bodyId, component) : nullptr;
    if (!socket) {
        position = {};
        return false;
    }
    const auto& p = socket->position;
    position = scale({p[0], p[1], p[2]}, node->size);
    if (node->parent) {
        // ORIGINAL_BEHAVIOR: The local query applies exactly two transforms, even when the second is the ship root.
        position = node->position + transformByColumns(position, node->rotation);
        const auto& parent = *node->parent;
        position = parent.position + transformByColumns(position, parent.rotation);
    }
    return true;
}

// O_GetWorldGunPosition. Linux 0x080fd9b0 | Windows has no standalone counterpart
bool SectorWeapons::worldGunPosition(const SectorObject& ship, int turret, int gun, int component,
                                     Vec3& position) {
    if (!localGunPosition(ship, turret, gun, component, position) || !ship.instance) {
        position = ship.instance ? ship.instance->position : Vec3{};
        return false;
    }
    position = ship.instance->position + transformByColumns(position, ship.instance->rotation);
    return true;
}

// Linux 0x08102c60 and 0x08105770 | Windows 0x0044ff50 and 0x004521d0 (turret muzzle transform)
std::optional<Muzzle> SectorWeapons::gunMuzzle(const SectorObject& ship, int turret, int index,
                                               const types::Gun& gun, int component) {
    auto instance = host.findGun(ship, turret, index);
    auto [node, root, size] = instance;
    if (!node || !root) {
        return {};
    }
    int body = host.bodyId(gun.secondaryBody);
    bool secondary = body > 0;
    auto loaded = host.loadGunBody(secondary ? body : host.bodyId(gun.primaryBody));
    if (!loaded) {
        return {};
    }
    const auto* socket = laserSocket(*loaded, component);
    if (!socket) {
        return {};
    }
    const auto& p = socket->position;
    Vec3 anchor = scale({p[0], p[1], p[2]}, size);
    Vec3 offset = transformByColumns(anchor, node->rotation);
    Vec3 direction{0, 0, kFixedOne};
    if (secondary && node->parent && node->parent->parent) {
        anchor = offset + node->position;
        node = node->parent;
        offset = transformByColumns(anchor, node->rotation);
    } else if (socket->flags & 1) {
        direction = {socket->direction[0], socket->direction[1], socket->direction[2]};
    }
    direction = transformByColumns(direction, node->rotation);
    if (node != root) {
        if (!node->parent) {
            return {};
        }
        anchor = offset + node->position;
        offset = transformByColumns(anchor, node->parent->rotation);
        direction = transformByColumns(direction, node->parent->rotation);
    }
    return Muzzle{root->position + offset, direction, anchor, instance};
}

// Linux 0x08102c60 | Windows 0x0044ff50
bool SectorWeapons::calculateAim(const SectorObject& ship, const SectorObject& target, Vec3 muzzle,
                                 int projectileSpeed, Vec3* direction, Vec3* impact, bool aimAtCenter) {
    auto point = position(target);
    if (direction && !aimAtCenter && target.type == MainType::Ship && isBigShip(target, combat.database)) {
        const auto& def = std::get<types::Ship>(combat.database.find(MainType::Ship, target.subtype)->data);
        // ORIGINAL_BEHAVIOR: A large target's nearest gun is chosen relative to the firing ship's
        // center, even when the actual launch point is far out on a turret.
        double best = sectorDistanceSquared(point - position(ship));
        for (int turret = 1; turret < static_cast<int>(def.turrets.size()); ++turret) {
            const auto& guns = def.turrets[turret].guns;
            for (int gun = 0; gun < static_cast<int>(guns.size()); ++gun) {
                if (auto candidate = gunMuzzle(target, turret, gun, guns[gun])) {
                    double d = sectorDistanceSquared(candidate->worldPosition - position(ship));
                    if (d < best) {
                        best = d;
                        point = candidate->worldPosition;
                    }
                }
            }
        }
    }
    auto d = point - muzzle;
    auto v = velocity(target) - velocity(ship);
    if (gameEdition() == GameEdition::FL) {
        return calculateIntercept<float>(point, d, v, projectileSpeed, direction, impact);
    }
    return calculateIntercept<double>(point, d, v, projectileSpeed, direction, impact);
}

// Linux 0x08105770 | Windows 0x004521d0
SectorObject* SectorWeapons::shootMissile(SectorObject& ship, SectorObject* target, int turretIndex,
                                          std::int16_t subtype, unsigned flags, int launchIndex, int now) {
    auto* record = combat.database.find(MainType::Missile, subtype);
    auto* shipRecord = combat.database.find(ship.type, ship.subtype);
    if (!record || !shipRecord || ship.type != MainType::Ship) {
        return nullptr;
    }
    const auto& missile = std::get<types::Missile>(record->data);
    const auto& turrets = std::get<types::Ship>(shipRecord->data).turrets;
    if ((!target && !(missile.guidance & Missile::NoLockRequired)) || turretIndex < 0 ||
        std::size_t(turretIndex) >= turrets.size() || !ship.parent || ship.parent->type != MainType::Space) {
        return nullptr;
    }
    if (target && missile.seeksEnemy() && !isEnemy(ship, target) &&
        !(target->type == MainType::Natural && target->subtype == SS_WARE_DEBRIS)) {
        int range = mulDiv(missile.speed, missile.lifetime, 1250);
        if (ship.eventObjectId) {
            if (auto scanner = host.scannerRange(ship)) {
                range = std::min(range, *scanner);
            }
        }
        target = combat.nearestEnemy(ship, range);
        if (!target) {
            return nullptr;
        }
    }

    auto* result = host.createAndRegister(MainType::Missile, subtype);
    if (!result) {
        return nullptr;
    }
    result->wareCount = 1;
    result->flags2 |= ship.flags2 & SectorObject::RestrictedSectorCollisions;
    result->missileLauncher = &ship;
    result->missileTarget = target;
    result->missileLaunchTime = now;
    result->group = ship.group;
    auto& flight = result->flight;
    if (turretIndex) {
        const auto& guns = turrets[turretIndex].guns;
        std::optional<Muzzle> muzzle;
        if (!guns.empty()) {
            int count = static_cast<int>(guns.size());
            int index =
                missile.guidance & Missile::Swarm ? launchIndex % count : combat.effects.randomInteger(count);
            if (index >= 0 && index < count && guns[index].count > 0) {
                muzzle = gunMuzzle(ship, turretIndex, index, guns[index]);
            }
        }
        if (!muzzle) {
            host.destroyRegistered(*result);
            return nullptr;
        }
        result->instancePosition = muzzle->worldPosition;
        orient(*result, transformByColumns(host.turretDirection(ship, turretIndex), ship.flight.orientation));
        flight.speed = add(maxSpeed(combat, *result, now) / 20, 5000);
        flight.glide = velocity(ship);
    } else {
        result->instancePosition =
            ship.instancePosition - scale(ship.flight.orientation.axis(1), ship.radius / 4);
        flight.angles = ship.flight.angles;
        bool rearward = false;
        // ORIGINAL_DEVIATION: Retail dereferences a missing target when testing for a rear launch.
        // Launch forward when there is no target. The cone test truncates both operands first.
        if (target && (ship.flags & 0x100u)) {
            Vec3 f = ship.flight.orientation.axis(2);
            Vec3 d = target->instancePosition - ship.instancePosition;
            rearward = dot({f.x / 4, f.y / 4, f.z / 4}, {d.x / 2, d.y / 2, d.z / 2}) < 0;
        }
        if (rearward) {
            flight.angles.alpha = Angle(add(flight.angles.alpha, 32768));
            flight.angles.beta = Angle(sub(0, flight.angles.beta));
        }
        flight.speed = add(maxSpeed(combat, *result, now) / 20, rearward ? 5000 : ship.flight.speed);
        flight.glide = ship.flight.glide;
        fromEuler(flight.orientation, flight.angles);
    }
    result->flags |= SectorObject::LaunchedMissile | SectorObject::Autopilot;
    flight.rotationSpeed = {};
    result->hull = combat.maxHull(*result);
    host.setMissileAppearance(*result, record->common.body, missile.scene, missile.ambientSound);
    result->radius = wrap(std::int64_t(host.cachedTotalSize(*result)) * 20);
    host.buildEightTriangleCollision(*result, {1310720, 655360, 655360}, 0);
    int top = maxSpeed(combat, *result, now);
    flight.desiredSpeed = std::max(flight.speed, top);
    if (!turretIndex && target && (missile.guidance & Missile::Unguided) && !(ship.flags & 0x202u)) {
        // ORIGINAL_DEVIATION: Retail consumes an unwritten aim vector when no intercept exists.
        // Initialize it to the missile's current heading.
        Vec3 direction = flight.orientation.axis(2);
        calculateAim(ship, *target, result->instancePosition, top, &direction, nullptr, true);
        orient(*result, direction, flight.angles.gamma);
        flight.speed = flight.desiredSpeed = std::max(5000, top);
    }
    result->missileLaunchIndex = static_cast<std::int16_t>(launchIndex);
    host.startInSpace(*result, *ship.parent);
    if (ship.inRenderScene) {
        host.playSound(*result, missile.launchSound);
    }
    if (flags & 2) {
        countedLaunches = add(countedLaunches, 1);
        result->flags2 |= SectorObject::CountedShot;
    }
    if (ship.eventObjectId) {
        host.queueStory(ship.eventObjectId, "MissileLaunched", std::array<int, 1>{subtype});
    }
    if (target && target->eventObjectId) {
        host.queueStory(target->eventObjectId, "MissileAlert", std::array<int, 2>{result->id, ship.id});
    }
    host.updateMissileAlert(*result);
    return result;
}

// Linux 0x08106260 | Windows 0x00452ad0
bool SectorWeapons::remoteDetonate(const SectorObject& launcher) {
    if (!launcher.parent) {
        return false;
    }
    bool detonated = false;
    // A host may unlink the current missile while processing KilledBy.
    auto missiles = launcher.parent->children[static_cast<unsigned>(MainType::Missile)];
    for (auto* m : missiles) {
        if (!m || m->missileLauncher != &launcher || (m->flags & SectorObject::PendingRemoval)) {
            continue;
        }
        const auto* type = combat.database.find(MainType::Missile, m->subtype);
        if (!type || !(std::get<types::Missile>(type->data).guidance & Missile::ManualDetonation)) {
            continue;
        }
        if (m->eventObjectId) {
            host.queueStory(m->eventObjectId, "KilledBy", std::array<int, 3>{2, 0, 0});
        } else {
            host.killObject(*m, 2, 0, 0);
        }
        detonated = true;
    }
    return detonated;
}

// Linux 0x08107020 | Windows 0x00453440
void SectorWeapons::spawnBulletFragments(SectorObject& parent, int now) {
    auto* record = combat.database.find(MainType::Bullet, parent.subtype);
    if (!record || !parent.parent) {
        return;
    }
    const auto& bullet = std::get<types::Bullet>(record->data);
    auto subtype = static_cast<std::int16_t>(bullet.fragmentBulletSubType);
    auto kind = static_cast<MainType>(static_cast<std::uint32_t>(bullet.fragmentBulletSubType) >> 16);
    auto* childType = combat.database.find(MainType::Bullet, subtype);
    if (!childType) {
        return;
    }
    const auto& fragment = std::get<types::Bullet>(childType->data);
    for (int i = 0; i < bullet.fragmentCount; ++i) {
        auto* child = host.createAndRegister(kind, subtype);
        if (!child) {
            continue;
        }
        child->flags2 |=
            parent.flags2 & (SectorObject::CountedShot | SectorObject::RestrictedSectorCollisions);
        auto scatter = [&] { return sub(host.scaledRandom(2 * kFixedOne), kFixedOne); };
        const auto direction =
            normalizeTo(parent.flight.orientation.axis(2) + Vec3{scatter(), scatter(), scatter()}, kFixedOne);
        auto v = velocity(parent) + scale(direction, fragment.speed);
        child->flight.velocity = v;
        child->flight.speed = child->flight.desiredSpeed = length(v);
        child->bulletExpires = add(now, fragment.lifetime);
        child->bulletSource = parent.bulletSource;
        child->group = parent.group;
        child->instancePosition = parent.instancePosition;
        orient(*child, v);
        host.startInSpace(*child, *parent.parent);
        child->flags &= ~4u;
        host.syncWorldTransform(*child);
        if (combat.player) {
            auto d = child->instancePosition - combat.player->instancePosition;
            if (maxAbs64(d) <= 99999) {
                int slot = bulletLightCounter;
                bulletLightCounter = add(bulletLightCounter, 1);
                int period = add(sub(100, adaptiveDetailPercent) / 10, 1);
                if (period && !(std::int64_t(slot) % period) && child->type == MainType::Bullet) {
                    host.createBulletLight(*child);
                }
            }
        }
    }
}

} // namespace x3::sector
