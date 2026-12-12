#include "gpu_renderer.hpp"

#include "engine3d/render/scene_buffers.hpp"
#include "game/profile.hpp"
#include "gpu_resources.hpp"
#include "video/display.hpp"

#ifdef __ANDROID__
#include <SDL3/SDL_log.h>
#endif
#include <SDL3/SDL_surface.h>
#include <algorithm>
#include <bit>
#include <cstdlib>
#include <utility>

namespace x3::engine3d {
using namespace gpu;
namespace RenderFlag2 = system::RenderFlag2;

namespace {
struct Device {
    std::unique_ptr<SDL_GPUDevice, decltype(&SDL_DestroyGPUDevice)> handle{nullptr, SDL_DestroyGPUDevice};
    SDL_Window* window{};

    Device(SDL_Window* target, bool vsync) {
#ifdef NDEBUG
        constexpr bool debug = false;
#else
        constexpr bool debug = true;
#endif
#ifdef __ANDROID__
        // Mobile Vulkan implementations may omit features unused by these pipelines.
        const auto props = SDL_CreateProperties();
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, debug);
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
        SDL_SetBooleanProperty(props, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN,
                               false);
        handle.reset(SDL_CreateGPUDeviceWithProperties(props));
        SDL_DestroyProperties(props);
#else
        handle.reset(SDL_CreateGPUDevice(shaderFormat, debug, nullptr));
#endif
        if (!handle || !SDL_ClaimWindowForGPUDevice(handle.get(), target)) {
            fail("Opening SDL GPU display");
        }
        window = target;
        if (!vsync) {
            for (auto mode : {SDL_GPU_PRESENTMODE_IMMEDIATE, SDL_GPU_PRESENTMODE_MAILBOX}) {
                if (SDL_WindowSupportsGPUPresentMode(handle.get(), window, mode) &&
                    SDL_SetGPUSwapchainParameters(handle.get(), window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                                  mode)) {
                    break;
                }
            }
        }
    }

    ~Device() {
        SDL_ReleaseWindowFromGPUDevice(handle.get(), window);
    }
};

struct CachedTexture {
    Image image;
    std::weak_ptr<video::Bitmap> source;
    std::uint64_t revision{};
};

struct Geometry {
    Buffer vertices, indices;
};

struct Quad {
    float left{-1}, top{1}, right{1}, bottom{-1};
    float u0{}, v0{}, u1{1}, v1{1};

    void offsetUV(float du, float dv) {
        u0 += du;
        u1 += du;
        v0 += dv;
        v1 += dv;
    }
};

// D3D9 samples integer pixel centers. SDL GPU's first sample is half a pixel to the right and down.
FloatMatrix pixelCenterTransform(FloatMatrix matrix, const SceneView& view) {
    const float x = 1.f / view.width, y = 1.f / view.height;
    for (auto& row : matrix.row) {
        row[0] += row[3] * x;
        row[1] -= row[3] * y;
    }
    return matrix;
}

Float4 unpack(std::uint32_t color) {
    return {float(color >> 16 & 255) / 255, float(color >> 8 & 255) / 255, float(color & 255) / 255,
            float(color >> 24) / 255};
}

SDL_FColor background(const SceneInstance& camera) {
    const auto color = camera.backgroundColor;
    return {color.x / 255.f, color.y / 255.f, color.z / 255.f, 0};
}

SDL_GPUSampleCount sampleCount(SDL_GPUDevice* device, const system::SystemState& settings) {
    if (settings.renderFlags & system::RenderFlag::Antialiasing) {
#ifdef _WIN32
        // The Windows registry indexes 2x, 4x, 6x, 8x. As in D3D9, fall back to 2x for unsupported 6x.
        const int requested = settings.antialias == 3 ? 3 : settings.antialias == 1 ? 2 : 1;
#else
        const int requested = std::min(3, settings.antialias);
#endif
        for (int n = requested; n > 0; --n) {
            auto samples = SDL_GPUSampleCount(n);
            if (SDL_GPUTextureSupportsSampleCount(device, colorFormat, samples) &&
                SDL_GPUTextureSupportsSampleCount(device, depthFormat, samples)) {
                return samples;
            }
        }
    }
    return SDL_GPU_SAMPLECOUNT_1;
}

int anisotropy(int mode) {
#ifdef _WIN32
    // VideoFilterMode is a zero-based list in the Windows registry. AF Mode in YAML uses zero for off.
    return mode < 0 ? 0 : mode >= 1 && mode <= 3 ? 2 << mode : 2;
#else
    return 1 << std::clamp(mode, 0, 4);
#endif
}

PipelineKey quadPipeline(ShaderProgram program = ShaderProgram::RenderPrimitive) {
    return {program, 0, Layout::Quad};
}
}

