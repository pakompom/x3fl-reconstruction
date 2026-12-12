#include "../types/ego_reader.hpp"
#include "cut_scene.hpp"
#include "load_workspace.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace x3fl::engine3d {
namespace {
enum StateFlag : std::uint32_t {
    AxisRotation = 0x2,
    LookAt = 0x8,
    SkipPosition = 0x10,
    SkipRotation = 0x20,
    SkipTarget = 0x40,
    RotationPrepared = 0x4,
    HasColor = 0x200,
    SkipColor = 0x400,
    HasFocus = 0x800,
    SkipFocus = 0x1000,
    AbsoluteRotation = 0x2000,
    PositionSpline = 0x4000,
    RotationSpline = 0x8000
};

Vec3 integerVector(types::EgoReader& in) {
    return {in.integer(), in.integer(), in.integer()};
}

Vec3 fixedVector(types::EgoReader& in) {
    return {in.fixed(), in.fixed(), in.fixed()};
}

SplineParameters parameters(types::EgoReader& in) {
    return {in.fixed(), in.fixed(), in.fixed(), in.fixed(), in.fixed()};
}

Word weight(Word tension, Word continuityFactor, Word biasFactor) {
    return fixedMul(fixedMul(sub(kFixedOne, tension), continuityFactor), biasFactor);
}

// Linux 0x0808d3c0 | Windows 0x004abb60
void interiorTangents(const PositionKey& first, PositionKey& mid, const PositionKey& last) {
    const auto& s = mid.spline;
    const auto before = mid.position - first.position;
    const auto after = last.position - mid.position;
    const auto duration = sub(last.time, first.time);
    auto weighted = [&](Word continuitySign, Word timePart) {
        const auto from = weight(s.tension, add(kFixedOne, continuitySign), add(kFixedOne, s.bias));
        const auto to = weight(s.tension, sub(kFixedOne, continuitySign), sub(kFixedOne, s.bias));
        return scale(scale(before, from) + scale(after, to), fixedDiv(timePart, duration));
    };
    mid.incoming = weighted(sub(0, s.continuity), sub(mid.time, first.time));
    mid.outgoing = weighted(s.continuity, sub(last.time, mid.time));
}

Vec3 endTangent(Vec3 span, Vec3 nearest, Word interval, Word fullInterval, Word tension) {
    Word time = fixedDiv(interval, add(fullInterval, fullInterval));
    auto half = scale(span, kFixedOne / 2);
    // ORIGINAL_BEHAVIOR: Endpoint tension applies to the time correction only.
    return half + scale(nearest - half, kFixedOne + kFixedOne / 2) +
           scale(scale(span, sub(kFixedOne / 4, time)), sub(kFixedOne, tension));
}

// Linux 0x0808d6b0 | Windows 0x004abf20
void firstTangent(PositionKey& a, const PositionKey& b, const PositionKey& c) {
    a.outgoing = endTangent(c.position - a.position, b.position - a.position, sub(b.time, a.time),
                            sub(c.time, a.time), a.spline.tension);
}

// Linux 0x0808d890 | Windows 0x004ac120
void lastTangent(const PositionKey& a, const PositionKey& b, PositionKey& c) {
    c.incoming = endTangent(c.position - a.position, c.position - b.position, sub(c.time, b.time),
                            sub(c.time, a.time), c.spline.tension);
}

// Linux 0x08097920, 0x080979a0, inlined in 0x0808abd0 | Windows 0x004b3250, 0x004b32c0, 0x004b3320
template <typename Key> std::size_t keyAt(std::span<const Key> keys, Word time) {
    if (keys.empty()) {
        throw std::out_of_range("empty motion track");
    }
    std::size_t begin = 0;
    std::size_t end = keys.size() - 1;
    if (time >= keys[end].time) {
        return end;
    }
    if (time <= keys[0].time) {
        return 0;
    }
    while (end - begin > 1) {
        auto mid = begin + (end - begin) / 2;
        if (keys[mid].time > time) {
            end = mid;
        } else {
            begin = mid;
        }
    }
    return begin;
}

Vec3 axisLog(const RotationKey& key) {
    auto rotation = key.axisAngle;
#ifndef _WIN32
    // ORIGINAL_BEHAVIOR: [port] Linux reads the next Euler key through the axis-angle union.
    // On Windows the axis starts past all three Euler angles.
    if (!(key.flags & AxisRotation)) {
        rotation = {key.euler.alpha, {key.euler.beta, key.euler.gamma, 0}};
    }
#endif
    const float angle = static_cast<float>(rotation.angle) / kFixedOne;
    float halfRadians = static_cast<float>(double(angle) * std::numbers::pi_v<float>);
    // ORIGINAL_BEHAVIOR: Only positive half-turns wrap here. Negative angles are left alone.
    if (halfRadians >= std::numbers::pi_v<float> / 2) {
        halfRadians -= std::numbers::pi_v<float>;
    }
    return scale(rotation.axis, truncateToWord(halfRadians * kFixedOne));
}

Quaternion expTangent(Vec3 log) {
    float radians = static_cast<float>(length(log)) / kFixedOne;
    float sine = std::sin(radians);
#ifdef _WIN32
    Word cosine = truncateToWord(std::cos(radians) * kFixedOne);
#else
    Word cosine = truncateToWord(std::cos(double(radians)) * kFixedOne);
#endif
    if (std::abs(sine) >= 0.001) {
        log = scaleRatio(log, truncateToWord(sine * kFixedOne), truncateToWord(radians * kFixedOne));
    }
    return {cosine, log.x, log.y, log.z};
}

Vec3 halfSum(Vec3 a, Vec3 b) {
    Vec3 sum = a + b;
    return {sum.x / 2, sum.y / 2, sum.z / 2};
}

Word adjustedInterval(Word ratio, Word continuity) {
    return sub(add(ratio, continuity), fixedMul(ratio, continuity));
}

// Linux inlined in 0x0808abd0 | Windows 0x00482a10
Word clampedTime(Word a, Word b, Word elapsed, Word duration) {
    Word mid = add(a, b) / 2;
    if (!duration) {
        return mid;
    }
    if (elapsed <= 0) {
        return a;
    }
    if (elapsed >= duration) {
        return b;
    }
    // ORIGINAL_BEHAVIOR: Interpolation is centered at the truncated integer midpoint.
    if (elapsed < kFixedOne && duration < kFixedOne) {
        return add(mid, mulDiv(sub(b, a), sub(2 * elapsed, duration), 2 * duration));
    }
    return add(mid, mulDiv(sub(b, a), sub(elapsed, duration / 2), duration));
}

template <typename Key, typename Visit>
void visitTrack(const system::NativeVector<Key, 4>& keys, Word time, Visit visit) {
    if (keys.empty()) {
        return;
    }
    auto i = keyAt(std::span<const Key>{keys}, time);
    const Key* next = i + 1 < keys.size() ? &keys[i + 1] : nullptr;
    visit(i, keys[i], next);
}
} // namespace

