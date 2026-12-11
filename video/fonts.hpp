#pragma once

#include "display.hpp"

namespace x3fl::video {

struct Glyph {
    std::int16_t x{};
    std::int16_t y{};
    std::uint8_t width{};
    std::int8_t bearing{};
    std::int8_t advance{};
};

struct BitmapFont {
    std::string name;
    BitmapRef atlas;
    int cellWidth{};
    int cellHeight{};
    int first{};
    int last{};
    int columns{};
    std::uint32_t flags{};
    std::uint32_t outlineColor{};
    std::vector<Glyph> glyphs;
    std::vector<std::uint16_t> lookup;
    const Glyph* glyph(unsigned character) const;
};

class Fonts {
public:
    Fonts(const vfs::AssetStore& files, TextureLoader& textures, const system::SystemState& settings,
          int language)
        : files_(files), textures_(textures), settings_(settings), language_(language) {}

    void beginFrame(int averageFps) {
        averageFps_ = averageFps;
        textDrawCount_ = 0;
    }

    int B3D_OpenFont(std::string_view prefix, int width, int height, unsigned flags, int parameter = 0);
    int X_OpenFont(std::string_view name, int width, int height, unsigned flags, int parameter);

    bool setOutlineColor(int slot, std::uint32_t rgb) {
        if (!find(slot)) {
            return false;
        }
        slots_[slot]->outlineColor = rgb;
        return true;
    }

    void X_CloseFont(int slot);
    int X_GetTextWidth(int slot, std::string_view text, unsigned style) const;
    int X_GetStyledLineHeight(int slot, unsigned style) const;

    struct Lines {
        std::vector<std::string_view> lines;
        int width{};
        int height{};
    };

    Lines X_WrapTextLines(int slot, std::string_view text, int maxLines, int maxWidth, unsigned style) const;
    int X_Text(ImageLevel& destination, int slot, std::string_view text, int x, int y, int right,
               std::uint32_t color, unsigned style) const;
    const BitmapFont* find(int slot) const;

private:
    std::unique_ptr<BitmapFont> X_OpenFont2(std::string_view name, int w, int h, unsigned flags,
                                            int parameter) const;
    const vfs::AssetStore& files_;
    TextureLoader& textures_;
    const system::SystemState& settings_;
    int language_;
    int averageFps_{};
    mutable unsigned textDrawCount_{};
    std::array<std::unique_ptr<BitmapFont>, 10> slots_;
};
} // namespace x3fl::video
