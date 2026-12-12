#include "engine3d/assets/body_store.hpp"
#include "engine3d/projection.hpp"
#include "engine3d/scene/texture_animations.hpp"
#include "game/profile.hpp"
#include "render_material.hpp"
#include "render_visibility.hpp"
#include "renderer.hpp"
#include "scene_buffers.hpp"
#include "system/ascii.hpp"
#include "system/native_sort.hpp"
#include "system/settings_flags.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace x3::engine3d {

namespace RenderFlag = system::RenderFlag;
namespace RenderFlag2 = system::RenderFlag2;

namespace {
Word floatDistance(Vec3 v) {
    return length(v);
}

// Linux 0x08082c80 | Windows 0x004a2ab0
SceneInstance* findBone(SceneInstance& node, std::string_view name) {
    if (auto* path = node.path(); path && !path->name.empty() && system::equalIgnoreCase(path->name, name)) {
        return &node;
    }
    for (auto* child : node.children) {
        if (auto* bone = findBone(*child, name)) {
            return bone;
        }
    }
    return nullptr;
}

// I3D_CreateBones and B3D_SceneRotate2. Linux 0x08083fe0, 0x08074570 | Windows 0x004a3c60, 0x00495710
void bindBones(SceneInstance& node, BodyStore& bodies, std::uint32_t renderFlags2) {
    if (node.bones().empty()) {
        auto* body = bodies.find(node.bodyId);
        if (!body || body->meshes.empty()) {
            return;
        }
        for (auto& name : body->meshes.front().bones) {
            SceneInstance* match = nullptr;
            for (auto* sibling : (node.parent ? node.parent->children : node.scene->instances)) {
                if ((match = findBone(*sibling, name))) {
                    break;
                }
            }
            if (match && !(renderFlags2 & 4)) {
                match->flags |= InstanceFlag::Invisible;
            }
            node.addBone(match);
        }
    }
    Vec3 center{};
    for (auto* bone : node.bones()) {
        // ORIGINAL_DEVIATION: [port] Both builds dereference a missing bone in this same pass;
        // only Linux logs its name first. Leave the position unchanged if a bone is missing.
        if (!bone) {
            return;
        }
        center = center + bone->worldPosition;
    }
    // ORIGINAL_DEVIATION: Both builds divide by zero for an empty bone list. Keep the position unchanged.
    if (Word count = static_cast<Word>(node.bones().size())) {
        node.worldPosition = {center.x / count, center.y / count, center.z / count};
    }
}

// I3D_Animate. Linux 0x080737d0 | Windows 0x00494a60
void animate(SceneInstance& node) {
    for (auto* child : node.children) {
        animate(*child);
    }
    // ORIGINAL_BEHAVIOR: The roll uses the last rendered camera's coordinates from the preceding frame.
    if ((node.flags & InstanceFlag::RollTowardCamera) && node.parent && node.parent->scene) {
        fromEuler(node.rotation, {0, 0, atan2FromTable(node.cameraPosition.x, node.cameraPosition.y)});
    }
}

// Linux 0x08085260 | Windows 0x004a5180
void updateCameraMotion(SceneInstance& camera, Word clock) {
    if (camera.previousFrameTime) {
        updateCameraVelocity(camera, clock);
        Vec3 right = transformByRows(camera.rotation.axis(0), camera.previousRotation);
        Vec3 up = transformByRows(camera.rotation.axis(1), camera.previousRotation);
        auto signedAngle = [](Word a, Word b) { return signedTurn(atan2FromTable(a, b)); };
        // Suppress apparent roll as each axis turns out of the image plane.
        Word r = wrappingAbs(right.x) <= 654 && wrappingAbs(right.y) <= 6552
                     ? 0
                     : fixedMul(signedAngle(right.x, right.y), sub(kFixedOne, wrappingAbs(right.z)));
        Word u = wrappingAbs(up.x) <= 654 && wrappingAbs(up.y) <= 6552
                     ? 0
                     : fixedMul(signedAngle(up.y, sub(0, up.x)), sub(kFixedOne, wrappingAbs(up.z)));
        camera.accumulatedRoll = static_cast<Angle>(sub(camera.accumulatedRoll, add(r, u) / 2));
    }
    camera.previousFrameTime = clock;
    camera.previousPosition = camera.position;
    camera.previousRotation = camera.rotation;
}

// B3D_RotateSceneForCamera. Linux 0x08073d00 | Windows 0x00495020
void wrapStarfield(SceneInstance& node, SceneInstance& camera, SceneGraph& graph, BodyStore& bodies) {
    if (node.flags & InstanceFlag::UseCameraRotation) {
        multiply(node.rotation, camera.rotation, node.worldRotation);
    }
    if (node.flags & InstanceFlag::Light) {
        node.worldPosition = camera.position;
        return;
    }
    auto wrapAxis = [](Word v) { return sub(add(v, 0x40000) & 0x7ffff, 0x40000); };
    Vec3 offset = node.position - camera.position;
    offset = {wrapAxis(offset.x), wrapAxis(offset.y), wrapAxis(offset.z)};
    node.worldPosition = offset + camera.position;
    float relativeDistance = float(fixedDiv(floatDistance(offset), 0x100000)) * kFixedToFloat;
    if (camera.cameraFlags & CameraFlag::AnimateStarfieldStreaks) {
        Vec3 delta = offset - node.velocity;
        node.velocity = offset;
        if (node.flags & InstanceFlag::StarfieldStreak) {
            Word speed = maxAbs(delta);
            if (speed > 0x40000) {
                speed = 0;
            }
            fromEuler(node.rotation, speed > 1 ? directionAngles(delta) : Euler{});
            node.worldRotation = node.rotation;
            Word angle = 2 * std::min(speed, 10000) - 10000;
            Word width = 49152 + mulDiv(-32768, angle, 20000);
            Word height = 1038745 + mulDiv(1854669, angle, 20000);
            if (speed == 0) {
                graph.setScale(node, {kFixedOne, kFixedOne, 111411});
            } else {
                graph.setScale(node, {width, width, height});
            }
        }
    }
    if (node.flags & InstanceFlag::StarfieldStreak) {
        if (auto* body = bodies.find(node.bodyId); body && !body->meshes.empty()) {
            Word size = wrap(4LL * body->meshes.front().baseSize);
            node.size =
                relativeDistance >= 0.1f ? size : truncateToWord(float(size) * (10.0f * relativeDistance));
            node.alphaOverride = truncateToWord(static_cast<float>(relativeDistance * 76.5 + 178.5));
        }
    } else {
        Word depth = std::clamp(fixedDiv(dot(offset, camera.rotation.axis(2)), 0x40000), 0, kFixedOne);
        auto fade = [](Word component) { return sub(kFixedOne, fixedDiv(wrappingAbs(component), 0x40000)); };
        Word edge = fixedMul(fixedMul(fade(offset.x), fade(offset.y)), fade(offset.z));
        Word alpha = fixedMul(fixedMul(depth, edge), 4080);
        node.alphaOverride = alpha ? std::min(alpha, 255) : 1;
        if (relativeDistance < 0.2f) {
            node.alphaOverride = truncateToWord(node.alphaOverride * (relativeDistance * 5));
        }
        if (node.alphaOverride <= 4) {
            node.flags2 |= InstanceFlag2::FadedStarfield;
        } else {
            node.flags2 &= ~InstanceFlag2::FadedStarfield;
        }
    }
}

Word fogEnd(const SceneView& view) {
    if (view.options.viewDistance < 2) {
        return view.camera.fogEnd;
    }
    return std::max(view.camera.fogEnd, view.options.viewDistance > 2 ? 500000000 : 100000000);
}

// I3D_UpdateVisibilityAndLod. Linux 0x08075dd0 | Windows 0x00496370
void selectDetail(SceneInstance& node, const SceneView& view, SceneGraph& graph, BodyStore& bodies,
                  bool byDistance) {
    if (add(node.scaledSize, node.cameraPosition.z) < 0 ||
        ((view.camera.cameraFlags & CameraFlag::CullContainingBody) && node.bodyId > 0 &&
         (node.flags & InstanceFlag::CullWhenCameraInside) &&
         node.scaledSize > maxAbs(node.cameraPosition)) ||
        !intersectsFrustum(node, view, bodies)) {
        node.flags &= ~InstanceFlag::Visible;
        return;
    }
    Word total = graph.totalSize(node);
    if ((view.camera.cameraFlags & CameraFlag::Fog) && !(node.flags & InstanceFlag::IgnoreFog) &&
        static_cast<unsigned>(floatDistance(view.camera.position - node.worldPosition)) >
            static_cast<unsigned>(add(total, fogEnd(view)))) {
        node.flags &= ~InstanceFlag::Visible;
        return;
    }
    if (node.bodyId < 0) {
        return;
    }
    Word depth = std::max({node.cameraPosition.x, node.cameraPosition.y, node.cameraPosition.z});
    if (depth <= 268435454) {
        depth = mulDiv(depth, view.camera.focus, 16384);
    }
    Word pixels = 117440512;
    Word lodPixels = pixels;
    const Word halfFrameWidth =
        view.options.width / 2; // B3D_SetFrameBitmap uses the complete destination bitmap.
    if (depth >= halfFrameWidth && depth && !(node.flags & InstanceFlag::IgnoreProjectedSize)) {
        pixels = mulDiv(node.scaledSize, halfFrameWidth, depth);
    }
    if (depth > 639) {
        lodPixels = mulDiv(node.scaledSize, 640, depth);
        if (!lodPixels) {
            lodPixels = 1;
        }
    }
    if (node.detailThreshold > 0 && pixels < node.detailThreshold) {
        node.flags2 |= InstanceFlag2::DisableBumpMapping;
    } else if (pixels < 20) {
        node.flags2 |= 0x180000;
    }
    if (view.camera.cameraFlags & CameraFlag::LowDetail) {
        node.flags2 |= 0x180000;
        if (pixels < 20) {
            pixels = 0;
        }
    }
    if (pixels < std::max(node.detailLevel, node.parent ? node.parent->detailLevel : 0) || pixels <= 0) {
        node.flags &= ~InstanceFlag::Visible;
        return;
    }
    const auto* body = bodies.load(node.bodyId);
    Word last = body ? Word(body->meshes.size()) - 1 : 0;
    if (body && last >= 0 && !(node.flags & InstanceFlag::FixedBodyPart)) {
        Word lod = 0;
        if ((view.options.renderFlags & RenderFlag::AutomaticQualityControl) && lodPixels <= 31) {
            lodPixels = mulDiv(lodPixels, view.options.adaptiveDetail + 10, 110);
        }
        if (byDistance) {
            Word nearSurface = sub(depth, total);
            lod = (nearSurface > 7000000) + (nearSurface > 15500000) + (nearSurface > 21000000) +
                  (nearSurface > 28500000);
            if (lod) {
                lod = std::min(lod, last);
                const auto& mesh = body->meshes[lod];
                if (mesh.lodPixelThreshold <= 1 ||
                    mesh.vertices.size() < body->meshes[std::max(lod - 1, 0)].vertices.size() / 3) {
                    --lod;
                }
            }
        } else {
            for (Word i = last; i > 0; --i) {
                // TC 0x0047dda2 and AP 0x0047d442 truncate the x87 product directly.
                // FL 0x00496892 rounds to float first, e.g. 20 * 1.15f becomes 23.
                const Word threshold = body->meshes[i].lodPixelThreshold;
                const double scaled = gameEdition() == GameEdition::FL
                                          ? float(threshold) * view.options.lodScale
                                          : double(threshold) * view.options.lodScale;
                if (lodPixels < truncateToWord(scaled)) {
                    lod = i;
                    break;
                }
            }
        }
        if (view.camera.cameraFlags & CameraFlag::LowDetail) {
            ++lod;
        } else if (view.options.viewDistance > 2) {
            --lod;
        }
        node.bodyPartIndex = view.options.viewDistance > 3 ? 0 : std::clamp(lod, 0, last);
    }
    if (node.bodyPartIndex > 0 && node.bodyPartIndex == last && (node.flags & InstanceFlag::HideLastLod)) {
        node.flags &= ~InstanceFlag::Visible;
    } else {
        node.flags = (node.flags & ~0x100u) | InstanceFlag::Visible;
    }
    if (node.bodyPartIndex > 2) {
        node.flags2 |= InstanceFlag2::DisableBumpMapping;
    }
}

void visibilityTree(SceneInstance& node, const SceneView& view, SceneGraph& graph, BodyStore& bodies,
                    bool byDistance) {
    // ORIGINAL_BEHAVIOR: FixedBodyPart skips LOD selection after this reset, pinning the first mesh.
    node.bodyPartIndex = 0;
    node.flags2 &= ~0x180000u;
    byDistance |= !node.parent && (node.flags & InstanceFlag::DistanceLod);
    if (node.flags & InstanceFlag::Invisible) {
        node.flags &= ~InstanceFlag::Visible;
    }
    if (node.flags2 & InstanceFlag2::HasBones) {
        return;
    }
    if (node.parent && (node.flags & InstanceFlag::RequireParentFullDetail) &&
        (!(node.parent->flags & InstanceFlag::Visible) || node.parent->bodyPartIndex > 0)) {
        node.flags &= ~InstanceFlag::Visible;
    }
    if (node.flags & InstanceFlag::Visible) {
        // ORIGINAL_BEHAVIOR: A streak in front of the near plane skips its children's LOD traversal too.
        if ((node.flags & InstanceFlag::StarfieldStreak) &&
            add(node.scaledSize, node.cameraPosition.z) >= 0) {
            return;
        }
        selectDetail(node, view, graph, bodies, byDistance);
    }
    for (auto* child : node.children) {
        visibilityTree(*child, view, graph, bodies, byDistance);
    }
}

// I3D_DrawInstanceTree. Linux 0x08076aa0 | Windows 0x00496de0
void faceCamera(SceneInstance& node, SceneInstance& camera) {
    Basis basis;
    if (node.flags & InstanceFlag::FaceCamera) {
        Vec3 f = normalize(node.worldPosition - camera.position);
        Vec3 up{0, kFixedOne, 0};
        auto& last = camera.billboardOrientation(node);
        constexpr Word kKeepBillboardUpDot = 62259; // 0.95 in 16.16.
        if (dot(last.axis(2), f) > kKeepBillboardUpDot) {
            up = last.axis(1);
        }
        Vec3 right = normalize(cross(up, f));
        basis.setAxis(0, right);
        basis.setAxis(1, cross(f, right));
        basis.setAxis(2, f);

    } else if (node.flags & InstanceFlag::UseCameraRotation) {
        if (node.flags & InstanceFlag::StarfieldStreak) {
            return;
        }
        basis = camera.rotation;
    } else if (node.flags & InstanceFlag::UseCameraRoll) {
        fromEuler(basis, {0, 0, camera.accumulatedRoll});
        if (node.rotation.rows[2][2] > 64879) {
            multiply(node.rotation, basis, basis);
        }
        multiply(basis, camera.rotation, node.worldRotation);
        return;
    } else if (node.flags & InstanceFlag::FaceCameraAroundUpAxis) {
        Vec3 up = node.worldRotation.axis(1);
        Vec3 right = normalize(cross(up, node.worldPosition - camera.position));
        node.worldRotation.setAxis(0, right);
        node.worldRotation.setAxis(2, cross(right, up));
        return;
    } else {
        return;
    }
    if (node.rotation.rows[2][2] > 64879) {
        multiply(node.rotation, basis, node.worldRotation);
    } else {
        node.worldRotation = basis;
    }
    if (node.flags & InstanceFlag::FaceCamera) {
        camera.billboardOrientation(node) = node.worldRotation;
    }
}

void drawInstanceMesh(SceneInstance& node, SceneView& view, SceneGraph& graph, BodyStore& bodies,
                      SceneRenderDevice& device, bool fog, QueuedMeshParts& queue) {
    if (!(node.flags & InstanceFlag::Visible) || node.bodyId < 0) {
        return;
    }
    auto* body = bodies.find(node.bodyId);
    if (!body || static_cast<unsigned>(node.bodyPartIndex) >= body->meshes.size()) {
        return;
    }

    if (node.totalSize < 0) {
        graph.totalSize(node);
    }
    if (view.uranusStarfieldBody < 0 && (view.camera.cameraFlags & 0xc00000) == 0x400000) {
        view.uranusStarfieldBody =
            bodies.resolveBody("environments\\nebulae\\uranus\\nebula_uranus_stars_01");
    }
    faceCamera(node, view.camera);
    selectInstanceLights(view, node);
    if (graph.textureAnimations) {
        for (auto& animation : node.textures) {
            if (graph.textureAnimations->update(animation, view.clock)) {
                node.flags |= InstanceFlag::TextureAnimationFinished;
            }
        }
    }

    auto& mesh = body->meshes[node.bodyPartIndex];
    if (!mesh.rendering) {
        return;
    }
    for (std::size_t index = 0; index < mesh.parts.size(); ++index) {
        auto& part = mesh.parts[index];
        if (part.flags & MeshPart::CockpitPosition) {
            continue;
        }
        if (!(node.flags & InstanceFlag::RollTowardCamera) && !(part.flags & MeshPart::AllTransparent) &&
            !(node.flags2 & InstanceFlag2::QueueMeshParts)) {
            QueuedMeshParts::drawPart({node, *body, mesh, index, node.cameraPosition.z, fog}, part, view,
                                      bodies, device);
            continue;
        }

        Vec3 offset =
            transformByRows(transformByColumns(part.centroid, node.worldRotation), view.camera.rotation);
        Word depth = add(node.cameraPosition.z, fixedMul(offset.z, node.size));
        queue.add({node, *body, mesh, index, depth, fog}, part);
    }
}

// I3D_DrawInstanceTree. Linux 0x08076aa0 | Windows 0x00496de0
void drawTree(SceneInstance& node, SceneView& view, SceneGraph& graph, BodyStore& bodies,
              SceneRenderDevice& device, bool fog, QueuedMeshParts& queue) {
    drawInstanceMesh(node, view, graph, bodies, device, fog, queue);
    if ((node.flags & (InstanceFlag::Visible | InstanceFlag::LensflareSource)) ==
            (InstanceFlag::Visible | InstanceFlag::LensflareSource) &&
        (view.camera.cameraFlags & CameraFlag::Lensflares)) {
        graph.projectLensflare(node, view);
    }
    for (auto* child : node.children) {
        if (node.flags2 & InstanceFlag2::FogPass) {
            child->flags2 |= InstanceFlag2::FogPass;
            drawTree(*child, view, graph, bodies, device, true, queue);
            child->flags2 &= ~InstanceFlag2::FogPass;
        } else {
            drawTree(*child, view, graph, bodies, device, fog, queue);
        }
    }
}

} // namespace

