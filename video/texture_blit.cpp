#include "../recording/recorder.hpp"
#include "raster.hpp"
#include "texture_canvas.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::video {

// Linux 0x08088980, 0x08088f10 | Windows 0x004a8040, 0x004a8490
void TextureCanvas::B3D_TexBltBlock(int src, int dst, int sx, int sy, int dx, int dy, int w, int h, int key,
                                    int clip, bool alpha) {
    if (dst < 0 && dst != INT32_MIN) {
        if (auto* def = animations_.find(-dst)) {
            for (auto& t : def->tiles) {
                int l = std::max<int>(dx, t.x);
                int r = std::min(dx + w, t.x + t.width);
                int top = std::max<int>(dy, t.y);
                int bottom = std::min(dy + h, t.y + t.height);
                if (l >= r || top >= bottom || t.texture < 0) {
                    continue;
                }
                B3D_TexBltBlock(src, t.texture, sx + l - dx, sy + top - dy, l - t.x + t.textureX,
                                top - t.y + t.textureY, r - l, bottom - top, key, 0, alpha);
            }
        }
        return;
    }
    auto source = TC_GetTextureEBM(src, true);
    if (!source || source->faces[0].empty()) {
        return;
    }
    auto to = writable(dst);
    if (!to) {
        return;
    }
    auto& data = *source->lockPixels();
    const auto originalX = dx;
    const auto originalY = dy;
    if (clip) {
        if (dx >= to->width / scale(dst) || dx + w <= 0 || dy >= to->height / scale(dst) || dy + h <= 0) {
            return;
        }
        if (dx < 0) {
            sx -= dx;
            w += dx;
            dx = 0;
        } else {
            w = std::min(w, to->width / scale(dst) - dx);
        }
        if (dy < 0) {
            sy -= dy;
            h += dy;
            dy = 0;
        } else {
            h = std::min(h, to->height / scale(dst) - dy);
        }
    }
    if (recording) {
        // ORIGINAL_BEHAVIOR: The recorder retains the unclipped destination even after adjusting source and dimensions.
        if (alpha) {
            recording->textureCommand(
                "RTBA", {src, dst, sx, sy, originalX, originalY, w, h, recording->textureColor(key)});
        } else if (key >= 0) {
            recording->textureCommand("RTBM", {src, dst, sx, sy, originalX, originalY, w, h, key});
        } else {
            recording->textureCommand("RTBB", {src, dst, sx, sy, originalX, originalY, w, h});
        }
    }
    auto dstScale = scale(dst);
    auto srcScale = dstScale > 1 ? scale(src) : 1;
    auto scaled = [](int value, int factor) { return std::int16_t(std::int64_t(value) * factor); };
    raster::BlitRect area{scaled(sx, srcScale), scaled(sy, srcScale), scaled(dx, dstScale),
                          scaled(dy, dstScale), scaled(w, srcScale),  scaled(h, srcScale)};
    auto from = raster::source(data);
    auto dest = raster::surface(*to);
    if (alpha) {
        raster::alphaBlit(from, dest, area, key);
    } else if (key >= 0) {
        raster::cookie(from, dest, area, static_cast<std::uint8_t>(key));
    } else {
        raster::blit(from, dest, area);
    }
}

// Linux 0x08089440, 0x08089660 | Windows 0x004a88b0, 0x004a89f0
void TextureCanvas::B3D_TexBltTiles(int src, int dst, int sx, int sy, int tw, int th, int dx, int dy, int w,
                                    int h, int key, bool alpha) {
    if (tw <= 0 || th <= 0) {
        return;
    }
    for (int x = 0; x < w; x += tw) {
        for (int y = 0; y < h; y += th) {
            B3D_TexBltBlock(src, dst, sx, sy, dx + x, dy + y, std::min(w - x, tw), std::min(h - y, th), key,
                            1, alpha);
        }
    }
}

