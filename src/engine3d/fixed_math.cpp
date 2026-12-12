#include "fixed_math.hpp"

#include "game/profile.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace x3::engine3d {
namespace {
constexpr double kTau = std::numbers::pi * 2.0;
constexpr float kTauFloat = std::numbers::pi_v<float> * 2.0f;
} // namespace

// Windows FL 0x00432aa0, AP 0x004f2491, TC 0x004f1db1
std::uint32_t integerSquareRoot(Word value) {
    unsigned result = 0;
    for (unsigned bit = 0x40000000u; bit; bit >>= 2) {
        if (value >= int(bit) && sub(value, int(bit)) >= int(result)) {
            value = sub(sub(value, int(bit)), int(result));
            result = (result >> 1) | bit;
        } else {
            result >>= 1;
        }
    }
    return result;
}

Word truncateToWord(double value) {
    // x86 CVTT returns the integer indefinite for NaN and overflow.
    if (!(value < 2147483648.0 && value > -2147483649.0)) {
        return std::numeric_limits<Word>::min();
    }
    return static_cast<Word>(value);
}

void detail::fixedQuotientOverflow() {
    // ORIGINAL_DEVIATION: Both builds fault when an IDIV quotient exceeds 32 bits.
    // Raise a C++ exception for the same overflow.
    throw std::overflow_error("fixed-point IDIV quotient overflow");
}

// CL_MapClampedInputRange. Linux 0x08059960, 0x0804ebb6 | Windows 0x00419fc0
Word mapClampedRange(Word inputMin, Word inputMax, Word outputMin, Word outputMax, Word input) {
    const Word outputMid = add(outputMin, outputMax) / 2;
    if (inputMin == inputMax) {
        return outputMid;
    }
    if (input <= inputMin) {
        return outputMin;
    }
    if (input >= inputMax) {
        return outputMax;
    }
    const Word width = sub(inputMax, inputMin);
    const Word height = sub(outputMax, outputMin);
    const Word sum = add(inputMin, inputMax);
    // ORIGINAL_BEHAVIOR: Small ranges retain a half-step of precision when the endpoints sum to an odd number.
    if (input < 65536 && width < 65536) {
        return add(outputMid, mulDiv(height, sub(add(input, input), sum), add(width, width)));
    }
    return add(outputMid, mulDiv(height, sub(input, sum / 2), width));
}

namespace {
Vec3 column(const Basis& basis, int j) {
    return {basis.rows[0][j], basis.rows[1][j], basis.rows[2][j]};
}

void setColumn(Basis& basis, int j, Vec3 value) {
    basis.rows[0][j] = value.x;
    basis.rows[1][j] = value.y;
    basis.rows[2][j] = value.z;
}

struct TrigTables {
    std::array<Word, 16385> quarterSine;
    std::array<std::uint16_t, 65537> arcsine;
    std::array<std::uint16_t, 65537> arctangent;
    std::array<std::uint16_t, 65537> complement;

    // Linux 0x080c69d0 | Windows 0x0050d7e0
    TrigTables() {
        // ORIGINAL_BEHAVIOR: The quarter-turn constant first went through single precision.
        const double quarterTurn = static_cast<double>(std::numbers::pi_v<float> / 2);
        for (int i = 0; i <= 16384; ++i) {
            quarterSine[i] = truncateToWord(std::sin(i * quarterTurn / 16384.0) * kFixedOne);
        }
        for (int i = 0; i <= kFixedOne; ++i) {
            const double x = static_cast<double>(i) / kFixedOne;
            arcsine[i] = static_cast<std::uint16_t>(std::asin(x) / kTau * kFixedOne);
            arctangent[i] = static_cast<std::uint16_t>(std::atan(x) / kTau * kFixedOne);
            complement[i] = static_cast<std::uint16_t>(
                std::min(65535, truncateToWord(std::sqrt(1.0 - x * x) * kFixedOne)));
        }
    }
};

const TrigTables& tables() {
    static const TrigTables result;
    return result;
}

double magnitude(Vec3 v) {
    const double x = double(v.x) * v.x;
    const double y = double(v.y) * v.y;
    const double z = double(v.z) * v.z;
    return std::sqrt(gameEdition() == GameEdition::FL ? x + y + z : z + y + x);
}

// TC 0x0046a4c0 and AP 0x0042f850 round the sum to float before FSQRT.
// FL uses single precision throughout. Keep these paths separate so Clang
// doesn't evaluate both square roots before selecting the result.
template <typename Scalar>
#if defined(__clang__)
[[clang::noinline]]
#endif
Word vectorLength(Vec3 v) {
    const Scalar x = Scalar(v.x), y = Scalar(v.y), z = Scalar(v.z);
    const float sum = static_cast<float>(x * x + y * y + z * z);
    const Scalar result = std::sqrt(Scalar(sum));
    return result < 2147483648.f ? static_cast<Word>(result) : std::numeric_limits<Word>::min();
}

Vec3 normalizeWithMessage(Vec3 v, Diagnostic report, const char* message) {
    if (!(v.x || v.y || v.z)) {
        if (report) {
            report(message);
        }
        return v;
    }
    // Windows FL 0x00432b30, AP 0x0049c8b0, TC 0x0049a250 reuse the reciprocal.
    const double inverse = kFixedOne / magnitude(v);
    // Each component is bounded by the fixed-point unit length.
    return {Word(v.x * inverse), Word(v.y * inverse), Word(v.z * inverse)};
}
} // namespace