struct GPURenderer::State {
    GPURenderer& owner;
    video::Display& display;
    Device context;
    SDL_GPUDevice* device{context.handle.get()};
    Uploads uploads{device};
    Pipelines pipelines{device};
    SDL_GPUSampleCount samples;
    std::unordered_map<Word, CachedTexture> textures;
    using Mesh = std::weak_ptr<RenderMesh>;
    std::map<Mesh, std::unordered_map<const RenderGroup*, Geometry>, std::owner_less<Mesh>> meshes;
    Image blank, black, blackCube;
    Image defaults[7];
    Image scene, multisample, depth, environment, environmentDepth, bloom[2];
    unsigned faces{};
    SDL_GPUCommandBuffer* commands{};
    SDL_GPURenderPass* pass{};
    SDL_GPUGraphicsPipeline* bound{};
    const Image* passDepth{};
    SDL_GPUSampleCount passSamples{};
    unsigned pendingClear{};
    SDL_FColor clearColor{};

    State(GPURenderer& renderer, video::Display& display, const system::SystemState& settings)
        : owner(renderer), display(display), context(display.sdlWindow(), settings.verticalSync),
          samples(sampleCount(device, settings)) {
        video::Bitmap pixel;
        pixel.width = pixel.height = 1;
        pixel.faces[0].push_back({1, 1, video::Format::Rgba, {0, 0, 0, 0}});
        uploads.upload(blank, pixel);
        pixel.faces[0][0].pixels[3] = 255;
        uploads.upload(black, pixel);
        pixel.cube = true;
        for (unsigned i = 1; i < 6; ++i) {
            pixel.faces[i] = pixel.faces[0];
        }
        uploads.upload(blackCube, pixel);
    }

    ~State() {
        endPass();
        if (commands) {
            SDL_CancelGPUCommandBuffer(commands);
        }
        SDL_WaitForGPUIdle(device);
    }

    SDL_GPUCommandBuffer* frame() {
        if (!commands && !(commands = SDL_AcquireGPUCommandBuffer(device))) {
            fail("Acquiring GPU frame");
        }
        return commands;
    }

    void endPass() {
        if (pass) {
            SDL_EndGPURenderPass(std::exchange(pass, nullptr));
            bound = nullptr;
        }
    }

#ifdef __ANDROID__
    std::vector<video::touch::Vertex> controls;
    bool reducedRendering{};

    // Draw once, after scaling the game. The retained scene must never accumulate
    // translucent buttons when Story updates only a small part of a menu.
    void drawControls(SDL_GPUTexture* swapchain, unsigned width, unsigned height) {
        display.drawTouchControls(controls);
        if (controls.empty() || !width || !height) {
            return;
        }
        auto vertices = uploads.stream(std::as_bytes(std::span(controls)));
        uploads.submit();
        SDL_GPUColorTargetInfo target{};
        target.texture = swapchain;
        target.load_op = SDL_GPU_LOADOP_LOAD;
        target.store_op = SDL_GPU_STOREOP_STORE;
        passDepth = nullptr;
        passSamples = SDL_GPU_SAMPLECOUNT_1;
        pass = SDL_BeginGPURenderPass(commands, &target, 1, nullptr);
        if (!pass) {
            fail("Drawing touch controls");
        }
        PipelineKey key{ShaderProgram::Overlay, 0, Layout::Overlay};
        key.targetFormat = SDL_GetGPUSwapchainTextureFormat(device, context.window);
        key.blend = true;
        key.alpha = AlphaBlend::Screen;
        ShaderUniforms transform{};
        transform.tint = {2.f / width, -2.f / height, 0, 0};
        SDL_GPUTextureSamplerBinding hud{scene.texture.get(), pipelines.sampler({})};
        bind(key, transform, vertices, {&hud, 1});
        SDL_DrawGPUPrimitives(pass, unsigned(controls.size()), 1, 0, 0);
        endPass();
    }
#endif

    void setViewport(SDL_Rect rect) {
        const SDL_GPUViewport area{float(rect.x), float(rect.y), float(rect.w), float(rect.h), 0, 1};
        SDL_SetGPUViewport(pass, &area);
        // An animated inset can cross a screen edge. Keep its projection and clip only the scissor.
        const SDL_Rect bounds{0, 0, int(scene.width), int(scene.height)};
        SDL_Rect visible{};
        SDL_GetRectIntersection(&rect, &bounds, &visible);
        SDL_SetGPUScissor(pass, &visible);
    }

    void beginPass(const Image& image, unsigned clear, SDL_FColor color = {}, unsigned layer = 0) {
        endPass();
        passDepth = &image == &scene ? &depth : &image == &environment ? &environmentDepth : nullptr;
        passSamples = &image == &scene ? samples : SDL_GPU_SAMPLECOUNT_1;
        const bool msaa = passSamples != SDL_GPU_SAMPLECOUNT_1;
        SDL_GPUColorTargetInfo target{};
        target.texture = msaa ? multisample.texture.get() : image.texture.get();
        target.layer_or_depth_plane = layer;
        target.load_op = (clear & ClearColor) ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        target.clear_color = color;
        target.store_op = msaa ? SDL_GPU_STOREOP_RESOLVE_AND_STORE : SDL_GPU_STOREOP_STORE;
        if (msaa) {
            target.resolve_texture = scene.texture.get();
        }
        SDL_GPUDepthStencilTargetInfo z{};
        z.texture = passDepth ? passDepth->texture.get() : nullptr;
        z.clear_depth = 1;
        z.load_op = (clear & ClearDepth) ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
        z.store_op = SDL_GPU_STOREOP_STORE;
        z.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
        z.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
        pass = SDL_BeginGPURenderPass(frame(), &target, 1, passDepth ? &z : nullptr);
        if (!pass) {
            fail("Beginning GPU render pass");
        }
    }

