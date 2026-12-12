#pragma once

#include "audio/platform.hpp"
#include "movie_system.hpp"
#include "vfs/asset_store.hpp"

namespace x3::movie {

struct NativeMovieOptions {
    std::shared_ptr<audio::OpenALContext> audio;
    std::function<std::uint32_t()> soundFlags;
    void* directDraw{}; // Windows IDirectDraw for the AMStream primary-video media stream.
    std::function<bool()> disableManualCodecControl;
    int windowsSampleRate{44100};
    std::filesystem::path discRoot;
    std::function<bool()> videoInitialized;
    std::function<void()> relieveMemoryPressure;
};

OpenStream nativeOpener(const vfs::AssetStore& assets, NativeMovieOptions options = {});

enum class MediaKind { Movie, Mp3, Wma };

struct MediaFile {
    std::filesystem::path path;
    MediaKind kind;
};

std::optional<MediaFile> findMediaFile(const vfs::AssetStore& assets, int id,
                                       const std::filesystem::path& discRoot);

// RGB/BGR order already matches the surface. The Linux decoder always supplies three bytes per pixel.
bool copyLinuxMovieFrame(std::span<const std::uint8_t> source, int width, int height,
                         VideoSurface& destination);

} // namespace x3::movie
