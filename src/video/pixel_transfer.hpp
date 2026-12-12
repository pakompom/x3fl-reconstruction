#pragma once

#include "raster.hpp"

namespace x3fl::video {

void X_ChangeBitOrdering(raster::Surface image, raster::PixelFormat screen, bool toFileOrder);
void X_CopyRGBToEbm(std::span<const std::uint8_t> rgb, Bitmap& destination, raster::PixelFormat screen);

bool X_WriteTgaFile(Bitmap& bitmap, const std::filesystem::path& filename, raster::PixelFormat screen);

} // namespace x3fl::video