    void resize() {
        const auto output = owner.drawableViewport();
        const unsigned w = std::max(output.width, 1), h = std::max(output.height, 1);
        if (scene.width == w && scene.height == h) {
            return;
        }
        endPass();
        scene = createImage(device, w, h, sampledTarget);
        depth = createImage(device, w, h, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, depthFormat, samples);
        if (samples != SDL_GPU_SAMPLECOUNT_1) {
            multisample = createImage(device, w, h, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, colorFormat, samples);
        }
        pendingClear |= ClearColor | ClearDepth;
    }

    void screen() {
        if (!pass || passDepth != &depth || pendingClear) {
            beginPass(scene, std::exchange(pendingClear, 0u), clearColor);
        }
    }

    void fullscreen() {
        screen();
        setViewport({0, 0, int(scene.width), int(scene.height)});
    }

    void bind(PipelineKey key, const ShaderUniforms& uniforms, SDL_GPUBufferBinding vertices,
              std::span<const SDL_GPUTextureSamplerBinding> bindings) {
        key.depthTarget = passDepth != nullptr;
        key.samples = passSamples;
        auto* pipeline = pipelines.get(key);
        if (pipeline != bound) {
            SDL_BindGPUGraphicsPipeline(pass, pipeline);
            bound = pipeline;
        }
        if (shaderBinary(key.program, true, key.features).uniformCount) {
            SDL_PushGPUVertexUniformData(commands, 0, &uniforms, sizeof(uniforms));
        }
        if (shaderBinary(key.program, false, key.features).uniformCount) {
            SDL_PushGPUFragmentUniformData(commands, 0, &uniforms, sizeof(uniforms));
        }
        SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
        if (!bindings.empty()) {
            SDL_BindGPUFragmentSamplers(pass, 0, bindings.data(), unsigned(bindings.size()));
        }
    }

    void quad(PipelineKey key, const Image& texture, const ShaderUniforms& uniforms, Quad q = {},
              Sampling sampling = {}) {
        const float coords[]{q.left, q.top,    q.u0, q.v0, q.right, q.top,    q.u1, q.v0,
                             q.left, q.bottom, q.u0, q.v1, q.right, q.bottom, q.u1, q.v1};
        const auto vertices = uploads.stream(std::as_bytes(std::span(coords)));
        const SDL_GPUTextureSamplerBinding binding{texture.texture.get(), pipelines.sampler(sampling)};
        bind(key, uniforms, vertices, {&binding, 1});
        SDL_DrawGPUPrimitives(pass, 4, 1, 0, 0);
    }

    Quad rectangle(video::Rect r) const {
        const float x = 2.f / display.width(), y = 2.f / display.height();
        return {r.left * x - 1, 1 - r.top * y, r.right * x - 1, 1 - r.bottom * y};
    }

    const Image& update(Word id, const RenderTexture& source) {
        auto& cached = textures[id];
        if (cached.source.lock() != source.bitmap || cached.revision != source.revision) {
            uploads.upload(cached.image, *source.bitmap);
            cached.source = source.bitmap;
            cached.revision = source.revision;
        }
        return cached.image;
    }

    const Image& texture(const SceneView& view, Word id, unsigned unit, bool substitute = true) {
        const auto& defs = view.definitions;
        if (unit == 4 && faces == 6 && view.environmentFace < 0 && view.environmentReady &&
            unsigned(id) < defs.textures.size() &&
            defs.textures[id].name.find("envmap_test") != std::string::npos) {
            return environment;
        }
        if (id > 0 && owner.textureOverride) {
            const auto source = owner.textureOverride(id);
            if (source.bitmap && source.bitmap->cube == (unit == 4)) {
                const auto& image = update(id, source);
                if (image.texture) {
                    return image;
                }
            }
        }
        if (substitute) {
            auto& fallback = defaults[unit];
            if (!fallback.texture) {
                const auto& bitmap = defaultMaterialTexture(owner.textures_, unit);
                if (bitmap && bitmap->cube == (unit == 4)) {
                    uploads.upload(fallback, *bitmap);
                }
            }
            if (fallback.texture) {
                return fallback;
            }
        }
        return unit == 4 ? blackCube : unit == 3 || unit == 5 ? blank : black;
    }