// Linux 0x080e7690 | Windows 0x00432ae0
Word dot(Vec3 a, Vec3 b) {
    return add(add(fixedMul(a.x, b.x), fixedMul(a.y, b.y)), fixedMul(a.z, b.z));
}

Vec3 cross(Vec3 a, Vec3 b) {
    return {sub(fixedMul(a.y, b.z), fixedMul(a.z, b.y)), sub(fixedMul(a.z, b.x), fixedMul(a.x, b.z)),
            sub(fixedMul(a.x, b.y), fixedMul(a.y, b.x))};
}

// Linux 0x080e7630 | Windows inlined, e.g. 0x00419ef0 after position subtraction
Word length(Vec3 v) {
    return gameEdition() == GameEdition::FL ? vectorLength<float>(v) : vectorLength<double>(v);
}

// Linux 0x080e75c0 | Windows 0x00419ef0
Word distance(Vec3 first, Vec3 second) {
    return length(first - second);
}

// Linux 0x080e76e0 | Windows 0x00432b30
Vec3 normalize(Vec3 v, Diagnostic report) {
    return normalizeWithMessage(v, report, "X_NormVectorToOne: Nullvektor!\n");
}

// Linux 0x0804eaee | Windows 0x00432bc0
Vec3 normalizeTo(Vec3 v, Word targetLength, Diagnostic report) {
    if (!(v.x || v.y || v.z)) {
        if (report) {
            report("X_NormVectorToOne: Nullvektor!\n");
        }
        return v;
    }
    const double inverse = 1.0 / magnitude(v);
    // AP 0x0042f970 and TC 0x004ef9c0 multiply the reciprocal by the target length first.
    if (gameEdition() != GameEdition::FL) {
        const double factor = targetLength * inverse;
        return {truncateToWord(v.x * factor), truncateToWord(v.y * factor), truncateToWord(v.z * factor)};
    }
    return {truncateToWord(double(v.x) * targetLength * inverse),
            truncateToWord(double(v.y) * targetLength * inverse),
            truncateToWord(double(v.z) * targetLength * inverse)};
}

// Linux inlined in 0x080c9f50 | Windows inlined in 0x00510370
Word sine(Angle angle) {
    const auto& lut = tables().quarterSine;
    if (angle <= 16384) {
        return lut[angle];
    }
    if (angle <= 32768) {
        return lut[32768 - angle];
    }
    if (angle <= 49152) {
        return -lut[angle - 32768];
    }
    return -lut[65536 - angle];
}

Word cosine(Angle angle) {
    return sine(static_cast<Angle>(angle + 16384));
}

// Linux 0x080c9250 | Windows 0x0050fa10
Angle atan2Angle(Word x, Word y) {
    double radians = std::atan2(double(y), double(x));
    if (radians < 0) {
        radians += kTau;
    }
    return static_cast<Angle>(truncateToWord(radians * (kFixedOne / kTau)));
}