// B3D_SysCall, TexBltImage. Linux 0x080923e0 | Windows 0x004b0100 (command 111)
void TextureCanvas::B3D_TexBltImage(int dst, std::string_view name, int sx, int sy, int dx, int dy, int w,
                                    int h, int depth) {
    auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : int(c); };
    if (!imageName_ || !std::ranges::equal(*imageName_, name, {}, fold, fold)) {
        blitImage_.reset();
        std::uint32_t flags = 0x80002c | (depth <= 16 ? 0x100000 : 0x80000);
        flags |= depth <= 23 ? 0x100 : depth <= 31 ? 0x200 : 0x2000;
        blitImage_ = textures_.X_OpenTexture(name, flags, 0);
        // ORIGINAL_BEHAVIOR: The one-entry, case-insensitive cache remembers a failed load too.
        imageName_ = name;
    }
    auto to = TC_GetTextureEBM(dst, true);
    if (!blitImage_ || blitImage_->faces[0].empty() || !to || to->faces[0].empty()) {
        return;
    }
    auto& raw = *blitImage_->lockPixels();
    auto* target = writable(dst);
    if (!target) {
        return;
    }
    auto coord = [s = scale(dst)](int v) {
        return static_cast<std::int16_t>(std::int64_t(std::int16_t(v)) * s);
    };
    raster::blit(raster::source(raw), raster::surface(*target),
                 {coord(sx), coord(sy), coord(dx), coord(dy), coord(w), coord(h)});
}

// B3D_TexRectStretch. Linux 0x08089880 | Windows 0x004a8b30
void TextureCanvas::B3D_TexRectStretch(int src, int dst, std::int16_t sx, std::int16_t sy, std::int16_t sr,
                                       std::int16_t sb, std::int16_t dx, std::int16_t dy, std::int16_t dr,
                                       std::int16_t db) {
    if (src < 0 || dst < 0) {
        return;
    }
    auto from = TC_GetTextureEBM(src, true);
    auto to = TC_GetTextureEBM(dst, true);
    if (!from || !to || from->faces[0].empty() || to->faces[0].empty()) {
        return;
    }
    if (recording) {
        recording->textureCommand("RTRS", {src, dst, sx, sy, sr, sb, dx, dy, dr, db});
    }
#ifdef _WIN32
    // W_RectStretch passes the coordinates as RECT endpoints and requests bilinear filtering.
    const auto source = rgbaPixels(from->faces[0].front());
    auto* target = writable(dst);
    if (!target || sx < 0 || sy < 0 || sr > source.width || sb > source.height || sx >= sr || sy >= sb ||
        dx < 0 || dy < 0 || dr > target->width || db > target->height || dx >= dr || dy >= db) {
        return;
    }
    auto surface = raster::surface(*target);
    if (!surface.valid()) {
        return;
    }
    for (int y = dy; y < db; ++y) {
        double fy =
            std::clamp(sy + ((y - dy) + 0.5) * (sb - sy) / (db - dy) - 0.5, double(sy), double(sb - 1));
        int y0 = static_cast<int>(fy);
        int y1 = std::min(y0 + 1, sb - 1);
        for (int x = dx; x < dr; ++x) {
            double fx =
                std::clamp(sx + ((x - dx) + 0.5) * (sr - sx) / (dr - dx) - 0.5, double(sx), double(sr - 1));
            int x0 = static_cast<int>(fx);
            int x1 = std::min(x0 + 1, sr - 1);
            auto sample = [&](int row, int col, int c) {
                return source.pixels[(std::size_t(row) * source.width + col) * 4 + c];
            };
            std::array<unsigned, 4> color{};
            for (int c = 0; c < 4; ++c) {
                double upper = std::lerp(double(sample(y0, x0, c)), double(sample(y0, x1, c)), fx - x0);
                double lower = std::lerp(double(sample(y1, x0, c)), double(sample(y1, x1, c)), fx - x0);
                color[c] = static_cast<std::uint8_t>(std::lround(std::lerp(upper, lower, fy - y0)));
            }
            auto packed =
                surface.format.pack((color[3] << 24) | (color[0] << 16) | (color[1] << 8) | color[2]);
            for (int c = 0; c < surface.format.bytes; ++c) {
                surface.at(x, y)[c] = std::uint8_t(packed >> (8 * c));
            }
        }
    }
#else
    // ORIGINAL_BEHAVIOR: [port] Linux W_RectStretch marks offscreen textures dirty without drawing into them.
    // Windows also draws into the offscreen texture.
    TC_GetTextureEBM(dst, false);
#endif
}
} // namespace x3fl::video