    const Geometry& geometry(const std::shared_ptr<RenderMesh>& mesh, const RenderGroup& group) {
        auto& buffers = meshes[mesh][&group];
        if (!buffers.vertices) {
            buffers.vertices = uploads.geometry(group.vertexData, SDL_GPU_BUFFERUSAGE_VERTEX);
            buffers.indices = uploads.geometry(group.indexData, SDL_GPU_BUFFERUSAGE_INDEX);
        }
        return buffers;
    }
};

GPURenderer::GPURenderer(video::TextureLoader& loader) : textures_(loader) {}

GPURenderer::~GPURenderer() = default;

void GPURenderer::initialize(video::Display& display, system::SystemState& settings) {
    state_ = std::make_unique<State>(*this, display, settings);
    auto& s = *state_;
#ifdef __ANDROID__
    if (const char* reduced = std::getenv("X3_REDUCED_RENDERING")) {
        s.reducedRendering = *reduced == '1';
    }
#endif
    s.resize();
    settings.graphicsApi = SDL_GetGPUDeviceDriver(s.device);
    settings.shaderProfile = shaderFormat == SDL_GPU_SHADERFORMAT_MSL    ? "Metal"
                             : shaderFormat == SDL_GPU_SHADERFORMAT_DXIL ? "DXIL"
                                                                         : "SPIR-V";
    display.multisampleCount = s.samples == SDL_GPU_SAMPLECOUNT_1 ? 0 : 1 << int(s.samples);
    // S_Create3DDevice on hardware supporting ps_3_0. Windows 0x004f2370
    settings.modelLodScale = settings.shaderQuality == 0 ? 1.2f : settings.shaderQuality == 1 ? 1.15f : 1.f;
    if (settings.shaderQuality < 2) {
        settings.renderFlags2 &= ~RenderFlag2::GlowFilter;
    }
    if (!settings.shaderQuality) {
        settings.renderFlags2 |= RenderFlag2::DisableEnvironmentMapping;
    } else {
        settings.renderFlags2 &= ~RenderFlag2::DisableEnvironmentMapping;
    }
    // The translated shaders use the ps_3_0 normal format at all quality settings.
    settings.renderFlags2 &= ~RenderFlag2::LowQualityBumpMaps;
    textures_.shaderNormals = true;
    settings.antialiasName =
        display.multisampleCount ? std::to_string(display.multisampleCount) + "x" : "NONE";
    const int level = anisotropy(settings.anisotropic);
    settings.anisotropicName = (settings.renderFlags2 & RenderFlag2::AnisotropicFiltering) && level > 1
                                   ? std::to_string(level) + "x"
                                   : "NONE";
#ifdef __ANDROID__
    SDL_Log("X3 scene %ux%u, HUD %dx%d, MSAA %s, AF %s", s.scene.width, s.scene.height, display.width(),
            display.height(), settings.antialiasName.c_str(), settings.anisotropicName.c_str());
#endif
}

DrawableViewport GPURenderer::drawableViewport() const {
    const auto r = state_->display.drawableViewport();
#ifdef __ANDROID__
    // Only the reduced preset scales the retained scene before presentation.
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (state_->reducedRendering && (w > 1920 || h > 1080)) {
        const double scale = std::min(1920.0 / w, 1080.0 / h);
        return {0, 0, int(w * scale), int(h * scale)};
    }
#endif
    return {0, 0, r.right - r.left, r.bottom - r.top};
}

bool GPURenderer::prepareShaderResources(const RenderFrameOptions& options) {
    // Compile each distinct module once while the startup screen is visible.
    for (unsigned i = 0; i < unsigned(ShaderProgram::Count); ++i) {
        for (unsigned features = 0; features < (ShaderFeature::XtFresnel << 1); ++features) {
            state_->pipelines.shader(ShaderProgram(i), true, features);
            state_->pipelines.shader(ShaderProgram(i), false, features);
        }
    }
    state_->pipelines.prepareScene(state_->samples, options.renderFlags2 & RenderFlag2::GlowFilter);
    return true;
}

void GPURenderer::releaseTexture(Word id) {
    if (state_) {
        state_->textures.erase(id);
    }
}

void GPURenderer::uploadMovieFrame(Word id, const RenderTexture& frame) {
    if (state_ && frame.bitmap && !frame.bitmap->cube) {
        state_->update(id, frame);
    }
}

void GPURenderer::beginFrame() {
    auto& s = *state_;
    std::erase_if(s.meshes, [](const auto& entry) { return entry.first.expired(); });
    std::erase_if(s.textures, [](const auto& entry) { return entry.second.source.expired(); });
    s.resize();
}

void GPURenderer::clearCameraBuffers(const SceneInstance& camera, std::uint32_t flags) {
    // Post-flip clears belong to the next frame. A fullscreen screenshot may still read the last one.
    auto& s = *state_;
    const auto mask = cameraClearMask(camera, flags);
    if (mask & ClearColor) {
        s.clearColor = background(camera);
    }
    s.pendingClear |= mask & (ClearColor | ClearDepth);
}

