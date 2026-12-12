#include "device_lights.hpp"

#include "scene_jobs.hpp"

namespace x3fl::engine3d {

// S_D3DLight. Linux 0x08171b20 | Windows 0x004de8b0
bool createDeviceLight(SceneInstance& light) {
#ifdef _WIN32
    if (light.deviceLight) {
        return false;
    }
#endif
    if (!light.deviceLight) {
        try {
            light.deviceLight = system::makeRecord<DeviceLight, 6, 108>();
        } catch (const std::bad_alloc&) {
            return false;
        }
    }
    light.deviceLight->assignedSlot = -1;
    updateLightParameters(light);
    return true;
}

// S3D_UpdateLightParameters. Linux 0x08171960 | Windows 0x004de710
void updateLightParameters(SceneInstance& light) {
    if (!light.deviceLight) {
        return;
    }
    auto& out = *light.deviceLight;
    if (light.flags & InstanceFlag::SpotLight) {
        out.kind = LightKind::Spot;
    } else if (light.flags & InstanceFlag::PointLight) {
        out.kind = LightKind::Point;
    } else {
        out.kind = LightKind::Directional;
        light.flags |= InstanceFlag::DirectionalLight;
    }

    const auto c = light.lightColor;
    out.diffuse = {std::int16_t(c.x) / 256.f, std::int16_t(c.y) / 256.f, std::int16_t(c.z) / 256.f, 1};
    out.specular = {1, 1, 1, 1};
    out.ambient = {};
    out.position = {};
    out.direction = {0, 0, 1};
    if (light.scene) {
        const auto a = light.lightAttenuation;
        const float range = float(light.lightRange) * light.scene->systemScale;
        out.range = range;
        // ORIGINAL_BEHAVIOR: A zero range reaches both attenuation divisions unchanged.
        out.attenuation = {a.x / 65536.f, (a.y / 65536.f) / range, (a.z / 65536.f) / (range * range)};
    }
    out.falloff = 1;
    if (out.kind == LightKind::Spot) {
        out.theta = .52333331f;
        out.phi = .78500003f;
    }
}

// S3D_UpdateLightTransform. Linux 0x08171b80 | Windows 0x004de960
void updateLightTransform(SceneInstance& light) {
    if (!light.deviceLight || !light.scene) {
        return;
    }
    auto& out = *light.deviceLight;
    const auto position = light.worldPosition;
#ifndef _WIN32
    // ORIGINAL_BEHAVIOR: [port] Linux leaves a directional light's position at the origin;
    // Windows copies its scaled world position for every light kind.
    if (out.kind != LightKind::Directional)
#endif
    {
        const float s = light.scene->systemScale;
        out.position = {position.x * s, position.y * s, position.z * s};
    }
    if (out.kind == LightKind::Spot) {
        const auto& forward = light.worldRotation.rows[2];
        out.direction = {forward[0] / 65536.f, forward[1] / 65536.f, forward[2] / 65536.f};
    } else if (out.kind == LightKind::Directional) {
        const auto n = normalize(position);
        out.direction = {-n.x / 65536.f, -n.y / 65536.f, -n.z / 65536.f};
    }
    out.assignedSlot = -1;
}

} // namespace x3fl::engine3d
