#include "gpu_resources.hpp"

#include "engine3d/render/scene_buffers.hpp"
#include "video/touch/draw.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace x3::engine3d::gpu {

[[noreturn]] void fail(const char* operation) {
    throw std::runtime_error(std::string(operation) + ": " + SDL_GetError());
}

Image createImage(SDL_GPUDevice* device, unsigned width, unsigned height, SDL_GPUTextureUsageFlags usage,
                  SDL_GPUTextureFormat format, SDL_GPUSampleCount samples, unsigned levels, bool cube) {
    SDL_GPUTextureCreateInfo info{};
    info.type = cube ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = usage;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = cube ? 6 : 1;
    info.num_levels = levels;
    info.sample_count = samples;
    Texture texture(SDL_CreateGPUTexture(device, &info), {device});
    if (!texture) {
        fail("Creating GPU texture");
    }
    return {std::move(texture), width, height, info.layer_count_or_depth, levels, format};
}

Transfer createTransfer(SDL_GPUDevice* device, SDL_GPUTransferBufferUsage usage, unsigned bytes) {
    SDL_GPUTransferBufferCreateInfo info{usage, bytes};
    Transfer transfer(SDL_CreateGPUTransferBuffer(device, &info), {device});
    if (!transfer) {
        fail("Creating GPU transfer buffer");
    }
    return transfer;
}

Uploads::~Uploads() {
    if (copy_) {
        SDL_EndGPUCopyPass(copy_);
    }
    if (commands_) {
        SDL_CancelGPUCommandBuffer(commands_);
    }
}

SDL_GPUCopyPass* Uploads::copyPass() {
    if (!commands_ && !(commands_ = SDL_AcquireGPUCommandBuffer(device_))) {
        fail("Acquiring upload commands");
    }
    if (!copy_ && !(copy_ = SDL_BeginGPUCopyPass(commands_))) {
        fail("Beginning GPU upload");
    }
    return copy_;
}

void Uploads::submit() {
    if (copy_) {
        SDL_EndGPUCopyPass(std::exchange(copy_, nullptr));
    }
    if (commands_ && !SDL_SubmitGPUCommandBuffer(std::exchange(commands_, nullptr))) {
        fail("Submitting GPU uploads");
    }
    used_ = vertexOffset_ = 0;
}

// Append to unused space. Only cycle on wrap, so in-flight draws keep the previous backing store.
SDL_GPUTransferBufferLocation Uploads::stage(const void* data, std::size_t bytes) {
    if (bytes > UINT32_MAX - 511u) {
        throw std::length_error("GPU transfer exceeds 4 GiB");
    }
    const unsigned size = (unsigned(bytes) + 511u) & ~511u;
    if (size > capacity_) {
        used_ = 0;
        capacity_ = std::max(4u << 20, size);
        staging_ = createTransfer(device_, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, capacity_);
    }
    if (size > capacity_ - used_) {
        used_ = 0;
    }
    auto* mapped = static_cast<std::byte*>(SDL_MapGPUTransferBuffer(device_, staging_.get(), used_ == 0));
    if (!mapped) {
        fail("Mapping GPU transfer buffer");
    }
    std::memcpy(mapped + used_, data, bytes);
    SDL_UnmapGPUTransferBuffer(device_, staging_.get());
    const SDL_GPUTransferBufferLocation location{staging_.get(), used_};
    used_ += size;
    return location;
}

Buffer Uploads::createBuffer(SDL_GPUBufferUsageFlags usage, std::size_t size) {
    if (size > UINT32_MAX) {
        throw std::length_error("Geometry buffer exceeds 4 GiB");
    }
    SDL_GPUBufferCreateInfo info{usage, unsigned(size)};
    Buffer buffer(SDL_CreateGPUBuffer(device_, &info), {device_});
    if (!buffer) {
        fail("Creating geometry buffer");
    }
    return buffer;
}