void GPURenderer::beginView(const SceneView& view) {
    auto& s = *state_;
    const int w = int(s.scene.width), h = int(s.scene.height);
    // S3D_UpdateCameraViewport (Windows 0x004dbdf0) measures Y from the top of the surface.
    const bool full = !view.x && !view.y && view.width == w && view.height == h;
    if (full) {
        clearCameraBuffers(view.camera, view.options.renderFlags);
    }
    s.screen();
    s.setViewport({view.x, view.y, view.width, view.height});
    if (!full) {
        // Attachment clears would also erase the main camera behind an inset monitor.
        const unsigned mask = cameraClearMask(view.camera, view.options.renderFlags);
        if (mask & (ClearColor | ClearDepth)) {
            auto key = quadPipeline();
            key.mask = mask & ClearColor ? rgba : 0;
            key.depth = mask & ClearDepth ? Depth::Clear : Depth::Off;
            const auto c = background(view.camera);
            ShaderUniforms uniforms{};
            uniforms.tint = {c.r, c.g, c.b, c.a};
            s.quad(key, s.blank, uniforms);
        }
    }
}

bool GPURenderer::beginEnvironment() {
    auto& s = *state_;
    if (!s.environment.texture) {
        s.environment =
            createImage(s.device, 256, 256, sampledTarget, colorFormat, SDL_GPU_SAMPLECOUNT_1, 9, true);
        s.environmentDepth =
            createImage(s.device, 256, 256, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, depthFormat);
    }
    s.faces = 0;
    return true;
}

bool GPURenderer::selectEnvironmentFace(unsigned face) {
    auto& s = *state_;
    s.beginPass(s.environment, ClearColor | ClearDepth, {}, face);
    ++s.faces;
    return true;
}

void GPURenderer::finishEnvironment() {
    auto& s = *state_;
    s.endPass();
    if (s.faces == 6) {
        SDL_GenerateMipmapsForGPUTexture(s.frame(), s.environment.texture.get());
    }
}

// S3D_CompositeRenderTargets. Linux 0x081770d0 | Windows 0x004e6cb0
void GPURenderer::composite(const RenderFrameOptions&) {
    auto& s = *state_;
    const auto w = s.scene.width / 2, h = s.scene.height / 2;
    if (!w || !h) {
        return;
    }
    s.screen();
    if (s.bloom[0].width != w || s.bloom[0].height != h) {
        for (auto& image : s.bloom) {
            image = createImage(s.device, w, h, sampledTarget);
        }
    }
    ShaderUniforms uniforms{};
    // Windows bloom.fb DEFAULT uses the unshifted scene UV, then adds 1/ViewPortSize
    // for the half-resolution glow map. Account for D3D9's integer pixel centers at each size.
    const float dx = 1.f / s.scene.width, dy = 1.f / s.scene.height;
    Quad downsample;
    downsample.offsetUV(-.5f / w, -.5f / h);
    s.beginPass(s.bloom[0], ClearColor);
    s.quad(quadPipeline(ShaderProgram::BloomNormalize), s.scene, uniforms, downsample);
    Quad filter;
    filter.offsetUV(dx - .5f / w, dy - .5f / h);
    for (int i = 0; i < 2; ++i) {
        s.beginPass(s.bloom[1 - i], ClearColor);
        uniforms.material[ShaderUniforms::FilterStep] = {i == 0 ? 2 * dx : 0, i == 1 ? 2 * dy : 0};
        s.quad(quadPipeline(ShaderProgram::BloomFilter), s.bloom[i], uniforms, filter);
    }
    s.screen();
    auto key = quadPipeline(ShaderProgram::BloomCombine);
    key.blend = true;
    key.source = BlendFactor::One;
    key.destination = BlendFactor::InvSrcColor;
    key.alpha = AlphaBlend::Clear;
    Quad combine;
    combine.offsetUV(.5f * dx, .5f * dy);
    s.quad(key, s.bloom[0], uniforms, combine);
}

