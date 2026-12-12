#pragma once

#include <cstdint>

namespace x3::engine3d {

enum class ShaderProgram : std::uint8_t {
    SceneBuffer,
    SceneBufferAlpha,
    BaseNormalShip,
    BaseNormalShipBumpOld,
    XtStandardLighting,
    XtTerraformer,
    XtStandardLightingDamage,
    Boron,
    Paranid,
    Glass,
    Asteroid,
    Moon,
    Planet,
    PlanetHaze,
    NebulaFog,
    ZOnly,
    ZOnlyAlpha,
    Particle,
    BloomNormalize,
    BloomFilter,
    BloomCombine,
    Texenv,
    AdditiveEffect,
    AdEffects,
    RenderPrimitive,
    Tag,
    Overlay,
    Count
};

namespace ShaderFeature {
inline constexpr unsigned Bump = 1u << 0;
inline constexpr unsigned TwoSided = 1u << 1;
inline constexpr unsigned XtFresnel = 1u << 2;
} // namespace ShaderFeature

} // namespace x3::engine3d
