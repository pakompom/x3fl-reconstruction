#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace x3fl::presentation {

using Word = std::int32_t;

struct TextureSize {
    Word width{};
    Word height{};
};

class HudTextures {
public:
    virtual ~HudTextures() = default;
    virtual std::optional<TextureSize> openBitmap(Word texture) = 0;
    virtual void fill(Word texture, Word x, Word y, Word width, Word height, std::uint32_t rgb) = 0;
    virtual void textBlock(Word texture, std::string_view, Word font, Word x, Word y, Word width,
                           std::uint32_t rgb, Word flags) = 0;
    virtual void pixel(Word texture, Word x, Word y, std::uint32_t rgb) = 0;
};

} // namespace x3fl::presentation
