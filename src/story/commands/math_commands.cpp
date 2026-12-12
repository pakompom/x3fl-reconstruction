#include "math_commands.hpp"

#include "engine3d/fixed_math.hpp"
#include "game/profile.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>

namespace x3::story {
namespace {

using namespace engine3d;
using Int = std::int32_t;

Array* array(const Value& v) {
    auto ref = v.getIf<ArrayRef>();
    return ref ? ref->get() : nullptr;
}

Int integer(const Value& v) {
    if (auto n = v.getIf<Int>()) {
        return *n;
    }
    if (auto s = v.getIf<PoolString>()) {
        return std::bit_cast<Int>(s->offset);
    }
    throw StoryFormatError("Story math requires an integer operand");
}

std::optional<Vec3> vector(const Value& value) {
    auto* a = array(value);
    if (!a || a->elements.size() < 3) {
        return {};
    }
    return Vec3{integer(a->elements[0]), integer(a->elements[1]), integer(a->elements[2])};
}

ArrayRef packedVector(Vec3 value) {
    return makeArray({value.x, value.y, value.z});
}

Basis basis(const Value& v) {
    Basis out{};
    auto* rows = array(v);
    if (!rows || rows->elements.size() < 3) {
        throw StoryFormatError("missing Story matrix row");
    }
    for (int i = 0; i != 3; ++i) {
        auto r = vector(rows->elements[i]);
        if (!r) {
            throw StoryFormatError("short Story matrix row");
        }
        out.rows[i] = {r->x, r->y, r->z, 0};
    }
    return out;
}

ArrayRef packedBasis(const Basis& basis) {
    auto result = makeArray();
    for (auto& row : basis.rows) {
        result->elements.push_back(packedVector({row[0], row[1], row[2]}));
    }
    return result;
}

void writeVector(const Value& dst, Vec3 value) {
    auto* a = array(dst);
    if (!a || a->elements.size() < 3) {
        throw StoryFormatError("short Story vector");
    }
    a->elements[0] = value.x;
    a->elements[1] = value.y;
    a->elements[2] = value.z;
}

// SB_SigmoidInterpolate. TC 0x004a65c0 and AP 0x004a5f50 use x87, FL 0x004c9ee3 uses single precision.
template <class Real> Int sigmoid(Int xMin, Int xMax, Int yMin, Int yMax, Int x) {
    const Real fraction = (Real(x) - Real(xMin)) / (Real(xMax) - Real(xMin));
    const Real e = std::exp((fraction - Real(0.5)) * Real(-15));
    return truncateToWord((Real(yMax) - Real(yMin)) / (e + Real(1)) + Real(yMin));
}

// SB_LogarithmicScale, SB_ExponentialScale. Linux 0x080aa690, 0x080aa720 | Windows in SE dispatcher 0x004c89e0
Int scaled(Int x, Int xMin, Int xMax, Int yMin, Int yMax, bool logarithmic) {
    const auto limit = std::min(std::max(x, xMin), xMax);
    // TC 0x004a64e0 and AP 0x004a5e70 divide directly. FL rounds the reciprocal before multiplication.
    const auto normalize = [xMin](double n) {
        return gameEdition() == GameEdition::FL ? n * (1.0 / xMin) : n / xMin;
    };
    const double v = normalize(limit);
    const double max = normalize(xMax);
    auto curve = [&](double u) { return logarithmic ? std::log(u) : std::exp(u); };
    return truncateToWord(sub(yMax, yMin) * curve(v) / curve(max) + yMin);
}

// SB_CubicInterpolate. Linux 0x080aaa80 | Windows 0x004c34d0
Int cubic(Int cx, Int cy, Int dx, Int dy, Int denominator, Int numerator, Int x) {
    // ORIGINAL_BEHAVIOR: The clamping range is based on the center coordinate, independently of dx.
    const double t = std::min(double(cx), std::max(double(sub(0, cx)), double(sub(x, cx))));
    const double dx3 = double(dx) * dx * dx;
    // TC 0x004a6680 and AP 0x004a6010 factor out t. The operation order affects integer truncation.
    if (gameEdition() != GameEdition::FL) {
        const double slope = double(numerator) / denominator;
        const double a = (dy - slope * dx) / dx3;
        return truncateToWord((a * (t * t) + slope) * t + cy);
    }
    const double reciprocal = 1.0 / denominator;
    const double a = (dy - double(dx) * numerator * reciprocal) / dx3;
    return truncateToWord(a * t * t * t + t * numerator * reciprocal + cy);
}

// X_VectorLength3Float. Windows TC 0x0049cf70, AP 0x0049c880
Int storyDistance(Vec3 delta) {
    if (gameEdition() == GameEdition::FL) {
        return length(delta);
    }
    // SE_Distance* passes three floats on the stack before the x87 products.
    // Sector and sphere tests keep the original integer coordinates until the sum.
    const double x = static_cast<float>(delta.x);
    const double y = static_cast<float>(delta.y);
    const double z = static_cast<float>(delta.z);
    const float sum = static_cast<float>(x * x + y * y + z * z);
    return truncateToWord(std::sqrt(double(sum)));
}

// SE_PointInsideSphereArray. Linux 0x080bc720 | Windows 0x004cc900
bool insideRanges(Vec3 position, const Value& ranges, Int maximum) {
    const auto* r = array(ranges);
    if (!r) {
        return false;
    }
    auto count = Int(r->elements.size());
    const auto cells = add(maximum, maximum);
    if (cells >= 0 && cells < count) {
        count = cells;
    }
    for (Int i = 0; i < count; i += 2) {
        auto center = vector(r->elements[i]);
        if (!center) {
            continue;
        }
        if (std::size_t(i) + 1 >= r->elements.size()) {
            throw StoryFormatError("missing Story sphere radius");
        }
        if (integer(r->elements[i + 1]) >= length(position - *center)) {
            return true;
        }
    }
    return false;
}

// SE_SortSphereArray. Linux 0x080bc860 | Windows 0x004cca10
Int compressRanges(const Value& ranges, Int maximum) {
    auto* a = array(ranges);
    if (!a) {
        return 0;
    }
    auto& cells = a->elements;
    const Int available = Int(cells.size() / 2);
    const Int count = maximum < 0 ? available : std::min(available, maximum);
    if (count < 2) {
        return count;
    }

    struct Sphere {
        Vec3 center;
        Int radius;
    };

    std::vector<Sphere> spheres;
    spheres.reserve(count);
    for (Int i = 0; i < count; ++i) {
        auto center = vector(cells[2 * i]);
        if (!center) {
            return 0;
        }
        spheres.push_back({*center, integer(cells[2 * i + 1])});
    }
    for (Int i = 0; i + 1 < count; ++i) {
        auto& first = spheres[i];
        if (first.radius <= 0) {
            continue;
        }
        for (Int j = i + 1; j < count; ++j) {
            auto& other = spheres[j];
            if (other.radius <= 0) {
                continue;
            }
            auto d = length(first.center - other.center);
            // ORIGINAL_BEHAVIOR: The later entry survives equal, coincident spheres.
            if (add(first.radius, d) <= other.radius) {
                first.radius = 0;
                break;
            }
            if (first.radius >= add(other.radius, d)) {
                other.radius = 0;
            }
        }
    }
    Int output = 0;
    for (Int i = 0; i < count; ++i) {
        if (spheres[i].radius <= 0) {
            continue;
        }
        if (i != output) {
            cells[2 * output] = copyValue(cells[2 * i]);
            cells[2 * output + 1] = copyValue(cells[2 * i + 1]);
        }
        ++output;
    }
    // ORIGINAL_BEHAVIOR: The discarded tail remains in the array, including duplicates.
    return output;
}

// SE_CalcGalaxyEscortOffset. Linux 0x080b5960 | Windows 0x004c89e0
Value escortOffset(Vec3 direction, Vec3 offset) {
    if (!direction.x && !direction.y && !direction.z) {
        return Int{0};
    }
    auto forward = normalize(direction);
    Vec3 referenceUp = std::abs(forward.y) > engine3d::kAlternateUpAxisThreshold ? Vec3{0, 0, -kFixedOne}
                                                                                 : Vec3{0, kFixedOne, 0};
    auto right = cross(referenceUp, forward);
    auto up = normalize(cross(forward, right));
    right = normalize(right);
    // ORIGINAL_BUG: Each subsequent axis uses offset components already overwritten above it.
    offset.x = dot({right.x, up.x, forward.x}, offset);
    offset.y = dot({right.y, up.y, forward.y}, offset);
    offset.z = dot({right.z, up.z, forward.z}, offset);
    return packedVector(offset);
}

} // namespace

// SE_DispatchNativeCommand, numeric and vector arms. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> dispatchMathCommand(std::uint16_t command, std::span<const Value> args,
                                                const std::function<int(int)>& random) {
    const Value zero = Int{0};
    auto operand = [&](std::size_t i) -> const Value& { return i < args.size() ? args[i] : zero; };
    auto n = [&](std::size_t i, Int fallback = 0) { return i < args.size() ? integer(args[i]) : fallback; };
    auto xyz = [&](std::size_t i) { return Vec3{n(i), n(i + 1), n(i + 2)}; };
    switch (command) {
    case SE_LinFunc:
        return nativeReturn(mapClampedRange(n(0), n(1), n(2), n(3), n(4)));
    case SE_SmoothInterpolate: {
        auto interpolate = gameEdition() == GameEdition::FL ? sigmoid<float> : sigmoid<double>;
        return nativeReturn(interpolate(n(0), n(1), n(2), n(3), n(4)));
    }
    case SE_LogFunc:
    case SE_ExpFunc:
        return nativeReturn(scaled(n(0), n(1), n(2), n(3), n(4), command == SE_LogFunc));

    case SE_LinFuncSum: {
        // SB_SumLinearInterpolation. Linux 0x080aa900 | Windows 0x004c3470
        auto line = [&](Int x) { return mapClampedRange(n(0), n(1), n(2), n(3), x); };
        const auto count = add(sub(n(5), n(4)), 1);
        return nativeReturn(wrap(std::int64_t(add(line(n(4)), line(n(5)))) * count) / 2);
    }

    case SE_CubicPoly:
        return nativeReturn(cubic(n(0), n(1), n(2), n(3), n(4), n(5), n(6)));

    case SE_GGT:
    case SE_KGV: {
        Int a = n(0);
        Int b = n(1);
        // ORIGINAL_DEVIATION: The retail subtractive GCD loop can stall when
        // unequal operands include zero or a negative value. Raise a Story format error.
        if (a != b && (a <= 0 || b <= 0)) {
            throw StoryFormatError("nonpositive Story GCD operands");
        }
        Int gcd = a == b ? a : std::gcd(a, b);
        if (command == SE_GGT) {
            return nativeReturn(gcd);
        }
        if (!gcd) {
            throw StoryFormatError("zero divisor in SE_KGV");
        }
        return nativeReturn(wrap(std::int64_t(b) * (a / gcd)));
    }

    case SE_Distance3:
        return nativeReturn(storyDistance(xyz(0)));
    case SE_DistanceA3:
        if (auto p = vector(operand(0))) {
            return nativeReturn(storyDistance(*p - xyz(1)));
        }
        break;
    case SE_DistanceAA:
        if (auto p = vector(operand(0)), q = vector(operand(1)); p && q) {
            return nativeReturn(storyDistance(*p - *q));
        }
        break;
    case SE_IsPosInRangeA:
        if (auto p = vector(operand(0))) {
            return nativeReturn(Int(insideRanges(*p, operand(1), n(2, -1))));
        }
        break;
    case SE_IsPosInRange3:
        return nativeReturn(Int(insideRanges(xyz(0), operand(3), n(4, -1))));
    case SE_CompressRangeData:
        return nativeReturn(compressRanges(operand(0), n(1, -1)));
    case SE_MulFix:
        return nativeReturn(fixedMul(n(0), n(1)));
    case SE_DivFix:
        return nativeReturn(fixedDiv(n(0), n(1)));
    case SE_MulDivFix:
        return nativeReturn(mulDiv(n(0), n(1), n(2)));
    case SE_Sqrt:
        return nativeReturn(Int(engine3d::integerSquareRoot(n(0))));
    case SE_Sin:
        return nativeReturn(sine(Angle(n(0))));
    case SE_Cos:
        return nativeReturn(cosine(Angle(n(0))));
    case SE_Random:
        return nativeReturn(random(n(0)));

    case SE_RandomLowNorm: {
        const Int range = n(0);
        const Int draws = n(1);
        if (!draws) {
            throw StoryFormatError("zero draws in SE_RandomLowNorm");
        }
        Int sum = 0;
        Int bound = add(range, range);
        for (Int i = 0; i < draws; ++i) {
            sum = add(sum, random(bound));
        }
        Int average = sum / draws;
        if (average < range) {
            average = sub(sub(bound, 1), average);
        }
        return nativeReturn(sub(average, range));
    }

    case SE_GetRotMatrixFromAngles: {
        Basis m{};
        fromEuler(m, {n(0), n(1), n(2)});
        return nativeReturn(packedBasis(m));
    }

    case SE_GetAnglesFromRotMatrix:
    case SE_GetAnglesFromVector: {
        const auto e =
            command == SE_GetAnglesFromVector ? directionAngles(xyz(0)) : toEuler(basis(operand(0)));
        return nativeReturn(packedVector({e.alpha, e.beta, e.gamma}));
    }

    case SE_MatrixMultiplySelfRight:
    case SE_MatrixMultiplySelfLeft:
    case SE_MatrixMultiply:
    case SE_MatrixMultiplyInv: {
        auto a = basis(operand(0));
        auto b = basis(operand(1));
        Basis m{};
        // ORIGINAL_BEHAVIOR: SelfRight stores second * first, and SelfLeft stores first * second.
        if (command == SE_MatrixMultiplySelfRight) {
            multiply(b, a, m);
        } else if (command == SE_MatrixMultiplyInv) {
            multiplyTransposed(a, b, m);
        } else {
            multiply(a, b, m);
        }
        if (command == SE_MatrixMultiply || command == SE_MatrixMultiplyInv) {
            return nativeReturn(packedBasis(m));
        }
        for (int i = 0; i != 3; ++i) {
            const auto& row = m.rows[i];
            writeVector(array(operand(0))->elements[i], {row[0], row[1], row[2]});
        }
        break;
    }

    case SE_RotateVector:
    case SE_RotateVectorInv: {
        auto point = vector(operand(0));
        if (!point) {
            throw StoryFormatError("short vector in SE_RotateVector");
        }
        Basis m{};
        fromEuler(m, {n(1), n(2), 0});
        writeVector(operand(0),
                    command == SE_RotateVector ? transformByColumns(*point, m) : transformByRows(*point, m));
        break;
    }

    case SE_CalcGalaxyEscortOffset:
        return nativeReturn(escortOffset(xyz(0), xyz(3)));
    default:
        return {};
    }
    return nativeReturn();
}

} // namespace x3::story
