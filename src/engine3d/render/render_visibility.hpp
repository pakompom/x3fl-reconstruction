#pragma once

#include "renderer.hpp"

namespace x3::engine3d {

struct ViewFrustum {
    std::array<FrustumPlane, 6> planes;
    std::array<unsigned, 6> signMask{};
    std::array<Float3, 8> corners;
};

Word renderDistance(Vec3 delta);
std::array<FrustumPlane, 6> extractClipPlanes(const FloatMatrix& viewProjection);
bool intersectPlanes(const FrustumPlane& a, const FrustumPlane& b, const FrustumPlane& c, Float3& point);
ViewFrustum extractViewFrustum(const FloatMatrix& viewProjection);
bool intersectsFrustum(const SceneInstance& node, const SceneView& view, BodyStore& bodies);
bool updateInstanceProjectedSize(SceneInstance& node, const SceneInstance& camera,
                                 const RenderFrameOptions& options, BodyStore& bodies);
float projectedBoxArea(Float3 eye, std::span<const Float3, 8> box,
                       std::span<const std::array<float, 2>, 8> screen);

} // namespace x3::engine3d
