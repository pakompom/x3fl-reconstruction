#pragma once

#include "engine3d/render/render_material.hpp"

#include <SDL3/SDL_gpu.h>
#include <span>

namespace x3fl::engine3d {

// Mirrors Draw in shaders/draw.hlsli. Transforms use the engine's row-vector convention.
struct ShaderUniforms {
    static constexpr unsigned FilterStep = 25;
    static constexpr unsigned TextureAlpha = 26;
    FloatMatrix clip, world, worldInverseTranspose, viewInverse, view, projection, uv, color;
    std::array<ShaderLight, 10> lights;
    std::array<Float4, 27> material{};
    float fogBias{}, fogSlope{}, lightCount{}, alphaReference{-1};
    Float4 tint{};
};

static_assert(sizeof(ShaderLight) == 48);
static_assert(sizeof(ShaderUniforms) == 1456);

struct ShaderBinary {
    std::span<const unsigned char> code;
    const char* entrypoint;
    // Bind the selected MaterialPass texture slots consecutively, lowest bit first.
    unsigned samplerMask;
    unsigned uniformCount;
    unsigned attributeMask;
};

#if defined(__APPLE__)
inline constexpr auto shaderFormat = SDL_GPU_SHADERFORMAT_MSL;
#elif defined(_WIN32)
inline constexpr auto shaderFormat = SDL_GPU_SHADERFORMAT_DXIL;
#else
inline constexpr auto shaderFormat = SDL_GPU_SHADERFORMAT_SPIRV;
#endif

const ShaderBinary& shaderBinary(ShaderProgram program, bool vertex, unsigned features);

} // namespace x3fl::engine3d