// Linux inlined in 0x0808abd0 | Windows inlined in 0x004a9dc0
Angle atan2FromTable(Word x, Word y) {
    if (!x && !y) {
        return 0;
    }
    const auto magnitude = [](Word v) { return v < 0 ? -std::int64_t(v) : std::int64_t(v); };
    auto ax = magnitude(x);
    auto ay = magnitude(y);
    const auto& octant = tables().arctangent;
    Word angle = ax > ay ? octant[(ay * kFixedOne) / ax] : 16384 - octant[(ax * kFixedOne) / ay];
    if (x < 0) {
        angle = 32768 - angle;
    }
    return static_cast<Angle>(y < 0 ? -angle : angle);
}

// Linux inlined in 0x0807b090 | Windows inlined in 0x0049abb0
Word acosFromTable(Word cosine) {
    if (cosine < -kFixedOne) {
        return 32768;
    }
    if (cosine > kFixedOne) {
        return 0;
    }
    return cosine < 0 ? 16384 + tables().arcsine[-cosine] : 16384 - tables().arcsine[cosine];
}

// Linux 0x080c6d10 | Windows 0x0050d940
void setIdentity(Basis& out) {
    // ORIGINAL_BEHAVIOR: 3x3 routines preserve the fourth word of every destination row.
    out.setAxis(0, {kFixedOne, 0, 0});
    out.setAxis(1, {0, kFixedOne, 0});
    out.setAxis(2, {0, 0, kFixedOne});
}

// Linux 0x080c6d60 | Windows 0x0050d980
void fromEuler(Basis& out, Euler a) {
    if (gameEdition() != GameEdition::FL) {
        // TC 0x004efb90 and AP 0x004f0270 keep the angles and trigonometric values
        // in x87 registers. Only three intermediate values spill to float.
        auto radians = [](Angle angle) { return double(angle) * (kTauFloat / kFixedOne); };
        const double alpha = radians(a.alpha), beta = radians(a.beta), gamma = radians(a.gamma);
        const double sa = std::sin(alpha), ca = std::cos(alpha);
        const double sb = std::sin(beta), cb = std::cos(beta);
        const double sg = std::sin(gamma), cg = std::cos(gamma);
        const double sbSg = float(sb * sg), sbCg = float(sb * cg);
        auto fixed = [](double x) { return truncateToWord(x * kFixedOne); };
        out.setAxis(0, {fixed(cg * ca + (sb * sg) * sa), fixed(cb * sg), fixed(cg * sa - sbSg * ca)});
        out.setAxis(1, {fixed(sbCg * sa - sg * ca), fixed(cg * cb), fixed(-sg * sa - sbCg * ca)});
        out.setAxis(2, {fixed(-cb * sa), fixed(float(sb)), fixed(ca * cb)});
        return;
    }
    auto sinCos = [](Angle angle) -> std::array<float, 2> {
        float radians = static_cast<float>(angle) / kFixedOne * kTauFloat;
        // ORIGINAL_BEHAVIOR: The Windows SSE2 math library rounds these two angles one ULP
        // above the double-precision result narrowed to float.
        const double r = radians;
        const float s = angle == 0x21d2 ? 0x1.79d8d0p-1f : static_cast<float>(std::sin(r));
        const float c = angle == 0xf287 ? 0x1.e4433cp-1f : static_cast<float>(std::cos(r));
        return {s, c};
    };
    const auto [sa, ca] = sinCos(static_cast<Angle>(a.alpha));
    const auto [sb, cb] = sinCos(static_cast<Angle>(a.beta));
    const auto [sg, cg] = sinCos(static_cast<Angle>(a.gamma));
    auto fixed = [](float x) { return truncateToWord(x * kFixedOne); };
    out.setAxis(0, {fixed(cg * ca + (sb * sg) * sa), fixed(cb * sg), fixed(cg * sa - (sb * sg) * ca)});
    out.setAxis(1, {fixed(-sg * ca + (sb * cg) * sa), fixed(cg * cb), fixed(-sg * sa - (sb * cg) * ca)});
    out.setAxis(2, {fixed(-cb * sa), fixed(sb), fixed(ca * cb)});
}

