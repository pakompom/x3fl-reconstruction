#include "effects/vertices.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/sector_world.hpp"
#include "types/type_queries.hpp"

#include <algorithm>
#include <cmath>

namespace x3::sector {
using types::Missile;
using namespace engine3d;

namespace {

// Linux 0x080c7e70 | Windows 0x0050e760
Vec3 rotateAboutAxis(Vec3 axis, Vec3 v, Angle angle) {
    axis = normalize(axis);
    // Swarm guidance uses x87 FSIN/FCOS in TC 0x004f088e and AP 0x004f0f6e.
    // FL 0x0050e80e rounds the angle and both trigonometric results to float.
    const double radians = (double(angle) / kFixedOne) * 6.2831855f;
    const bool single = gameEdition() == GameEdition::FL;
    int s = truncateToWord((single ? std::sin(float(radians)) : std::sin(radians)) * kFixedOne);
    int c = truncateToWord((single ? std::cos(float(radians)) : std::cos(radians)) * kFixedOne);
    const std::array<int, 3> a{axis.x, axis.y, axis.z};
    std::array<std::array<int, 3>, 3> skew{
        {{0, -axis.z, axis.y}, {axis.z, 0, -axis.x}, {-axis.y, axis.x, 0}}};
    Basis b{};
    for (unsigned i = 0; i < 3; ++i) {
        for (unsigned j = 0; j < 3; ++j) {
            int outer = fixedMul(a[i], a[j]);
            b.rows[i][j] =
                add(add(outer, fixedMul(skew[i][j], s)), fixedMul(sub(i == j ? kFixedOne : 0, outer), c));
        }
    }
    return transformByColumns(v, b);
}

bool targetHasHullGeometry(MainType type) {
    switch (type) {
    case MainType::Dock:
    case MainType::Factory:
    case MainType::Ship:
    case MainType::WarpGate:
    case MainType::DockWreck:
    case MainType::FactoryWreck:
    case MainType::ShipWreck:
        return true;
    default:
        return false;
    }
}
}

// Linux 0x080f2bf0 | Windows 0x00444ee0
void SectorWorld::decoupleMissile(SectorObject& missile, int cutId) {
    if (missile.type != MainType::Missile || !missile.instance || !missile.eventObjectId) {
        return;
    }
    auto* cut = data.scenes.loadCut(cutId);
    if (!cut) {
        return;
    }
    auto* target = missile.missileTarget;
    auto* old = missile.instance;
    auto* shell = data.graph.createInstance();
    shell->worldPosition = old->worldPosition;
    shell->worldRotation = old->worldRotation;
    shell->position = old->position;
    shell->rotation = old->rotation;
    shell->velocity = old->velocity;
    if (old->scene) {
        data.graph.attach(*shell, *old->scene);
    }
    data.graph.destroy(*old);
    missile.instance = missile.originalInstance = shell;
    missile.bodyId = shell->bodyId;
    missile.instanceSize = shell->size;
    missile.instanceScale = shell->scale;
    dropReferences(missile, false);
    missile.flags |= 0x401;
    missile.flags2 |= 4;
    for (std::size_t i = 0; i < cut->paths.size(); ++i) {
        int part = cut->paths[i].bodyOrCutId;
        if (!((part >= 50000 && part < 80000) || (part >= 4000 && part < 10000))) {
            continue;
        }
        auto kind = types::typeFromScene(data.objects, part);
        if (!kind) {
            continue;
        }
        auto* child = create(kind->main, static_cast<std::int16_t>(kind->sub));
        if (!child) {
            continue;
        }
        if (child->instance) {
            auto* anchor = data.graph.createInstance();
            data.graph.attach(*anchor, *shell);
            data.graph.jobs.start(*anchor, *cut, int(i));
            child->instancePosition = shell->position + transformByColumns(anchor->position, shell->rotation);
            multiply(anchor->rotation, shell->rotation, child->flight.orientation);
            child->flight.velocity = shell->velocity + transformByColumns(anchor->velocity, shell->rotation);
            child->flags |= SectorObject::AttachedTransform;
            child->attachedInstance = anchor;
            child->attachmentOwner = &missile;
            // ORIGINAL_BUG: The lookup uses the returned subtype as a TMissiles index regardless of the object's main type.
            if (auto* typeRecord = data.objects.find(MainType::Missile, kind->sub);
                typeRecord &&
                (std::get<types::Missile>(typeRecord->data).guidance & Missile::NoLockRequired)) {
                target = combat.nearestEnemy(*child, 2500000);
            }
            child->missileTarget = target;
            syncWorldTransform(*child);
        }
        if (services.callGlobal) {
            services.callGlobal("CreateDecoupleMissile", std::array{child->id});
        }
    }
    shell->flags |= engine3d::InstanceFlag::Invisible;
}

// Linux 0x08112400 | Windows 0x0045c810 (guided and unguided missile courses)
void SectorWorld::updateMissileCourse(SectorObject& missile, SectorObject& space, bool& threat) {
    if (!(missile.flags & SectorObject::LaunchedMissile)) {
        return;
    }
    auto* entry = data.objects.find(MainType::Missile, missile.subtype);
    if (!entry) {
        return;
    }
    auto& m = std::get<types::Missile>(entry->data);
    int age = sub(now_, missile.missileLaunchTime);
    int guidance = m.guidance;
    if (age >= m.lifetime) {
        if (missile.missileTarget && ((missile.missileTarget->flags & SectorObject::PlayerObject) ||
                                      (!(guidance & Missile::Unguided) && missile.missileLauncher &&
                                       (missile.missileLauncher->flags & SectorObject::PlayerObject)))) {
            queueStory(150, "NotifySelfDestruct", std::array<int, 1>{missile.subtype});
        }
        if (missile.eventObjectId && !(missile.flags & SectorObject::PendingRemoval)) {
            queueStory(missile.eventObjectId, "KilledBy", std::array{4, 0, 0});
        }
        if (!(missile.flags & SectorObject::PendingRemoval)) {
            killObject(missile, 4, 0, 0);
        }
        return;
    }
    auto release = [&] {
        decoupleMissile(missile, add(m.scene.id ? *m.scene.id : data.models.cutId(m.scene.name), 1));
    };
    auto* launcher = missile.missileLauncher;
    auto* target = missile.missileTarget;
    if (m.seeksEnemy() && launcher &&
        (!target ||
         (relation(*launcher, target) >= 0 && !(target->type == MainType::Natural && !target->subtype)))) {
        target = combat.nearestEnemyFrom(*launcher, missile, mulDiv(m.speed, sub(m.lifetime, age), 1250));
        if (!target) {
            return;
        }
        missile.missileTarget = target;
    }
    if ((guidance & Missile::Unguided) || !target) {
        if (m.seeksEnemy() && !target) {
            return;
        }
        if (age > 2000) {
            missile.flight.desiredSpeed = maxSpeed(combat, missile, now_);
        }
        if ((guidance & Missile::MultiWarhead) && age > m.lifetime / 2) {
            release();
        }
        return;
    }
    if (target->flags & SectorObject::PlayerObject) {
        threat = true;
    }
    if (!target->instance || !missile.instance) {
        return;
    }
    if (age > 2000) {
        missile.flight.desiredSpeed = maxSpeed(combat, missile, now_);
    }
    if (missile.missileSteerHold) {
        if (sub(now_, missile.missileSteerResume) >= 0) {
            missile.missileSteerHold = false;
        }
        return;
    }
    int range = distance(target->instancePosition, missile.instancePosition);
    if (guidance & Missile::MultiWarhead) {
        if (range >= add(wrap(2ll * cachedTotalSize(*target)), 250000)) {
            steerTowardPositionXY(missile, target->instancePosition);
        } else {
            release();
        }
        return;
    }
    if (!missile.missileHasAimPoint && (guidance & Missile::Swarm) &&
        missile.missileLaunchIndex < swarmCount_) {
        int size = cachedTotalSize(*target);
        if (range > add(wrap(2ll * size), 250000)) {
            int wiggle = 0;
            if (swarmWiggle_ > 0) {
                auto random = data.random.X_RandomBounded(static_cast<std::int16_t>(swarmWiggle_));
                wiggle = static_cast<std::int16_t>(random & 1 ? random : -random);
            }
            int rotation = swarmRotationTime_ > 0 ? mulDiv(age, kFixedOne, swarmRotationTime_) : 0;
            int offset = 200000;
            if (range > add(size, 374999)) {
                offset = launcher && distance(launcher->instancePosition, missile.instancePosition) <=
                                         add(launcher->radius, 249999)
                             ? 800000
                             : 400000;
            }
            if (!swarmCount_) {
                return;
            }
            Angle roll = Angle(
                rotation + std::uint32_t(missile.missileLaunchIndex) * (kFixedOne / swarmCount_) + wiggle);
            Vec3 spread = rotateAboutAxis(target->instancePosition - missile.instancePosition,
                                          missile.flight.orientation.axis(1), roll);
            steerTowardPositionXY(missile,
                                  target->instancePosition + normalizeTo(spread, add(wiggle, offset)));
            return;
        }
        missile.missileLaunchIndex = static_cast<std::int16_t>(add(missile.missileLaunchIndex, swarmCount_));
    }
    if (!missile.missileHasAimPoint) {
        std::optional<effects::InstanceVertex> vertex;
        if ((guidance & Missile::HeatSeeker) && target->type == MainType::Ship) {
            vertex = effects::pickRandomVertex(data, *target->instance, {0, 1, 1, false, 1});
        } else if (targetHasHullGeometry(target->type)) {
            vertex = effects::pickRandomVertex(data, *target->instance, {0x8104800, 17, 4094, true, 1});
        }
        missile.missileAimPoint = vertex ? vertex->position : Vec3{};
        missile.missileHasAimPoint = true;
    }
    const Vec3 heading = normalize(target->instancePosition - missile.instancePosition);
    int alignment = dot(heading, missile.flight.orientation.axis(2));
    if (alignment < -19659 || alignment > 19659 || randomInteger(100) > 4) {
        // ORIGINAL_BEHAVIOR: The target can turn locally during docking before its world pose updates.
        const auto& instance = *target->instance;
        auto offset = transformByColumns(missile.missileAimPoint, instance.worldRotation);
        steerTowardPositionXY(missile, instance.position + offset);
    } else {
        missile.missileSteerResume = add(now_, add(randomInteger(2000), 1000));
        missile.missileSteerHold = true;
        // ORIGINAL_BUG: The random turn is assigned to the sector's rotation field, leaving the missile's turn unchanged.
        space.flight.rotationRemaining.x = sub(scaledRandom(117964), 58982);
        space.flight.rotationRemaining.y = sub(scaledRandom(117964), 58982);
    }
}
} // namespace x3::sector
