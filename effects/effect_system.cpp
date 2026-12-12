#include "effect_system.hpp"

#include "../audio/scene_sound.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../game/data.hpp"
#include "../sector/object_subtypes.hpp"
#include "../sector/sector_world.hpp"
#include "../system/settings_flags.hpp"

#include <algorithm>

namespace x3fl::effects {
using namespace engine3d;

using types::MainType;

EffectSystem::EffectSystem(sector::SectorWorld& world, audio::SoundSystem& sound)
    : particles(world.data), world_(world), data_(world.data), sound_(sound) {}

// EO_Init. Linux 0x08152760 | Windows inlined into CL_GameMain (0x00476c60)
bool EffectSystem::init() {
    clearActive();
    particles.clearEmitters();
    if (!definitions.load(data_.assets, data_.models, data_.language(), world_.services.report) &&
        world_.services.report) {
        world_.services.report("EO_Init() Can't load Effects file!");
    }
    return true;
}

// EO_Shutdown. Linux 0x081527b0 | Windows callers of 0x004135c0 / 0x004178f0
void EffectSystem::shutdown() {
    clearAll();
    clearActive();
    definitions.clear();
}

void EffectSystem::bindWorldServices() {
    auto& s = world_.services;
    s.relativeExplosion = [this](JobScene& scene, int body, Vec3 position, int size) {
        relativeExplosion(scene, body, position, size);
    };
    // EO_ShowObjectEffect. Linux 0x08154e20 | Windows inlined in SA_SysCall at 0x0046e5e5 and 0x0046e6d5
    s.objectEffect = [this](int kind, int key, int id, SectorObject& owner) {
        return objectEffect(Kind(kind), key, id, owner) != nullptr;
    };
    s.releaseSceneEffects = [this](JobScene& scene) { deleteObjectEffects(scene); };
    world_.takes.clearEffects = [this] { clearAll(); };
    s.deathEffect = [this](auto& o, auto* attacker, int story) { objectDeath(o, attacker, story); };
    s.impactVisual = [this](auto& o, const auto& other) { collisionImpact(o, other); };
    s.movingEffects = [this](auto& o) { movingObject(o); };
    s.removedFromEffects = [this](auto& o) { removeObject(o); };
    s.explosionSound = [this](auto& o) { explosionSound(o); };
    s.impactAudio = [this](auto& o, const auto& other) { impactSound(o, other); };
    s.objectSound = [this](auto& object, int id) { playLocal(id, object.instance); };
    world_.weapons.lasers.launchEffect = [this](const auto& o, int def, int slot, Vec3 pos,
                                                const Basis& rotation) {
        if (auto* owner = world_.find(o.id)) {
            bulletLaunch(*owner, def, slot, pos, rotation);
        }
    };
}

void EffectSystem::setFrame(Word time, Word delta, std::uint32_t renderFlags, std::uint32_t renderFlags2) {
    now_ = time;
    delta_ = delta;
    renderFlags_ = renderFlags;
    renderFlags2_ = renderFlags2;
}

// SA_TypeCreatesDebris / B3DB_CanLoadCut. Linux 0x080f1da0 / 0x080645f0 | Windows 0x004443b0 (cut loadability inlined)
bool EffectSystem::typeCreatesDebris(types::TypeId type) const {
    Word id = types::debrisMap(data_.objects, type);
    return id > 0 && definitions.typeCreatesDebris(data_.objects, type) && !data_.models.cutLoadFailure(id) &&
           data_.scenes.loadCut(id);
}

// SA_TypeCreatesWreck / B3DB_CanLoadBody. Linux 0x080f1eb0 / 0x08064370 | Windows 0x00444480 / 0x00486f00
bool EffectSystem::typeCreatesWreck(types::TypeId type) const {
    MainType wreckType;
    switch (type.main) {
    case MainType::Dock:
        wreckType = MainType::DockWreck;
        break;
    case MainType::Factory:
        wreckType = MainType::FactoryWreck;
        break;
    case MainType::Ship:
        wreckType = MainType::ShipWreck;
        break;
    default:
        return false;
    }
    auto* entry = data_.objects.find(wreckType, type.sub);
    int body = entry ? entry->common.body.id.value_or(0) : 0;
    return body > 0 && definitions.typeCreatesWreck(data_.objects, type) && data_.bodies.canLoad(body);
}

void EffectSystem::playLocal(Word id, const SceneInstance* node) {
    if (!node) {
        sound_.playSound3D({}, id, nullptr);
        return;
    }
    auto source = audio::spatialSource(*node);
    sound_.playSound3D({}, id, &source);
}

// EO_PlayExplosionSound. Linux 0x08157760 | Windows 0x00417960
void EffectSystem::explosionSound(SectorObject& object) {
    if (!object.instance || !object.instance->scene) {
        return;
    }
    if (object.type == MainType::Missile && (object.flags & SectorObject::LaunchedMissile)) {
        if (auto* row = data_.objects.find(object.type, object.subtype)) {
            playLocal(std::get<types::Missile>(row->data).explosionSound, object.instance);
        }
        return;
    }
    if (object.type == MainType::Bullet) {
        playLocal(object.radius > 100000 ? 1216 : 1215, object.instance);
    } else {
        playLocal(object.radius > 100000 ? 920 : object.radius > 20000 ? 919 : 918, object.instance);
    }
}

// EO_PlayImpactSound. Linux 0x08157850 | Windows 0x00417a40
void EffectSystem::impactSound(SectorObject& first, const SectorObject& second) {
    if (!first.instance || !first.instance->scene || !second.instance) {
        return;
    }
    if (second.type == MainType::Bullet) {
        if (auto* row = data_.objects.find(second.type, second.subtype)) {
            playLocal(std::get<types::Bullet>(row->data).impactSound, second.instance);
        }
    } else if (second.type == MainType::Missile && (second.flags & SectorObject::LaunchedMissile)) {
        return;
    } else if (second.type == MainType::Ship && second.subtype == sector::SS_SH_SPACEFLY) {
        playLocal(992, second.instance);
    } else if (first.radius >= second.radius) {
        int id = first.radius > 20000 || second.radius > 20000 ? 904 : 903;
        if (!sound_.playing(id)) {
            playLocal(id, second.instance);
        }
    }
}

// EO_CreateEffectObject, EO_StartEffectAfterDelay, EO_RestartEffect. Linux 0x08154ac0 / 0x08154fe0 / 0x08155040
// Windows 0x004150e0 / 0x004153a0 / 0x00415400
Effect* EffectSystem::create(Kind kind, Word key, Word id, SectorObject& owner, SectorObject* source,
                             Word story, Word map, Vec3 pos, Word delay, const Basis* rotation) {
    auto* def = definitions.find(id);
    if (!def) {
        return nullptr;
    }
    auto it = std::ranges::find_if(
        active_, [&](const Effect& e) { return e.owner == &owner && e.kind == kind && e.key == key; });
    if (it == active_.end()) {
        it = active_.emplace(active_.end());
        auto& e = *it;
        // EO_AllocateElementInstances. Linux 0x08154f20 | Windows 0x00415340
        e.definition = def;
        e.elements.resize(def->elements.size());
        e.owner = &owner;
        e.source = source;
        e.storyObject = story;
        e.debrisCut = map;
        e.kind = kind;
        e.key = key;
        e.position = pos;
        if (rotation) {
            e.rotation = *rotation;
        }
        e.startTime = add(now_, delay);
        update(e);
    }
    auto& e = *it;
    // ORIGINAL_BEHAVIOR: Reusing the same owner/kind/key keeps its original definition, source and Story ID.
    e.position = pos;
    if (rotation) {
        e.rotation = *rotation;
    }
    if (e.definition->flags & DefinitionFlag::Reinit) {
        for (std::size_t i = 0; i < e.elements.size(); ++i) {
            if (!(e.definition->elements[i].flags & ElementFlag::NoReinit)) {
                auto& el = e.elements[i];
                if (el.node) {
                    data_.graph.destroy(*el.node);
                }
                el = {};
            }
        }
    }
    // ORIGINAL_BEHAVIOR: A newly created effect runs its initial update and this restart in the same call.
    e.startTime = add(now_, delay);
    update(e);
    return &e;
}

// EO_CreateObjectEffect. Linux 0x08154d00 | Windows 0x00415270
Effect* EffectSystem::objectEffect(Kind kind, Word key, Word id, SectorObject& owner, Vec3 pos,
                                   const Basis* rotation) {
    auto* def = definitions.find(id);
    SectorObject* source = nullptr;
    if (kind == Kind::Impact && def) {
        // ORIGINAL_BEHAVIOR: Each pushing element performs the lookup, including its missing-object diagnostic.
        for (const auto& element : def->elements) {
            if (element.flags & ElementFlag::Push) {
                source = world_.SA_FindObjectByID(key);
            }
        }
    }
    return create(kind, key, id, owner, source, 0, 0, pos, 0, rotation);
}

// EO_CreateBulletLaunchEffect. Linux 0x08153910 | Windows inlined into O_FireLasers
void EffectSystem::bulletLaunch(SectorObject& object, Word id, Word slot, Vec3 pos, const Basis& rot) {
    if (id) {
        objectEffect(Kind::Launch, slot, id, object, pos, &rot);
    }
}

void EffectSystem::free(Effect& e) {
    for (auto& el : e.elements) {
        if (el.node) {
            data_.graph.destroy(*el.node);
            el.node = nullptr;
            el.state = ElementState::Finished;
        }
    }
}

// EO_FreeActiveEffectObjects. Linux 0x081575d0 | Windows 0x004177e0
void EffectSystem::clearActive() {
    for (auto& e : active_) {
        free(e);
    }
    active_.clear();
}

// EO_RemoveObjectReferences. Linux 0x08157400 | Windows 0x00417600
void EffectSystem::removeObject(SectorObject& object) {
    active_.remove_if([&](Effect& e) {
        if (e.source == &object) {
            e.source = nullptr;
        }
        if (e.owner != &object) {
            return false;
        }
        free(e);
        return true;
    });
    particles.remove(object);
}

// EO_ClearAllEffects. Linux 0x081576f0 | Windows 0x004178f0
void EffectSystem::clearAll() {
    for (auto& r : relative_) {
        if (r.node) {
            data_.graph.destroy(*r.node);
        }
    }
    relative_.clear();
    particles.clearEmitters();
}

// EO_DeleteObjectEffects. Linux 0x08157670 | Windows 0x00417890
void EffectSystem::deleteObjectEffects(JobScene& scene) {
    relative_.remove_if([&](auto& r) {
        if (!r.node || r.node->scene != &scene) {
            return false;
        }
        data_.graph.destroy(*r.node);
        return true;
    });
}

// EO_CreateRelativeExplosion. Linux 0x08153740 | Windows 0x00414350
void EffectSystem::relativeExplosion(JobScene& scene, Word body, Vec3 pos, Word size) {
    auto* node = data_.graph.createInstance();
    node->position = pos;
    fromEuler(node->rotation, {0, 0, 16 * std::int16_t(data_.random.X_ScaleRandomInteger(4096))});
    node->flags |= engine3d::InstanceFlag::UseCameraRotation;
    data_.graph.setBody(*node, body);
    if (auto* loaded = data_.bodies.load(node->bodyId)) {
        loaded->flags |= ModelBody::RetainRenderGeometry;
    }
    node->size = size / 4;
    node->name.overwrite({});
    data_.graph.attach(*node, scene);
    relative_.push_back({node, 0, add(now_, 4000), 2, 2, 0, 0});
}

// EO_MoveExplObjects. Linux 0x08156d00 | Windows 0x00416f40
void EffectSystem::updateRelative() {
    for (auto i = relative_.begin(); i != relative_.end();) {
        auto& r = *i;
        auto& instance = *r.node;
        bool finished = false;
        switch (r.phase) {
        case 1:
            if (sub(now_, r.start) >= 0) {
                r.phase = 2;
                instance.flags &= ~engine3d::InstanceFlag::Invisible;
            }
            break;
        case 2:
            if (r.flags & 4) {
                bool running = false;
                auto children = instance.children;
                for (auto* child : children) {
                    auto* body = data_.bodies.load(std::uint16_t(instance.bodyId));
                    if (body && !body->meshes.empty()) {
                        int base = wrap(std::int64_t(instance.size) * body->meshes.front().baseSize / 4000);
                        data_.graph.setSize(*child, wrap(std::int64_t(sub(r.expiry, now_)) * base / 9000));
                        if (JobFlag::running(child->jobFlags)) {
                            running = true;
                            continue;
                        }
                    }
                    data_.graph.destroy(*child);
                }
                finished = !running;
            } else if ((instance.flags & engine3d::InstanceFlag::TextureAnimationFinished) ||
                       sub(now_, r.expiry) >= 0) {
                finished = true;
            } else {
                instance.position = instance.position + scaleRatio(instance.velocity, delta_, 1000);
                if ((r.flags & 1) && r.expiry != r.start) {
                    data_.graph.setSize(
                        instance, add(r.initialSize, mulDiv(sub(r.finalSize, r.initialSize),
                                                            sub(now_, r.start), sub(r.expiry, r.start))));
                }
            }
            break;
        case 3:
            if (r.flags & 4) {
                for (auto* child : instance.children) {
                    if (!JobFlag::running(child->jobFlags) && child->cut) {
                        data_.graph.jobs.start(*child, *child->cut, child->pathIndex);
                    }
                }
            }
            break;
        }
        if (finished) {
            data_.graph.destroy(instance);
            i = relative_.erase(i);
        } else {
            ++i;
        }
    }
}

void EffectSystem::updateActive() {
    for (auto i = active_.begin(); i != active_.end();) {
        auto& e = *i;
        auto* owner = e.owner;
        auto next = std::next(i);
        auto groupEnd = next;
        while (groupEnd != active_.end() && groupEnd->owner == owner) {
            ++groupEnd;
        }
        if (owner && update(e)) {
            i = groupEnd;
            continue;
        }
        bool keep = false;
        for (std::size_t j = 0; owner && j < e.elements.size(); ++j) {
            auto& el = e.elements[j];
            const auto& def = e.definition->elements[j];
            if (!el.node) {
                keep |= el.state == ElementState::Pending;
                continue;
            }
            if ((el.node->flags & engine3d::InstanceFlag::TextureAnimationFinished) ||
                ((def.flags & ElementFlag::Timeout) &&
                 sub(now_, e.startTime) > add(def.timeOffset, def.duration))) {
                data_.graph.destroy(*el.node);
                el.node = nullptr;
                el.state = ElementState::Finished;
            } else {
                keep = true;
            }
        }
        if (!keep) {
            auto* def = e.definition;
            auto kind = e.kind;
            free(e);
            active_.erase(i);
            if (owner && owner->type == MainType::ExplosionBody &&
                std::ranges::none_of(active_, [&](auto& other) {
                    return other.owner == owner && other.kind == kind && other.definition == def;
                })) {
                world_.markForRemoval(*owner);
                next = groupEnd;
            }
        }
        i = next;
    }
}

void EffectSystem::moveExplObjects() {
    keyBase_ = wrap(std::int64_t(data_.random.X_LongRandom(1000)) * 1000000);
    updateRelative();
    updateActive();
    if (renderFlags_ & system::RenderFlag::ParticleEffects) {
        particles.emit(now_);
    }
    if (!(data_.graph.flags & 2)) {
        particles.advance(now_);
    }
}
} // namespace x3fl::effects