Buffer Uploads::geometry(std::span<const std::uint8_t> data, SDL_GPUBufferUsageFlags usage) {
    auto buffer = createBuffer(usage, data.size());
    const auto source = stage(data.data(), data.size());
    const SDL_GPUBufferRegion destination{buffer.get(), 0, unsigned(data.size())};
    SDL_UploadToGPUBuffer(copyPass(), &source, &destination, false);
    return buffer;
}

SDL_GPUBufferBinding Uploads::stream(std::span<const std::byte> data) {
    const auto source = stage(data.data(), data.size());
    const unsigned size = unsigned(data.size());
    if (size > vertexCapacity_) {
        vertexCapacity_ = std::max(1u << 20, size);
        vertices_ = createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, vertexCapacity_);
        vertexOffset_ = 0;
    }
    if (size > vertexCapacity_ - vertexOffset_) {
        vertexOffset_ = 0;
    }
    const SDL_GPUBufferRegion region{vertices_.get(), vertexOffset_, size};
    SDL_UploadToGPUBuffer(copyPass(), &source, &region, vertexOffset_ == 0);
    vertexOffset_ += size;
    return {vertices_.get(), region.offset};
}

namespace {
SDL_GPUTextureFormat nativeFormat(video::Format format) {
    switch (format) {
    case video::Format::Dxt1:
        return SDL_GPU_TEXTUREFORMAT_BC1_RGBA_UNORM;
    case video::Format::Dxt3:
        return SDL_GPU_TEXTUREFORMAT_BC2_RGBA_UNORM;
    case video::Format::Dxt5:
        return SDL_GPU_TEXTUREFORMAT_BC3_RGBA_UNORM;
    default:
        return colorFormat;
    }
}
}

void Uploads::upload(Image& image, const video::Bitmap& bitmap) {
    if (bitmap.faces[0].empty() || bitmap.width <= 0 || bitmap.height <= 0 ||
        (bitmap.cube && bitmap.width != bitmap.height)) {
        image = {};
        return;
    }
    const unsigned w = bitmap.width, h = bitmap.height;
    const unsigned available = std::bit_width(std::max(w, h));
    const unsigned supplied = std::min(available, unsigned(bitmap.faces[0].size()));
    auto format = nativeFormat(bitmap.faces[0][0].format);
    const auto type = bitmap.cube ? SDL_GPU_TEXTURETYPE_CUBE : SDL_GPU_TEXTURETYPE_2D;
    if (format != colorFormat &&
        ((w | h) % 4 || !SDL_GPUTextureSupportsFormat(device_, format, type, SDL_GPU_TEXTUREUSAGE_SAMPLER))) {
        format = colorFormat;
    }
    // Compressed chains are sampled as authored. Generating missing levels requires a renderable format.
    unsigned levels = supplied;
    if (format == colorFormat && !bitmap.cube && bitmap.mipFilter != video::MipFilter::Base) {
        levels = std::clamp(unsigned(std::max(bitmap.requestedLevels, 1)), supplied, available);
    }
    const bool generate = levels > supplied;
    if (image.width != w || image.height != h || image.layers != (bitmap.cube ? 6 : 1) ||
        image.levels != levels || image.format != format) {
        image = createImage(device_, w, h, generate ? sampledTarget : SDL_GPU_TEXTUREUSAGE_SAMPLER, format,
                            SDL_GPU_SAMPLECOUNT_1, levels, bitmap.cube);
    }
    for (unsigned face = 0; face < image.layers; ++face) {
        const auto& chain = bitmap.faces[face];
        for (unsigned level = 0; level < (generate ? 1u : supplied); ++level) {
            const unsigned width = std::max(w >> level, 1u), height = std::max(h >> level, 1u);
            if (level >= chain.size() || chain[level].width != int(width) ||
                chain[level].height != int(height)) {
                image = {};
                return;
            }
            const auto& src = chain[level];
            const bool convert = format == colorFormat && (src.format != video::Format::Rgba ||
                                                           (src.pitch && src.pitch != int(width * 4)));
            const auto rgbaImage = convert ? video::rgbaPixels(src) : video::ImageLevel{};
            const auto& pixels = convert ? rgbaImage.pixels : src.pixels;
            const auto bytes = SDL_CalculateGPUTextureFormatSize(format, width, height, 1);
            if (!bytes || pixels.size() < bytes) {
                image = {};
                return;
            }
            const auto location = stage(pixels.data(), bytes);
            const SDL_GPUTextureTransferInfo source{location.transfer_buffer, location.offset};
            const SDL_GPUTextureRegion destination{
                image.texture.get(), level, face, 0, 0, 0, width, height, 1};
            SDL_UploadToGPUTexture(copyPass(), &source, &destination, face == 0 && level == 0);
        }
    }
    if (generate) {
        SDL_EndGPUCopyPass(std::exchange(copy_, nullptr));
        SDL_GenerateMipmapsForGPUTexture(commands_, image.texture.get());
    }
}

