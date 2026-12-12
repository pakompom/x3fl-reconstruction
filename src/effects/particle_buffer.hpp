#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace x3fl::effects {

struct ParticleVertex {
    std::array<float, 3> position;
    std::array<float, 2> cornerOffset;
    std::array<float, 2> uv;
    std::uint32_t color;
};

struct ParticleBatch {
    std::size_t firstParticle{};
    std::size_t particleCount{};
    int materialId{};
    std::uint32_t flags{};
};

struct ParticleBuffer {
    static constexpr std::size_t kPoolLimit = 20000; // B3DB_InitState, Linux 0x0805f930 | Windows 0x00482ad0

    std::vector<ParticleVertex> vertices;
    std::vector<ParticleBatch> batches;
};

} // namespace x3fl::effects
