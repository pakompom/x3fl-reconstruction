#include "../game_profile.hpp"
#include "native_movie.hpp"

#include <algorithm>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace x3fl::movie {

#ifdef _WIN32
// Win_FindGameDiscRoot. Windows 0x004ec1f0 | Linux reads movies from the installation.
static std::filesystem::path gameDiscRoot() {
    std::filesystem::path result;
    const DWORD drives = GetLogicalDrives();
    char root[] = "A:\\";
    for (int i = 0; i < 26; ++i) {
        if (!(drives & (1u << i))) {
            continue;
        }
        root[0] = static_cast<char>('A' + i);
        char volume[MAX_PATH + 1]{};
        if (GetVolumeInformationA(root, volume, sizeof(volume), nullptr, nullptr, nullptr, nullptr, 0) &&
            GetDriveTypeA(root) == DRIVE_CDROM && std::string_view(volume) == gameProfile().name) {
            // ORIGINAL_BEHAVIOR: The highest matching drive letter wins.
            result = root;
        }
    }
    return result;
}
#endif

// S_OpenMovie. Linux 0x08182830 | Windows 0x004fdf90
std::optional<MediaFile> findMediaFile(const vfs::AssetStore& assets, int id,
                                       const std::filesystem::path& discRoot) {
    char number[24];
    std::snprintf(number, sizeof(number), "%05d", id);
    auto match = [&](std::string path, MediaKind kind, int minimumBytes = 1) -> std::optional<MediaFile> {
        if (assets.fileSize(path) < minimumBytes) {
            return {};
        }
        // ORIGINAL_BEHAVIOR: X_fsize accepts a catalogue entry, but the codec then opens the
        // chosen filename on the host filesystem. A packed-only file does not fall back.
        return MediaFile{assets.rootPath() / path, kind};
    };
    std::string dat = std::string(number) + ".dat";
#ifdef _WIN32
    constexpr int kMinAddonMovieBytes = 1;
#else
    constexpr int kMinAddonMovieBytes = 8;
    (void)discRoot;
#endif
    if (gameEdition() != GameEdition::TC) {
        if (auto result = match(gamePath("mov/") + dat, MediaKind::Movie, kMinAddonMovieBytes)) {
            return result;
        }
    }
    if (auto result = match("mov/" + dat, MediaKind::Movie)) {
        return result;
    }
    std::string song = std::string(number) + ".mp3";
    if (gameEdition() == GameEdition::FL) {
        if (auto result = match(gamePath("soundtrack/") + song, MediaKind::Mp3)) {
            return result;
        }
    }
    if (auto result = match("soundtrack/" + song, MediaKind::Mp3)) {
        return result;
    }
    // ORIGINAL_DEVIATION: [port] Linux stops after the two MP3 paths. Also search
    // the Windows WMA paths so a Windows installation can supply the soundtrack.
    song = std::string(number) + ".wma";
    if (gameEdition() == GameEdition::FL) {
        if (auto result = match(gamePath("soundtrack/") + song, MediaKind::Wma)) {
            return result;
        }
    }
    if (auto result = match("soundtrack/" + song, MediaKind::Wma)) {
        return result;
    }
#ifdef _WIN32
    if (id == 810 || id == 811) {
        auto root = discRoot.empty() ? gameDiscRoot() : discRoot;
        if (root.empty()) {
            return {};
        }
        auto file = root / "Data" / "mov" / dat;
        std::error_code ec;
        auto size = std::filesystem::file_size(file, ec);
        if (!ec && size) {
            return MediaFile{file, MediaKind::Movie};
        }
    }
#endif
    return {};
}

// Pixel copy inside S_RunMoviePlayback. Linux 0x081839d0 | Windows uses DirectDraw media samples.
bool copyLinuxMovieFrame(std::span<const std::uint8_t> source, int width, int height, VideoSurface& target) {
    if (width <= 0 || height <= 0 || target.width <= 0 || target.height <= 0 || target.rowBytes < 0) {
        return false;
    }
    bool hasAlpha = target.format == PixelFormat::Rgba32 || target.format == PixelFormat::Bgra32;
    int pixelBytes = hasAlpha ? 4 : 3;
    bool enlarge = target.width == 2LL * width;
    bool shrink = width == 2LL * target.width;
    std::int64_t outputHeight = enlarge ? 2LL * height : shrink ? (std::int64_t(height) + 1) / 2 : height;
    int lines = static_cast<int>(std::min<std::int64_t>(target.height, outputHeight));
    int columns = enlarge || shrink ? target.width : std::min(width, target.width);
    int top = !enlarge && !shrink ? std::max(0, (target.height - height) / 2) : 0;
    std::uint64_t base = std::uint64_t(top) * target.rowBytes;
    for (int y = 0; y < lines; ++y) {
        std::uint64_t sourceRow = enlarge ? y / 2 : shrink ? 2LL * y : y;
        // ORIGINAL_BUG: Only the vertical centering offset uses rowBytes. Subsequent rows
        // advance by the tightly packed texture width, including for the 2x paths.
        auto destRow = base + std::uint64_t(y) * target.width * pixelBytes;
        for (int x = 0; x < columns; ++x) {
            // ORIGINAL_DEVIATION: The ordinary 24-bit copy advances the source by two pixels
            // per destination pixel, reading into the next row. Keep that stride but zero-fill reads
            // beyond the source allocation and stop writes at the destination allocation's end.
            std::uint64_t sourceX = enlarge ? x / 2 : shrink || !hasAlpha ? 2LL * x : x;
            auto from = 3 * (sourceRow * width + sourceX);
            auto to = destRow + std::uint64_t(x) * pixelBytes;
            if (to + pixelBytes > target.pixels.size()) {
                break;
            }
            for (int k = 0; k < 3; ++k) {
                target.pixels[to + k] = from + k < source.size() ? source[from + k] : 0;
            }
            if (hasAlpha) {
                target.pixels[to + 3] = 255;
            }
        }
    }
    if (target.upload) {
        target.upload();
    }
    return true;
}
} // namespace x3fl::movie
