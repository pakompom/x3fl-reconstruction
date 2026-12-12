#pragma once
#include "engine3d/scene/scene_jobs.hpp"

namespace x3fl::engine3d {
struct ProjectionViewport {
    Word width{};
    Word height{};
    Word scaleX{kFixedOne};
    Word scaleY{kFixedOne};
};

void updateCameraFogParameters(SceneInstance& camera, Word color, Word start, Word end);
Vec3 unprojectCameraPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                          Word depth);
Vec3 unprojectWorldPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                         Word depth);
} // namespace x3fl::engine3d
