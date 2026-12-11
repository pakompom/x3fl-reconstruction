#include "texture_canvas.hpp"

#include "../engine3d/render_material.hpp"
#include "../recording/recorder.hpp"
#include "raster.hpp"

#include <algorithm>

namespace x3fl::video {
int TextureCanvas::scale(int id) const {
    return unsigned(id) < definitions_.materials.size() && (definitions_.materials[id].flags & 0x10000)
               ? std::max(1, settings_.interfaceScale)
               : 1;
}

std::optional<presentation::TextureSize> TextureCanvas::openBitmap(int id) {
    if (id < 0 && id != INT32_MIN) {
        if (auto* def = animations_.find(-id)) {
            presentation::TextureSize size{};
            for (auto& t : def->tiles) {
                size.width = std::max(size.width, t.x + t.width);
                size.height = std::max(size.height, t.y + t.height);
            }
            return size;
        }
    }
    auto bitmap = TC_GetTextureEBM(id, true);
    if (!bitmap) {
        return {};
    }
    return presentation::TextureSize{bitmap->width / scale(id), bitmap->height / scale(id)};
}

// B3D_TexGetWidth and B3D_TexGetHeight. Linux 0x08089c10, 0x08089c70 | Windows 0x004a8e00, 0x004a8e50
int TextureCanvas::B3D_TexGetWidth(Word id) {
    auto b = TC_GetTextureEBM(id, true);
    return b ? b->width / scale(id) : 0;
}

int TextureCanvas::B3D_TexGetHeight(Word id) {
    auto b = TC_GetTextureEBM(id, true);
    return b ? b->height / scale(id) : 0;
}

// Linux 0x08089a20 | Windows 0x004a8bd0
Fonts::Lines TextureCanvas::B3D_TexGetTextArray(Word id, std::string_view text, int font, int width,
                                                unsigned flags) {
    const int ui = std::max(1, settings_.interfaceScale);
    int pixels = engine3d::wrap(std::int64_t(width) * ui);
    if (width <= 0) {
        if (id < 0) {
            if (auto size = openBitmap(id)) {
                pixels = engine3d::wrap((std::int64_t(width) + size->width) * ui);
            }
        } else {
            auto b = TC_GetTextureEBM(id, true);
            if (!b) {
                return {};
            }
            pixels = engine3d::add(pixels, b->width);
        }
    }
    return fonts_.X_WrapTextLines(font, text, 100, pixels, std::int16_t(flags));
}

// Linux 0x08087e40 | Windows 0x004a7720
int TextureCanvas::B3D_TexTextBlockCentered(Word id, std::string_view text, int font, int x, int y, int width,
                                            int height, std::uint32_t color, unsigned flags) {
    const int ui = std::max(1, settings_.interfaceScale);
    auto lines = fonts_.X_WrapTextLines(font, text, 100, engine3d::wrap(std::int64_t(width) * ui), flags);
    const auto lineHeight = std::int16_t(fonts_.X_GetStyledLineHeight(font, flags) / ui);
    // ORIGINAL_BEHAVIOR: The block is bottom aligned using unscaled pixel height. Only the horizontal axis is centered.
    int top = y + height - lines.height;
    for (auto line : lines.lines) {
        const int inset = (width - fonts_.X_GetTextWidth(font, line, flags) / ui) / 2;
        B3D_TexDrawText(id, line, font, x + inset, top, x + width, color, flags);
        top += lineHeight;
    }
    return int(lines.lines.size());
}

// B3D_SetTexturePixel. Linux 0x08088130 | Windows 0x004a7a40
void TextureCanvas::pixel(int id, int x, int y, std::uint32_t color) {
    if (id < 0 && id != INT32_MIN) {
        if (auto* def = animations_.find(-id)) {
            for (auto& t : def->tiles) {
                if (t.texture >= 0 && x >= t.x && x < t.x + t.width && y >= t.y && y < t.y + t.height) {
                    pixel(t.texture, x - t.x + t.textureX, y - t.y + t.textureY, color);
                }
            }
        }
    } else if (auto level = writable(id)) {
        if (recording) {
            recording->textureCommand("RTSP", {id, x, y, recording->textureColor(color)});
        }
        int factor = scale(id);
        raster::setPixel(raster::surface(*level), std::int16_t(std::int64_t(x) * factor),
                         std::int16_t(std::int64_t(y) * factor), color);
    }
}

// B3D_TexRectFill. Linux 0x08087640 | Windows 0x004a7070
void TextureCanvas::fill(int id, int x, int y, int w, int h, std::uint32_t color) {
    if (id < 0 && id != INT32_MIN) {
        if (auto* def = animations_.find(-id)) {
            for (auto& t : def->tiles) {
                int left = std::max<int>(x, t.x);
                int top = std::max<int>(y, t.y);
                int right = std::min(x + w, t.x + t.width);
                int bottom = std::min(y + h, t.y + t.height);
                if (t.texture >= 0 && left < right && top < bottom) {
                    fill(t.texture, left - t.x + t.textureX, top - t.y + t.textureY, right - left,
                         bottom - top, color);
                }
            }
        }
        return;
    }
    if (auto level = writable(id)) {
        if (recording) {
            recording->textureCommand("RTRF", {id, x, y, w, h, recording->textureColor(color)});
        }
        int factor = scale(id);
        x = std::int16_t(std::int64_t(x) * factor);
        y = std::int16_t(std::int64_t(y) * factor);
        w = std::int16_t(std::int64_t(w) * factor);
        h = std::int16_t(std::int64_t(h) * factor);
        raster::rectangle(raster::surface(*level), x, y, w, h, color);
    }
}

// Linux 0x08087930 | Windows 0x004a72a0
int TextureCanvas::B3D_TexDrawText(int id, std::string_view text, int font, int x, int y, int right,
                                   std::uint32_t color, int flags) {
    if (id < 0 && id != INT32_MIN) {
        int best = 0;
        auto* f = fonts_.find(font);
        if (auto* def = animations_.find(-id); def && f) {
            for (auto& t : def->tiles) {
                if (t.texture < 0 || right <= t.x || x >= t.x + t.width || y + f->cellHeight <= t.y ||
                    y >= t.y + t.height) {
                    continue;
                }
                best = std::max(best, B3D_TexDrawText(t.texture, text, font, x - t.x + t.textureX,
                                                      y - t.y + t.textureY, right - t.x + t.textureX, color,
                                                      flags));
            }
        }
        return best;
    }
    auto* level = writable(id);
    if (level && recording) {
        recording->textureCommand("RTTX", {id, font, x, y, right, recording->textureColor(color), flags},
                                  text);
    }
    int s = scale(id);
    return level ? fonts_.X_Text(*level, font, text, x * s, y * s, right * s, color, flags) : 0;
}

// Linux 0x08087ba0 | Windows 0x004a7490
int TextureCanvas::B3D_TexTextBlock(int id, std::string_view text, int font, int x, int y, int right,
                                    std::uint32_t color, int flags) {
    if (right <= 0) {
        auto size = openBitmap(id);
        if (!size) {
            return 0;
        }
        const bool scaled =
            unsigned(id) < definitions_.materials.size() && (definitions_.materials[id].flags & 0x10000);
        if (id < 0 || scaled) {
            right += size->width;
        } else {
            right = size->width;
        }
    }
    int s = std::max(1, settings_.interfaceScale);
    auto wrap = fonts_.X_WrapTextLines(font, text, 100, (right - x) * s, flags);
    int lineHeight = std::int16_t(fonts_.X_GetStyledLineHeight(font, flags) / s);
    for (auto line : wrap.lines) {
        B3D_TexDrawText(id, line, font, x, y, right, color, flags);
        y += lineHeight;
    }
    return int(wrap.lines.size());
}

void TextureCanvas::textBlock(int id, std::string_view text, int font, int x, int y, int right,
                              std::uint32_t color, int flags) {
    B3D_TexTextBlock(id, text, font, x, y, right, color, flags);
}

// Linux 0x080882c0 | Windows 0x004a7b70
void TextureCanvas::B3D_TexLine(int id, int x1, int y1, int x2, int y2, std::uint32_t color) {
    if (id < 0 && id != INT32_MIN) {
        if (auto* def = animations_.find(-id)) {
            for (auto& t : def->tiles) {
                // ORIGINAL_BEHAVIOR: Collection culling compares endpoints in their supplied order.
                if (t.texture >= 0 && t.x <= x2 && t.x + t.width > x1 && t.y <= y2 && t.y + t.height > y1) {
                    B3D_TexLine(t.texture, x1 - t.x + t.textureX, y1 - t.y + t.textureY,
                                x2 - t.x + t.textureX, y2 - t.y + t.textureY, color);
                }
            }
        }
        return;
    }
    auto* level = writable(id);
    if (!level) {
        return;
    }
    if (recording) {
        recording->textureCommand("RTLI", {id, x1, y1, x2, y2, recording->textureColor(color)});
    }
    int s = scale(id);
    x1 = std::int16_t(std::int64_t(x1) * s);
    x2 = std::int16_t(std::int64_t(x2) * s);
    y1 = std::int16_t(std::int64_t(y1) * s);
    y2 = std::int16_t(std::int64_t(y2) * s);
    raster::line(raster::surface(*level), x1, y1, x2, y2, color);
}

// Linux 0x080884c0, 0x08088720 | Windows 0x004a7d20, 0x004a7eb0
void TextureCanvas::B3D_TexCircle(int id, int cx, int cy, int radius, int aspect, std::uint32_t color,
                                  bool filled) {
    if (id < 0 && id != INT32_MIN) {
        if (auto* def = animations_.find(-id)) {
            for (auto& t : def->tiles) {
                if (t.texture >= 0 && cx + radius >= t.x && cx - radius < t.x + t.width &&
                    cy + radius >= t.y && cy - radius < t.y + t.height) {
                    B3D_TexCircle(t.texture, cx - t.x + t.textureX, cy - t.y + t.textureY, radius, aspect,
                                  color, filled);
                }
            }
        }
        return;
    }
    auto* level = writable(id);
    if (!level) {
        return;
    }
    if (cx + radius < 0 || cy + radius < 0 || cx - radius >= level->width || cy - radius >= level->height) {
        return;
    }
    if (recording) {
        recording->textureCommand(filled ? "RTCF" : "RTCI",
                                  {id, cx, cy, radius, aspect / 4, recording->textureColor(color)});
    }
    int s = scale(id);
    radius = std::int16_t(std::int64_t(radius) * s);
    cx = std::int16_t(std::int64_t(cx) * s);
    cy = std::int16_t(std::int64_t(cy) * s);
    raster::ellipse(raster::surface(*level), cx, cy, radius, aspect, color, filled);
}

} // namespace x3fl::video
