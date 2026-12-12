#include "fonts.hpp"

#include "raster.hpp"

#include <algorithm>
#include <bit>

namespace x3fl::video {
namespace {
using Bytes = std::span<const std::uint8_t>;

std::uint16_t u16(Bytes b, std::size_t n) {
    return b[n] | (std::uint16_t(b[n + 1]) << 8);
}

std::uint32_t u32(Bytes b, std::size_t n) {
    return u16(b, n) | (std::uint32_t(u16(b, n + 2)) << 16);
}

float f32(Bytes b, std::size_t n) {
    return std::bit_cast<float>(u32(b, n));
}

// Linux 0x080e61e0 | Windows inside X_GetTextWidth at 0x005173f0
unsigned nextChar(std::string_view text, std::size_t& i) {
    if (i >= text.size()) {
        return 0;
    }
    unsigned c = std::uint8_t(text[i++]);
    if (c < 128) {
        return c;
    }
    // ORIGINAL_BEHAVIOR: Continuations are masked without validation. Four-byte UTF-8 stops the run.
    if (c >= 240 || i == text.size()) {
        return 0;
    }
    auto n = std::uint8_t(text[i++]) & 63;
    if (c < 224) {
        return ((c & 31) << 6) + n;
    }
    if (i == text.size()) {
        return 0;
    }
    return ((c & 15) << 12) + (n << 6) + (std::uint8_t(text[i++]) & 63);
}

struct Pass {
    int x;
    int y;
    bool ink;
};

struct Style {
    std::vector<Pass> passes;
    int left{};
    int right{};
    int top{};
    int bottom{};
};

// X_InitTextStyle. Linux 0x080e4d50 | Windows 0x00516930
Style textStyle(unsigned flags, int interfaceScale) {
    static constexpr std::array<Pass, 8> kRing{{{0, -1, false},
                                                {1, -1, false},
                                                {1, 0, false},
                                                {1, 1, false},
                                                {0, 1, false},
                                                {-1, 1, false},
                                                {-1, 0, false},
                                                {-1, -1, false}}};
    Style style;
    auto add = [&](Pass p, int scale) {
        p.x *= scale;
        p.y *= scale;
        style.passes.push_back(p);
        style.left = std::min(style.left, p.x);
        style.right = std::max(style.right, p.x);
        style.top = std::min(style.top, p.y);
        style.bottom = std::max(style.bottom, p.y);
    };
    int scale = interfaceScale > 1 ? 2 : 1;
    if (flags & 2) {
        for (auto p : kRing) {
            add(p, scale);
        }
    }
    for (unsigned i = 0; i < 8; ++i) {
        if (flags & (64u << i)) {
            add(kRing[i], scale);
        }
    }
    if (flags & 1) {
        add({0, 0, true}, 1);
    }
    if (flags & 4) {
        add({1, 0, true}, 1);
    }
    return style;
}

unsigned escapeColor(unsigned c, unsigned current, unsigned original) {
    switch (c) {
    case 'A':
        return 0xcccccc;
    case 'B':
        return 0x5555ff;
    case 'C':
        return 0x00ffff;
    case 'G':
        return 0x55ff55;
    case 'K':
        return 0;
    case 'M':
        return 0xff00ff;
    case 'O':
        return 0xff7700;
    case 'R':
        return 0xff5555;
    case 'W':
        return 0xffffff;
    case 'X':
        return original;
    case 'Y':
        return 0xffff00;
    case 'Z':
        return 0xaaaaaa;
    default:
        return current;
    }
}

bool readMetrics(BitmapFont& font, Bytes b, int offset) {
    if (b.size() < 24) {
        return false;
    }
    std::size_t pos;
    unsigned count;
    auto version = u32(b, 0);
    if (version == 4) {
        if (b.size() < 28) {
            return false;
        }
        font.first = u16(b, 20);
        font.last = u16(b, 22);
        if (font.last < font.first) {
            return false;
        }
        count = font.last - font.first + 1;
        pos = 28;
    } else if (version == 5) {
        font.first = 0;
        font.last = u16(b, 20);
        pos = 22;
        if (b.size() - pos < 2u * (font.last + 1) + 4) {
            return false;
        }
        for (int i = 0; i <= font.last; ++i, pos += 2) {
            font.lookup.push_back(u16(b, pos));
        }
        count = u32(b, pos);
        pos += 4;
    } else {
        return false;
    }
    if (count > (b.size() - pos) / 24) {
        return false;
    }
    font.flags |= 0x20020;
    for (unsigned n = 0; n < count; ++n, pos += 24) {
        Glyph g;
        g.x = static_cast<std::int16_t>(int(float(font.atlas->width) * f32(b, pos)));
        g.y = static_cast<std::int16_t>(int(float(font.atlas->height) * f32(b, pos + 4) + float(offset)));
        g.bearing = std::int8_t(u16(b, pos + 16));
        g.width = std::uint8_t(u16(b, pos + 18));
        g.advance = std::int8_t(u16(b, pos + 20));
        font.glyphs.push_back(g);
    }
    return true;
}
}

const Glyph* BitmapFont::glyph(unsigned code) const {
    unsigned i = code - first;
    if (i > unsigned(last - first)) {
        return nullptr;
    }
    if (!lookup.empty()) {
        i = lookup[i];
    }
    return i < glyphs.size() ? &glyphs[i] : nullptr;
}

const BitmapFont* Fonts::find(int slot) const {
    return unsigned(slot) < slots_.size() ? slots_[slot].get() : nullptr;
}

// Linux 0x080e3ca0 | Windows 0x00515cf0
std::unique_ptr<BitmapFont> Fonts::X_OpenFont2(std::string_view name, int w, int h, unsigned flags,
                                               int parameter) const {
    if (w < 0 || h <= 0) {
        return {};
    }
    std::string stem = "F/" + std::string(name);
    auto location = files_.locatePreferred(stem, "tga bmp", language_);
    if (!location) {
        return {};
    }
    auto f = std::make_unique<BitmapFont>();
    f->name = name;
    f->cellWidth = std::int16_t(w);
    f->cellHeight = std::int16_t(h);
    f->flags = flags & 0xffffc030;
    bool monochrome = location->logicalPath.ends_with(".bmp");
    if (monochrome) {
        auto bytes = files_.readPreferred(stem, "bmp", language_);
        if (bytes) {
            f->atlas = X_ReadBMP(*bytes);
        }
    } else {
        f->atlas = textures_.X_OpenTexture(stem, 0x88602c);
    }
    if (!f->atlas || (f->atlas->flags & 0x20000)) {
        return {};
    }
    if (!monochrome) {
        f->flags |= 0x8000;
    }
    auto metrics = files_.locatePreferred(stem, "abc siz", language_);
    if (!metrics) {
        return {};
    }
    auto input = vfs::AssetInput::open(*metrics);
    auto b = input ? input->unpack() : std::nullopt;
    if (!b) {
        return {};
    }
    if (metrics->logicalPath.ends_with(".abc")) {
        if (!readMetrics(*f, *b, parameter)) {
            return {};
        }
    } else {
        if (!w) {
            return {};
        }
        f->flags |= 0x20;
        f->first = 32;
        f->columns = (w + f->atlas->width - 1) / w;
        f->last = std::min(255, 32 + f->atlas->height / h * f->columns);
        for (std::size_t i = 0; i < b->size(); ++i) {
            f->glyphs.push_back(
                {std::int16_t(1 + i % f->columns * w), std::int16_t(1 + i / f->columns * h), (*b)[i], 0, 0});
        }
    }
    if (!monochrome && !f->atlas->lockPixels()) {
        return {};
    }
    return f;
}

// Linux 0x080e4ac0 | Windows 0x00516440
int Fonts::X_OpenFont(std::string_view name, int w, int h, unsigned flags, int parameter) {
    for (unsigned i = 0; i < slots_.size(); ++i) {
        if (slots_[i] && slots_[i]->name == name) {
            return int(i);
        }
    }
    for (unsigned i = 0; i < slots_.size(); ++i) {
        if (!slots_[i]) {
            slots_[i] = X_OpenFont2(name, w, h, flags, parameter);
            return slots_[i] ? int(i) : -1;
        }
    }
    return -1;
}

// Linux 0x08089d00 | Windows 0x004a8ea0
int Fonts::B3D_OpenFont(std::string_view prefix, int w, int h, unsigned flags, int parameter) {
    return X_OpenFont(std::string(prefix) + std::to_string(h), w, h, flags, parameter);
}

// Linux 0x080e4c30 | Windows 0x005167d0
void Fonts::X_CloseFont(int slot) {
    if (unsigned(slot) < slots_.size()) {
        slots_[slot].reset();
    }
}

// Linux 0x080e6430, 0x080e59f0 | Windows 0x005173f0
int Fonts::X_GetTextWidth(int slot, std::string_view text, unsigned style) const {
    auto f = find(slot);
    if (!f) {
        return 0;
    }
    style |= f->flags;
    int width = 0, trailing = 0;
    for (std::size_t i = 0; i < text.size();) {
        unsigned c = nextChar(text, i);
        if (!c) {
            break;
        }
        if (c == 27) {
            if (!nextChar(text, i)) {
                break;
            }
            continue;
        }
        if (auto g = f->glyph(c)) {
            if (f->flags & 0x20000) {
                width += g->bearing + g->advance;
                trailing = g->advance - g->width;
            } else {
                width += 1 + ((style & 0x20) ? g->width : f->cellWidth);
            }
        }
    }
    auto s = textStyle(style, settings_.interfaceScale);
    return width - trailing + s.right - s.left;
}

// Linux 0x080e5a20 | Windows in X_GetWrappedTextHeight 0x00517940
int Fonts::X_GetStyledLineHeight(int slot, unsigned style) const {
    auto f = find(slot);
    if (!f) {
        return 0;
    }
    auto s = textStyle(style, settings_.interfaceScale);
    return f->cellHeight + s.bottom - s.top;
}

// Linux 0x080e5a60 | Windows 0x005175d0
Fonts::Lines Fonts::X_WrapTextLines(int slot, std::string_view text, int maxLines, int maxWidth,
                                    unsigned style) const {
    Lines lines;
    auto f = find(slot);
    if (!f || maxLines <= 0) {
        return lines;
    }
    std::size_t start = 0;
    std::size_t i = 0;
    std::size_t space = 0;
    int used = 0;
    while (i < text.size() && int(lines.lines.size()) < maxLines) {
        auto before = i;
        unsigned c = nextChar(text, i);
        if (!c) {
            i = before;
            break;
        }
        if (c == 27) {
            if (!nextChar(text, i)) {
                break;
            }
            continue;
        }
        if (c == '\n') {
            lines.lines.push_back(text.substr(start, before - start));
            lines.width = std::max(lines.width, used);
            // ORIGINAL_BUG: Exhausting the line array on a newline returns before the height is calculated.
            if (int(lines.lines.size()) == maxLines) {
                return lines;
            }
            start = space = i;
            used = 0;
            continue;
        }
        if (c == ' ') {
            space = before;
        }
        auto g = f->glyph(c);
        if (!g) {
            continue;
        }
        int next = used + ((f->flags & 0x20000) ? g->bearing + g->advance
                                                : 1 + ((style & 0x20) ? g->width : f->cellWidth));
        if (next <= maxWidth) {
            used = next;
            continue;
        }
        auto end = space > start ? space : before;
        lines.lines.push_back(text.substr(start, end - start));
        if (space <= start) {
            lines.width = std::max(lines.width, used);
        }
        // ORIGINAL_DEVIATION: Retail retries an oversized first glyph without advancing the input,
        // repeatedly emitting empty lines. Stop at the caller's line capacity.
        i = end;
        while (i < text.size() && (text[i] == ' ' || text[i] == '\n')) {
            ++i;
        }
        start = space = i;
        used = 0;
    }
    if (i > start && int(lines.lines.size()) < maxLines) {
        lines.lines.push_back(text.substr(start, i - start));
        lines.width = std::max(lines.width, used);
    }
    lines.height = int(lines.lines.size()) * X_GetStyledLineHeight(slot, style) + 1;
    return lines;
}

// Linux 0x080e4f70 | Windows 0x00516af0
int Fonts::X_Text(ImageLevel& dst, int slot, std::string_view text, int x, int y, int right,
                  std::uint32_t color, unsigned flags) const {
    auto font = find(slot);
    auto destination = raster::surface(dst);
    if (!font || !destination.valid()) {
        return 0;
    }
#ifndef _WIN32
    std::string fps;
    if (settings_.fpsText < 0 || ++textDrawCount_ == static_cast<unsigned>(settings_.fpsText)) {
        fps = "fps " + std::to_string(averageFps_);
        text = fps;
    }
#endif
    flags |= font->flags;
    auto style = textStyle(flags, settings_.interfaceScale);
    const int originX = x - style.left;
    const int originY = y - style.top;
    const auto& atlas = font->atlas->faces[0].front();
    auto pixels = raster::source(atlas);
    auto outline = font->outlineColor;
    if (!outline) {
        outline = ((color & 0xff0000) > 0x880000 || (color & 0xff00) > 0x8800 || (color & 255) > 0x88)
                      ? 0x444444
                      : 0xcccccc;
    }
    int result = originX;
    for (bool ink : {false, true}) {
        if (!ink && (settings_.renderFlags2 & system::RenderFlag2::DisableFontOutline)) {
            continue;
        }
        if (std::ranges::none_of(style.passes, [ink](Pass p) { return p.ink == ink; })) {
            continue;
        }
        int pen = originX;
        auto tint = ink ? color : outline;
        for (std::size_t i = 0; i < text.size();) {
            auto c = nextChar(text, i);
            if (!c) {
                break;
            }
            if (c == 27) {
                c = nextChar(text, i);
                if (!c) {
                    break;
                }
                if (ink) {
                    tint = escapeColor(c, tint, color);
                }
                continue;
            }
            auto g = font->glyph(c);
            if (!g) {
                continue;
            }
            bool abc = font->flags & 0x20000;
            if (abc) {
                pen += g->bearing;
            }
            int width = (abc || (flags & 0x20)) ? g->width : font->cellWidth;
            if (!width) {
                continue;
            }
            if (pen + width > right) {
                break;
            }
            int drawWidth = (!abc && (flags & 0x10000)) ? font->cellWidth - 1 : width;
            for (auto p : style.passes) {
                if (p.ink != ink) {
                    continue;
                }
                int left = pen + p.x;
                int top = originY + p.y;
                int bottom = top + font->cellHeight - 1;
                // ORIGINAL_BUG: A glyph touching the bottom edge vanishes. The top and side edges clip normally.
                if (bottom <= 0 || bottom >= dst.height) {
                    continue;
                }
                raster::BlitRect area{g->x, g->y, left, top, drawWidth, font->cellHeight - 1};
                if (flags & 0x8000) {
                    raster::alphaBlit(pixels, destination, area, tint);
                } else {
                    raster::bitBltSet(atlas.pixels, atlas.width, atlas.height, atlas.pitch, destination, area,
                                      tint);
                }
            }
            pen += abc ? int(g->advance) : width + 1;
        }
        result = pen;
    }
    return result;
}
} // namespace x3fl::video
