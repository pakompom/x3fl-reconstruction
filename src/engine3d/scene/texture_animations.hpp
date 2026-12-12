#pragma once

#include "engine3d/assets/render_definitions.hpp"
#include "scene_jobs.hpp"
#include "types/object_types.hpp"

namespace x3fl::engine3d {

namespace TextureAnimationFlag {
inline constexpr std::uint32_t Static = 1u << 0;
inline constexpr std::uint32_t Reverse = 1u << 1;
inline constexpr std::uint32_t RestartAtTag = 1u << 2;
inline constexpr std::uint32_t StoppedAtTag = 1u << 3;
} // namespace TextureAnimationFlag

enum class TextureAnimationKind : Word {
    Loop = 1,
    PingPong,
    OneShot,
    Movie,
    TaggedLoop,
    TaggedPingPong,
    TaggedOneShot,
    Collection,
    TaggedRestart,
    SingleStep,
    TaggedSingleStep,
    ArraySingleStep
};

struct TimedTextureFrame {
    std::int16_t flags{};
    std::int16_t texture{};
    std::int16_t delay{};
    Vec3 offset{};
};

struct TextureTile {
    std::int16_t texture{};
    std::int16_t x{};
    std::int16_t y{};
    std::int16_t textureX{};
    std::int16_t textureY{};
    std::int16_t width{};
    std::int16_t height{};
};

struct TextureAnimationDefinition {
    TextureAnimationKind kind{};
    Word flags{};
    Word duration{-1};
    Word movie{};
    std::int16_t first{};
    std::int16_t last{};
    Vec3 startUv{};
    Vec3 endUv{};
    std::array<Word, 3> movieStart{};
    std::array<Word, 3> movieEnd{};
    std::vector<TimedTextureFrame> frames;
    std::vector<Word> steps;
    std::vector<TextureTile> tiles;
    std::vector<std::uint16_t> savedFrameIds;
};

class TextureAnimations {
public:
    bool load(const vfs::AssetStore&, RenderDefinitions&, int language, const types::Report& report = {});
    bool read(types::EgoReader&, RenderDefinitions&, const types::Report& report = {});
    const TextureAnimationDefinition* find(Word id) const;
    bool initialize(InstanceTexture&, Word definition, Word clock) const;
    bool update(InstanceTexture&, Word clock) const;
    void setTextureCoords(SceneInstance&, std::int16_t texture, const Basis& transform, Word clock) const;
    Word setIndex(std::span<InstanceTexture>, Word definition, Word index) const;
    bool requestFrameStop(InstanceTexture&) const;
    void setMovieIndex(std::span<InstanceTexture>, Word index) const;
    void setRange(std::span<InstanceTexture>, Word tile, Word count) const;
    std::function<void(Word texture, const TextureAnimationDefinition&)> startMovie;

private:
    std::vector<TextureAnimationDefinition> definitions_;
};

} // namespace x3fl::engine3d
