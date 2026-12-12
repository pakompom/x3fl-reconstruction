#pragma once

#include <cstdint>

namespace x3fl::engine3d {

enum class ShaderProgram : std::uint8_t {
    SceneBuffer,
    BaseNormalShip,
    BaseNormalShipBumpOld,
    XtStandardLighting,
    XtTerraformer,
    XtStandardLightingDamage,
    Boron,
    Paranid,
    Asteroid,
    Planet,
    PlanetHaze,
    NebulaFog,
    ZOnly,
    Particle,
    BloomNormalize,
    BloomFilter,
    BloomCombine,
    Texenv,
    AdditiveEffect,
    AdEffects,
    RenderPrimitive,
    Tag,
    Count
};

namespace ShaderFeature {
inline constexpr unsigned Bump = 1u << 0;
inline constexpr unsigned TwoSided = 1u << 1;
inline constexpr unsigned XtFresnel = 1u << 2;
} // namespace ShaderFeature

} // namespace x3fl::engine3d