// S3D_RenderMaterialPasses. Linux 0x0817ca80 | Windows 0x004e1470
void GPURenderer::draw(const SceneView& view, const DrawPart& draw) {
    const auto& mesh = draw.mesh.rendering;
    if (!mesh || draw.part >= mesh->parts.size() ||
        (draw.node.flags & (InstanceFlag::Visible | InstanceFlag::Invisible |
                            InstanceFlag::StarfieldStreak)) != InstanceFlag::Visible) {
        return;
    }
    auto& s = *state_;
    const auto m = prepareMeshTransform(view, draw);
    const auto lights = selectLights(draw, view);
    ShaderUniforms u{};
    u.clip = pixelCenterTransform(m.clip, view);
    u.tint = materialQualityColor(gameEdition() == GameEdition::FL ? draw.node.qualityModifier : 0);
    u.world = m.world;
    u.worldInverseTranspose = m.worldInverseTranspose;
    u.viewInverse = m.viewInverse;
    u.view = m.view;
    u.projection = m.projection;
    u.lights = lights.sources;
    // Windows binds an unclaimed major light as a point light when a shader lacks LightDir_Dir1.
    // Reserve its data once, then vary the active count between materials sharing this mesh.
    int singleDirectionCount = lights.count;
    if (const auto* second = lights.primary[1]) {
        const bool directional = second->flags & InstanceFlag::DirectionalLight;
        if (directional ||
            sub(sub(distance(draw.node.worldPosition, second->worldPosition), second->lightRange),
                draw.node.size) <= 0) {
            const auto& light = *second->deviceLight;
            auto& target = u.lights[singleDirectionCount++];
            target.position = {light.position[0], light.position[1], light.position[2], 0};
            target.diffuse = lights.sources[1].diffuse;
            target.attenuation =
                directional ? Float3{1, 0, 0}
                            : Float3{light.attenuation[0], light.attenuation[1], light.attenuation[2]};
        }
    }
    for (const auto& group : mesh->parts[draw.part].groups) {
        if (group.indexData.empty() || group.vertexData.empty()) {
            continue;
        }
        const auto material = materialPass(draw, group, view, lights, true);
        if (material.result == MaterialResult::EndPart) {
            break;
        }
        PipelineKey key{material.program, material.features,
                        group.usesTangents ? Layout::Tangents : Layout::Mesh};
        key.depth = !material.depthTest ? Depth::Off : material.depthWrite ? Depth::Write : Depth::Read;
        key.cull = material.cull;
        key.blend = material.blend;
        key.source = material.source;
        key.destination = material.destination;
        key.mask = (material.writeColor ? rgb : 0) | (material.writeAlpha ? SDL_GPU_COLORCOMPONENT_A : 0);
        if (material.writeAlpha && material.blend) {
            // These Windows effect passes hard-code separate alpha factors in their state blocks.
            if (material.effect == EffectKind::Effects) {
                key.alpha = AlphaBlend::Screen;
            } else if (material.effect == EffectKind::Advertising) {
                key.alpha = AlphaBlend::Add;
            } else if (material.clearAlpha && material.effect != EffectKind::Engine) {
                key.alpha = AlphaBlend::Clear;
            }
        }
        u.uv = material.uv;
        u.color = material.color;
        const bool oneDirection = key.program == ShaderProgram::Planet ||
                                  key.program == ShaderProgram::Moon || key.program == ShaderProgram::Paranid;
        u.lightCount = float(oneDirection ? singleDirectionCount : lights.count);
        u.fogBias = material.fogBias;
        u.fogSlope = material.fogSlope;
        u.alphaReference = material.alphaTest ? material.alphaReference : -1;
        for (unsigned i = 0; i < u.material.size(); ++i) {
            u.material[i] = material.uniforms[i].value;
        }

        SDL_GPUTextureSamplerBinding bindings[7]{};
        unsigned count = 0;
        auto mask = shaderBinary(key.program, false, key.features).samplerMask;
        while (mask) {
            const unsigned unit = std::countr_zero(mask);
            mask &= mask - 1;
            const auto& image = s.texture(view, material.texture[unit], unit);
            Sampling sampling{};
            if (unit != 4) {
                sampling.wrap = material.wrap;
                sampling.nearestMin = material.nearestMin;
                sampling.nearestMag = material.nearestMag;
                if (material.effect != EffectKind::Gui && image.levels > 1) {
                    sampling.mip = sampling.nearestMag ? video::MipFilter::Nearest : video::MipFilter::Linear;
                }
                if (material.anisotropic && (view.options.renderFlags2 & RenderFlag2::AnisotropicFiltering)) {
                    sampling.anisotropy = anisotropy(view.options.anisotropic);
                }
            }
            bindings[count++] = {image.texture.get(), s.pipelines.sampler(sampling)};
        }
        const auto& buffers = s.geometry(mesh, group);
        s.bind(key, u, {buffers.vertices.get(), 0}, {bindings, count});
        SDL_GPUBufferBinding indices{buffers.indices.get(), 0};
        SDL_BindGPUIndexBuffer(s.pass, &indices,
                               group.largeIndices ? SDL_GPU_INDEXELEMENTSIZE_32BIT
                                                  : SDL_GPU_INDEXELEMENTSIZE_16BIT);
        SDL_DrawGPUIndexedPrimitives(s.pass, unsigned(group.indices()), 1, 0, 0, 0);
    }
}

