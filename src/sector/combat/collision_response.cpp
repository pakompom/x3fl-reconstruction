#include "engine3d/fixed_math.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/object_subtypes.hpp"
#include "sector/sector_world.hpp"
#include "system/native_sort.hpp"

#include <algorithm>
#include <limits>

namespace x3::sector {
using types::Bullet;
using namespace engine3d;

namespace {

int id(const SectorObject* object) {
    return object ? object->id : 0;
}

void createRock(SectorWorld& world, SectorObject& rock) {
    if (rock.type == MainType::Asteroid && !rock.eventObjectId && rock.creationParent &&
        rock.creationParent->type == MainType::Debris) {
        world.queueStory(rock.creationParent->eventObjectId, "CreateRock", std::array{rock.id});
    }
}

std::pair<int, SectorObject*> killCredit(SectorObject& attacker, int collisionCause) {
    if (attacker.type == MainType::Bullet) {
        return {2, attacker.bulletSource};
    }
    if (attacker.isFlyingMissile()) {
        return {5, attacker.missileLauncher};
    }
    return {collisionCause, &attacker};
}
}

// SS_KillObject. Linux 0x08108000 | Windows 0x004542f0
void SectorWorld::killObject(SectorObject& victim, int cause, int attacker, int flags) {
    if (victim.flags & SectorObject::PendingRemoval) {
        return;
    }
    victim.flags |= SectorObject::PendingRemoval;
    if (cause < 14 || cause > 21 || cause == 15) {
        bool space = victim.parent && victim.parent->type == MainType::Space;
        bool explosive = !(victim.flags & SectorObject::BulletObject);
        if (!explosive) {
            if (auto* typeRecord = data.objects.find(MainType::Bullet, victim.subtype)) {
                explosive = (std::get<types::Bullet>(typeRecord->data).flags & Bullet::Flak) != 0;
            }
        }
        if (explosive) {
            auto& flightState = victim.flight;
            flightState.rotationSpeed = {};
            flightState.rotationRemaining = {flightState.angles.alpha, flightState.angles.beta,
                                             flightState.angles.gamma};
            if (victim.flags & SectorObject::BulletObject) {
                flightState.speed = flightState.desiredSpeed = 0;
            }
            if (space) {
                if (services.deathEffect) {
                    services.deathEffect(victim, find(attacker), flags);
                }
                if (shouldPlaySectorEffects(victim, combat.player) && services.explosionSound) {
                    services.explosionSound(victim);
                }
            }
        }
        if (space && victim.isFlyingMissile()) {
            const auto& m =
                std::get<types::Missile>(data.objects.find(MainType::Missile, victim.subtype)->data);
            if (m.blastRadius > 0) {
                radialDamage(*victim.parent, victim, m.maxDamage, m.blastRadius, find(attacker), cause == 2);
            }
        }
        if (space && victim.type == MainType::Bullet && victim.subtype == SS_BULLET_MINING) {
            radialDamage(*victim.parent, victim, data.objects.global(types::SG_MM_BULLET_ENERGY, 0),
                         data.objects.global(types::SG_MM_DESTRUCTION_RANGE, 0), find(attacker), false);
        }
    }
    dropReferences(victim, false);
}

// SS_ApplyRadialDamage. Linux 0x081224d0 | Windows 0x00468db0
void SectorWorld::radialDamage(SectorObject& space, SectorObject& source, int damage, int radius,
                               SectorObject* excluded, bool creditExcluded) {
    if (damage <= 0 || radius <= 0) {
        return;
    }
    for (const auto& list : space.children) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            auto* target = list[i];
            if ((target->flags & 0x400) || target == excluded || !target->instance || !source.instance) {
                continue;
            }
            if (target->type == MainType::Missile && source.type == MainType::Missile &&
                source.group == target->group) {
                continue;
            }
            int d = distance(source.instance->worldPosition, target->instance->worldPosition);
            if (d <= 0 || d >= radius) {
                continue;
            }
            createRock(*this, *target);
            // ORIGINAL_BEHAVIOR: Both percentages use wrapped 32-bit products and truncate after each division.
            int percent = add(100, engine3d::wrappingProduct(-100, d) / radius);
            int energy = engine3d::wrappingProduct(damage, percent) / 100;
            combat.applyDamage(*target, source,
                               engine3d::wrappingProduct(95 + randomInteger(6), energy) / 100, -1);
            bool rock = (target->flags & 0x20000) && target->creationParent &&
                        target->creationParent->type == MainType::Debris;
            if ((target->hull && !rock) || (target->flags & SectorObject::PendingRemoval)) {
                continue;
            }
            auto [cause, killer] = killCredit(source, 0);
            if (source.type == MainType::Missile) {
                cause = 5;
                killer = creditExcluded && excluded ? excluded : source.missileLauncher;
            }
            if (target->eventObjectId) {
                queueStory(target->eventObjectId, "KilledBy", std::array{cause, id(killer), source.id});
            } else {
                killObject(*target, cause, id(killer), 0);
            }
        }
    }
}

