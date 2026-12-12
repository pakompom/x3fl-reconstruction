#include "render_visibility.hpp"

#include "engine3d/assets/body_store.hpp"
#include "game/profile.hpp"
#include "system/settings_flags.hpp"

#include <cmath>

namespace x3::engine3d {

namespace RenderFlag = system::RenderFlag;

namespace {

std::array<FrustumPlane, 6> clipPlanes(const FloatMatrix& matrix) {
    std::array<FrustumPlane, 6> planes;
    const auto& m = matrix.row;
    for (int i = 0; i < 6; ++i) {
        int axis = i / 2;
        float sign = i & 1 ? 1.f : -1.f;
        Float3 n{m[0][3] + sign * m[0][axis], m[1][3] + sign * m[1][axis], m[2][3] + sign * m[2][axis]};
        float w = m[3][3] + sign * m[3][axis];
        if (gameEdition() == GameEdition::FL) {
            const float inverse = 1.f / std::sqrt(dot(n, n));
            planes[i] = {n * inverse, w * inverse};
        } else {
            // TC 0x004c7d80 and AP 0x004c7c80 keep the reciprocal in x87.
            const double inverse = 1.0 / std::sqrt(double(n.z) * n.z + double(n.y) * n.y + double(n.x) * n.x);
            planes[i] = {{float(n.x * inverse), float(n.y * inverse), float(n.z * inverse)},
                         float(w * inverse)};
        }
    }
    return planes;
}

} // namespace

// S3D_IntersectThreeFrustumPlanes. Windows 0x004eb7c0 | Linux 0x0817b590 only calculates the planes.
bool intersectPlanes(const FrustumPlane& a, const FrustumPlane& b, const FrustumPlane& c, Float3& point) {
    auto bc = cross(b.normal, c.normal);
    float determinant = dot(a.normal, bc);
    if (!std::isnormal(determinant)) {
        return false;
    }
    point = (bc * a.offset + cross(c.normal, a.normal) * b.offset + cross(a.normal, b.normal) * c.offset) *
            (-1.f / determinant);
    return true;
}

// S3D_ExtractViewFrustum. Linux 0x0817b590 (planes inline) | Windows 0x004eba10
ViewFrustum extractViewFrustum(const FloatMatrix& viewProjection) {
    ViewFrustum out;
    out.planes = clipPlanes(viewProjection);
    for (std::size_t i = 0; i < out.planes.size(); ++i) {
        auto n = out.planes[i].normal;
        out.signMask[i] = (n.x < 0) | ((n.y < 0) << 1) | ((n.z < 0) << 2);
    }
    for (unsigned i = 0; i < 8; ++i) {
        intersectPlanes(out.planes[i & 1 ? 4 : 5], out.planes[i & 2 ? 3 : 2], out.planes[i & 4 ? 0 : 1],
                        out.corners[i]);
    }
    return out;
}

// CheckVisibility. Linux 0x0817b590 | Windows 0x004e9560
bool intersectsFrustum(const SceneInstance& node, const SceneView& view, BodyStore& bodies) {
    constexpr unsigned kFrustumExempt = InstanceFlag::Light | InstanceFlag::SpotLight |
                                        InstanceFlag::BumpMappedLight | InstanceFlag::PointLight |
                                        InstanceFlag::DirectionalLight | InstanceFlag::LensflareSource;
    if ((node.flags2 & InstanceFlag2::ScreenSpace) || (node.flags & kFrustumExempt) ||
        (view.camera.cameraFlags & CameraFlag::WrapStarfield)) {
        return true;
    }
    if (node.bodyId <= 0) {
        return false;
    }
    const auto* body = bodies.load(node.bodyId);
    if (!body || body->meshes.empty()) {
        return false;
    }
    // TC 0x004c6ba0 and AP 0x004c6aa0 use x87 until each integer conversion.
    // FL rounds the products to single precision before truncation.
    const bool single = gameEdition() == GameEdition::FL;
    const Vec3 extent = scale(body->meshes.front().maxExtent, node.size);
    auto scaledExtent = [single](Word value, Word factor) {
        return truncateToWord(single ? float(value) * (float(factor) * kFixedToFloat)
                                     : double(value) * (double(factor) * kFixedToFloat));
    };
    const Word wholeRadius =
        length({scaledExtent(extent.x, node.scale.x), scaledExtent(extent.y, node.scale.y),
                scaledExtent(extent.z, node.scale.z)});
    auto sceneUnits = [single, scale = view.scene.systemScale](Word value) {
        return single ? float(value) * scale : double(value) * scale;
    };
    const float radius = float(truncateToWord(sceneUnits(wholeRadius ? wholeRadius : node.scaledSize)));
    const Float3 center{float(sceneUnits(node.worldPosition.x)), float(sceneUnits(node.worldPosition.y)),
                        float(sceneUnits(node.worldPosition.z))};
    const auto planes = clipPlanes(view.viewProjection);
    for (const auto& plane : planes) {
        // S3D_FrustumIntersectsSphere (TC 0x004c8370, AP 0x004c8270) sums Z, X, Y.
        const auto n = plane.normal;
        const double distance = single ? dot(n, center) + plane.offset + radius
                                       : double(n.z) * center.z + double(n.x) * center.x +
                                             double(n.y) * center.y + plane.offset + radius;
        if (!(distance >= 0)) {
            return false;
        }
    }
    return true;
}

// S3D_UpdateInstanceProjectedSize. Linux 0x0817c450 | Windows uses I3D_UpdateVisibilityAndLod at 0x00496370.
bool updateInstanceProjectedSize(SceneInstance& node, const SceneInstance& camera,
                                 const RenderFrameOptions& options, BodyStore& bodies) {
    if (node.bodyId < 0) {
        return true;
    }
    Word depth = distance(node.worldPosition, camera.position);
    if (depth <= 268435454) {
        depth = mulDiv(depth, camera.focus, 16384);
    }
    Word pixels = node.flags & InstanceFlag::IgnoreProjectedSize
                      ? 117440512
                      : mulDiv(node.scaledSize, options.width / 2, depth);
    Word lodPixels = 117440512;
    if (depth > 639) {
        lodPixels = mulDiv(node.scaledSize, 640, depth);
        if (!lodPixels) {
            lodPixels = 1;
        }
    }
    if (pixels <= 0) {
        node.flags &= ~InstanceFlag::Visible;
        return true;
    }
    const auto* body = bodies.load(node.bodyId);
    if (!body) {
        node.flags &= ~InstanceFlag::Visible;
        return true;
    }
    const Word last = Word(body->meshes.size()) - 1;
    if (!(node.flags & InstanceFlag::FixedBodyPart)) {
        if ((options.renderFlags & RenderFlag::AutomaticQualityControl) && lodPixels <= 31) {
            lodPixels = mulDiv(lodPixels, add(options.adaptiveDetail, 10), 110);
        }
        Word lod = last;
        while (lod > 0 && lodPixels >= body->meshes[lod].lodPixelThreshold) {
            --lod;
        }
        node.bodyPartIndex = std::max(lod, 0);
    }
    if (node.bodyPartIndex > 0 && node.bodyPartIndex == last && (node.flags & InstanceFlag::HideLastLod)) {
        node.flags &= ~InstanceFlag::Visible;
    } else {
        node.flags = (node.flags & ~0x100u) | InstanceFlag::Visible;
    }
    return true;
}

// S3D_ComputeProjectedBoxArea. Linux 0x0817c340 | Windows 0x004e9560 projects the three size probes through D3DX.
float projectedBoxArea(Float3 eye, std::span<const Float3, 8> box,
                       std::span<const std::array<float, 2>, 8> screen) {
    constexpr std::array<std::uint8_t, 6> kOutlines[]{{},
                                                      {0, 4, 7, 3},
                                                      {1, 2, 6, 5},
                                                      {},
                                                      {0, 1, 5, 4},
                                                      {0, 1, 5, 4, 7, 3},
                                                      {0, 1, 2, 6, 5, 4},
                                                      {},
                                                      {2, 3, 7, 6},
                                                      {4, 7, 6, 2, 3, 0},
                                                      {2, 3, 7, 6, 5, 1},
                                                      {},
                                                      {},
                                                      {},
                                                      {},
                                                      {},
                                                      {0, 3, 2, 1},
                                                      {0, 4, 7, 3, 2, 1},
                                                      {0, 3, 2, 6, 5, 1},
                                                      {},
                                                      {0, 3, 2, 1, 5, 4},
                                                      {2, 1, 5, 4, 7, 3},
                                                      {0, 3, 2, 6, 5, 4},
                                                      {},
                                                      {0, 3, 7, 6, 2, 1},
                                                      {0, 4, 7, 6, 2, 1},
                                                      {0, 3, 7, 6, 5, 1},
                                                      {},
                                                      {},
                                                      {},
                                                      {},
                                                      {},
                                                      {4, 5, 6, 7},
                                                      {4, 5, 6, 7, 3, 0},
                                                      {1, 2, 6, 7, 4, 5},
                                                      {},
                                                      {0, 1, 5, 6, 7, 4},
                                                      {0, 1, 5, 6, 7, 3},
                                                      {0, 1, 2, 6, 7, 4},
                                                      {},
                                                      {2, 3, 7, 4, 5, 6},
                                                      {0, 4, 5, 6, 2, 3},
                                                      {1, 2, 3, 7, 4, 5}};
    const auto& low = box.front();
    const auto& high = box.back();
    unsigned side = (eye.x < low.x) | ((eye.x > high.x) << 1) | ((eye.y < low.y) << 2) |
                    ((eye.y > high.y) << 3) | ((eye.z < low.z) << 4) | ((eye.z > high.z) << 5);
    // ORIGINAL_DEVIATION: [dead] The unreferenced Linux helper reads the next row's first word
    // as the count. Row 42 reads 65793 from row 43, beyond the outline table; return zero here.
    if (side + 1 >= std::size(kOutlines)) {
        return 0;
    }
    auto count = kOutlines[side + 1][0];
    float area = 0;
    for (unsigned i = 0; i < count; ++i) {
        const auto& a = screen[kOutlines[side][i]];
        const auto& b = screen[kOutlines[side][(i + 1) % count]];
        area += (a[0] - b[0]) * (a[1] + b[1]);
    }
    return area * .5f;
}

} // namespace x3::engine3d