// Linux 0x080c7430 | Windows 0x0050de60
Euler toEuler(const Basis& m) {
    const Vec3 right = m.axis(0);
    const Vec3 up = m.axis(1);
    const Vec3 forward = m.axis(2);
    if (forward.y == kFixedOne || forward.y == -kFixedOne) {
        return {atan2Angle(right.x, right.z), forward.y > 0 ? 16384 : -16384, 0};
    }
    // The original indexed two lookup tables directly. Reject a corrupt non-unit basis safely.
    if (forward.y > kFixedOne || forward.y < -kFixedOne) {
        throw std::domain_error("rotation basis outside unit range");
    }
    auto absoluteSine = std::abs(forward.y);
    Word beta = tables().arcsine[absoluteSine];
    if (forward.y < 0) {
        beta = kFixedOne - beta;
    }
    Word cb = forward.y == 0 ? kFixedOne : tables().complement[absoluteSine];
    Angle gamma = atan2Angle(fixedDiv(up.y, cb), fixedDiv(right.y, cb));
    Angle alpha;
    if (absoluteSine > 58982) {
        Word sg = sine(gamma);
        Word cg = cosine(gamma);
        Word y = fixedDiv(add(fixedMul(right.x, sg), fixedMul(up.x, cg)), forward.y);
        alpha = atan2Angle(sub(fixedMul(right.x, cg), fixedMul(up.x, sg)), y);
    } else {
        alpha = atan2Angle(fixedDiv(forward.z, cb), sub(0, fixedDiv(forward.x, cb)));
    }
    return {alpha, beta, gamma};
}

// Linux 0x080c7840 | Windows 0x0050e340
Euler directionAngles(Vec3 direction, Diagnostic report) {
    auto v = normalize(direction, report);
    if (!(direction.x || direction.z)) {
        // ORIGINAL_BEHAVIOR: Vertical and zero vectors use near-pole constants instead of quarter turns.
        return {0, v.y > 0 ? 16318 : 49217, 0};
    }
    Angle alpha = atan2Angle(direction.z, sub(0, direction.x));
    double radians = static_cast<Angle>(-alpha) * kTau / kFixedOne;
    Word horizontal = truncateToWord(v.x * std::sin(radians) + v.z * std::cos(radians));
    return {alpha, atan2Angle(horizontal, v.y), 0};
}

// Linux 0x080c79d0 | Windows 0x0050e520
Vec3 transformByRows(Vec3 v, const Basis& m) {
    return {dot(v, m.axis(0)), dot(v, m.axis(1)), dot(v, m.axis(2))};
}

// Linux 0x080c7ac0 | Windows 0x0050e640
Vec3 transformByColumns(Vec3 v, const Basis& m) {
    return {dot(v, column(m, 0)), dot(v, column(m, 1)), dot(v, column(m, 2))};
}

// Linux 0x080c7d10 | Windows no paired entry identified
Vec3 transformWithOffset(Vec3 point, const Basis& basis, Vec3 offset) {
    Vec3 pos = transformByColumns(point, basis) + offset;
    Word w = add(kFixedOne, dot(point, column(basis, 3)));
    return scaleRatio(pos, kFixedOne, w);
}

// Linux 0x080c7bb0 | Windows no paired entry identified
Vec3 transformPoint(Vec3 p, const Matrix4& m) {
    auto project = [&](int j) {
        return add(dot(p, {m.rows[0][j], m.rows[1][j], m.rows[2][j]}), m.rows[3][j]);
    };
    return scaleRatio({project(0), project(1), project(2)}, kFixedOne, project(3));
}

// Linux 0x080c8980 | Windows 0x0050f160
void multiply(const Basis& a, const Basis& b, Basis& result) {
    const Vec3 x = transformByColumns(a.axis(0), b);
    const Vec3 y = transformByColumns(a.axis(1), b);
    const Vec3 z = transformByColumns(a.axis(2), b);
    result.setAxis(0, x);
    result.setAxis(1, y);
    result.setAxis(2, z);
}

// Linux 0x080c8c60 | Windows 0x0050f4b0
void multiplyTransposed(const Basis& a, const Basis& b, Basis& result) {
    const Vec3 x = transformByRows(a.axis(0), b);
    const Vec3 y = transformByRows(a.axis(1), b);
    const Vec3 z = transformByRows(a.axis(2), b);
    result.setAxis(0, x);
    result.setAxis(1, y);
    result.setAxis(2, z);
}