// Linux 0x0808e310 | Windows 0x004acc60
template <class Tracks>
static bool decodePathState(types::EgoReader& in, std::uint32_t flags, Word& time, Tracks& path,
                            Diagnostic report) {
    auto append = [&](auto& track, const auto& key) {
        track.push_back(key);
        // ORIGINAL_BEHAVIOR: The 20,000th key is stored, then the whole cut is rejected.
        if (track.size() < 20000) {
            return true;
        }
        if (report) {
            report("J3D_LoadCutKey: maximum number of path states reached");
        }
        in.setError();
        return false;
    };
    if (!(flags & SkipPosition)) {
        PositionKey key{time, flags, {}, integerVector(in)};
        if (flags & PositionSpline) {
            key.spline = parameters(in);
        }
        if (!append(path.position, key)) {
            return false;
        }
    }
    if (flags & LookAt) {
        if (!(flags & SkipTarget) && !append(path.target, PositionKey{time, flags, {}, integerVector(in)})) {
            return false;
        }
        if (!(flags & SkipRotation) && !append(path.roll, ScalarKey{time, flags, sub(0, in.fixed())})) {
            return false;
        }
    } else if (flags & AxisRotation) {
        RotationKey key{time, flags, {}};
        if (flags & SkipRotation) {
            // ORIGINAL_BEHAVIOR: An omitted axis rotation creates a zero-angle negative-X key and clears the skip flag.
            flags &= ~SkipRotation;
            key.flags = flags;
            key.axisAngle.axis.x = -kFixedOne;
        } else {
            key.axisAngle.angle = in.fixed();
            key.axisAngle.axis = Vec3{} - fixedVector(in);
            if (flags & RotationSpline) {
                key.spline = parameters(in);
            }
        }
        if (!append(path.rotation, key)) {
            return false;
        }
    } else if (!(flags & (SkipRotation | HasColor))) {
        RotationKey key{time, flags, {}};
        key.euler = {in.fixed(), in.fixed(), in.fixed()};
        if (!append(path.rotation, key)) {
            return false;
        }
    }
    if ((flags & HasColor) && !(flags & SkipColor)) {
        if (!append(path.color, ColorKey{time, flags, fixedVector(in)})) {
            return false;
        }
    }
    if ((flags & HasFocus) && !(flags & SkipFocus)) {
        if (!append(path.focus, ScalarKey{time, flags, fixedDiv(in.fixed(), 411774)})) {
            return false;
        }
    }

    Word duration = in.integer();
    // ORIGINAL_BEHAVIOR: Zero and values below -1 produce a diagnostic but still advance the running time.
    if ((duration < -1 || !duration) && report) {
        report("J3D_LoadCutKey: invalid key duration");
    }
    time = add(time, duration);
    (void)in.integer(); // Exporter's next-state field is consumed and ignored.
    return !in.failed();
}

