#include "../engine3d/scene_flags.hpp"
#include "../game/data.hpp"
#include "../sector/sector_world.hpp"
#include "../system/settings_flags.hpp"
#include "effect_system.hpp"
#include "vertices.hpp"

#include <algorithm>

namespace x3fl::effects {
using types::Bullet;
using namespace engine3d;

using types::MainType;

namespace {
constexpr VertexFilter kEffectVertices{0x100000, 17, 4094, true, 2};

void copyTransform(SectorObject& dest, const SectorObject& source) {
    auto& node = *source.instance;
    dest.instancePosition = node.position;
    dest.flight.orientation = node.rotation;
    dest.flight.angles = source.flight.angles;
    dest.worldPosition = node.worldPosition;
    dest.worldRotation = node.worldRotation;
    dest.instance->position = node.position;
    dest.instance->rotation = node.rotation;
    dest.instance->worldPosition = node.worldPosition;
    dest.instance->worldRotation = node.worldRotation;
}

// I3D_CloneChildren. Linux 0x08082f40 | Windows 0x004a2cd0
void cloneChildren(SceneGraph& graph, SceneInstance& dest, const SceneInstance& source) {
    if (source.bodyId) {
        graph.setBody(dest, source.bodyId);
    }
    dest.flags2 = source.flags2 & 1;
    dest.position = source.position;
    dest.rotation = source.rotation;
    dest.worldPosition = source.worldPosition;
    dest.worldRotation = source.worldRotation;
    for (auto* part : source.children) {
        auto* child = graph.createInstance();
        graph.attach(*child, dest);
        cloneChildren(graph, *child, *part);
    }
}
}

// EO_UpdateMovingObjectEffects. Linux 0x08154500 | Windows 0x00414d90
void EffectSystem::movingObject(SectorObject& object) {
    if (!object.instance) {
        return;
    }
    auto* record = data_.objects.find(object.type, object.subtype);
    if (!record) {
        return;
    }
    int glow = 0;
    int emitter = 0;
    if (const auto* b = std::get_if<types::Bullet>(&record->data)) {
        if (b->trailEffect > 0) {
            objectEffect(Kind::Engine, 0, b->trailEffect, object);
        }
        if (b->particleEffect > 0 && (renderFlags_ & system::RenderFlag::ParticleEffects) &&
            (renderFlags2_ & system::RenderFlag2::BulletParticleEffects)) {
            particles.attach(object, 0, b->particleEffect, {}, now_);
        }
        return;
    } else if (const auto* s = std::get_if<types::Ship>(&record->data)) {
        glow = s->engineColor;
        emitter = s->particleEffect;
    } else if (const auto* m = std::get_if<types::Missile>(&record->data)) {
        glow = m->trailEffect;
        emitter = m->particleEffect;
    } else {
        return;
    }
    if (glow <= 0 && emitter <= 0) {
        return;
    }
    int index = 0;
    for (auto* instance : object.instance->children) {
        if (instance->flags2 & 1) {
            const unsigned special = instance->cockpit;
            if (!(special & sector::EngineNozzleFlag::ManeuverJetMask)) {
                Vec3 p = instance->position;
                if (instance->flags & engine3d::InstanceFlag::RelativeToParentSize) {
                    p = scale(p, object.instance->size);
                }
                p = {fixedMul(p.x, object.instance->scale.x), fixedMul(p.y, object.instance->scale.y),
                     fixedMul(p.z, object.instance->scale.z)};
                if (glow > 0 && !(special & sector::EngineNozzleFlag::NoEngineGlow)) {
                    objectEffect(Kind::Engine, index, glow, object, p);
                }
                if (emitter > 0 && !(special & sector::EngineNozzleFlag::NoExhaustParticles) &&
                    (renderFlags_ & system::RenderFlag::ParticleEffects)) {
                    particles.attach(object, index, emitter, p, now_);
                }
            }
            // ORIGINAL_BEHAVIOR: Maneuver jets still consume attachment indices in the exhaust list.
            ++index;
        }
    }
}

// EO_CreateCollisionImpactEffects. Linux 0x08153970 | Windows 0x00414440
void EffectSystem::collisionImpact(SectorObject& first, const SectorObject& second) {
    if (!first.instance || !first.instance->scene || !second.instance || !second.instance->scene) {
        return;
    }
    auto projectile = [](const SectorObject& object) {
        return object.type == MainType::Bullet || object.type == MainType::Missile;
    };
    auto* shot = projectile(first) ? &first : &second;
    auto* target = shot == &first ? world_.find(second.id) : &first;
    if (!target || !projectile(*shot)) {
        return;
    }
    const SceneInstance& smaller = *(first.radius < second.radius ? first.instance : second.instance);
    Vec3 hit = smaller.position + transformByColumns(smaller.collisionCenter, smaller.rotation);
    Vec3 local = transformByRows(hit - target->instance->position, target->instance->rotation);
    auto* record = data_.objects.find(shot->type, shot->subtype);
    if (!record) {
        return;
    }
    int id = shot->type == MainType::Bullet ? std::get<types::Bullet>(record->data).impactEffect
                                            : std::get<types::Missile>(record->data).impactEffect;
    propagateElements(*target, Kind::Impact, id, &local);
    if (auto* effect = objectEffect(Kind::Impact, shot->id, id, *target, local)) {
        effect->sourceRotation = shot->instance->rotation;
        effect->source = world_.find(shot->id);
    }
}

// EO_SpawnEffectsOnModelVertices. Linux 0x08153cc0 | Windows 0x004146a0
Word EffectSystem::spawnOnVertices(SectorObject& object, Kind kind, Word key, const ElementDefinition& el,
                                   const Vec3* impact, Word delay) {
    auto& root = *object.instance;
    auto origin = impact ? nearestVertex(data_, root, kEffectVertices, *impact)
                         : pickRandomVertex(data_, root, kEffectVertices);
    if (!origin) {
        return delay;
    }
    auto& p = el.propagation;
    int base = add(add(object.id, keyBase_), key);
    auto spawn = [&](Word index, Vec3 position) {
        if (p.delay > 0) {
            delay = add(delay, std::int16_t(data_.random.X_RandomBounded(std::int16_t(p.delay))));
        }
        create(kind, add(base, index), p.effect, object, nullptr, 0, 0, position, delay);
    };
    spawn(0, origin->position);
    int stages = sub(p.length, 1);
    if (stages <= 0) {
        return delay;
    }
    auto radius = [&](int stage) {
        return fixedMul(data_.graph.totalSize(root), wrap(std::int64_t(p.steps) * stage));
    };
    // ORIGINAL_BUG: The range search rotates the root-local origin by the selected part's local rotation again.
    auto nearby =
        verticesInRange(data_, root, kEffectVertices,
                        transformByRows(origin->position, origin->node->rotation), 0, radius(stages), 1000);
    for (Word i = 1; i <= stages && !nearby.empty(); ++i) {
        int lo = (el.flags & ElementFlag::Wave) ? radius(i - 1) : 0;
        int hi = radius(i);
        auto eligible = [&](const auto& v) { return v.distance >= lo && v.distance <= hi; };
        int count = static_cast<int>(std::ranges::count_if(nearby, eligible));
        if (!count) {
            continue;
        }
        auto selected = nearby.begin();
        if (count > 1) {
            auto ordinal = data_.random.X_LongRandom(count);
            selected =
                std::ranges::find_if(nearby, [&](const auto& v) { return eligible(v) && ordinal-- == 0; });
        }
        // ORIGINAL_BUG: A ring with one qualifying vertex uses table entry zero even if another entry qualified.
        if (selected != nearby.end()) {
            spawn(i, selected->position);
        }
    }
    return delay;
}

// EO_PropagateEffectElements. Linux 0x08154350 | Windows 0x00414c10
Word EffectSystem::propagateElements(SectorObject& object, Kind kind, Word id, const Vec3* impact) {
    auto* def = definitions.find(id);
    if (!def) {
        return 0;
    }
    int latest = 0;
    for (const auto& el : def->elements) {
        if (el.flags & ElementFlag::Propagate) {
            auto& p = el.propagation;
            int delay = el.timeOffset;
            latest = std::max(latest, delay);
            if (!object.instance || !object.instance->scene || kind == Kind::Engine) {
                continue;
            }
            int count = p.minCount;
            if (count < p.maxCount) {
                count = add(count, std::int16_t(data_.random.X_RandomBounded(
                                       std::int16_t(add(1, sub(p.maxCount, count))))));
            }
            int range = sub(p.maxDelay, p.minDelay);
            int remaining = wrap(std::int64_t(count) * range);
            for (int i = 0; i < count; ++i) {
                delay = add(delay, add(std::min(p.minDelay, p.maxDelay), remaining / count));
                latest = std::max(latest, spawnOnVertices(object, kind, wrap(1000LL * i), el, impact, delay));
                remaining = sub(remaining, range);
            }
        }
    }
    return latest;
}

// EO_CreateObjectDeathEffects. Linux 0x08153200 | Windows 0x00413ed0
void EffectSystem::objectDeath(SectorObject& object, SectorObject* attacker, Word storyObject) {
    if (!object.instance || !object.instance->scene || !object.parent || object.type == MainType::Debris) {
        return;
    }
    auto& node = *object.instance;
    data_.bodies.load(node.bodyId);
    types::TypeId type{object.type, object.subtype};
    Word id = explosionEffectId(data_.objects, type, object.flags);
    if (object.type == MainType::Missile && (object.flags & SectorObject::LaunchedMissile) && attacker) {
        return;
    }
    if (object.type == MainType::Bullet) {
        if (auto* row = data_.objects.find(object.type, object.subtype);
            row && (std::get<types::Bullet>(row->data).flags & Bullet::Flak)) {
            object.flight.desiredSpeed = 0;
            object.flight.speed = 0;
            node.velocity = {};
        }
    }
    auto* def = definitions.find(id);
    if (!id || !def) {
        return;
    }
    auto newBody = [&] {
        return world_.create(MainType::ExplosionBody, std::int16_t(node.bodyId == -1 ? 1 : node.bodyId));
    };
    auto* body = newBody();
    if (!body || !body->instance) {
        return;
    }
    if (def->flags & DefinitionFlag::HideObject) {
        body->instance->flags |= engine3d::InstanceFlag::Invisible;
        body->instanceFlags = body->instance->flags;
    }
    copyTransform(*body, object);
    body->flight.speed = 0;
    body->flight.glide = object.flight.glide + node.velocity;
    if (!(def->flags & DefinitionFlag::NoRotate)) {
        auto spin = [&] { return data_.random.X_LongRandom(1024) - 512; };
        body->flight.rotationSpeed = {spin(), spin(), spin()};
    }
    body->eventObjectId = object.eventObjectId;
    world_.startInSpace(*body, *object.parent);
    int cutId = types::debrisMap(data_.objects, type);
    SectorObject* copy = nullptr;
    int delay = 0;
    if (def->flags & DefinitionFlag::HasPropagation) {
        copy = newBody();
        if (copy && copy->instance) {
            cloneChildren(data_.graph, *copy->instance, node);
            copy->instanceFlags2 = copy->instance->flags2;
            copy->instanceSize = copy->instance->size;
            copyTransform(*copy, object);
            copy->flight.speed = 0;
            copy->flight.glide = body->flight.glide;
            copy->flight.rotationSpeed = body->flight.rotationSpeed;
            copy->explosionSourceType = object.type;
            copy->explosionSourceSubtype = object.subtype;
            world_.startInSpace(*copy, *object.parent);
            auto* first = def->element(ElementFlag::Breakup);
            delay = add(propagateElements(*copy, Kind::Impact, id, nullptr), first ? first->timeOffset : 0);
        }
    }
    create(Kind::Death, body->id, id, *body, copy, storyObject, cutId, {}, delay);
}

// EO_CreateBreakupEffects. Linux 0x08152e10 | Windows 0x00413b60
bool EffectSystem::breakupObject(SectorObject& object) {
    if (!object.instance || !object.instance->scene || !object.parent) {
        return false;
    }
    auto& root = *object.instance;
    data_.bodies.load(root.bodyId);
    // ORIGINAL_BEHAVIOR: Both builds query the object's live type. An explosion clone retains its source type in separate fields.
    types::TypeId type{object.type, object.subtype};
    auto* def = definitions.find(explosionEffectId(data_.objects, type, object.flags));
    int bodyDef = bodyExplosionDefinition(data_.objects, type, object.flags);
    if (!def || !bodyDef) {
        return false;
    }
    for (auto* part : root.children) {
        if (part->bodyId <= 0 || (part->flags2 & 1)) {
            continue;
        }
        int childDef = data_.models.explosionEffect(part->bodyId);
        if (!childDef) {
            continue;
        }
        auto* piece = world_.create(MainType::ExplosionBody, std::int16_t(part->bodyId));
        if (!piece || !piece->instance) {
            continue;
        }
        piece->instancePosition = root.position + transformByColumns(part->position, root.rotation);
        multiply(part->rotation, root.rotation, piece->flight.orientation);
        piece->flight.angles = toEuler(piece->flight.orientation);
        piece->flight.speed = 0;
        if (!(def->flags & DefinitionFlag::NoDrift)) {
            piece->flight.glide =
                scale(piece->instancePosition - root.position, def->partSpeedMultiplier) + root.velocity;
        }
        if (!(def->flags & DefinitionFlag::NoRotate)) {
            piece->flight.rotationSpeed = {data_.random.X_LongRandom(8192) - 4096,
                                           data_.random.X_LongRandom(8192) - 4096,
                                           data_.random.X_LongRandom(16384) - 8192};
        }
        world_.startInSpace(*piece, *object.parent);
        int delay = propagateElements(*piece, Kind::Impact, bodyDef, nullptr);
        if (def->partDelay) {
            delay = add(delay, data_.random.X_LongRandom(def->partDelay));
        }
        create(Kind::Body, piece->id, childDef > 0 ? childDef : bodyDef, *piece, nullptr, 0, 0, {}, delay);
    }
    world_.markForRemoval(object);
    return true;
}
} // namespace x3fl::effects