// S3D_ClearBuffersWithColor. Linux 0x0816ee70 | Windows 0x004dbca0
unsigned cameraClearMask(const SceneInstance& camera, std::uint32_t renderFlags) {
    if (camera.deviceViewport == CameraViewport::Released) {
        return 0;
    }
    const auto cameraFlags = camera.cameraFlags;
    const bool depth = (cameraFlags & (CameraFlag::DepthBuffer | CameraFlag::ClearDepth)) ==
                       (CameraFlag::DepthBuffer | CameraFlag::ClearDepth);
    if (!(cameraFlags & CameraFlag::ClearColor) && !depth) {
        return 0;
    }
    unsigned mask = cameraFlags & CameraFlag::ClearColor ? ClearColor : 0;
    if (depth && (renderFlags & RenderFlag::DepthBuffer)) {
        mask |= ClearDepth;
    }
    if ((cameraFlags & CameraFlag::ClearStencil) && (renderFlags & RenderFlag::StencilBuffer)) {
        mask |= ClearStencil;
    }
    return mask;
}

// B3D_CollectLightsForCamera. Linux 0x08074820 | Windows 0x00495970
std::vector<SceneInstance*> collectCameraLights(const JobScene& scene, const SceneInstance& camera) {
    std::vector<SceneInstance*> lights;
    auto consider = [&](SceneInstance* node) {
        if (!(node->flags & InstanceFlag::Light) || lights.size() >= 254) {
            return;
        }
        Word distance = maxAbs(node->worldPosition - camera.position);
        if (!(node->flags & (InstanceFlag::SpotLight | InstanceFlag::PointLight)) ||
            node->lightRange > distance || fixedDiv(node->lightRange, distance) > 3276) {
            lights.push_back(node);
        }
    };
    // ORIGINAL_BEHAVIOR: The camera considers scene roots and their immediate children only.
    for (auto* root : scene.instances) {
        consider(root);
    }
    for (auto* root : scene.instances) {
        for (auto* child : root->children) {
            consider(child);
        }
    }
    return lights;
}