bool readPathState(types::EgoReader& in, std::uint32_t flags, Word& time, MotionPath& path,
                   Diagnostic report) {
    return decodePathState(in, flags, time, path, report);
}

bool readPathState(types::EgoReader& in, std::uint32_t flags, Word& time, CutLoadWorkspace& path,
                   Diagnostic report) {
    return decodePathState(in, flags, time, path, report);
}

// Linux 0x0808da70 | Windows 0x004ac310
void preparePositionKeys(std::span<PositionKey> keys) {
    if (keys.empty()) {
        return; // Safe replacement for the original writes through keys[0] and keys[-1].
    }
    keys.front().incoming = {};
    keys.back().outgoing = {};
    if (keys.size() == 2) {
        Vec3 delta = keys[1].position - keys[0].position;
        keys[0].outgoing = scale(delta, sub(kFixedOne, keys[0].spline.tension));
        keys[1].incoming = scale(delta, sub(kFixedOne, keys[1].spline.tension));
    } else if (keys.size() > 2) {
        for (std::size_t i = 1; i + 1 < keys.size(); ++i) {
            interiorTangents(keys[i - 1], keys[i], keys[i + 1]);
        }
        firstTangent(keys[0], keys[1], keys[2]);
        auto n = keys.size();
        lastTangent(keys[n - 3], keys[n - 2], keys[n - 1]);
    }
}

// Linux 0x0808d2b0 | Windows 0x004abac0
void prepareRotationKeys(std::span<RotationKey> keys, Diagnostic report) {
    Quaternion previous{kFixedOne, 0, 0, 0};
    for (auto& key : keys) {
        if ((key.flags & (AxisRotation | RotationPrepared | SkipRotation)) == AxisRotation) {
            auto rotation = fromAxisAngle(key.axisAngle);
            previous = (key.flags & AbsoluteRotation) ? rotation : multiplyUnit(previous, rotation, report);
            key.quaternion = previous;
        }
        key.flags |= RotationPrepared;
    }
}

// Linux 0x08091730 | Windows 0x004af750
void setCutPosition(Cut& cut, Vec3 position) {
    cut.position = position;
    if (!(cut.flags & 1)) {
        cut.flags |= 1;
        fromEuler(cut.rotation, {});
    }
}

// Linux 0x08089e00 | Windows 0x004a8fb0
Word lastKeyTime(const MotionPath& path) {
    auto last = [](const auto& keys) { return keys.empty() ? 0 : keys.back().time; };
    return std::max({0, last(path.position), last(path.rotation), last(path.target), last(path.roll),
                     last(path.color), last(path.focus)});
}

