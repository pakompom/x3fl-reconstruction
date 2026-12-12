#include "particles.hpp"

#include "game/data.hpp"
#include "sector/flight/flight.hpp"

#include <algorithm>

namespace x3fl::effects {
using namespace engine3d;

namespace {

// X_MatrixToQuaternion. Linux 0x080c9540 | Windows 0x0050fbd0
Quaternion orientation(const Basis& m) {
    const auto& r = m.rows[0];
    const auto& u = m.rows[1];
    const auto& f = m.rows[2];
    int trace = add(add(r[0], u[1]), add(f[2], kFixedOne));
    int w = wrap(integerSquareRoot(trace, trace) << 8) >> 1;
    Vec3 skew{sub(f[1], u[2]), sub(r[2], f[0]), sub(u[0], r[1])};
    Vec3 sums;
    int sign;
    if (r[0] >= u[1] && r[0] >= f[2]) {
        sums = {add(sub(sub(r[0], u[1]), f[2]), kFixedOne), add(r[1], u[0]), add(f[0], r[2])};
        sign = skew.x;
    } else if (f[2] <= u[1]) {
        sums = {add(u[0], r[1]), add(sub(sub(u[1], r[0]), f[2]), kFixedOne), add(u[2], f[1])};
        sign = skew.y;
    } else {
        sums = {add(r[2], f[0]), add(f[1], u[2]), add(sub(sub(f[2], r[0]), u[1]), kFixedOne)};
        sign = skew.z;
    }
    Vec3 axis = sign < 0 ? skew - sums : skew + sums;
    if (!(axis.x || axis.y || axis.z)) {
        return {kFixedOne, 0, 0, 0};
    }
    int magnitude = wrap(integerSquareRoot(sub(kFixedOne, trace / 4), add(trace, 3)) << 8);
    axis = normalizeTo(axis, magnitude);
    return {w, axis.x, axis.y, axis.z};
}

Word interpolateSpeed(Word lo, Word hi, Word speed) {
    if (speed <= 0) {
        return lo;
    }
    if (speed >= kFixedOne) {
        return hi;
    }
    return add(add(hi, lo) / 2, mulDiv(sub(hi, lo), sub(speed, kFixedOne / 2), kFixedOne));
}
}

// EO_FindParticleEmitter / EO_FindOrCreateParticleEmitter. Linux 0x08152a30 / 0x081527f0 | Windows 0x00413640
void Particles::attach(sector::SectorObject& owner, int attachment, int type, Vec3 pos, int now) {
    if (auto it = std::ranges::find_if(
            systems_, [&](auto& s) { return s.owner == &owner && s.attachment == attachment; });
        it != systems_.end()) {
        // ORIGINAL_BEHAVIOR: A reused attachment updates only its position, even when its particle type differs.
        it->local = pos;
        return;
    }
    if (!owner.instance || type < 0 || std::size_t(type) >= data_.rendering.particles.size()) {
        return;
    }
    auto& sys = systems_.emplace_back();
    sys.owner = &owner;
    sys.attachment = attachment;
    sys.type = type;
    sys.local = pos;
    sys.lastUpdate = now;
    sys.previousPosition = owner.instance->position;
    sys.previousOrientation = orientation(owner.instance->rotation);
    int top = sector::tunedTopSpeed(data_.objects, owner);
    sys.relativeSpeed = top ? fixedDiv(owner.flight.speed, top) : 0;
    sys.id = registry_.allocateKey(&sys);
    setType(sys, type, now);
}

// Linux 0x08157400 / 0x081550d0 | Windows 0x00417600 / 0x00415490
void Particles::remove(sector::SectorObject& owner, int temporaryType) {
    systems_.remove_if([&](auto& s) {
        if (s.owner != &owner || (temporaryType >= 0 && s.attachment < kFirstTemporaryAttachment)) {
            return false;
        }
        // ORIGINAL_BUG: A timed-out generator unlinks every temporary attachment of this owner.
        // A different particle type loses the EO link but remains in B3D's system list and ID table.
        if (temporaryType >= 0 && s.type != temporaryType) {
            s.owner = nullptr;
            return false;
        }
        registry_.remove(s.id);
        return true;
    });
}

// EO_ClearParticleEmitters. Linux 0x08152a70 | Windows inlined in EO_ClearAllEffects (0x004178f0)
void Particles::clearEmitters() {
    // ORIGINAL_DEVIATION: Retail leaves dangling pointers in occupied ID slots. Null entries keep the allocation order.
    systems_.remove_if([&](auto& s) {
        if (!s.owner) {
            return false;
        }
        registry_.add(s.id, nullptr);
        return true;
    });
}

// EO_MoveExplObjects emitter pass. Linux 0x08156d00 | Windows 0x00416f40
void Particles::emit(int now) {
    for (auto& s : systems_) {
        if (!s.owner || !s.owner->instance) {
            continue;
        }
        auto& owner = *s.owner;
        auto& instance = *owner.instance;
        int top = sector::tunedTopSpeed(data_.objects, owner);
        s.relativeSpeed = top ? fixedDiv(owner.flight.speed, top) : 0;
        s.scene = instance.scene;
        auto rates = owner.flight.rotationSpeed;
        int angular = fixedMul(add(add(engine3d::wrappingAbs(rates.x), engine3d::wrappingAbs(rates.y)),
                                   engine3d::wrappingAbs(rates.z)),
                               wrap(6LL * owner.radius));
        emit(s, now, instance.position, orientation(instance.rotation), instance.velocity, owner.flight.speed,
             angular);
    }
}

Particles::System* Particles::find(int id) const {
    auto entry = registry_.find(id);
    return entry ? *entry : nullptr;
}

// B3D_ReplayFrame RPGE allocation. Linux 0x0806d790 | Windows 0x0048fa90
Particles::System& Particles::createReplaySystem(int recordedId, int now) {
    auto& sys = systems_.emplace_back();
    // ORIGINAL_BUG: Particle generators keep the recorded ID even when another live generator has that key.
    sys.id = recordedId;
    sys.lastUpdate = now;
    setIdentity(sys.localRotation);
    sys.previousOrientation = orientation(sys.localRotation);
    registry_.add(recordedId, &sys);
    return sys;
}

void Particles::setType(System& s, int type, int now) {
    s.type = type;
    s.emitters.clear();
    if (type < 0 || std::size_t(type) >= data_.rendering.particles.size()) {
        return;
    }
    s.emitters.resize(data_.rendering.particles[type].emitters.size());
    for (auto& e : s.emitters) {
        e.lastUpdate = now;
    }
}

// B3DB_EmitParticles. Linux 0x08061c10 | Windows 0x00484f40
void Particles::emit(System& s, int now, Vec3 position, Quaternion rot, Vec3 velocity, int linearSpeed,
                     int angular) {
    if (s.type < 0 || std::size_t(s.type) >= data_.rendering.particles.size()) {
        return;
    }
    int dt = sub(now, s.lastUpdate);
    if (std::uint32_t(dt) > 1000) {
        dt = 1000;
    }
    const auto& defs = data_.rendering.particles[s.type].emitters;
    for (std::size_t j = 0; s.scene && j < std::min(s.emitters.size(), defs.size()); ++j) {
        auto& e = s.emitters[j];
        auto& d = defs[j];
        int size = interpolateSpeed(d.minSize, d.maxSize, s.relativeSpeed);
        bool visible = std::ranges::any_of(s.scene->cameras, [&](auto* cam) {
            if (!(cam->cameraFlags & 0x4001)) {
                return false;
            }
            Vec3 offset = cam->position - position;
            return (std::max({engine3d::wrappingAbs(offset.x), engine3d::wrappingAbs(offset.y),
                              engine3d::wrappingAbs(offset.z)}) >>
                    10) < size;
        });
        if (!visible) {
            e.lastPosition = {};
            continue;
        }
        int speed = (d.flags & ParticleEmitter::PEDF_TRAIL)
                        ? 0
                        : interpolateSpeed(d.minSpeed, d.maxSpeed, s.relativeSpeed);
        int variation = d.variation ? sub(kFixedOne, data_.random.X_LongRandom(d.variation)) : kFixedOne;
        int travel = add(add(angular, speed), engine3d::wrappingAbs(linearSpeed));
        int timeForSize = travel ? mulDiv(size, 1000, travel) : fixedMul(size, 1000);
        int interval = fixedMul(variation, fixedMul(d.density, timeForSize));
        while (sub(now, e.lastUpdate) > interval) {
            // B3DB_AcquireParticle. Linux 0x08061880 | Windows inlined in 0x00484f40.
            if (active_.size() == ParticleBuffer::kPoolLimit) {
                // ORIGINAL_BEHAVIOR: Only the oldest particle can be recycled, once the advance pass has visited it.
                if (!active_.front().advanced) {
                    e.lastUpdate = now;
                    break;
                }
                active_.splice(active_.end(), active_, active_.begin());
                active_.back() = {};
            } else {
                active_.emplace_back();
            }
            auto& p = active_.back();
            const int next = add(e.lastUpdate, interval);
            e.lastUpdate = sub(next, s.lastUpdate) < 0 ? s.lastUpdate : next;
            p.lastUpdate = e.lastUpdate;
            p.expiry = add(add(p.lastUpdate, d.lifetime),
                           d.lifetimeVariation ? data_.random.X_LongRandom(d.lifetimeVariation) : 0);
            p.fade = d.fadeDuration ? d.fadeDuration : d.lifetime;
            p.texture = d.texture;
            p.uv = d.uv;
            p.flags = d.flags & (ParticleEmitter::PEDF_2D | ParticleEmitter::PEDF_TRAIL);
            p.size = size;
            p.rotationSpeed = d.rotationSpeed;
            p.randomRotation = d.randomRotationSpeed;
            p.scene = s.scene;
            Word t = dt ? fixedDiv(sub(p.lastUpdate, s.lastUpdate), dt) : 0;
            auto point = hermite(s.previousPosition, position, scaleRatio(s.previousVelocity, dt, 1000),
                                 scaleRatio(velocity, dt, 1000), t)
                             .position;
            Basis basis;
            fromQuaternion(basis, slerp(s.previousOrientation, rot, t));
            if (!(p.flags & ParticleEmitter::PEDF_TRAIL)) {
                std::array<int, 3> v{};
                // ORIGINAL_BEHAVIOR: The emitter draws independent horizontal/vertical spread for each Cartesian component.
                for (int i = 0; i < 3; ++i) {
                    v[i] = fixedMul(sub(0, basis.rows[2][i]), speed);
                    if (d.spreadX) {
                        v[i] = add(v[i], fixedMul(basis.rows[0][i],
                                                  sub(data_.random.X_LongRandom(add(d.spreadX, d.spreadX)),
                                                      d.spreadX)));
                    }
                    if (d.spreadY) {
                        v[i] = add(v[i], fixedMul(basis.rows[1][i],
                                                  sub(data_.random.X_LongRandom(add(d.spreadY, d.spreadY)),
                                                      d.spreadY)));
                    }
                }
                p.velocity = {v[0], v[1], v[2]};
                if (speed && (d.spreadX || d.spreadY)) {
                    p.velocity = normalizeTo(p.velocity, speed);
                }
            }
            p.position = point + transformByColumns(s.local, basis);
            if (p.flags & ParticleEmitter::PEDF_TRAIL) {
                p.trail =
                    (e.lastPosition.x || e.lastPosition.y || e.lastPosition.z) ? e.lastPosition : p.position;
                e.lastPosition = p.position;
            } else {
                p.angle = data_.random.X_LongRandom(kFixedOne);
            }
            if (p.flags & ParticleEmitter::PEDF_2D) {
                setIdentity(p.orientation);
            } else {
                p.orientation = basis;
            }
        }
    }
    s.lastUpdate = now;
    s.previousPosition = position;
    s.previousVelocity = velocity;
    s.previousOrientation = rot;
}

// B3DB_AdvanceParticles. Linux 0x080618f0 | Windows 0x00484c70
void Particles::advance(int now) {
    for (auto i = active_.begin(); i != active_.end();) {
        auto& p = *i;
        int remaining = sub(p.expiry, now);
        if (remaining <= 0) {
            i = active_.erase(i);
            continue;
        }
        int dt = sub(now, p.lastUpdate);
        Vec3 step = scaleRatio(p.velocity, dt, 1000);
        p.position = p.position + step;
        if (p.flags & ParticleEmitter::PEDF_TRAIL) {
            p.trail = p.trail + step;
            p.angle = 0;
        } else if (p.flags & ParticleEmitter::PEDF_2D) {
            p.angle = add(p.angle, mulDiv(p.rotationSpeed, dt, 1000));
            if (p.randomRotation) {
                p.angle = add(p.angle,
                              mulDiv(sub(data_.random.X_LongRandom(add(p.randomRotation, p.randomRotation)),
                                         p.randomRotation),
                                     dt, 1000));
            }
            p.angle = std::uint16_t(p.angle);
        }
        if (!p.fade) {
            p.opacity = 128;
        } else if (remaining >= p.fade) {
            p.opacity = 255;
        } else if (remaining <= 65535 && p.fade <= 65535) {
            p.opacity = add(mulDiv(254, sub(add(remaining, remaining), p.fade), add(p.fade, p.fade)), 128);
        } else {
            p.opacity = add(mulDiv(254, add(p.fade / -2, remaining), p.fade), 128);
        }
        p.lastUpdate = now;
        p.advanced = true;
        ++i;
    }
}

// B3DB_ReleaseSceneParticles. Linux 0x08097510 | Windows 0x00484ec0
void Particles::releaseScene(JobScene& scene) {
    active_.remove_if([&](auto& p) { return p.scene == &scene; });
    // ORIGINAL_DEVIATION: Retail leaves generators pointing to freed scenes. Clear their pointers on release.
    for (auto& s : systems_) {
        if (s.scene == &scene) {
            s.scene = nullptr;
        }
    }
    scene.flags &= ~2u;
}
} // namespace x3fl::effects
