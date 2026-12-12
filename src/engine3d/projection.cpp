#include "projection.hpp"

namespace x3::engine3d {

// B3D_UpdateCameraFogParameters. Linux 0x08085190 | Windows 0x004a50c0
void updateCameraFogParameters(SceneInstance& camera, Word color, Word start, Word end) {
    camera.fogColor = color;
    camera.fogStart = start;
    camera.fogEnd = end;
    if (color < 0) {
        camera.cameraFlags &= ~CameraFlag::Fog;
    } else {
        camera.cameraFlags |= CameraFlag::Fog;
    }
}

// IC_UpdateCockpit / B3D_UpdateCameraMotionHistory. Linux 0x08139c40, 0x08085260 | Windows 0x00421f50, 0x004a5180
void updateCameraVelocity(SceneInstance& camera, Word clock) {
    const Word dt = sub(clock, camera.previousFrameTime);
    if (!camera.previousFrameTime || dt <= 0 || dt >= 3000) {
        return;
    }
    const Vec3 delta = camera.position - camera.previousPosition;
    // The unsigned comparison also rejects lengths that overflow a signed word on sector jumps.
    if (static_cast<unsigned>(length(delta)) >= 5000000) {
        return;
    }
    camera.velocity = scaleRatio(delta, 1000, dt);
    camera.forwardVelocity =
        scaleRatio(forwardAxis(camera.rotation) - forwardAxis(camera.previousRotation), 1000, dt);
}

// B3D_UnprojectCameraPoint. Linux 0x08085890 | Windows 0x004a55f0
Vec3 unprojectCameraPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                          Word depth) {
    auto angle = static_cast<Angle>(camera.focus / 2);
    Word span = mulDiv(depth, sine(angle), cosine(angle));
    bool explicitAspect = camera.aspectX > 0 && camera.aspectY > 0;
    auto axis = [&](Word sample, Word pixels, Word lo, Word hi, Word aspect, bool invert) {
        Word center = add(hi, lo) / 2;
        Word offset = sub(fixedDiv(sample, pixels), center);
        Word scaled = fixedMul(fixedMul(span, aspect), offset);
        return fixedDiv(wrap(std::int64_t(scaled) * (invert ? -2 : 2)), sub(hi, lo));
    };
    return {axis(x, viewport.width, camera.viewport[2], camera.viewport[3],
                 explicitAspect ? camera.aspectX : viewport.scaleX, false),
            axis(y, viewport.height, camera.viewport[0], camera.viewport[1],
                 explicitAspect ? camera.aspectY : viewport.scaleY, true),
            depth};
}

// B3D_UnprojectWorldPoint. Linux 0x08085aa0 | Windows 0x004a5860
Vec3 unprojectWorldPoint(const SceneInstance& camera, ProjectionViewport viewport, Word x, Word y,
                         Word depth) {
    return transformByColumns(unprojectCameraPoint(camera, viewport, x, y, depth), camera.rotation) +
           camera.position;
}
} // namespace x3::engine3d
