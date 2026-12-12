#pragma once

#include "engine3d/render/render_material.hpp"

namespace x3fl::system {
struct SystemState;
}

namespace x3fl::engine3d {

class D3DRenderer final : public SceneRenderDevice {
public:
    explicit D3DRenderer(video::TextureLoader&);
    ~D3DRenderer() override;
    D3DRenderer(const D3DRenderer&) = delete;
    D3DRenderer& operator=(const D3DRenderer&) = delete;
    bool initialize(void* direct3DDevice9);
    void applyDeviceSettings(system::SystemState& settings);
    bool prepareShaderResources(const RenderFrameOptions& options);
    void release();
    void onLostDevice(SceneGraph& graph);
    void onResetDevice(SceneGraph& graph);
    TextureOverride textureOverride;
    std::function<void(Word, int)> changeTextureReference;
    std::function<void(std::string_view)> report;
    void clearTextureBindings(bool resetRenderState) override;
    void S3D_ResetAlphaAndCullState();
    void releaseTexture(Word id) override;
    void uploadMovieFrame(Word id, const RenderTexture& frame);
    void beginFrame() override;
    void beginView(const SceneView&) override;
    void clearCameraBuffers(const SceneInstance& camera, std::uint32_t renderFlags) override;
    bool beginEnvironment() override;
    bool selectEnvironmentFace(unsigned face) override;
    void finishEnvironment() override;
    void composite(const RenderFrameOptions&) override;
    void draw(const SceneView&, const DrawPart&) override;

    bool supportsSceneBuffers() const override {
        return state_ != nullptr;
    }

    void drawBatch(const SceneView&, const BodyBatch&, const MaterialBatch&) override;
    void updateParticles(const JobScene&, const effects::ParticleBuffer&) override;
    void drawParticles(const SceneView&, const effects::ParticleBuffer&) override;
    void drawFade(const SceneView&, std::uint32_t) override;
    void drawOverlay(const SceneView&, Word diffuse, Word alpha, bool tiled) override;
    void endFrame() override;

private:
    struct State;
    std::unique_ptr<State> state_;
    video::TextureLoader& textures_;
};
} // namespace x3fl::engine3d