// Linux 0x08089ea0 | Windows 0x004a9050
Word easeTime(Word t, Word from, Word to) {
    Word total = add(from, to);
    if (!total) {
        return t;
    }
    if (total > kFixedOne) {
        from = fixedDiv(from, total);
        to = fixedDiv(to, total);
    }
    Word gain = fixedDiv(kFixedOne, sub(sub(2 * kFixedOne, from), to));
    if (t < from) {
        return mulDiv(gain, fixedMul(t, t), from);
    }
    if (t < sub(kFixedOne, to)) {
        return fixedMul(gain, sub(add(t, t), from));
    }
    Word left = sub(kFixedOne, t);
    return sub(kFixedOne, mulDiv(gain, fixedMul(left, left), to));
}

// Linux 0x08089fb0 | Windows 0x004a91a0
Vec3 interpolatePosition(const PositionKey& a, const PositionKey& b, Word time) {
    Word t = fixedDiv(sub(time, a.time), sub(b.time, a.time));
    if (!(a.flags & PositionSpline)) {
        return scale(a.position, sub(kFixedOne, t)) + scale(b.position, t);
    }
    t = easeTime(t, a.spline.easeFrom, b.spline.easeTo);
    return hermite(a.position, b.position, a.outgoing, b.incoming, t).position;
}

// Linux 0x0808a210 | Windows 0x004a9450
Quaternion interpolateRotation(std::span<const RotationKey> keys, std::size_t i, Word time,
                               Diagnostic report) {
    if (i >= keys.size() || keys.size() - i < 2) {
        throw std::out_of_range("rotation key interval");
    }
    const auto& a = keys[i];
    const auto& b = keys[i + 1];
    // ORIGINAL_BEHAVIOR: Negative times clamp to zero, not to the first key's time.
    if (time < 0) {
        if (report) {
            report("J3D_InterpolateRot: negative time");
        }
        time = 0;
    }
    if (time > b.time) {
        if (report) {
            report("J3D_InterpolateRot: time after interval");
        }
        time = b.time;
    }
    Word t = fixedDiv(sub(time, a.time), sub(b.time, a.time));
    if (!((a.flags | b.flags) & RotationSpline)) {
        return slerp(a.quaternion, b.quaternion, t);
    }

    const Vec3 segment = axisLog(b);
    Vec3 before = segment;
    Vec3 after = segment;
    Word gainA = kFixedOne;
    Word gainB = kFixedOne;
    if (i > 0) {
        const auto& prev = keys[i - 1];
        before = axisLog(a);
        Word ratio = mulDiv(2 * kFixedOne, sub(a.time, prev.time), sub(b.time, prev.time));
        gainA = adjustedInterval(sub(2 * kFixedOne, ratio), a.spline.continuity);
    }
    if (i + 2 < keys.size()) {
        const auto& next = keys[i + 2];
        after = axisLog(next);
        auto ratio = mulDiv(2 * kFixedOne, sub(b.time, a.time), sub(next.time, a.time));
        gainB = adjustedInterval(ratio, b.spline.continuity);
    }
    const auto& left = a.spline;
    const auto& right = b.spline;
    auto tangentWeight = [](const SplineParameters& s, int cSign, int bSign, Word gain) {
        Word c = cSign > 0 ? add(kFixedOne, s.continuity) : sub(kFixedOne, s.continuity);
        Word b = bSign > 0 ? add(kFixedOne, s.bias) : sub(kFixedOne, s.bias);
        return fixedMul(weight(s.tension, c, b) / 2, gain);
    };
    auto logA = halfSum(scale(before, tangentWeight(left, 1, 1, gainA)),
                        scale(segment, sub(tangentWeight(left, -1, -1, gainA), kFixedOne)));
    auto logB = halfSum(scale(segment, sub(kFixedOne, tangentWeight(right, -1, 1, gainB))),
                        scale(after, sub(0, tangentWeight(right, 1, -1, gainB))));
    auto controlA = multiplyUnit(a.quaternion, expTangent(logA), report);
    auto controlB = multiplyUnit(b.quaternion, expTangent(logB), report);
    t = easeTime(t, a.spline.easeFrom, b.spline.easeTo);
    Word blend = fixedMul(t, sub(kFixedOne, t));
    return slerp(slerp(a.quaternion, b.quaternion, t), slerp(controlA, controlB, t), add(blend, blend));
}