// I3D_TransformPositionToCamera. Linux 0x08073460 | Windows 0x00494760
void transformPositionToCamera(SceneInstance& node, const SceneInstance& camera) {
    node.cameraPosition = transformByRows(node.worldPosition - camera.position, camera.rotation);
}

// SC3D_Rotate. Linux 0x080739f0 | Windows 0x00494cd0
static void rotateForCamera(SceneInstance& node, const SceneInstance& camera) {
    if (node.flags2 & InstanceFlag2::CameraRelativePosition) {
        node.worldPosition = node.position + camera.position;
    }
    node.flags |= InstanceFlag::Visible;
    transformPositionToCamera(node, camera);
    if (node.soundId > 0) {
        node.soundVelocity = transformByRows(node.velocity - camera.velocity, camera.rotation);
    }
    if (node.flags & InstanceFlag::Light) {
        updateLightTransform(node);
    }
    // ORIGINAL_BEHAVIOR: This test examines only the positive side of each camera-space axis.
    if (std::max({node.cameraPosition.x, node.cameraPosition.y, node.cameraPosition.z}) > 100000000) {
        node.flags2 |= InstanceFlag2::FarFromCamera;
    } else {
        node.flags2 &= ~InstanceFlag2::FarFromCamera;
    }
}

// Linux 0x08073580 | Windows 0x00494890
void updateWorldTransforms(SceneInstance& root) {
    for (auto* child : root.children) {
        Vec3 offset = transformByColumns(child->position, root.worldRotation);
        if (!(root.flags & InstanceFlag::IgnoreScaleForChildOffsets)) {
            offset = {fixedMul(offset.x, root.scale.x), fixedMul(offset.y, root.scale.y),
                      fixedMul(offset.z, root.scale.z)};
        }
        if (child->flags & InstanceFlag::RelativeToParentSize) {
            offset = scale(offset, root.size);
        }
        child->worldPosition = root.worldPosition + offset;
        if (child->flags &
            (InstanceFlag::FaceCamera | InstanceFlag::UseCameraRotation | InstanceFlag::UseCameraRoll)) {
            child->worldRotation = child->rotation;
        } else {
            multiply(child->rotation, root.worldRotation, child->worldRotation);
        }
        updateWorldTransforms(*child);
    }
}