SDL_GPUSampler* Pipelines::sampler(Sampling key) {
    auto& sampler = samplers_[key];
    if (!sampler) {
        SDL_GPUSamplerCreateInfo info{};
        info.min_filter = key.nearestMin ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
        info.mag_filter = key.nearestMag ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
        info.mipmap_mode = key.mip == video::MipFilter::Linear ? SDL_GPU_SAMPLERMIPMAPMODE_LINEAR
                                                               : SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
        info.max_lod = key.mip == video::MipFilter::Base ? 0.f : 32.f;
        info.address_mode_u = info.address_mode_v = info.address_mode_w =
            key.wrap ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
        info.enable_anisotropy = key.anisotropy > 1 && !key.nearestMin && !key.nearestMag;
        info.max_anisotropy = float(std::max(1, key.anisotropy));
        sampler = Sampler(SDL_CreateGPUSampler(device_, &info), {device_});
        if (!sampler) {
            fail("Creating texture sampler");
        }
    }
    return sampler.get();
}

SDL_GPUShader* Pipelines::shader(ShaderProgram program, bool vertex, unsigned features) {
    const auto& binary = shaderBinary(program, vertex, features);
    auto& shader = shaders_[&binary];
    if (!shader) {
        SDL_GPUShaderCreateInfo info{};
        info.code = binary.code.data();
        info.code_size = binary.code.size();
        info.entrypoint = binary.entrypoint;
        info.format = shaderFormat;
        info.stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
        info.num_samplers = std::popcount(binary.samplerMask);
        info.num_uniform_buffers = binary.uniformCount;
        shader = Shader(SDL_CreateGPUShader(device_, &info), {device_});
        if (!shader) {
            fail("Creating GPU shader");
        }
    }
    return shader.get();
}

namespace {
constexpr SDL_GPUBlendFactor factors[] = {SDL_GPU_BLENDFACTOR_ZERO,
                                          SDL_GPU_BLENDFACTOR_ONE,
                                          SDL_GPU_BLENDFACTOR_SRC_COLOR,
                                          SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR,
                                          SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                                          SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                          SDL_GPU_BLENDFACTOR_DST_ALPHA,
                                          SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA,
                                          SDL_GPU_BLENDFACTOR_DST_COLOR,
                                          SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR,
                                          SDL_GPU_BLENDFACTOR_SRC_ALPHA_SATURATE};

// The alpha component of a color factor uses its corresponding alpha factor.
SDL_GPUBlendFactor alphaFactor(BlendFactor factor) {
    switch (factor) {
    case BlendFactor::SrcColor:
        return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    case BlendFactor::InvSrcColor:
        return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    case BlendFactor::DstColor:
        return SDL_GPU_BLENDFACTOR_DST_ALPHA;
    case BlendFactor::InvDstColor:
        return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
    case BlendFactor::SrcAlphaSaturate:
        return SDL_GPU_BLENDFACTOR_ONE;
    default:
        return factors[unsigned(factor)];
    }
}

struct VertexInput {
    SDL_GPUVertexBufferDescription buffer{};
    SDL_GPUVertexAttribute attributes[5]{};
    unsigned count{};

