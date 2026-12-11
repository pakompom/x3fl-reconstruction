#include "pixel_format.hpp"

#include "../engine3d/fixed_math.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::video {
namespace {
using namespace engine3d;

template <class T> void setHueSector(int sector, T value, T low, T falling, T rising, RGBColor<T>& rgb) {
    switch (sector) {
    case 0:
        rgb = {value, rising, low};
        break;
    case 1:
        rgb = {falling, value, low};
        break;
    case 2:
        rgb = {low, value, rising};
        break;
    case 3:
        rgb = {low, falling, value};
        break;
    case 4:
        rgb = {rising, low, value};
        break;
    case 5:
        rgb = {value, low, falling};
        break;
    }
}
}

// Linux 0x080e6740 | Windows 0x00500c10
HSVColor<Word> X_RGBToHSVFixed(RGBColor<Word> rgb) {
    const auto [r, g, b] = rgb;
    const Word value = std::max({r, g, b});
    const Word span = sub(value, std::min({r, g, b}));
    const Word saturation = value ? fixedDiv(span, value) : 0;
    // ORIGINAL_BEHAVIOR: Achromatic pixels receive hue 1 in both the fixed and double routines.
    if (!saturation) {
        return {1, 0, value};
    }
    const Word sector = value == r   ? fixedDiv(sub(g, b), span)
                        : value == g ? add(2 * kFixedOne, fixedDiv(sub(b, r), span))
                                     : add(4 * kFixedOne, fixedDiv(sub(r, g), span));
    Word hue = wrap(60ll * sector);
    return {hue < 0 ? add(hue, 360 * kFixedOne) : hue, saturation, value};
}

// Linux 0x080e65a0 | Windows retains the fixed-point variant at 0x00500c10.
HSVColor<double> X_RGBToHSVDouble(RGBColor<double> rgb) {
    const auto [r, g, b] = rgb;
    const double value = std::max({r, g, b});
    const double span = value - std::min({r, g, b});
    const double saturation = value == 0.0 ? 0.0 : span / value;
    if (saturation == 0.0) {
        return {1.0, 0.0, value};
    }
    double hue = (value == r   ? (g - b) / span
                  : value == g ? 2.0 + (b - r) / span
                               : 4.0 + (r - g) / span) *
                 60.0;
    return {hue < 0.0 ? hue + 360.0 : hue, saturation, value};
}

// Linux 0x080e6af0 | No separate reverse-conversion body identified in Windows.
void X_HSVToRGBFixed(HSVColor<Word> hsv, RGBColor<Word>& rgb) {
    auto [hue, saturation, value] = hsv;
    if (!saturation) {
        rgb = {value, value, value};
        return;
    }
    // ORIGINAL_BEHAVIOR: The reverse converters subtract a full turn only once. Outside the six sectors the output survives.
    if (hue >= 360 * kFixedOne) {
        hue -= 360 * kFixedOne;
    }
    Word position = hue / 60;
    Word fraction = static_cast<std::uint16_t>(position);
    setHueSector(position >> 16, value, fixedMul(value, sub(kFixedOne, saturation)),
                 fixedMul(value, sub(kFixedOne, fixedMul(saturation, fraction))),
                 fixedMul(value, sub(kFixedOne, fixedMul(saturation, kFixedOne - fraction))), rgb);
}

// Linux 0x080e6950 | No separate reverse-conversion body identified in Windows.
void X_HSVToRGBDouble(HSVColor<double> hsv, RGBColor<double>& rgb) {
    auto [hue, saturation, value] = hsv;
    if (saturation == 0.0) {
        rgb = {value, value, value};
        return;
    }
    if (hue >= 360.0) {
        hue -= 360.0;
    }
    double position = hue / 60.0;
    double sector = std::floor(position);
    if (!(sector >= 0.0 && sector <= 5.0)) {
        return;
    }
    const double fraction = position - sector;
    setHueSector(int(sector), value, (1.0 - saturation) * value, (1.0 - saturation * fraction) * value,
                 (1.0 - (1.0 - fraction) * saturation) * value, rgb);
}

} // namespace x3fl::video