namespace {
SceneView makeView(JobScene& scene, SceneInstance& camera, RenderDefinitions& defs,
                   const RenderFrameOptions& o, Word clock) {
    SceneView view{scene, camera, o, defs, clock};
    const auto output = o.outputViewport();
    view.x = fixedMul(camera.viewport[2], output.width);
    view.y = fixedMul(camera.viewport[0], output.height);
    view.width = fixedMul(sub(camera.viewport[3], camera.viewport[2]), output.width);
    view.height = fixedMul(sub(camera.viewport[1], camera.viewport[0]), output.height);
    view.view = sceneViewMatrix(camera, scene.systemScale);
    view.projection = cameraProjectionMatrix(camera, o.scaleX, o.scaleY);
    view.viewProjection = product(cameraViewMatrix(camera, scene.systemScale), view.projection);
    return view;
}

// S3D_MakeCubeFaceViewMatrix, S3D_BeginEnvironmentMapView. Linux 0x0817a490, 0x08172a80 | Windows 0x004e8480, 0x004df510
FloatMatrix cubeView(SceneInstance& camera, unsigned face) {
    constexpr Vec3 kDirections[]{{kFixedOne, 0, 0},  {-kFixedOne, 0, 0}, {0, kFixedOne, 0},
                                 {0, -kFixedOne, 0}, {0, 0, kFixedOne},  {0, 0, -kFixedOne}};
    // SDL GPU and D3D9 both render to the top-left origin used by DDS cube faces.
    const Vec3 forward = kDirections[face];
    const Vec3 up = face == 2   ? Vec3{0, 0, -kFixedOne}
                    : face == 3 ? Vec3{0, 0, kFixedOne}
                                : Vec3{0, kFixedOne, 0};
    // D3D_ExportViewMatrixQ16 (Windows 0x004e83b0) transposes the view matrix.
    // Culling and preciseModelView read the camera axes as rows.
    camera.rotation.setAxis(0, cross(up, forward));
    camera.rotation.setAxis(1, up);
    camera.rotation.setAxis(2, forward);
    FloatMatrix m = FloatMatrix::identity();
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            m.row[i][j] = camera.rotation.rows[j][i] * kFixedToFloat;
        }
    }
    return m;
}