// S_3DRenderSceneBuffer. Linux 0x081745b0 | Windows 0x004e1080
void GPURenderer::drawBatch(const SceneView& view, const BodyBatch& batch, const MaterialBatch& material) {
    if (!material.buffer || material.buffer->vertices.empty()) {
        return;
    }
    auto& s = *state_;
    const auto& data = material.buffer->vertices;
    const auto vertices = s.uploads.stream(std::as_bytes(std::span(data)));
    const auto& image = s.texture(view, material.texture, 0);
    const bool gui = material.effect == "gui2d";
    const bool dust = material.effect == "stardust";
    const Sampling sampling{!dust, gui, gui, gui ? video::MipFilter::Base : video::MipFilter::Linear};
    const SDL_GPUTextureSamplerBinding binding{image.texture.get(), s.pipelines.sampler(sampling)};
    PipelineKey key{gui || dust ? ShaderProgram::SceneBufferAlpha : ShaderProgram::SceneBuffer, 0,
                    Layout::Batch};
    key.blend = true;
    if (gui || dust) {
        key.mask = rgb;
    } else if (batch.instanceFlags2 & InstanceFlag2::Bullet) {
        key.source = BlendFactor::One;
        key.destination = BlendFactor::InvSrcColor;
        key.depth = Depth::Read;
    } else {
        // ORIGINAL_DEVIATION: The generic INSTANCE technique inherits the last D3DX effect
        // block. SDL batches only retain a texture and effect name, so use source alpha.
        if (material.effect != "engine") {
            key.alpha = AlphaBlend::Screen;
        }
    }
    ShaderUniforms u{};
    u.clip = pixelCenterTransform(gui ? FloatMatrix::identity() : view.viewProjection, view);
    s.bind(key, u, vertices, {&binding, 1});
    SDL_DrawGPUPrimitives(s.pass, unsigned(data.size()), 1, 0, 0);
}

// S_3DRenderParticleSystems. Linux 0x08173ac0 | Windows 0x004e0490
void GPURenderer::drawParticles(const SceneView& view, const effects::ParticleBuffer& particles) {
    if (particles.vertices.empty() || particles.vertices.size() > SceneParticles::kCapacity ||
        particles.batches.empty()) {
        return;
    }
    auto& s = *state_;
    const auto vertices = s.uploads.stream(std::as_bytes(std::span(particles.vertices)));
    PipelineKey key{ShaderProgram::Particle, 0, Layout::Particle, Depth::Read};
    key.blend = true;
    key.mask = rgb;
    ShaderUniforms u{};
    u.view = view.view;
    u.projection = pixelCenterTransform(view.projection, view);
    auto* sampler = s.pipelines.sampler({true, false, false, video::MipFilter::Linear});
    for (const auto& batch : particles.batches) {
        const auto capacity = particles.vertices.size() / 6;
        if (unsigned(batch.materialId) >= view.definitions.materials.size() ||
            batch.firstParticle > capacity || batch.particleCount > capacity - batch.firstParticle) {
            continue;
        }
        const auto& mat = view.definitions.materials[batch.materialId];
        auto blend = [&](BlendFactor src, BlendFactor dst) {
            key.source = src;
            key.destination = dst;
        };
        if (mat.flags & MPF_MULTIPLY) {
            blend(BlendFactor::DstColor, BlendFactor::Zero);
        } else if (mat.flags & MPF_MULTIPLY2X) {
            blend(BlendFactor::DstColor, BlendFactor::SrcColor);
        } else if (mat.flags & MPF_SRCCOLOR) {
            blend(BlendFactor::SrcColor, BlendFactor::InvSrcColor);
        } else if (mat.flags & MPF_DESTINATIONBLEND) {
            blend(BlendFactor::SrcAlpha, BlendFactor::One);
        } else if (mat.flags & MPF_ALPHABLEND) {
            blend(BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha);
        }
        // ORIGINAL_BUG: Unmarked materials retain the previous batch's blend factors.
        constexpr auto useAlpha = MPF_TEXTUREALPHA | MPF_ALPHABLEND;
        u.material[ShaderUniforms::TextureAlpha][0] = (mat.flags & useAlpha) == useAlpha ? 1.f : 0.f;
        const auto& texture = s.texture(view, mat.texture, 0);
        const SDL_GPUTextureSamplerBinding binding{texture.texture.get(), sampler};
        s.bind(key, u, vertices, {&binding, 1});
        SDL_DrawGPUPrimitives(s.pass, unsigned(batch.particleCount * 6), 1, unsigned(batch.firstParticle * 6),
                              0);
    }
}

void GPURenderer::drawFade(const SceneView&, std::uint32_t color) {
    if (color >> 24) {
        auto key = quadPipeline();
        key.blend = true;
        ShaderUniforms u{};
        u.tint = unpack(color);
        state_->quad(key, state_->blank, u);
    }
}

// RenderScreenOverlay. Windows 0x004e7cc0
void GPURenderer::drawOverlay(const SceneView& view, Word diffuse, Word alpha, bool tiled) {
    auto& s = *state_;
    const auto& d = s.texture(view, diffuse, 0, false);
    const auto& a = s.texture(view, alpha, 0, false);
    if (&d == &s.black || &a == &s.black) {
        return;
    }
    s.fullscreen();
    Quad q;
    q.u1 = tiled ? float(view.options.width) / d.width : 1;
    q.v1 = tiled ? float(view.options.height) / d.height : 1;
    const Sampling sampling{tiled, true, true};
    auto key = quadPipeline();
    key.mask = rgb;
    key.blend = true;
    s.quad(key, a, {}, q, sampling);
    key.source = key.destination = BlendFactor::One;
    s.quad(key, d, {}, q, sampling);
}

