#include "float_matrix.hpp"

#include <cmath>
#include <cstring>

namespace x3fl::engine3d {

// Identity constant in CheckVisibility. Linux 0x081c75a0 | Windows 0x0057d1e0
FloatMatrix FloatMatrix::identity() {
    return scaleMatrix(1, 1, 1);
}

// S3D_MatrixEqual / S3D_MatrixNotEqual. Linux 0x08186c50, 0x08186c80 | Windows D3DXMATRIX operators
bool FloatMatrix::operator==(const FloatMatrix& rhs) const {
    // ORIGINAL_BEHAVIOR: The matrix class compares all bit patterns, including the sign of zero.
    return std::memcmp(row.data(), rhs.row.data(), sizeof(row)) == 0;
}

// S3D_MatrixProduct / S3D_MatrixMultiply. Linux 0x08186540, 0x081854c0 | Windows D3DXMatrixMultiply
FloatMatrix product(const FloatMatrix& a, const FloatMatrix& b) {
    FloatMatrix result;
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            result.row[i][j] = a.row[i][0] * b.row[0][j] + a.row[i][1] * b.row[1][j] +
                               a.row[i][2] * b.row[2][j] + a.row[i][3] * b.row[3][j];
        }
    }
    return result;
}

// S3D_MatrixTransposeTo / S3D_MatrixTransposeInPlace. Linux 0x08185420, 0x08185470 | Windows D3DXMatrixTranspose
FloatMatrix transpose(const FloatMatrix& m) {
    FloatMatrix result;
    for (unsigned i = 0; i < 4; ++i) {
        for (unsigned j = 0; j < 4; ++j) {
            result.row[j][i] = m.row[i][j];
        }
    }
    return result;
}

// S3D_Vector4Cross. Linux 0x08185270 | Windows D3DXVec4Cross
const Float4& vector4Cross(Float4& dest, const Float4& a, const Float4& b, const Float4& c) {
    auto minor = [&](unsigned i, unsigned j, unsigned k) {
        return a[i] * (b[j] * c[k] - b[k] * c[j]) - a[j] * (b[i] * c[k] - b[k] * c[i]) +
               a[k] * (b[i] * c[j] - b[j] * c[i]);
    };
    dest = {minor(1, 2, 3), -minor(0, 2, 3), minor(0, 1, 3), -minor(0, 1, 2)};
    // ORIGINAL_BUG: The Linux helper returns its first input. The matrix routines use dest.
    return a;
}

// S3D_MatrixDeterminant. Linux 0x081859e0 | Windows D3DXMatrixDeterminant
float determinant(const FloatMatrix& m) {
    auto columns = transpose(m);
    Float4 cofactors;
    vector4Cross(cofactors, columns.row[0], columns.row[1], columns.row[2]);
    const auto& w = columns.row[3];
    return -(w[0] * cofactors[0] + w[1] * cofactors[1] + w[2] * cofactors[2] + w[3] * cofactors[3]);
}

// S3D_MatrixInverse. Linux 0x08185af0 | Windows D3DXMatrixInverse
bool invertMatrix(const FloatMatrix& m, FloatMatrix& output, float* detOut) {
    const float det = determinant(m);
    if (det == 0) {
        return false;
    }
    if (detOut) {
        *detOut = det;
    }
    FloatMatrix inverse;
    for (unsigned col = 0; col < 4; ++col) {
        Float4 cofactors;
        vector4Cross(cofactors, m.row[col == 0 ? 1 : 0], m.row[col <= 1 ? 2 : 1], m.row[col <= 2 ? 3 : 2]);
        const double sign = col & 1 ? -1. : 1.;
        for (unsigned row = 0; row < 4; ++row) {
            inverse.row[row][col] = float(sign * cofactors[row] / double(det));
        }
    }
    output = inverse;
    return true;
}

// S3D_MakeScaleMatrix. Linux 0x08186d20 | Windows D3DXMatrixScaling
FloatMatrix scaleMatrix(float x, float y, float z) {
    FloatMatrix out;
    out.row[0][0] = x;
    out.row[1][1] = y;
    out.row[2][2] = z;
    out.row[3][3] = 1;
    return out;
}

// S3D_MakeTranslationMatrix. Linux 0x08186d90 | Windows D3DXMatrixTranslation
FloatMatrix translationMatrix(float x, float y, float z) {
    auto out = FloatMatrix::identity();
    out.row[3] = {x, y, z, 1};
    return out;
}

// S3D_MakeAxisRotationMatrix. Linux 0x08186e10 | Windows equivalent D3DXMatrixRotationAxis
FloatMatrix axisRotationMatrix(std::array<float, 3> axis, float radians) {
    const auto [x, y, z] = axis;
    const float cs = std::cos(radians);
    const float sn = std::sin(radians);
    const float t = 1.f - cs;
    // ORIGINAL_BEHAVIOR: The Linux port uses the axis at its supplied length.
    FloatMatrix out;
    out.row[0] = {x * x * t + cs, x * y * t - z * sn, x * z * t + y * sn, 0};
    out.row[1] = {x * y * t + z * sn, y * y * t + cs, y * z * t - x * sn, 0};
    out.row[2] = {x * z * t - y * sn, y * z * t + x * sn, z * z * t + cs, 0};
    out.row[3][3] = 1;
    return out;
}

} // namespace x3fl::engine3d