    VertexInput(Layout layout, unsigned mask) {
        auto add = [&](unsigned location, SDL_GPUVertexElementFormat format, unsigned offset) {
            if (mask & (1u << location)) {
                attributes[count++] = {location, 0, format, offset};
            }
        };
        switch (layout) {
        case Layout::Mesh:
        case Layout::Tangents:
            buffer.pitch = layout == Layout::Tangents ? 48 : 32;
            add(0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, 0);
            add(1, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, 16);
            add(2, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, 24);
            add(3, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, 32);
            add(4, SDL_GPU_VERTEXELEMENTFORMAT_HALF4, 40);
            break;
        case Layout::Batch:
            buffer.pitch = sizeof(SceneBatchVertex);
            add(0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(SceneBatchVertex, position));
            add(1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(SceneBatchVertex, uv));
            add(2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(SceneBatchVertex, color));
            break;
        case Layout::Particle: {
            using Vertex = effects::ParticleVertex;
            buffer.pitch = sizeof(Vertex);
            add(0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, offsetof(Vertex, position));
            add(1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, uv));
            add(2, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(Vertex, color));
            add(3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, cornerOffset));
            break;
        }
        case Layout::Overlay:
            buffer.pitch = sizeof(video::touch::Vertex);
            add(0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(video::touch::Vertex, x));
            add(1, SDL_GPU_VERTEXELEMENTFORMAT_UBYTE4_NORM, offsetof(video::touch::Vertex, r));
            add(2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(video::touch::Vertex, u));
            break;
        case Layout::Quad:
            buffer.pitch = 16;
            add(0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 0);
            add(1, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 8);
            break;
        }
    }
};
}

void Pipelines::prepareScene(SDL_GPUSampleCount samples, bool glow) {
    // Metal links shader stages at pipeline creation. Prepare common flight states while
    // loading so a camera turn or the first particle burst doesn't stall the frame.
    auto warm = [&](PipelineKey key) {
        key.depthTarget = true;
        key.samples = samples;
        get(key);
    };
    for (auto program : {ShaderProgram::BaseNormalShip, ShaderProgram::XtStandardLighting}) {
        unsigned mask = ShaderFeature::Bump | ShaderFeature::TwoSided;
        if (program == ShaderProgram::XtStandardLighting) {
            mask |= ShaderFeature::XtFresnel;
        }
        for (unsigned features = 0; features <= mask; ++features) {
            const bool cull = !(features & ShaderFeature::TwoSided);
            PipelineKey hull{program, features, Layout::Tangents, Depth::Write, cull};
            if (glow) {
                warm(hull);
            }
            hull.mask = rgb;
            warm(hull);
            // Fading hulls switch to depth reads. Cutouts retain the write pipeline above.
            hull.blend = true;
            hull.depth = Depth::Read;
            warm(hull);
        }
    }

    for (bool cull : {false, true}) {
        PipelineKey depth{ShaderProgram::ZOnly, 0, Layout::Tangents, Depth::Write, cull};
        depth.mask = 0;
        warm(depth);
        depth.program = ShaderProgram::ZOnlyAlpha;
        warm(depth);
        const unsigned features = cull ? 0 : ShaderFeature::TwoSided;
        warm({ShaderProgram::AdditiveEffect, features, Layout::Mesh, Depth::Read, cull, true,
              BlendFactor::One, BlendFactor::InvSrcColor, rgba, AlphaBlend::Screen});
        warm({ShaderProgram::AdditiveEffect, features, Layout::Mesh, Depth::Read, cull, true,
              BlendFactor::One, BlendFactor::One, rgba, AlphaBlend::Screen});
    }
    warm({ShaderProgram::BaseNormalShip, ShaderFeature::TwoSided, Layout::Tangents, Depth::Read, false, true,
          BlendFactor::One, BlendFactor::InvSrcColor, rgb});
    warm({ShaderProgram::BaseNormalShip, 0, Layout::Mesh, Depth::Off, true, true, BlendFactor::One,
          BlendFactor::One, rgb});
    warm({ShaderProgram::BaseNormalShip, 0, Layout::Mesh, Depth::Read, false, true, BlendFactor::One,
          BlendFactor::One, rgb});
    warm({ShaderProgram::Texenv, ShaderFeature::TwoSided, Layout::Mesh, Depth::Off, false, true,
          BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha, rgb});
    warm({ShaderProgram::AdEffects, ShaderFeature::TwoSided, Layout::Tangents, Depth::Read, false, true,
          BlendFactor::SrcColor, BlendFactor::InvSrcColor, rgba, AlphaBlend::Add});
    warm({ShaderProgram::SceneBufferAlpha, 0, Layout::Batch, Depth::Off, false, true, BlendFactor::SrcAlpha,
          BlendFactor::InvSrcAlpha, rgb});
    warm({ShaderProgram::SceneBuffer, 0, Layout::Batch, Depth::Read, false, true, BlendFactor::One,
          BlendFactor::InvSrcColor});
    warm({ShaderProgram::Particle, 0, Layout::Particle, Depth::Read, false, true, BlendFactor::SrcColor,
          BlendFactor::InvSrcColor, rgb});
}