// SC3D_SubmitInstancesAndSceneBuffers. Linux 0x08077d60 | Windows 0x00497e00
void submitSceneMeshes(SceneView& view, SceneGraph& graph, BodyStore& bodies, SceneRenderDevice& device,
                       bool isLensflare) {
    auto& scene = view.scene;
    if (device.supportsSceneBuffers() && !scene.buffers) {
        scene.buffers = bodies.createSceneBuffers();
    }
    SceneBuffers* buffers = device.supportsSceneBuffers() ? scene.buffers.get() : nullptr;
    std::set<Word> passes;
    if (isLensflare) {
        passes.insert(0);
    } else {
        for (auto* root : scene.instances) {
            passes.insert(root->renderPass);
        }
    }
    for (Word pass : passes) {
        auto& queue = *graph.queuedParts;
        for (bool fog : {true, false}) {
            if (fog && !(view.camera.cameraFlags & CameraFlag::DrawFogPass)) {
                continue;
            }
            // ORIGINAL_BEHAVIOR: Each submission resets the transparent queue, including the normal pass following a fog pass.
            queue.recycle();
            if (buffers) {
                buffers->prepare(view, bodies, pass);
            }
            for (auto* root : scene.instances) {
                if (root->renderPass != pass) {
                    continue;
                }
                if (buffers && buffers->queue(*root, view, bodies)) {
                    continue;
                }
                if ((view.camera.cameraFlags & CameraFlag::Fog) && !(root->flags & InstanceFlag::IgnoreFog)) {
                    Word distance = floatDistance(root->worldPosition - view.camera.position);
                    Word radius = graph.totalSize(*root);
                    bool inFog = add(distance, radius) >= view.camera.fogStart;
                    if (inFog && sub(distance, radius) > fogEnd(view)) {
                        continue;
                    }
                    if (fog && !inFog) {
                        continue;
                    }
                } else if (fog) {
                    continue;
                }
                if (fog) {
                    root->flags2 |= InstanceFlag2::FogPass;
                }
                drawTree(*root, view, graph, bodies, device, fog, queue);
                if (fog) {
                    root->flags2 &= ~InstanceFlag2::FogPass;
                }
            }
            if (buffers) {
                buffers->draw(view, device);
            }
        }
        queue.submit(view, bodies, graph, device);
    }
}

