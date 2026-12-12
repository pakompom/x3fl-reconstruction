#include "effect_system.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector/object_scene.hpp"
#include "sector/sector_world.hpp"

#include <algorithm>

namespace x3fl::effects {
using namespace engine3d;

namespace {
void orient(SceneInstance& instance, const Effect& e, const ElementDefinition& def, system::GameRandom& rng) {
    if (def.flags & ElementFlag::RandomRotation) {
        Word roll = rng.X_LongRandom(kFixedOne);
        if (instance.flags & engine3d::InstanceFlag::UseCameraRotation) {
            fromEuler(instance.rotation, {0, 0, roll});
        } else {
            Word pitch = rng.X_LongRandom(kFixedOne / 2) - kFixedOne / 4;
            fromEuler(instance.rotation, {rng.X_LongRandom(kFixedOne), pitch, roll});
        }
    } else if (def.flags & ElementFlag::BulletRotation) {
        instance.rotation = e.sourceRotation;
    } else {
        multiply(e.rotation, e.owner->instance->rotation, instance.rotation);
    }
}

void hideWreck(SceneInstance& instance) {
    instance.flags |= InstanceFlag::Invisible | InstanceFlag::DisableMeshCollision;
    for (auto* child : instance.children) {
        hideWreck(*child);
    }
}
}

// Cut and particle-generator arms of EO_UpdateEffectElements. Linux 0x081550d0 | Windows 0x00415490
void EffectSystem::configureCut(Effect& e, Element& el, const ElementDefinition& def, SceneInstance& parent) {
    const int divisor = (def.flags & ElementFlag::CutActualSize) ? kFixedOne : 1000;
    int id = (def.flags & ElementFlag::DebrisMap) && e.debrisCut ? e.debrisCut : def.resource;
    auto* cut = data_.scenes.loadCut(id);
    if (!cut) {
        return;
    }
    parent.cut = cut;
    for (std::size_t index = 0; index < cut->paths.size(); ++index) {
        auto& path = cut->paths[index];
        if (path.bodyOrCutId == -1) {
            continue;
        }
        auto* instance = data_.graph.createInstance();
        data_.graph.setBody(*instance, path.bodyOrCutId);
        if (auto* body = data_.bodies.load(instance->bodyId)) {
            body->flags |= ModelBody::RetainRenderGeometry;
        }
        data_.graph.attach(*instance, parent);
        instance->name.overwrite({});
        instance->cut = cut;
        instance->pathIndex = static_cast<Word>(index);
        instance->cutIndex = 1;
        sector::applySpecialBodyFlags(data_, *instance);
        if ((def.flags & ElementFlag::ParticleGenerator) && el.state != ElementState::Active &&
            (instance->flags2 & 1)) {
            instance->flags |= engine3d::InstanceFlag::Invisible;
            instance->rotation = e.sourceRotation;
            instance->position = e.position;
            particles.attach(*e.owner, Particles::kFirstTemporaryAttachment + data_.random.X_LongRandom(10),
                             def.flareOrParticle, instance->position, now_);
            e.startTime = now_;
        }
        instance->flags |= engine3d::InstanceFlag::RelativeToParentSize;
        // ORIGINAL_BEHAVIOR: The first effect using a cached CUT rescales its shared position keys in place.
        if (!(cut->flags & 2)) {
            for (auto& k : path.position) {
                k.position = {fixedDiv(k.position.x, divisor), fixedDiv(k.position.y, divisor),
                              fixedDiv(k.position.z, divisor)};
            }
        }
        data_.graph.setSize(*instance, mulDiv(instance->size, add(el.sizeVariation, def.minSize), divisor));
        data_.graph.jobs.start(*instance, *cut, static_cast<Word>(index));
    }
    cut->flags |= 2;
}

// Push arm of EO_UpdateEffectElements. Linux 0x081550d0 | Windows 0x00415490
void EffectSystem::pushObjects(Effect& e) {
    auto& target = *e.owner;
    auto* shot = e.source;
    if (target.type != types::MainType::Ship || (target.flags2 & SectorObject::IgnoreImpactImpulse) ||
        sector::isBigShip(target, data_.objects) || !shot || !shot->instance || !shot->flight.speed) {
        return;
    }
    Word speed = shot->flight.speed;
    Vec3 impulse = transformByColumns({0, 0, speed / 8}, shot->instance->rotation);
    target.flight.glide = target.flight.glide + impulse;
    auto angles = target.flight.angles;
    target.flight.rotationRemaining = {angles.alpha, angles.beta, angles.gamma};
    Vec3 lever =
        transformByColumns(shot->instance->position - target.instance->position, target.instance->rotation);
    Vec3 torque = cross(transformByRows(impulse, target.instance->rotation), lever);
    sector::setRotationSpeeds(target,
                              target.flight.rotationSpeed + Vec3{torque.y, torque.x, sub(0, torque.z)});
    if (!target.parent) {
        return;
    }
    for (auto* object : target.parent->children[unsigned(types::MainType::Ship)]) {
        if (object == &target || !object->instance || (object->flags2 & SectorObject::IgnoreImpactImpulse) ||
            (object->flags & SectorObject::PlayerObject) || sector::isBigShip(*object, data_.objects)) {
            continue;
        }
        Vec3 delta = object->instance->position - shot->instance->position;
        int dist = length(delta);
        if (dist >= 600000) {
            continue;
        }
        Word magnitude = speed / 8;
        if (dist > 0) {
            magnitude = add(mulDiv(sub(speed / 16, magnitude), dist - 300000, 600000),
                            add(speed / 16, magnitude) / 2);
        }
        object->flight.glide = object->flight.glide + scale(normalize(delta), magnitude);
    }
}

void EffectSystem::finishWreck(Effect& e) {
    if (!e.storyObject) {
        return;
    }
    for (auto* object : {e.owner, e.source}) {
        if (object) {
            if (object->instance) {
                hideWreck(*object->instance);
                object->instanceFlags = object->instance->flags;
            }
            object->flags |= 0x400;
        }
    }
    // SA_RunCreateWreck. Linux 0x080f1f40 | Windows inlined into EO_UpdateEffectElements
    if (callStory) {
        callStory(e.storyObject, "CreateWreck");
    }
}

// EO_UpdateEffectElements. Linux 0x081550d0 | Windows 0x00415490
bool EffectSystem::update(Effect& e) {
    if (!e.owner || !e.owner->instance) {
        return false;
    }
    auto& owner = *e.owner;
    auto& root = *owner.instance;
    bool brokeUp = false;
    int fadeBodyAt = -1;
    for (std::size_t index = 0; index < e.elements.size(); ++index) {
        auto& el = e.elements[index];
        const auto& d = e.definition->elements[index];
        auto& n = el.node;
        Word elapsed = sub(sub(now_, e.startTime), d.timeOffset);
        auto* lt = (d.flags & ElementFlag::Light) && d.resource >= 0 &&
                           std::size_t(d.resource) < data_.rendering.lights.size()
                       ? &data_.rendering.lights[d.resource]
                       : nullptr;
        if (el.state == ElementState::Pending && !n && elapsed >= 0) {
            if (d.flags & ElementFlag::Distant) {
                el.state = ElementState::Finished;
                continue;
            }
            if (d.flags & ElementFlag::HullDamage) {
                if (world_.combat.shield(owner) >= 100) {
                    continue;
                }
                constexpr int kHullSounds[]{903, 904, 1200, 1201, 1202};
                playLocal(kHullSounds[data_.random.X_RandomBounded(5)], n);
            }
            el.sizeVariation = (d.flags & ElementFlag::RandomSize) && d.maxSize > d.minSize
                                   ? data_.random.X_LongRandom(sub(d.maxSize, d.minSize))
                                   : 0;
            if (d.flags & ElementFlag::Cut) {
                n = data_.graph.createInstance();
                n->flags |= d.instanceFlags;
                n->position = root.position;
                n->bodyId = -1;
                data_.graph.setSize(*n, add(el.sizeVariation, d.minSize));
                orient(*n, e, d, data_.random);
                n->name.overwrite({});
                configureCut(e, el, d, *n);
                if (root.scene) {
                    data_.graph.attach(*n, *root.scene);
                }
            } else if (d.flags & ElementFlag::Light) {
                n = data_.graph.createLight();
                if (lt && lt->type) {
                    n->lightAttenuation = {kFixedOne, 0, 8 * kFixedOne};
                    n->lightRange = lt->lightRange > 0 ? lt->lightRange : 10000;
                    data_.graph.jobs.setLightColor(*n, {lt->red, lt->green, lt->blue});
                    if (lt->type == 1) {
                        n->flags |= engine3d::InstanceFlag::DirectionalLight;
                    } else if (lt->type == 2) {
                        n->flags |= engine3d::InstanceFlag::PointLight;
                    } else if (lt->type == 3) {
                        n->flags |= engine3d::InstanceFlag::SpotLight;
                    }
                    if (lt->shadowRange > 0) {
                        n->flags |= engine3d::InstanceFlag::CastShadows;
                        n->shadowRange = lt->shadowRange;
                    }
                    if (lt->bumpMaps > 0) {
                        n->flags |= engine3d::InstanceFlag::BumpMappedLight;
                    }
                    if (root.scene) {
                        data_.graph.attach(*n, *root.scene);
                    }
                    n->name.overwrite({});
                    n->flags2 |= 0x40000000;
                }
            } else if (d.flags & ElementFlag::Breakup) {
                if (e.source) {
                    brokeUp = breakupObject(*e.source);
                    e.source = nullptr;
                }
                el.state = ElementState::Finished;
            } else {
                n = data_.graph.createInstance();
                n->flags |= d.instanceFlags;
                if (d.resource > 0) {
                    data_.graph.setBody(*n, d.resource);
                    if (auto* body = data_.bodies.load(n->bodyId)) {
                        body->flags |= ModelBody::RetainRenderGeometry;
                    }
                    data_.graph.setSize(*n, (d.flags & ElementFlag::RelativeSize)
                                                ? owner.radius
                                                : add(el.sizeVariation, d.minSize));
                    orient(*n, e, d, data_.random);
                }
                n->name.overwrite({});
                if (root.scene) {
                    data_.graph.attach(*n, *root.scene);
                }
            }
            if (n) {
                el.state = ElementState::Active;
                if (d.flags & ElementFlag::Lensflare) {
                    n->flags |= engine3d::InstanceFlag::LensflareSource;
                    n->lensflareType = d.flareOrParticle;
                    data_.graph.jobs.setLightColor(*n, {255, 255, 255});
                    n->lensflareAttenuation = d.attenuation;
                }
            }
            if (d.flags & ElementFlag::Push) {
                pushObjects(e);
                el.state = ElementState::Active;
            }
        }

        if (n) {
            elapsed = sub(sub(now_, e.startTime), d.timeOffset);
            Vec3 offset = (d.flags & ElementFlag::RelativeSize) ? scale(d.offset, owner.radius) : d.offset;
            n->position = root.position + transformByColumns(e.position + offset, root.rotation);
            if (d.flags & ElementFlag::BulletRotation) {
                n->rotation = e.sourceRotation;
            } else if (!(n->flags & engine3d::InstanceFlag::UseCameraRotation)) {
                multiply(e.rotation, root.rotation, n->rotation);
            }
            Word size = add(el.sizeVariation, d.minSize);
            Word range = sub(d.maxSize, d.minSize);
            if (d.flags & ElementFlag::SpeedDependent) {
                int half = fixedMul(sector::tunedTopSpeed(data_.objects, owner), d.halfSpeed);
                int sum = add(half, engine3d::wrappingAbs(owner.flight.speed));
                size = add(el.sizeVariation, d.maxSize);
                if (half > 0 && sum && !(d.flags & ElementFlag::Light)) {
                    size = sub(size, mulDiv(range, half, sum));
                } else if (half > 0 && sum && lt && lt->type) {
                    auto color = [&](std::uint16_t c) { return sub(c, mulDiv(c, half, sum)); };
                    data_.graph.jobs.setLightColor(*n, {color(lt->red), color(lt->green), color(lt->blue)});
                }
            } else if (d.flags & (ElementFlag::GrowAndShrink | ElementFlag::Grow)) {
                bool pulse = d.flags & ElementFlag::GrowAndShrink;
                Word k;
                if (pulse) {
                    int phase = d.duration
                                    ? std::clamp(sub(mulDiv(2 * kFixedOne, elapsed, d.duration), kFixedOne),
                                                 -kFixedOne, kFixedOne)
                                    : 0;
                    k = fixedMul(phase, phase);
                    size = std::max(size, sub(add(el.sizeVariation, d.maxSize), fixedMul(range, k)));
                } else {
                    k = d.duration
                            ? (elapsed > d.duration ? kFixedOne
                                                    : std::clamp(fixedDiv(elapsed, d.duration), 0, kFixedOne))
                            : 0;
                    size = add(size, fixedMul(range, k));
                }
                if (d.flags & ElementFlag::Light) {
                    size = 0;
                    if (lt && lt->type) {
                        auto color = [&](std::uint16_t c) { return sub(c, fixedMul(c, k)); };
                        data_.graph.jobs.setLightColor(*n,
                                                       {color(lt->red), color(lt->green), color(lt->blue)});
                    }
                }
            }
            if (d.flags & ElementFlag::NoZTest) {
                n->flags2 |= 0x18;
            }
            if (d.sizeVariation != 0 && d.sizeVariation < kFixedOne) {
                size = fixedMul(size, sub(kFixedOne, data_.random.X_LongRandom(d.sizeVariation)));
            }
            data_.graph.setSize(*n,
                                (d.flags & ElementFlag::RelativeSize) ? fixedMul(owner.radius, size) : size);
            if ((d.flags & (ElementFlag::FadeOut | ElementFlag::Propagate)) == ElementFlag::FadeOut) {
                Word fraction = d.duration ? std::max(0, fixedDiv(elapsed, d.duration)) : 0;
                Word alpha = std::max(1, sub(254, fixedMul(fraction, 255)));
                n->alphaOverride = alpha;
                for (auto* child : n->children) {
                    child->alphaOverride = alpha;
                }
            }
            if (n->flags & engine3d::InstanceFlag::LensflareSource) {
                data_.graph.jobs.setLightColor(*n, {255, 255, 255});
            }
            if (d.flags & (ElementFlag::Cut | ElementFlag::Debris | ElementFlag::DebrisMap)) {
                bool running = false;
                auto children = n->children;
                for (auto* child : children) {
                    if (JobFlag::running(child->jobFlags)) {
                        running = true;
                    } else if (!(d.flags & ElementFlag::CutKeepBody)) {
                        data_.graph.destroy(*child);
                    }
                }
                if (!running) {
                    // SA_RunCreateDebris. Linux 0x080f1e00 | Windows inlined into EO_UpdateEffectElements
                    if ((d.flags & (ElementFlag::Debris | ElementFlag::DebrisMap)) && e.storyObject &&
                        callStory) {
                        callStory(e.storyObject, "CreateDebris");
                    }
                    if (d.flags & ElementFlag::Wreck) {
                        finishWreck(e);
                    }
                    data_.graph.destroy(*n);
                    n = nullptr;
                    if (!(d.flags & ElementFlag::ParticleGenerator)) {
                        el.state = ElementState::Finished;
                    }
                }
            }
            if (n && (d.flags & ElementFlag::Timeout) && elapsed >= d.duration) {
                if (d.flags & ElementFlag::ParticleGenerator) {
                    particles.remove(owner, d.flareOrParticle);
                }
                if (d.flags & ElementFlag::Wreck) {
                    finishWreck(e);
                }
                data_.graph.destroy(*n);
                n = nullptr;
                el.state = ElementState::Finished;
            }
        }
        if (d.flags & ElementFlag::FadeOutBody) {
            fadeBodyAt = d.timeOffset;
        }
    }
    if (owner.type == types::MainType::ExplosionBody) {
        if (fadeBodyAt >= 0) {
            int age = sub(sub(now_, e.startTime), fadeBodyAt);
            root.alphaOverride = age <= 0      ? 255
                                 : age >= 1000 ? 1
                                               : add(mulDiv(-254, 2 * age - 1000, 2000), 128);
        }
        if (root.alphaOverride == 255) {
            root.alphaOverride = 0;
        }
        owner.alphaOverride = root.alphaOverride;
    }
    return brokeUp;
}
} // namespace x3fl::effects
