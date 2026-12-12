#pragma once

#include "effects/particle_buffer.hpp"
#include "engine3d/float_matrix.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "render_mesh.hpp"

namespace x3::engine3d {

FloatMatrix cameraViewMatrix(const SceneInstance& camera, float systemScale);
FloatMatrix instanceWorldMatrix(const SceneInstance& node, float systemScale);
FloatMatrix cameraProjectionMatrix(const SceneInstance& camera, Word scaleX, Word scaleY);

struct DrawableViewport {
    int x{}; // Top-left origin in render target pixels.
    int y{};
    int width{};
    int height{};
};

struct RenderFrameOptions {
    int width{};
    int height{};
    Word scaleX{kFixedOne};
    Word scaleY{kFixedOne};
    Word viewDistance{2};
    Word adaptiveDetail{100};
    Word averageFps{};
    float lodScale{1};
    std::uint32_t renderFlags{0x500};
    std::uint32_t renderFlags2{};
    Word interfaceScale{1};
    Word shaderQuality{2};
    Word anisotropic{};
    std::function<void()> uploadTextures;
    std::function<void()> captureFrame;
    std::function<void()> replayFrame;
    std::function<effects::ParticleBuffer(const JobScene&, const SceneInstance&)> particles;

    // Cameras, HUD geometry and Story use width/height. The GPU rasterizes into the drawable.
    DrawableViewport drawable{};

    DrawableViewport outputViewport() const {
        return drawable.width > 0 && drawable.height > 0 ? drawable : DrawableViewport{0, 0, width, height};
    }
};

std::vector<SceneInstance*> collectCameraLights(const JobScene&, const SceneInstance&);

// B3DState::selected_lights. Linux 0x080765a0 | Windows 0x004969e0
struct SelectedLights {
    struct Slot {
        SceneInstance* node{};
        Word intensity{};
    };

    std::array<Slot, 8> slots;
    std::size_t count{};
};

struct FrustumPlane {
    Float3 normal;
    float offset{};
};

struct SceneView {
    JobScene& scene;
    SceneInstance& camera;
    const RenderFrameOptions& options;
    const RenderDefinitions& definitions;
    Word clock{};
    int x{};
    int y{};
    int width{};
    int height{};
    FloatMatrix view;
    FloatMatrix projection;
    FloatMatrix viewProjection;
    FloatMatrix viewInverse;
    std::array<FrustumPlane, 6> clipPlanes;
    std::vector<SceneInstance*> lights;
    int environmentFace{-1};
    bool environmentReady{};
    bool lensflare{};
    Word uranusStarfieldBody{-1};
    std::optional<SelectedLights> selectedLights;
    std::size_t lightSlots{8};
};

struct DrawPart {
    SceneInstance& node;
    const ModelBody& body;
    const ModelMesh& mesh;
    std::size_t part{};
    Word depth{};
    bool fogPass{};
};

FloatMatrix instanceTransformMatrix(const SceneView& view, const DrawPart& draw);

struct MeshTransform {
    FloatMatrix world;
    FloatMatrix worldInverseTranspose;
    FloatMatrix view;
    FloatMatrix viewInverse;
    FloatMatrix projection;
    FloatMatrix clip;
};

using InvertDrawMatrix = std::function<bool(const FloatMatrix&, FloatMatrix&)>;
MeshTransform prepareMeshTransform(const SceneView&, const DrawPart&, const InvertDrawMatrix& invert = {});
struct MaterialBatch;
struct BodyBatch;

class SceneRenderDevice {
public:
    virtual ~SceneRenderDevice() = default;

    std::size_t lightSlotCount() const {
        return lightSlots_;
    }

    virtual void clearTextureBindings(bool) {}

    virtual void releaseTexture(Word) {}

    virtual void beginFrame() {}

    virtual void beginView(const SceneView&) = 0;

    virtual void clearCameraBuffers(const SceneInstance&, std::uint32_t) {}

    virtual bool beginEnvironment() {
        return false;
    }

    virtual bool selectEnvironmentFace(unsigned) {
        return false;
    }

    virtual void finishEnvironment() {}

    virtual void composite(const RenderFrameOptions&) {}

    virtual void draw(const SceneView&, const DrawPart&) = 0;

    virtual bool supportsSceneBuffers() const {
        return false;
    }

    virtual void drawBatch(const SceneView&, const BodyBatch&, const MaterialBatch&) {}

    virtual void updateParticles(const JobScene&, const effects::ParticleBuffer&) {}

    virtual void drawParticles(const SceneView&, const effects::ParticleBuffer&) {}

    virtual void drawFade(const SceneView&, std::uint32_t) {}

    virtual void drawOverlay(const SceneView&, Word, Word, bool) {}

    virtual void endView(const SceneView&) {}

    virtual void endFrame() {}

protected:
    std::size_t lightSlots_{8};
};

enum CameraClearBuffer : unsigned { ClearColor = 1, ClearDepth = 2, ClearStencil = 4 };

unsigned cameraClearMask(const SceneInstance&, std::uint32_t renderFlags);
void updateWorldTransforms(SceneInstance& root);
void transformPositionToCamera(SceneInstance& node, const SceneInstance& camera);
void renderScenes(SceneGraph& graph, BodyStore& bodies, SceneRenderDevice& device,
                  const RenderFrameOptions& options);

} // namespace x3::engine3d