SDL_GPUGraphicsPipeline* Pipelines::get(PipelineKey key) {
    // Depth-only passes inherit the material's flags, which have no effect on their output.
    if (key.program == ShaderProgram::ZOnly) {
        key.features = 0;
        key.blend = false;
    }
    if (!key.blend) {
        key.source = BlendFactor::One;
        key.destination = BlendFactor::Zero;
    }
    auto& pipeline = pipelines_[key];
    if (pipeline) {
        return pipeline.get();
    }
    SDL_GPUGraphicsPipelineCreateInfo info{};
    info.vertex_shader = shader(key.program, true, key.features);
    info.fragment_shader = shader(key.program, false, key.features);
    const VertexInput input(key.layout, shaderBinary(key.program, true, key.features).attributeMask);
    info.vertex_input_state = {&input.buffer, 1, input.attributes, input.count};
    info.primitive_type =
        key.layout == Layout::Quad ? SDL_GPU_PRIMITIVETYPE_TRIANGLESTRIP : SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
    info.rasterizer_state.cull_mode = key.cull ? SDL_GPU_CULLMODE_FRONT : SDL_GPU_CULLMODE_NONE;
    info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
    info.rasterizer_state.enable_depth_clip = true;
    info.multisample_state.sample_count = key.samples;
    auto& depth = info.depth_stencil_state;
    depth.enable_depth_test = key.depthTarget && key.depth != Depth::Off;
    depth.enable_depth_write =
        depth.enable_depth_test && (key.depth == Depth::Write || key.depth == Depth::Clear);
    depth.compare_op = key.depth == Depth::Clear ? SDL_GPU_COMPAREOP_ALWAYS : SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
    SDL_GPUColorTargetDescription color{key.targetFormat};
    auto& blend = color.blend_state;
    blend.enable_blend = key.blend;
    blend.src_color_blendfactor = factors[unsigned(key.source)];
    blend.dst_color_blendfactor = factors[unsigned(key.destination)];
    switch (key.alpha) {
    case AlphaBlend::MatchColor:
        blend.src_alpha_blendfactor = alphaFactor(key.source);
        blend.dst_alpha_blendfactor = alphaFactor(key.destination);
        break;
    case AlphaBlend::Clear:
        blend.src_alpha_blendfactor = blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
        break;
    case AlphaBlend::Screen:
        blend.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
        break;
    case AlphaBlend::Add:
        blend.src_alpha_blendfactor = blend.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
        break;
    }
    blend.color_blend_op = blend.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    blend.enable_color_write_mask = true;
    blend.color_write_mask = key.mask;
    info.target_info = {&color, 1, depthFormat, key.depthTarget};
    pipeline = Pipeline(SDL_CreateGPUGraphicsPipeline(device_, &info), {device_});
    if (!pipeline) {
        fail("Creating graphics pipeline");
    }
    return pipeline.get();
}
} // namespace x3::engine3d::gpu
