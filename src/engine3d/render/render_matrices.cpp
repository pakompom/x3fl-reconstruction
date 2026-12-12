#include "game/profile.hpp"
#include "renderer.hpp"

#include <cmath>
#include <numbers>

namespace x3::engine3d {
namespace {
std::array<Word, 3> xyz(Vec3 v) {
    return {v.x, v.y, v.z};
}
}

// Linux 0x0817a980 | Windows 0x004e8910
FloatMatrix cameraViewMatrix(const SceneInstance& camera, float systemScale) {
    FloatMatrix view;
    auto pos = xyz(camera.position);
    for (int axis = 0; axis < 3; ++axis) {
        double offset = 0;
        for (int j = 0; j < 3; ++j) {
            view.row[j][axis] = float(camera.rotation.rows[axis][j]) * kFixedToFloat;
            offset += double(pos[j]) * view.row[j][axis];
        }
        view.row[3][axis] = float(-offset * systemScale);
    }
    view.row[3][3] = 1;
    return view;
}

// Linux 0x0817aab0 | Windows 0x004e8b60
FloatMatrix instanceWorldMatrix(const SceneInstance& node, float systemScale) {
    FloatMatrix world = FloatMatrix::identity();
    const bool screen = (node.flags2 & InstanceFlag2::ScreenSpace) != 0;
    const auto scales = xyz(node.scale);
    const auto position = xyz(node.worldPosition);
    for (int i = 0; i < 3; ++i) {
        if (screen && (node.flags2 & InstanceFlag2::UnrotatedScreenQuad)) {
            world.row[i][i] = float(node.size);
            continue;
        }
        for (int j = 0; j < 3; ++j) {
            float angle = float(node.worldRotation.rows[i][j]) * kFixedToFloat;
            float axisScale = float(scales[i]) * kFixedToFloat;
            world.row[i][j] = screen ? angle * float(node.size) * axisScale
                                     : float(angle * double(node.size) * systemScale * axisScale);
        }
        if (!screen) {
            world.row[3][i] = float(double(position[i]) * systemScale);
        }
    }
    return world;
}

// Linux 0x08172580 | Windows 0x004df1c0
FloatMatrix cameraProjectionMatrix(const SceneInstance& camera, Word scaleX, Word scaleY) {
    if (camera.aspectX > 0 && camera.aspectY > 0) {
        scaleX = camera.aspectX;
        scaleY = camera.aspectY;
    }
    FloatMatrix out;
    if (gameEdition() == GameEdition::FL) {
        const float halfAngle = float(camera.focus) * kFixedToFloat * std::numbers::pi_v<float>;
        const float cot = std::cos(halfAngle) / std::sin(halfAngle);
        out.row[0][0] = (65536.f / float(scaleX)) * cot;
        out.row[1][1] = (65536.f / float(scaleY)) * cot;
    } else {
        // TC 0x004be680 and AP 0x004be460 divide in x87 before storing the matrix.
        const double halfAngle = double(camera.focus) * kFixedToFloat * std::numbers::pi_v<float>;
        const double cot = std::cos(halfAngle) / std::sin(halfAngle);
        out.row[0][0] = float(cot / (double(scaleX) * kFixedToFloat));
        out.row[1][1] = float(cot / (double(scaleY) * kFixedToFloat));
    }
    out.row[2][2] = 1.000003f;
    out.row[3][2] = -6.0000181f;
    out.row[2][3] = 1;
    return out;
}

// S3D_BeginSceneView. Linux 0x08172690 | Windows 0x004df2e0
FloatMatrix sceneViewMatrix(const SceneInstance& camera, float systemScale) {
    // TC 0x004be740 and AP 0x004be520 keep the sector coordinates in x87.
    if (gameEdition() != GameEdition::FL) {
        return cameraViewMatrix(camera, systemScale);
    }
    FloatMatrix view = FloatMatrix::identity();
    const auto position = xyz(camera.position);
    for (int axis = 0; axis < 3; ++axis) {
        float distance = 0;
        for (int i = 0; i < 3; ++i) {
            view.row[i][axis] = float(camera.rotation.rows[axis][i]) * kFixedToFloat;
            distance += float(position[i]) * view.row[i][axis];
        }
        view.row[3][axis] = -distance * systemScale;
    }
    return view;
}

namespace {
// S3D_PrepareScaledDrawInstance. Linux 0x08171e20 | Windows 0x004deac0
FloatMatrix screenProjection(const SceneView& view, const SceneInstance& node) {
    const auto& viewport = view.camera.viewport;
    const float width = float(fixedMul(sub(viewport[3], viewport[2]), view.options.width));
    const float height = float(fixedMul(sub(viewport[1], viewport[0]), view.options.height));
    FloatMatrix m;
    m.row[0][0] = 2 / width;
    m.row[1][1] = 2 / height;
    m.row[3][0] = (float(node.position.x) - 0.25f) * 2 / width;
    m.row[3][1] = float(double(float(sub(0, node.position.y)) - 0.25f) * 2 / height);
    if (node.flags2 & InstanceFlag2::AnchorLeft) {
        --m.row[3][0];
    } else if (node.flags2 & InstanceFlag2::AnchorRight) {
        ++m.row[3][0];
    }
    if (node.flags2 & InstanceFlag2::AnchorTop) {
        ++m.row[3][1];
    } else if (node.flags2 & InstanceFlag2::AnchorBottom) {
        --m.row[3][1];
    }
    m.row[3][2] = m.row[3][3] = 1;
    return m;
}

// S3D_RenderMaterialPasses. Linux 0x0817ca80 | Windows 0x004e1470
FloatMatrix preciseModelView(const SceneInstance& node, const SceneInstance& camera, float systemScale) {
    // The world and view uniforms are single precision. The clip transform has a separate
    // double-precision product so a few units of displacement survive at sector-scale coordinates.
    const auto position = xyz(node.worldPosition);
    const auto eye = xyz(camera.position);
    const auto scale = xyz(node.scale);
    double world[4][3]{};
    double view[3][3]{};
    for (int i = 0; i < 3; ++i) {
        world[3][i] = double(position[i]) * systemScale;
        for (int j = 0; j < 3; ++j) {
            world[i][j] = double(float(node.worldRotation.rows[i][j]) * kFixedToFloat) * node.size *
                          systemScale * (float(scale[i]) * kFixedToFloat);
            view[j][i] = float(camera.rotation.rows[i][j]) * kFixedToFloat;
        }
    }
    FloatMatrix result = FloatMatrix::identity();
    for (int column = 0; column < 3; ++column) {
        double eyeOffset = 0;
        for (int k = 0; k < 3; ++k) {
            eyeOffset += (double(eye[k]) * -systemScale) * view[k][column];
        }
        for (int i = 0; i < 4; ++i) {
            double value = 0;
            for (int k = 0; k < 3; ++k) {
                value += world[i][k] * view[k][column];
            }
            result.row[i][column] = float(i == 3 ? value + eyeOffset : value);
        }
    }
    return result;
}
}

// S3D_BuildInstanceTransformMatrix. Linux 0x0817ad90 | Windows 0x004e8fd0
FloatMatrix instanceTransformMatrix(const SceneView& view, const DrawPart& draw) {
    const auto world = instanceWorldMatrix(draw.node, view.scene.systemScale);
    if (draw.node.flags2 & InstanceFlag2::ScreenSpace) {
        return product(world, screenProjection(view, draw.node));
    }
    return product(product(world, cameraViewMatrix(view.camera, view.scene.systemScale)), view.projection);
}

// S3D_PrepareScaledDrawInstance, S3D_DrawInstanceMeshPart. Linux 0x08171e20, 0x081775f0 | Windows 0x004deac0, 0x004e7430
MeshTransform prepareMeshTransform(const SceneView& view, const DrawPart& draw,
                                   const InvertDrawMatrix& invert) {
    const auto& node = draw.node;
    const bool screen = node.flags2 & InstanceFlag2::ScreenSpace;
    const auto scale = xyz(node.scale);
    const auto position = xyz(node.worldPosition);
    MeshTransform out;
    auto basis = FloatMatrix::identity();
    out.world = FloatMatrix::identity();
    for (int axis = 0; axis < 3; ++axis) {
        if (screen && (node.flags2 & InstanceFlag2::UnrotatedScreenQuad)) {
            basis.row[axis][axis] = out.world.row[axis][axis] = float(node.size);
            continue;
        }
        const float extent =
            float(fixedMul(node.size, scale[axis])) * (screen ? 1.f : view.scene.systemScale);
        for (int j = 0; j < 3; ++j) {
            const float cosine = float(node.worldRotation.rows[axis][j]) * kFixedToFloat;
            out.world.row[axis][j] = cosine * extent;
            basis.row[axis][j] = screen ? out.world.row[axis][j] : cosine;
        }
        if (!screen) {
            out.world.row[3][axis] = float(position[axis]) * view.scene.systemScale;
        }
    }
    auto inverseOrIdentity = [&](const FloatMatrix& input) {
        // ORIGINAL_DEVIATION: The draw calls ignore failure for a singular matrix and upload the
        // old stack contents. Use identity as a defined substitute for that case.
        auto result = FloatMatrix::identity();
        if (invert) {
            invert(input, result);
        } else {
            invertMatrix(input, result);
        }
        return result;
    };
    out.worldInverseTranspose = transpose(inverseOrIdentity(basis));
    out.view = screen ? FloatMatrix::identity() : view.view;
    out.viewInverse = inverseOrIdentity(out.view);
    out.projection = view.projection;
    if (view.camera.cameraFlags & CameraFlag::FocusNearPlane) {
        if (view.camera.focus <= 8518) {
            const float near = (100.f - (float(view.camera.focus) * kFixedToFloat) * 400.f) + 6.f;
            out.projection.row[2][2] = 2000000 / (2000000 - near);
            out.projection.row[3][2] = -out.projection.row[2][2] * near;
        }
    } else if (view.uranusStarfieldBody > 0 && node.bodyId == view.uranusStarfieldBody) {
        // ORIGINAL_BEHAVIOR: This one named background body uses a 0.35-unit near plane.
        out.projection.row[2][2] = 1.0000002f;
        out.projection.row[3][2] = -0.35000008f;
    }
    out.clip = screen ? product(out.world, screenProjection(view, node))
                      : product(preciseModelView(node, view.camera, view.scene.systemScale), out.projection);
    return out;
}
} // namespace x3::engine3d
