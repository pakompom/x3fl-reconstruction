#pragma once

#include "movie_system.hpp"

namespace x3fl::movie {

struct DirectDrawFrame {
    int width{};
    int height{};
    int pitch{};
    int bitsPerPixel{};
    std::uint32_t redMask{};
    std::uint32_t greenMask{};
    std::uint32_t blueMask{};
    std::span<const std::uint8_t> pixels;
};

bool copyDirectDrawFrame(const DirectDrawFrame& frame, VideoSurface& target);

} // namespace x3fl::movie
