#pragma once

#include "engine3d/render/render_material.hpp"

namespace x3fl::system {
struct SystemState;
}

namespace x3fl::video {
class Display;
struct Rect;
}

namespace x3fl::engine3d {

// The display owns the window. The renderer owns its swapchain and all device resources.
class GPURenderer final : public SceneRenderDevice {
public:
    explicit GPURenderer(video::TextureLoader&);
    ~GPURenderer() override;
    void initialize(video::Display&, system::SystemState&);
    bool prepareShaderResources(const RenderFrameOptions&);
    DrawableViewport drawableViewport() const;
    void present();
    void fill(video::Rect, std::uint32_t);
    void drawScreenImage(const video::Bitmap&, video::Rect source, video::Rect destination, bool blend);
    bool saveScreen(const std::filesystem::path&);

    TextureOverride textureOverride;
    void releaseTexture(Word id) override;
    void uploadMovieFrame(Word id, const RenderTexture&);
    void beginFrame() override;
    void beginView(const SceneView&) override;
    void clearCameraBuffers(const SceneInstance&, std::uint32_t renderFlags) override;
    bool beginEnvironment() override;
    bool selectEnvironmentFace(unsigned face) override;
    void finishEnvironment() override;
    void composite(const RenderFrameOptions&) override;
    void draw(const SceneView&, const DrawPart&) override;

    bool supportsSceneBuffers() const override {
        return true;
    }

    void drawBatch(const SceneView&, const BodyBatch&, const MaterialBatch&) override;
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