// Linux 0x08074740 | Windows in B3D_RenderScenes 0x0048bbf0
void clearTemporaryFlags(SceneInstance& node) {
    visitInstanceTree(node,
                      [](SceneInstance& instance) { instance.flags &= ~InstanceFlag::CullWhenCameraInside; });
}
}

// B3D_RenderScenes. Linux 0x080692f0 | Windows 0x0048bbf0
void renderScenes(SceneGraph& graph, BodyStore& bodies, SceneRenderDevice& device,
                  const RenderFrameOptions& options) {
    graph.lightSlots = device.lightSlotCount();
    if (options.width <= 0 || options.height <= 0) {
        return;
    }
    auto* lensflareScene = graph.createLensflareScene();
    for (auto* scene : graph.jobs.scenes) {
        if (scene != lensflareScene) {
            for (auto* node : scene->instances) {
                animate(*node);
            }
        }
    }
    graph.beginLensflareFrame();
    if (!graph.queuedParts) {
        graph.queuedParts = std::make_shared<QueuedMeshParts>();
    }
    device.beginFrame();
    std::vector<SceneInstance*> cameras;
    for (auto* scene : graph.jobs.scenes) {
        if (scene == lensflareScene) {
            continue;
        }
        for (auto* root : scene->instances) {
            root->worldPosition = root->position;
            root->worldRotation = root->rotation;
            updateWorldTransforms(*root);
        }
        for (auto* root : scene->instances) {
            if (root->flags2 & InstanceFlag2::HasBones) {
                bindBones(*root, bodies, options.renderFlags2);
            }
        }
        SceneInstance* particleCamera = nullptr;
        if (scene->flags & SceneFlag::Active) {
            for (auto* camera : scene->cameras) {
                if (!(camera->cameraFlags & CameraFlag::Active)) {
                    continue;
                }
                cameras.push_back(camera);
                if (camera->cameraFlags & CameraFlag::DrawParticles) {
                    particleCamera = camera;
                }
            }
        }
        if (particleCamera) {
            scene->flags |= SceneFlag::HasParticles;
            if (options.particles) {
                if (!scene->particles) {
#ifdef _WIN32
                    scene->particles = system::makeRecord<SceneParticles, 6, 0x650>();
#else
                    scene->particles = system::makeRecord<SceneParticles, 6, 0x654>();
#endif
                }
                scene->particles->geometry = options.particles(*scene, *particleCamera);
                device.updateParticles(*scene, scene->particles->geometry);
            } else {
                scene->particles.reset();
            }
        } else if (scene->flags & SceneFlag::HasParticles) {
            if (graph.releaseSceneParticles) {
                graph.releaseSceneParticles(*scene);
            }
            scene->particles.reset();
            scene->flags &= ~SceneFlag::HasParticles;
        }
    }
    system::nativeSort(std::span(cameras), [](const auto* a, const auto* b) {
        return int(a->priority > b->priority) - int(a->priority < b->priority);
    });
    auto beginView = [&](const SceneView& view) {
        if (options.uploadTextures) {
            options.uploadTextures();
        }
        device.beginView(view);
        if (graph.beginViewSound) {
            graph.beginViewSound(view.camera);
        }
    };
    auto endView = [&](const SceneView& view) {
        if (graph.endViewSound) {
            graph.endViewSound(view.camera);
        }
        device.endView(view);
    };
    auto rotateScene = [&](const SceneView& view) {
        auto& camera = view.camera;
        for (auto* root : view.scene.instances) {
            if (camera.cameraFlags & CameraFlag::WrapStarfield) {
                wrapStarfield(*root, camera, graph, bodies);
            }
            visitInstanceTree(*root, [&](SceneInstance& node) { rotateForCamera(node, camera); });
        }
    };
    auto drawView = [&](SceneView& view, bool isLensflare) {
        auto* camera = &view.camera;
        auto& scene = view.scene;
        if (view.width <= 0 || view.height <= 0) {
            return;
        }
        rotateScene(view);
        if (view.environmentFace < 0) {
            view.lights = collectCameraLights(scene, *camera);
            beginView(view);
            if (camera->causticId && graph.textureAnimations) {
                graph.textureAnimations->update(camera->causticAnimation, view.clock);
            }
        }
        for (auto* root : scene.instances) {
            visibilityTree(*root, view, graph, bodies, false);
        }
        if (graph.updateSceneSound) {
            graph.updateSceneSound(scene, *camera);
        }
        submitSceneMeshes(view, graph, bodies, device, isLensflare);

        if (view.environmentFace >= 0) {
            return;
        }
        if ((camera->cameraFlags & CameraFlag::DrawParticles) && scene.particles) {
            device.drawParticles(view, scene.particles->geometry);
        }
        if (isLensflare && graph.fadeValue) {
            device.drawFade(view, graph.fadeValue);
        }
        endView(view);
        if (!isLensflare && lensflareScene) {
            graph.setActive(*lensflareScene, true);
            if (!(camera->cameraFlags & CameraFlag::SkipLensflareOcclusion)) {
                graph.checkLensflareVisibility(view);
            }
        }
    };
    auto viewFor = [&](SceneInstance& camera) {
        auto view = makeView(*camera.scene, camera, bodies.rendering(), options, graph.jobs.clock);
        view.lightSlots = graph.lightSlots;
        view.environmentReady = (graph.flags & SceneGraphFlag::EnvironmentMapReady) != 0;
        view.lensflare = camera.scene == lensflareScene;
        return view;
    };
    bool composited = false;
    for (auto* camera : cameras) {
        if (!composited && camera->priority > 17) {
            if (options.renderFlags2 & RenderFlag2::GlowFilter) {
                device.composite(options);
            }
            composited = true;
        }
        if (camera->cameraFlags & CameraFlag::RenderEnvironmentMap) {
            if (!(camera->scene->flags & SceneFlag::RenderEnvironmentMap) ||
                (options.renderFlags2 & RenderFlag2::DisableEnvironmentMapping) ||
                ((graph.flags & SceneGraphFlag::EnvironmentMapReady) &&
                 (!(graph.flags & SceneGraphFlag::UpdateEnvironmentMap) || options.averageFps <= 10))) {
                continue;
            }
            // SC3D_DrawToEnvMap. Linux 0x08077c30 | Windows 0x00497ce0
            if (auto* source = camera->environmentSource()) {
                camera->position = source->position;
                if (device.beginEnvironment()) {
                    for (unsigned face = 0; face < 6; ++face) {
                        if (!device.selectEnvironmentFace(face)) {
                            break;
                        }
                        auto view = viewFor(*camera);
                        view.view = cubeView(*camera, face);
                        view.viewProjection =
                            product(cameraViewMatrix(*camera, view.scene.systemScale), view.projection);
                        view.environmentFace = int(face);
                        view.y = 0;
                        view.x = 0;
                        view.width = view.height = 256;
                        // ORIGINAL_BEHAVIOR: Sample lights before moving camera-relative roots on each face.
                        view.lights = collectCameraLights(view.scene, *camera);
                        updateCameraMotion(*camera, graph.jobs.clock);
                        drawView(view, false);
                    }
                    device.finishEnvironment();
                }
                graph.flags = (graph.flags & ~SceneGraphFlag::UpdateEnvironmentMap) |
                              SceneGraphFlag::EnvironmentMapReady;
            }
            continue;
        }
        updateCameraMotion(*camera, graph.jobs.clock);
        auto view = viewFor(*camera);
        drawView(view, false);
    }
    for (auto* camera : cameras) {
        if (camera->fadeValue) {
            auto flags = camera->cameraFlags;
            camera->cameraFlags &= ~(CameraFlag::ClearColor | CameraFlag::ClearDepth);
            auto view = viewFor(*camera);
            // ORIGINAL_BEHAVIOR: Fades repeat rotation without another visibility or LOD pass.
            rotateScene(view);
            beginView(view);
            device.drawFade(view, camera->fadeValue);
            endView(view);
            camera->cameraFlags = flags;
        }
    }
    if (!cameras.empty() && lensflareScene && (lensflareScene->flags & SceneFlag::Active) &&
        !lensflareScene->cameras.empty()) {
        graph.updateLensflareInstances(options.scaleX, options.scaleY);
        auto view = viewFor(*lensflareScene->cameras.front());
        drawView(view, true);
    }
    if (!graph.screenOverlay.empty() && lensflareScene && !lensflareScene->cameras.empty()) {
        auto view = viewFor(*lensflareScene->cameras.front());
        Word diffuse = bodies.rendering().textureId(graph.screenOverlay + "_diff");
        Word alpha = bodies.rendering().textureId(graph.screenOverlay + "_alpha8");
        device.drawOverlay(view, diffuse, alpha, graph.screenOverlayTiled != 0);
    }
    device.endFrame();
    if ((graph.flags & SceneGraphFlag::Recording) && options.captureFrame) {
        options.captureFrame();
    }
    if (!(graph.flags & SceneGraphFlag::Replay)) {
        for (auto* scene : graph.jobs.scenes) {
            if (scene != lensflareScene) {
                for (auto* node : scene->instances) {
                    clearTemporaryFlags(*node);
                }
            }
        }
    }
    if ((graph.flags & SceneGraphFlag::Replay) && options.replayFrame) {
        options.replayFrame();
    }
}
} // namespace x3::engine3d
