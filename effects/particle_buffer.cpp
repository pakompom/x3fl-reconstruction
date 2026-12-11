#include "../game_data.hpp"
#include "particles.hpp"

#include <algorithm>

namespace x3fl::effects {
using namespace engine3d;

namespace {
using Position = std::array<float, 3>;
using Plane = std::array<float, 2>;

Position scaledPosition(Vec3 v, float s) {
    return {v.x * s, v.y * s, v.z * s};
}

std::uint32_t particleColor(const Material& m, int opacity, std::uint32_t previous) {
    unsigned alpha = 255;
    auto rgb = m.emissive;
    if (m.flags & 0xc0) {
        for (auto& c : rgb) {
            c = std::uint8_t(c + opacity * (255 - c) / 255);
        }
    } else if (m.flags & 0x400) {
        for (auto& c : rgb) {
            c = std::uint8_t(opacity * c / 255);
        }
    } else if (m.flags & 6) {
        alpha = std::uint8_t(opacity);
    } else {
#ifdef _WIN32
        return 0;
#else
        // ORIGINAL_BEHAVIOR: [port] For an unclassified material Linux reuses the last particle color. Windows uses zero.
        return previous;
#endif
    }
    return (alpha << 24) | (std::uint32_t(rgb[0]) << 16) | (std::uint32_t(rgb[1]) << 8) | rgb[2];
}
}

// S_3DUpdateParticleSystems. Linux 0x08172d80 | Windows 0x004df6f0
ParticleBuffer Particles::build(const JobScene& scene, const SceneInstance& camera) const {
    ParticleBuffer out;
    auto& materials = data_.rendering.materials;
    std::vector<std::array<std::size_t, 4>> slots(materials.size());
    std::size_t count = 0;
    for (const auto& p : active_) {
        if (p.scene == &scene && p.texture >= 0 && std::size_t(p.texture) < materials.size()) {
            ++slots[p.texture][p.flags];
            ++count;
        }
    }
    if (!count) {
        return out;
    }
    out.vertices.resize(6 * count);
    std::size_t end = 0;
    for (std::size_t m = 0; m < slots.size(); ++m) {
        for (unsigned f = 0; f < 4; ++f) {
            auto& slot = slots[m][f];
            if (!slot) {
                continue;
            }
            out.batches.push_back({end, slot, static_cast<int>(m), f});
            end += slot;
            slot = out.batches.back().firstParticle;
        }
    }
    std::uint32_t color = 0;
    for (const auto& p : active_) {
        if (p.scene != &scene || p.texture < 0 || std::size_t(p.texture) >= materials.size()) {
            continue;
        }
        color = particleColor(materials[p.texture], p.opacity, color);
        const Position head = scaledPosition(p.position, scene.systemScale);
        const Position tail =
            (p.flags & ParticleEmitter::PEDF_TRAIL) ? scaledPosition(p.trail, scene.systemScale) : head;
        const float u0 = p.uv[0] / 65536.f;
        const float v0 = p.uv[1] / 65536.f;
        const float u1 = p.uv[2] / 65536.f;
        const float v1 = p.uv[3] / 65536.f;
        std::array<Position, 4> xyz{head, head, tail, tail};
        std::array<Plane, 4> offsets{};
        if (p.flags & ParticleEmitter::PEDF_2D) {
            Angle a = Angle(p.angle);
            if (p.flags & ParticleEmitter::PEDF_TRAIL) {
                Vec3 delta = p.trail - p.position;
                // ORIGINAL_BUG: The fixed-point promotion tests signed coordinates, so a large negative delta also shifts.
                if (delta.x <= 65535 && delta.y <= 65535 && delta.z <= 65535) {
                    delta = {wrap(std::int64_t(delta.x) * kFixedOne), wrap(std::int64_t(delta.y) * kFixedOne),
                             wrap(std::int64_t(delta.z) * kFixedOne)};
                }
                delta = transformByRows(delta, camera.rotation);
                a = Angle(atan2Angle(sub(0, delta.x), delta.y) + 0x2000);
            }
            float c = fixedMul(cosine(a), p.size) * scene.systemScale;
            float s = fixedMul(sine(a), p.size) * scene.systemScale;
            offsets = {Plane{s, c}, Plane{c, -s}, Plane{-c, s}, Plane{-s, -c}};
        } else {
            auto axis = [&](int i) {
                auto& v = p.orientation.rows[i];
                return scaledPosition(scale({v[0], v[1], v[2]}, p.size), scene.systemScale);
            };
            auto right = axis(0);
            auto up = axis(1);
            for (unsigned i = 0; i < 4; ++i) {
                for (unsigned j = 0; j < 3; ++j) {
                    xyz[i][j] = (head[j] + ((i & 1) ? right[j] : -right[j])) + ((i & 2) ? -up[j] : up[j]);
                }
            }
        }
        std::array<Plane, 4> uv{Plane{u0, v0}, Plane{u1, v0}, Plane{u0, v1}, Plane{u1, v1}};
        auto dest = out.vertices.begin() + 6 * slots[p.texture][p.flags]++;
        for (unsigned corner : {0u, 1u, 2u, 1u, 3u, 2u}) {
            *dest++ = {xyz[corner], offsets[corner], uv[corner], color};
        }
    }
    return out;
}
} // namespace x3fl::effects