// Linux 0x0808abd0 (track evaluation branches) | Windows 0x004a9dc0
MotionSample sampleTracks(const MotionPath& path, Word time, Diagnostic report) {
    MotionSample out;
    visitTrack(path.position, time, [&](auto, const auto& key, const auto* next) {
        out.position = !next || time == key.time ? key.position : interpolatePosition(key, *next, time);
        out.velocity = Vec3{};
        if (next) {
            Word dt = sub(next->time, key.time);
            auto delta = next->position - key.position;
            auto speed = [&](Word d) {
                // ORIGINAL_BEHAVIOR: The denominator gets a 10 ms bias even on an exact key.
                auto absDelta = d < 0 ? sub(0, d) : d;
                return dt > 1000 || wrap(2147483LL * dt) > absDelta ? mulDiv(d, 1000, add(dt, 10)) : 0;
            };
            out.velocity = Vec3{speed(delta.x), speed(delta.y), speed(delta.z)};
        }
    });
    visitTrack(path.target, time, [&](auto, const auto& key, const auto* next) {
        out.target = !next || time == key.time ? key.position : interpolatePosition(key, *next, time);
    });
    visitTrack(path.rotation, time, [&](auto i, const RotationKey& key, const RotationKey* next) {
        Basis m;
        if (next && time != key.time && ((key.flags | next->flags) & AxisRotation)) {
            out.quaternion = interpolateRotation(path.rotation, i, time, report);
            fromQuaternion(m, *out.quaternion);
        } else if (key.flags & AxisRotation) {
            out.quaternion = key.quaternion;
            fromQuaternion(m, key.quaternion);
        } else {
            Euler e = key.euler;
            if (next && time != key.time) {
                Word dt = sub(next->time, key.time);
                Word elapsed = sub(time, key.time);
                e.alpha = clampedTime(e.alpha, next->euler.alpha, elapsed, dt);
                e.beta = clampedTime(e.beta, next->euler.beta, elapsed, dt);
                e.gamma = clampedTime(e.gamma, next->euler.gamma, elapsed, dt);
            }
            out.euler =
                Euler{static_cast<Angle>(e.alpha), static_cast<Angle>(e.beta), static_cast<Angle>(e.gamma)};
            fromEuler(m, e);
        }
        out.orientation = m;
    });
    visitTrack(path.roll, time, [&](auto, const ScalarKey& key, const ScalarKey* next) {
        Word roll = key.value;
        if (next && time != key.time) {
            Word delta = static_cast<Angle>(sub(next->value, roll));
            if (delta > 32768) {
                delta -= kFixedOne;
            }
            roll = clampedTime(roll, add(roll, delta), sub(time, key.time), sub(next->time, key.time));
        }
        out.roll = static_cast<Angle>(roll);
    });
    visitTrack(path.color, time, [&](auto, const ColorKey& key, const ColorKey* next) {
        auto rgb = key.rgb;
        if (next && time != key.time) {
            auto channel = [&](Word a, Word b) {
                return clampedTime(a, b, sub(time, key.time), sub(next->time, key.time));
            };
            rgb = {channel(rgb.x, next->rgb.x), channel(rgb.y, next->rgb.y), channel(rgb.z, next->rgb.z)};
        }
        auto color = scale(rgb, 255);
        out.lightColor = Vec3{static_cast<std::int16_t>(color.x), static_cast<std::int16_t>(color.y),
                              static_cast<std::int16_t>(color.z)};
    });
    visitTrack(path.focus, time, [&](auto, const ScalarKey& key, const ScalarKey* next) {
        out.focus = next && time != key.time
                        ? clampedTime(key.value, next->value, sub(time, key.time), sub(next->time, key.time))
                        : key.value;
    });
    return out;
}
} // namespace x3fl::engine3d