// Linux 0x080c8f40 | Windows 0x0050f800
bool invert(const Basis& a, Basis& result, Diagnostic report) {
    const auto& m = a.rows;
    auto cofactor = [&](int i, int j) {
        int r1 = (i + 1) % 3;
        int r2 = (i + 2) % 3;
        int c1 = (j + 1) % 3;
        int c2 = (j + 2) % 3;
        return sub(fixedMul(m[r1][c1], m[r2][c2]), fixedMul(m[r1][c2], m[r2][c1]));
    };
    Word det = 0;
    for (int i = 0; i < 3; ++i) {
        det = add(det, fixedMul(m[i][0], cofactor(i, 0)));
    }
    if (!det) {
        if (report) {
            report("X_MatrixInvert: Zero determinant!\n");
        }
        return false;
    }
    // ORIGINAL_BEHAVIOR: The adjugate is written directly. In-place inversion can read its earlier writes.
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            result.rows[j][i] = fixedDiv(cofactor(i, j), det);
        }
    }
    return true;
}

// Linux 0x080c8280 | Windows 0x0050eb90
void orthonormalizeColumns(Basis& m, Diagnostic report) {
    auto norm = [&](Vec3 v) { return normalizeWithMessage(v, report, "X_Norm3ToOne: Nullvektor!\n"); };
    Vec3 x = norm(column(m, 0));
    Vec3 z = norm(cross(x, column(m, 1)));
    Vec3 y = norm(cross(z, x));
    setColumn(m, 0, x);
    setColumn(m, 1, y);
    setColumn(m, 2, z);
}

// Linux 0x080c8600 | Windows 0x0050ee70
void orthonormalizeRows(Basis& m, Diagnostic report) {
    auto norm = [&](Vec3 v) { return normalizeWithMessage(v, report, "X_Norm3ToOne: Nullvektor!\n"); };
    Vec3 z = norm(m.axis(2));
    Vec3 y = norm(cross(z, m.axis(0)));
    Vec3 x = norm(cross(y, z));
    m.setAxis(0, x);
    m.setAxis(1, y);
    m.setAxis(2, z);
}

// Linux 0x080c9140 | Windows no paired entry identified
Matrix4 multiply(const Matrix4& a, const Matrix4& b) {
    Matrix4 out;
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            for (int k = 0; k < 4; ++k) {
                out.rows[i][j] = add(out.rows[i][j], fixedMul(a.rows[i][k], b.rows[k][j]));
            }
        }
    }
    return out;
}

// Linux 0x080ca3a0 | Windows no paired entry identified
Matrix4 compose(Vec3 translation, Vec3 size, const Basis& rotation, const Matrix4* parent) {
    Matrix4 r;
    Matrix4 t;
    Matrix4 s;
    std::copy(rotation.rows.begin(), rotation.rows.end(), r.rows.begin());
    r.rows[3][3] = kFixedOne;
    for (int i = 0; i < 4; ++i) {
        t.rows[i][i] = kFixedOne;
    }
    t.rows[3] = {translation.x, translation.y, translation.z, kFixedOne};
    s.rows[0][0] = size.x;
    s.rows[1][1] = size.y;
    s.rows[2][2] = size.z;
    s.rows[3][3] = kFixedOne;
    // ORIGINAL_BEHAVIOR: Scaling comes after translation and affects the translation components too.
    Matrix4 local = multiply(multiply(r, t), s);
    return parent ? multiply(*parent, local) : local;
}

// Linux 0x080c9f50 | Windows 0x00510370
Quaternion fromAxisAngle(AxisAngle input) {
    if (!(input.axis.x || input.axis.y || input.axis.z)) {
        return {kFixedOne, 0, 0, 0};
    }
    const auto half = static_cast<Angle>(input.angle / 2);
    auto v = scale(input.axis, sine(half));
    return {cosine(half), v.x, v.y, v.z};
}

