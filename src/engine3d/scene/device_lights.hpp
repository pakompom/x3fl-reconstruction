#pragma once

#include <array>
#include <cstdint>

namespace x3fl::engine3d {

struct SceneInstance;
enum class LightKind : std::int32_t { Point = 1, Spot = 2, Directional = 3 };

// S3DLight / D3DLIGHT9 followed by the assigned shader slot.
struct DeviceLight {
    LightKind kind{};
    std::array<float, 4> diffuse{};
    std::array<float, 4> specular{};
    std::array<float, 4> ambient{};
    std::array<float, 3> position{};
    std::array<float, 3> direction{};
    float range{};
    float falloff{};
    std::array<float, 3> attenuation{};
    float theta{};
    float phi{};
    std::int32_t assignedSlot{-1};
};

static_assert(sizeof(DeviceLight) == 108);

bool createDeviceLight(SceneInstance&);
void updateLightParameters(SceneInstance&);
void updateLightTransform(SceneInstance&);

} // namespace x3fl::engine3d
