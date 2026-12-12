#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>

namespace x3fl::engine3d {

// World coordinates are integers. Orientations, scales and interpolation weights use 16.16.
using Word = std::int32_t;
using Angle = std::uint16_t;
constexpr Word kFixedOne = 65536;
constexpr float kFixedToFloat = 1.0f / kFixedOne;
// Above this vertical component (~0.95 in 16.16), a forward vector needs a different up axis.
constexpr Word kAlternateUpAxisThreshold = 62259;
using Diagnostic = void (*)(const char* message);

struct Vec3 {
    Word x{};
    Word y{};
    Word z{};
};

struct Vec4 {
    Word x{};
    Word y{};
    Word z{};
    Word w{};
};

struct Euler {
    Word alpha{};
    Word beta{};
    Word gamma{};
};

struct Quaternion {
    Word w{};
    Word x{};
    Word y{};
    Word z{};
};

struct AxisAngle {
    Word angle{};
    Vec3 axis{};
};

struct Basis {
    // Each row has a fourth, independently stored component (used by projective transforms).
    std::array<std::array<Word, 4>, 3> rows{};

    constexpr Vec3 axis(unsigned i) const {
        const auto& r = rows[i];
        return {r[0], r[1], r[2]};
    }

    constexpr void setAxis(unsigned i, Vec3 value) {
        auto& r = rows[i];
        r[0] = value.x;
        r[1] = value.y;
        r[2] = value.z;
    }
};

struct Matrix4 {
    std::array<std::array<Word, 4>, 4> rows{};
};

constexpr Word wrap(std::int64_t value) {
    return static_cast<Word>(value);
}

constexpr Word add(Word a, Word b) {
    return wrap(std::int64_t(a) + b);
}

constexpr Word sub(Word a, Word b) {
    return wrap(std::int64_t(a) - b);
}

constexpr Word wrappingAbs(Word value) {
    return value < 0 ? sub(0, value) : value;
}

constexpr Word maxAbs(Vec3 value) {
    return std::max({wrappingAbs(value.x), wrappingAbs(value.y), wrappingAbs(value.z)});
}

// Widen before taking the magnitude when INT32_MIN must count as 2147483648.
constexpr std::int64_t maxAbs64(Vec3 value) {
    auto magnitude = [](std::int64_t x) { return x < 0 ? -x : x; };
    return std::max({magnitude(value.x), magnitude(value.y), magnitude(value.z)});
}

constexpr Word wrappingProduct(Word left, Word right) {
    return wrap(std::int64_t(left) * right);
}

constexpr Vec3 forwardAxis(const Basis& basis) {
    return basis.axis(2);
}

// A half turn stays positive.
constexpr Word signedTurn(Word angle) {
    return angle > 32768 ? sub(angle, kFixedOne) : angle;
}

// Linux 0x08184ff0 | Windows inlined, e.g. 0x00432ae6 in X_VectorDot3
constexpr Word fixedMul(Word a, Word b) {
    // ORIGINAL_BEHAVIOR: Halfway products round toward positive infinity on either side of zero.
    return wrap((std::int64_t(a) * b + 0x8000) >> 16);
}

std::uint32_t integerSquareRoot(Word value, std::uint32_t callerAccumulator);
Word truncateToWord(double value);

namespace detail {
[[noreturn]] void fixedQuotientOverflow();

constexpr Word checkedQuotient(std::int64_t numerator, Word denominator) {
    if (!denominator) {
        return 0;
    }
    const auto answer = numerator / denominator;
    if (answer < std::numeric_limits<Word>::min() || answer > std::numeric_limits<Word>::max()) {
        fixedQuotientOverflow();
    }
    return static_cast<Word>(answer);
}
} // namespace detail

// Linux 0x08185010 | Windows 0x00419e10
constexpr Word fixedDiv(Word value, Word divisor) {
    return detail::checkedQuotient(std::int64_t(value) * kFixedOne, divisor);
}

// Linux 0x08185030 | Windows 0x00412b50
constexpr Word mulDiv(Word value, Word numerator, Word denominator) {
    return detail::checkedQuotient(std::int64_t(value) * numerator, denominator);
}

Word mapClampedRange(Word inputMin, Word inputMax, Word outputMin, Word outputMax, Word input);

Word dot(Vec3 a, Vec3 b);
Vec3 cross(Vec3 a, Vec3 b);

// Linux 0x08134d00 | Windows 0x00412c00
constexpr Vec3 scale(Vec3 point, Word factor) {
    return {fixedMul(point.x, factor), fixedMul(point.y, factor), fixedMul(point.z, factor)};
}

// Linux 0x08134d60 | Windows 0x00412d10
constexpr Vec3 scaleRatio(Vec3 point, Word numerator, Word denominator) {
    return {mulDiv(point.x, numerator, denominator), mulDiv(point.y, numerator, denominator),
            mulDiv(point.z, numerator, denominator)};
}

constexpr Vec3 operator+(Vec3 a, Vec3 b) {
    return {add(a.x, b.x), add(a.y, b.y), add(a.z, b.z)};
}

constexpr Vec3 operator-(Vec3 a, Vec3 b) {
    return {sub(a.x, b.x), sub(a.y, b.y), sub(a.z, b.z)};
}

Word length(Vec3 vector);
Word distance(Vec3 first, Vec3 second);
Vec3 normalize(Vec3 vector, Diagnostic report = nullptr);
Vec3 normalizeTo(Vec3 vector, Word targetLength, Diagnostic report = nullptr);

Word sine(Angle angle);
Word cosine(Angle angle);
Angle atan2Angle(Word x, Word y);
Angle atan2FromTable(Word x, Word y);
Word acosFromTable(Word cosine);
void setIdentity(Basis& result);
void fromEuler(Basis& result, Euler angles);
Euler toEuler(const Basis& rotation);
Euler directionAngles(Vec3 direction, Diagnostic report = nullptr);
Vec3 transformByRows(Vec3 vector, const Basis& basis);
Vec3 transformByColumns(Vec3 vector, const Basis& basis);
Vec3 transformPoint(Vec3 point, const Matrix4& matrix);
Vec3 transformWithOffset(Vec3 point, const Basis& basis, Vec3 offset);
void multiply(const Basis& left, const Basis& right, Basis& result);
void multiplyTransposed(const Basis& left, const Basis& right, Basis& result);
bool invert(const Basis& source, Basis& result, Diagnostic report = nullptr);
void orthonormalizeRows(Basis& basis, Diagnostic report = nullptr);
void orthonormalizeColumns(Basis& basis, Diagnostic report = nullptr);
Matrix4 multiply(const Matrix4& left, const Matrix4& right);
Matrix4 compose(Vec3 translation, Vec3 scale, const Basis& rotation, const Matrix4* parent = nullptr);

Quaternion fromAxisAngle(AxisAngle input);
void fromQuaternion(Basis& result, Quaternion rotation);
Quaternion multiplyUnit(Quaternion left, Quaternion right, Diagnostic report = nullptr);
Quaternion slerp(Quaternion first, Quaternion second, Word fraction);

struct CurveSample {
    Vec3 position;
    Vec3 tangent;
};

CurveSample hermite(Vec3 start, Vec3 end, Vec3 startTangent, Vec3 endTangent, Word time);
Vec3 bezier(Vec3 start, Vec3 control1, Vec3 control2, Vec3 end, Word time);

} // namespace x3fl::engine3d