// Linux 0x080c9400 | Windows 0x0050fa60
void fromQuaternion(Basis& out, Quaternion q) {
    Word xx = fixedMul(q.x, q.x);
    Word yy = fixedMul(q.y, q.y);
    Word zz = fixedMul(q.z, q.z);
    Word xy = fixedMul(q.x, q.y);
    Word xz = fixedMul(q.x, q.z);
    Word yz = fixedMul(q.y, q.z);
    Word wx = fixedMul(q.w, q.x);
    Word wy = fixedMul(q.w, q.y);
    Word wz = fixedMul(q.w, q.z);
    auto twice = [](Word x) { return add(x, x); };
    out.setAxis(0, {sub(kFixedOne, twice(add(yy, zz))), twice(sub(xy, wz)), twice(add(xz, wy))});
    out.setAxis(1, {twice(add(xy, wz)), sub(kFixedOne, twice(add(xx, zz))), twice(sub(yz, wx))});
    out.setAxis(2, {twice(sub(xz, wy)), twice(add(yz, wx)), sub(kFixedOne, twice(add(xx, yy)))});
}

// Linux 0x080c97b0 | Windows 0x0050fde0
Quaternion multiplyUnit(Quaternion a, Quaternion b, Diagnostic report) {
    Vec3 av{a.x, a.y, a.z};
    Vec3 bv{b.x, b.y, b.z};
    Word real = sub(fixedMul(a.w, b.w), dot(av, bv));
    Vec3 v = scale(av, b.w) + scale(bv, a.w) + cross(av, bv);
    if (!(real || v.x || v.y || v.z)) {
        if (report) {
            report("X_Norm4ToOne: Nullvektor!\n");
        }
        return {};
    }
    const double inverse = kFixedOne / std::sqrt(double(v.x) * v.x + double(v.y) * v.y + double(v.z) * v.z +
                                                 double(real) * real);
    return {truncateToWord(real * inverse), truncateToWord(v.x * inverse), truncateToWord(v.y * inverse),
            truncateToWord(v.z * inverse)};
}

// Linux 0x080c9b80 | Windows 0x00510070
Quaternion slerp(Quaternion first, Quaternion second, Word fraction) {
    // ORIGINAL_BUG: Both binaries copy an endpoint for out-of-range t, then overwrite it with extrapolation.
    auto unit = [](Word x) -> double { return static_cast<float>(x) / kFixedOne; };
    const double t = unit(fraction);
    auto cosineAngle = unit(first.w) * unit(second.w) + unit(first.x) * unit(second.x) +
                       unit(first.y) * unit(second.y) + unit(first.z) * unit(second.z);
    cosineAngle = std::clamp(cosineAngle, -1.0, 1.0);
    const double arc = std::acos(std::abs(cosineAngle));
    const double denominator = std::sin(arc);
    if (denominator == 0) {
        return first;
    }
    const double inverse = 1.0 / denominator;
    auto weight = [&](double part) { return std::sin(part * arc) * inverse; };
    const double a = weight(1.0 - t);
    const double b = cosineAngle < 0 ? -weight(t) : weight(t);
    auto blend = [&](Word x, Word y) { return truncateToWord((unit(x) * a + unit(y) * b) * kFixedOne); };
    return {blend(first.w, second.w), blend(first.x, second.x), blend(first.y, second.y),
            blend(first.z, second.z)};
}

// Linux 0x080c6b40 | Windows no paired entry identified
Vec3 bezier(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Word t) {
    Word u = sub(kFixedOne, t);
    Word uu = fixedMul(u, u);
    Word tt = fixedMul(t, t);
    return scale(a, fixedMul(uu, u)) + scale(b, wrap(3LL * fixedMul(uu, t))) +
           scale(c, wrap(3LL * fixedMul(u, tt))) + scale(d, fixedMul(tt, t));
}

// Linux 0x080ca070 | Windows 0x005104a0
CurveSample hermite(Vec3 p, Vec3 q, Vec3 v, Vec3 w, Word t) {
    Word tt = fixedMul(t, t);
    Word ttt = fixedMul(tt, t);
    Word qWeight = wrap(3LL * tt - 2LL * ttt);
    Word derivative = wrap(6LL * (std::int64_t(tt) - t));
    return {scale(p, sub(kFixedOne, qWeight)) + scale(q, qWeight) +
                scale(v, wrap(std::int64_t(ttt) - 2LL * tt + t)) + scale(w, sub(ttt, tt)),
            scale(p, derivative) + scale(q, sub(0, derivative)) +
                scale(v, wrap(3LL * tt - 4LL * t + kFixedOne)) + scale(w, wrap(3LL * tt - 2LL * t))};
}

} // namespace x3::engine3d