// O_TestObjectTreeForCollisions. Linux 0x0811ee00 | Windows 0x00466660
SectorObject* SectorWorld::testBulletTree(SectorObject& shot) {
    auto* node = shot.instance;
    if (!node || !shot.parent) {
        return nullptr;
    }
    const int halfRange = shot.type == MainType::Bullet ? combat.projectileRange(shot) / 2 : 0;
    const Vec3 direction = forwardAxis(node->rotation);
    const Vec3 saved = node->position;
    const Vec3 tail = saved - scale(direction, shot.radius);
    const bool testAll = (shot.flags2 & SectorObject::CountedShot) != 0;
    node->worldPosition = node->position = saved + scale(direction, sub(halfRange, shot.radius));

    struct Candidate {
        SectorObject* object;
        int distance;
    };

    std::vector<Candidate> candidates;
    for (const auto& list : shot.parent->children) {
        for (auto* target : list) {
            if (&shot == target || !target->instance || (target->flags & 0x48000404)) {
                continue;
            }
            if (target->type == MainType::Missile && (target->flags2 & SectorObject::CountedShot) &&
                sub(now_, target->missileLaunchTime) <= 2000) {
                continue;
            }
            if (shot.bulletSource && (shot.bulletSource == target ||
                                      (shot.bulletSource->group == target->group && target->group != 10))) {
                continue;
            }
            const Vec3 position = target->instance->position;
            const Vec3 rel = position - node->position;
            if (length(rel) > add(target->radius, halfRange)) {
                continue;
            }
            if (length(rel - scale(direction, dot(rel, direction))) > add(target->radius, 1000)) {
                continue;
            }
            candidates.push_back({target, distance(tail, position)});
            // ORIGINAL_DEVIATION: A full retail stack buffer ends only the current type list.
            // Later lists can write past its 32 entries. Use a growable vector to preserve the scan order.
            if (candidates.size() >= 32) {
                break;
            }
        }
    }
    if (candidates.size() > 1) {
        // S_CompareCollisionCandidateDistance. Linux 0x0811edf0 | Windows 0x00466650
        // ORIGINAL_BEHAVIOR: The CRT decides which equidistant target gets the first intersection test.
        system::nativeSort(std::span(candidates), [](const Candidate& a, const Candidate& b) {
            return sub(a.distance, b.distance);
        });
    }

    int nearest = std::numeric_limits<int>::max();
    SceneInstance* hitNode = nullptr;
    SectorObject* hit = nullptr;
    for (const auto& candidate : candidates) {
        if (!data.graph.checkPairAndStoreContacts(*node, *candidate.object->instance, halfRange, 0)) {
            continue;
        }
        if (node->collisionCenter.z < nearest) {
            nearest = node->collisionCenter.z;
            hitNode = node->collisionPartner;
            hit = candidate.object;
        }
        if (!testAll) {
            break;
        }
    }
    node->position = node->worldPosition = saved;
    if (hit) {
        shot.bullet.flags |= BulletState::BeamContact;
        shot.bullet.lastHit = hit;
        node->collisionPartner = hitNode;
        node->collisionCenter = shot.collisionCenter = {0, 0, sub(add(nearest, halfRange), shot.radius)};
        computeLocalImpactPosition(shot, *hit);
    }
    return hit;
}

