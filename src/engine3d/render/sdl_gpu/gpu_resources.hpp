#pragma once

#include "gpu_shaders.hpp"

#include <map>
#include <unordered_map>

namespace x3::engine3d::gpu {

inline constexpr auto colorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
inline constexpr auto depthFormat = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
inline constexpr auto sampledTarget = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;

[[noreturn]] void fail(const char* operation);

template <class T, auto release> struct Release {
    SDL_GPUDevice* device{};

    void operator()(T* value) const {
        release(device, value);
    }
};
template <class T, auto release> using Resource = std::unique_ptr<T, Release<T, release>>;
using Buffer = Resource<SDL_GPUBuffer, SDL_ReleaseGPUBuffer>;
using Transfer = Resource<SDL_GPUTransferBuffer, SDL_ReleaseGPUTransferBuffer>;
using Texture = Resource<SDL_GPUTexture, SDL_ReleaseGPUTexture>;
using Sampler = Resource<SDL_GPUSampler, SDL_ReleaseGPUSampler>;
using Pipeline = Resource<SDL_GPUGraphicsPipeline, SDL_ReleaseGPUGraphicsPipeline>;
using Shader = Resource<SDL_GPUShader, SDL_ReleaseGPUShader>;

struct Image {
    Texture texture;
    unsigned width{}, height{};
    unsigned layers{}, levels{};
    SDL_GPUTextureFormat format{};
};

Image createImage(SDL_GPUDevice* device, unsigned width, unsigned height, SDL_GPUTextureUsageFlags usage,
                  SDL_GPUTextureFormat format = colorFormat,
                  SDL_GPUSampleCount samples = SDL_GPU_SAMPLECOUNT_1, unsigned levels = 1, bool cube = false);
Transfer createTransfer(SDL_GPUDevice*, SDL_GPUTransferBufferUsage, unsigned bytes);

// Record copies separately so discovering a new mesh or bitmap during a draw needn't
// interrupt the current render pass. Submit these commands before the frame that uses them.
class Uploads {
public:
    explicit Uploads(SDL_GPUDevice* device) : device_(device) {}

    ~Uploads();
    void submit();
    Buffer geometry(std::span<const std::uint8_t>, SDL_GPUBufferUsageFlags);
    SDL_GPUBufferBinding stream(std::span<const std::byte>);
    void upload(Image&, const video::Bitmap&);

private:
    SDL_GPUDevice* device_;
    SDL_GPUCommandBuffer* commands_{};
    SDL_GPUCopyPass* copy_{};
    Transfer staging_;
    unsigned capacity_{}, used_{};
    Buffer vertices_;
    unsigned vertexCapacity_{}, vertexOffset_{};

    SDL_GPUCopyPass* copyPass();
    SDL_GPUTransferBufferLocation stage(const void*, std::size_t);
    Buffer createBuffer(SDL_GPUBufferUsageFlags, std::size_t);
};

struct Sampling {
    bool wrap{}, nearestMin{}, nearestMag{};
    video::MipFilter mip{};
    int anisotropy{};
    auto operator<=>(const Sampling&) const = default;
};

enum class Layout { Mesh, Tangents, Batch, Particle, Quad, Overlay };
enum class Depth { Off, Read, Write, Clear };
enum class AlphaBlend { MatchColor, Clear, Screen, Add };
inline constexpr unsigned rgb =
    SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
inline constexpr unsigned rgba = rgb | SDL_GPU_COLORCOMPONENT_A;

struct PipelineKey {
    ShaderProgram program{};
    unsigned features{};
    Layout layout{};
    Depth depth{};
    bool cull{};
    bool blend{};
    BlendFactor source{BlendFactor::SrcAlpha}, destination{BlendFactor::InvSrcAlpha};
    unsigned mask{rgba};
    AlphaBlend alpha{};
    bool depthTarget{};
    SDL_GPUSampleCount samples{};
    SDL_GPUTextureFormat targetFormat{colorFormat};
    auto operator<=>(const PipelineKey&) const = default;
};

class Pipelines {
public:
    explicit Pipelines(SDL_GPUDevice* device) : device_(device) {}

    SDL_GPUSampler* sampler(Sampling);
    SDL_GPUGraphicsPipeline* get(PipelineKey);
    SDL_GPUShader* shader(ShaderProgram, bool vertex, unsigned features);
    void prepareScene(SDL_GPUSampleCount samples, bool glow);

private:
    SDL_GPUDevice* device_;
    std::map<Sampling, Sampler> samplers_;
    std::map<PipelineKey, Pipeline> pipelines_;
    std::unordered_map<const ShaderBinary*, Shader> shaders_;
};
} // namespace x3::engine3d::gpu