void GPURenderer::endFrame() {
    // The game can skip a flip while profiling. Finish the offscreen frame independently.
    auto& s = *state_;
    s.endPass();
    s.uploads.submit();
    if (s.commands && !SDL_SubmitGPUCommandBuffer(std::exchange(s.commands, nullptr))) {
        fail("Submitting scene commands");
    }
}

void GPURenderer::fill(video::Rect area, std::uint32_t rgb) {
    auto& s = *state_;
    s.resize();
    s.fullscreen();
    ShaderUniforms u{};
    u.tint = unpack(rgb);
    s.quad(quadPipeline(), s.blank, u, s.rectangle(area));
}

void GPURenderer::drawScreenImage(const video::Bitmap& bitmap, video::Rect src, video::Rect dst, bool blend) {
    if (bitmap.cube || bitmap.faces[0].empty() || bitmap.width <= 0 || bitmap.height <= 0) {
        return;
    }
    auto& s = *state_;
    s.resize();
    s.fullscreen();
    Image image;
    s.uploads.upload(image, bitmap);
    if (!image.texture) {
        return;
    }
    auto key = quadPipeline();
    key.blend = blend;
    auto q = s.rectangle(dst);
    q.u0 = float(src.left) / bitmap.width;
    q.u1 = float(src.right) / bitmap.width;
    q.v0 = float(src.top) / bitmap.height;
    q.v1 = float(src.bottom) / bitmap.height;
    s.quad(key, image, {}, q);
}

// The swapchain is write-only. Keep the scene for bloom, screenshots and incremental UI updates.
void GPURenderer::present() {
    auto& s = *state_;
    if (s.pendingClear) {
        s.screen();
    }
    s.endPass();
    s.uploads.submit();
    SDL_GPUTexture* swapchain{};
    unsigned width{}, height{};
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(s.frame(), s.context.window, &swapchain, &width, &height)) {
        fail("Acquiring GPU swapchain");
    }
    if (swapchain) {
        const auto r = s.display.drawableViewport();
        SDL_GPUBlitInfo blit{};
        blit.source = {s.scene.texture.get(), 0, 0, 0, 0, s.scene.width, s.scene.height};
        blit.destination = {swapchain, 0, 0, 0, 0, width, height};
        if (r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top && unsigned(r.right) <= width &&
            unsigned(r.bottom) <= height) {
            blit.destination = {swapchain,
                                0,
                                0,
                                unsigned(r.left),
                                unsigned(r.top),
                                unsigned(r.right - r.left),
                                unsigned(r.bottom - r.top)};
        }
        blit.load_op = SDL_GPU_LOADOP_CLEAR;
        blit.clear_color.a = 1;
        blit.filter = SDL_GPU_FILTER_LINEAR;
        SDL_BlitGPUTexture(s.commands, &blit);
#ifdef __ANDROID__
        s.drawControls(swapchain, width, height);
#endif
    }
    if (!SDL_SubmitGPUCommandBuffer(std::exchange(s.commands, nullptr))) {
        fail("Presenting GPU frame");
    }
}

bool GPURenderer::saveScreen(const std::filesystem::path& base) {
    auto& s = *state_;
    s.endPass();
    s.uploads.submit();
    const unsigned w = s.scene.width, h = s.scene.height;
    if (std::uint64_t(w) * h * 4 > UINT32_MAX) {
        return false;
    }
    auto transfer = createTransfer(s.device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, w * h * 4);
    auto* copy = SDL_BeginGPUCopyPass(s.frame());
    if (!copy) {
        return false;
    }
    const SDL_GPUTextureRegion source{s.scene.texture.get(), 0, 0, 0, 0, 0, w, h, 1};
    const SDL_GPUTextureTransferInfo destination{transfer.get()};
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);
    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(std::exchange(s.commands, nullptr));
    if (!fence) {
        return false;
    }
    const bool ready = SDL_WaitForGPUFences(s.device, true, &fence, 1);
    SDL_ReleaseGPUFence(s.device, fence);
    if (!ready) {
        return false;
    }
    auto* data = SDL_MapGPUTransferBuffer(s.device, transfer.get(), false);
    if (!data) {
        return false;
    }
    // The scene's alpha channel stores bloom intensity. Export opaque RGB.
    auto* surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBX32, data, w * 4);
    auto path = base;
    path += ".bmp";
    const auto file = path.u8string();
    const bool ok = surface && SDL_SaveBMP(surface, reinterpret_cast<const char*>(file.c_str()));
    SDL_DestroySurface(surface);
    SDL_UnmapGPUTransferBuffer(s.device, transfer.get());
    return ok;
}
} // namespace x3::engine3d
