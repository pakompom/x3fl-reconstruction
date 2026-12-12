#pragma once

#include <array>

namespace x3fl::engine3d {

using Float4 = std::array<float, 4>;

// Row-vector convention shared by D3DX and the row-major HLSL shader constants.
struct FloatMatrix {
    std::array<Float4, 4> row{};
    static FloatMatrix identity();

    const float* data() const {
        return row.front().data();
    }

    bool operator==(const FloatMatrix&) const;
};

FloatMatrix product(const FloatMatrix&, const FloatMatrix&);
FloatMatrix transpose(const FloatMatrix&);
const Float4& vector4Cross(Float4& dest, const Float4& a, const Float4& b, const Float4& c);
float determinant(const FloatMatrix&);
bool invertMatrix(const FloatMatrix& source, FloatMatrix& dest, float* determinant = nullptr);
FloatMatrix scaleMatrix(float x, float y, float z);
FloatMatrix translationMatrix(float x, float y, float z);
FloatMatrix axisRotationMatrix(std::array<float, 3> axis, float radians);

} // namespace x3fl::engine3d
