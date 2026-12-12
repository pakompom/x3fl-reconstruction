#pragma once

#include <cstdint>

namespace x3fl::video {

template <class T> struct RGBColor {
    T red{};
    T green{};
    T blue{};
};

template <class T> struct HSVColor {
    T hue{};
    T saturation{};
    T value{};
};

HSVColor<std::int32_t> X_RGBToHSVFixed(RGBColor<std::int32_t> rgb);
HSVColor<double> X_RGBToHSVDouble(RGBColor<double> rgb);
void X_HSVToRGBFixed(HSVColor<std::int32_t> hsv, RGBColor<std::int32_t>& rgb);
void X_HSVToRGBDouble(HSVColor<double> hsv, RGBColor<double>& rgb);

} // namespace x3fl::video
