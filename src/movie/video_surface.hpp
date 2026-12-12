#pragma once

#include <cstdint>
#include <functional>
#include <span>

namespace x3fl::movie {

enum class PixelFormat { Rgb24, Bgr24, Rgba32, Bgra32 };

struct VideoSurface {
    int width{};
    int height{};
    int rowBytes{};
    PixelFormat format{};
    std::span<std::uint8_t> pixels;
    std::function<void()> upload;
};

} // namespace x3fl::movie
