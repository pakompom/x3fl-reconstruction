#pragma once
#include "engine3d/scene/scene_jobs.hpp"

namespace x3::engine3d {
struct ProjectionViewport {
    Word width{};
    Word height{};
    Word scaleX{kFixedOne};
    Word scaleY{kFixedOne};
};

void updateCameraFogParameters(SceneInstance& camera, Word color, Word start, Word end);
void updateCameraVelocity(SceneInstance& camera, Word clock);
Vec3 unprojectCameraPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                          Word depth);
Vec3 unprojectWorldPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                         Word depth);
} // namespace x3::engine3d