// O_ComputeLocalImpactPosition. Linux 0x0811f440 | Windows 0x00466b50
void SectorWorld::computeLocalImpactPosition(SectorObject& shot, SectorObject& target) {
    auto& projectile = *shot.instance;
    auto& hit = *target.instance;
    Vec3 contact =
        projectile.position + scale(forwardAxis(projectile.rotation), projectile.collisionCenter.z);
    hit.collisionCenter = target.collisionCenter = transformByRows(contact - hit.position, hit.rotation);
}

// S_CollisionObjects. Linux 0x08120d20 | Windows 0x00467f10
void SectorWorld::collide(SectorObject& first, SectorObject& second) {
    if ((canContainObjects(first) && isCollectible(second)) ||
        (canContainObjects(second) && isCollectible(first))) {
        bool firstCatches = canContainObjects(first) && !isCollectible(first);
        auto& catcher = firstCatches ? first : second;
        auto& ware = firstCatches ? second : first;
        createRock(*this, ware);
        if (catcher.eventObjectId && services.callStory) {
            int firstId = first.id;
            int secondId = second.id;
            if (services.callStory(catcher, "CatchWare", std::array{ware.id}).value_or(0) || !find(firstId) ||
                !find(secondId)) {
                return;
            }
        }
    }
    if ((first.type == MainType::Bullet && first.bulletSource == &second) ||
        (second.type == MainType::Bullet && second.bulletSource == &first)) {
        return;
    }
    auto weaponHit = [&](SectorObject& source, SectorObject& target) {
        if (source.type == MainType::Bullet) {
            auto& b = std::get<types::Bullet>(data.objects.find(MainType::Bullet, source.subtype)->data);
            int shield = b.sectorShieldDamage;
            int hull = b.sectorHullDamage;
            if (b.flags & Bullet::Continuous) {
                shield = mapClampedRange(0, b.lifetime, 0, shield, frameTime_);
                hull = mapClampedRange(0, b.lifetime, 0, hull, frameTime_);
            } else if (b.flags & Bullet::Charged) {
                shield = add(shield, source.bullet.chargedDamage);
            }
            combat.applyDamage(target, source, shield, hull);
            if (target.type == MainType::Ship) {
                if (b.flags & Bullet::ReduceSpeed) {
                    combat.slowShip(target, source, now_);
                }
                if (b.flags & Bullet::DrainWeapons) {
                    combat.drainLaserEnergy(target, source);
                }
                if (b.flags & Bullet::DamageOverTime) {
                    combat.startOngoingDamage(target, source);
                }
            }
        } else if (source.isFlyingMissile()) {
            combat.applyDamage(target, source,
                               engine3d::wrappingProduct(randomInteger(6) + 95, combat.shield(source)) / 100,
                               -1);
        } else {
            return;
        }
        auto [cause, owner] = killCredit(source, 3);
        if (target.eventObjectId) {
            queueStory(target.eventObjectId, "AttackedBy", std::array{id(owner), source.id});
        }
        if ((source.flags2 & (SectorObject::CountedShot | SectorObject::HitCounted)) ==
            SectorObject::CountedShot) {
            if (cause == 2) {
                ++laserHits;
            } else if (target.type != MainType::Bullet) {
                ++missileHits;
            }
            target.flags2 |= SectorObject::HitByCountedShot;
            source.flags2 |= SectorObject::HitCounted;
        }
        target.flags2 |= SectorObject::HitByWeaponThisFrame;
    };
    weaponHit(first, second);
    weaponHit(second, first);
    if (first.type != MainType::Missile && second.type != MainType::Missile &&
        first.type != MainType::Bullet && second.type != MainType::Bullet) {
        auto velocity = [](const SectorObject& object) {
            return object.flight.glide +
                   (object.instance ? object.instance->velocity : object.flight.velocity);
        };
        Vec3 relative = velocity(second) - velocity(first);
        int totalMass = add(first.mass, second.mass);
        if (!(first.flags2 & SectorObject::IgnoreImpactImpulse)) {
            first.flight.glide =
                first.flight.glide +
                scale(relative, mulDiv(kFixedOne, engine3d::wrappingProduct(2, second.mass), totalMass));
            first.flight.velocity = {};
            if (first.instance) {
                first.instance->velocity = {};
            }
        }
        if (!(second.flags2 & SectorObject::IgnoreImpactImpulse)) {
            second.flight.glide =
                second.flight.glide +
                scale(Vec3{} - relative,
                      mulDiv(kFixedOne, engine3d::wrappingProduct(2, first.mass), totalMass));
            second.flight.velocity = {};
            if (second.instance) {
                second.instance->velocity = {};
            }
        }
        auto* player = (first.flags & SectorObject::PlayerObject)    ? &first
                       : (second.flags & SectorObject::PlayerObject) ? &second
                                                                     : nullptr;
        if (player && services.forceEffect) {
            int speed = maxSpeed(combat, *player, now_);
            Vec3 local = transformByRows(player->flight.glide, player->instance ? player->instance->rotation
                                                                                : player->flight.orientation);
            auto axis = [&](int v) {
                return v > speed ? kFixedOne : sub(0, v) > speed ? -kFixedOne : fixedDiv(v, speed);
            };
            services.forceEffect(1, axis(local.x), axis(local.z));
        }
        bool playerCollision = (first.isPlayerControlled() || second.isPlayerControlled()) &&
                               !(first.type == MainType::Ship && first.subtype == SS_SH_ASTRON) &&
                               !(second.type == MainType::Ship && second.subtype == SS_SH_ASTRON);
        if (playerCollision) {
            if (second.eventObjectId) {
                queueStory(second.eventObjectId, "AttackedBy", std::array{first.id, 0});
            }
            if (first.eventObjectId) {
                queueStory(first.eventObjectId, "AttackedBy", std::array{second.id, 0});
            }
        }
        auto combined = [&](const SectorObject& object) {
            return add(combat.shield(object), engine3d::wrappingProduct(2, combat.maxHull(object)));
        };
        int a = combined(first);
        int b = combined(second);
        int strong = std::max(a, b);
        int weak = std::min(a, b);
        if (!weak) {
            weak = strong;
        }
        int d1 = strong;
        int d2 = strong;
        if (first.type != MainType::Planet && second.type != MainType::Planet) {
            int energy = mulDiv(weak, maxAbs(relative), 100000);
            d1 = std::max(energy, first.type == MainType::Ship ? weak / 50 : 100);
            d2 = std::max(energy, second.type == MainType::Ship ? weak / 50 : 100);
        }
        if (playerCollision) {
            if (first.type == MainType::Ship && first.eventObjectId) {
                queueStory(first.eventObjectId, "MakeDamage", std::array{d1, 1});
            }
            if (second.type == MainType::Ship && second.eventObjectId) {
                queueStory(second.eventObjectId, "MakeDamage", std::array{d2, 1});
            }
        }
        if (!(first.type == MainType::Asteroid && (first.flags2 & SectorObject::NewDebrisRock)) &&
            !(second.type == MainType::Asteroid && (second.flags2 & SectorObject::NewDebrisRock))) {
            combat.applyDamage(first, second, d1, -1);
            combat.applyDamage(second, first, d2, -1);
        }
        for (auto* object : {&first, &second}) {
            object->instancePosition = object->previousPosition;
            object->flight.angles = object->previousAngles;
            if (object->instance) {
                object->instance->position = object->instancePosition;
            }
        }
    }
    auto death = [&](SectorObject& target, SectorObject& source) {
        bool dies = (target.flags & 0x20000) != 0;
        if (target.type == MainType::Bullet) {
            auto& b = std::get<types::Bullet>(data.objects.find(MainType::Bullet, target.subtype)->data);
            dies |= !(b.flags & (Bullet::Continuous | Bullet::Area));
        } else {
            // TC 0x0045f6bf destroys missiles on any contact. AP 0x0045ec85 and FL
            // 0x00468b9e let their hull absorb bullet hits.
            dies |= !target.hull || (target.type == MainType::Missile &&
                                     (gameEdition() == GameEdition::TC || source.type != MainType::Bullet));
        }
        if (!dies || (target.flags & SectorObject::PendingRemoval)) {
            return;
        }
        createRock(*this, target);
        auto [cause, killer] = killCredit(source, 3);
        if (target.eventObjectId) {
            queueStory(target.eventObjectId, "KilledBy", std::array{cause, id(killer), source.id});
        } else {
            killObject(target, cause, id(killer), 0);
        }
    };
    death(first, second);
    death(second, first);
}
} // namespace x3::sector
