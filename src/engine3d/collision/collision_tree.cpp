#include "collision.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace x3fl::engine3d {

Float3 BoxAxes::rotate(Float3 p) const {
    return axis[0] * p.x + axis[1] * p.y + axis[2] * p.z;
}

Float3 BoxAxes::inverseRotate(Float3 p) const {
    return {dot(axis[0], p), dot(axis[1], p), dot(axis[2], p)};
}

namespace {
using Matrix = std::array<std::array<float, 3>, 3>;
using Triple = std::array<float, 3>;

Triple elements(Float3 v) {
    return {v.x, v.y, v.z};
}

Float3 unpackVertex(CollisionVertex v) {
    return {v[0], v[1], v[2]};
}

FloatTriangle triangle(const ModelCollision& m, std::size_t i) {
    const auto& t = m.triangles[i].vertices;
    return {unpackVertex(t[0]), unpackVertex(t[1]), unpackVertex(t[2])};
}

struct Moment {
    float area{};
    Float3 centroid{};
    Matrix second{};
};

// Linux in 0x0815ca30 | Windows 0x005189a0
Moment triangleMoment(const FloatTriangle& t) {
    Moment m;
    auto n = cross(t[1] - t[0], t[2] - t[0]);
    m.area = std::sqrt(dot(n, n)) * .5f;
    auto center = t[0] + t[1] + t[2];
#ifdef _WIN32
    m.centroid = center * (1.f / 3.f);
#else
    m.centroid = {center.x / 3.f, center.y / 3.f, center.z / 3.f};
#endif
    auto c = elements(m.centroid);
    for (int i = 0; i < 3; ++i) {
        for (int j = i; j < 3; ++j) {
            float sum = m.area ? 9.f * c[i] * c[j] : 0.f;
            for (auto p : t) {
                auto v = elements(p);
                sum += v[i] * v[j];
            }
#ifdef _WIN32
            m.second[i][j] = m.second[j][i] = m.area ? sum * m.area * (1.f / 12.f) : sum;
#else
            m.second[i][j] = m.second[j][i] = m.area ? sum * m.area / 12.f : sum;
#endif
        }
    }
    return m;
}

// Linux 0x0815b990 | Windows 0x00517fb0 with column selection in caller
BoxAxes principalAxes(Matrix a, bool root) {
    Matrix v{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Triple diagonal{a[0][0], a[1][1], a[2][2]};
    Triple base = diagonal;
    int iteration = 0;
    for (; iteration < 50; ++iteration) {
        const float sum = std::abs(a[0][1]) + std::abs(a[0][2]) + std::abs(a[1][2]);
        if (!sum) {
            break;
        }
        float threshold = iteration < 3 ? static_cast<float>(sum * .2 / 9.) : 0.f;
        Triple offset{};
        for (int i = 0; i < 2; ++i) {
            for (int j = i + 1; j < 3; ++j) {
                auto& off = a[i][j];
                float magnitude = 100.f * std::abs(off);
                if (iteration > 3 && std::abs(diagonal[i]) + magnitude == std::abs(diagonal[i]) &&
                    std::abs(diagonal[j]) + magnitude == std::abs(diagonal[j])) {
                    off = 0;
                    continue;
                }
                if (std::abs(off) <= threshold) {
                    continue;
                }
                float h = diagonal[j] - diagonal[i];
                float t;
                if (std::abs(h) + magnitude == std::abs(h)) {
                    t = off / h;
                } else {
#ifdef _WIN32
                    float theta = (.5f * h) / off;
                    double hypotenuse = std::sqrt(static_cast<double>(1.f + theta * theta));
#else
                    float theta = static_cast<float>((.5 * h) / off);
                    double hypotenuse = std::sqrt(1. + static_cast<double>(theta * theta));
#endif
                    t = static_cast<float>(1. / (std::abs(theta) + hypotenuse));
                    // ORIGINAL_BEHAVIOR: Negative zero follows the positive branch when moments tie.
                    if (theta < 0) {
                        t = -t;
                    }
                }
#ifdef _WIN32
                float c = 1.f / std::sqrt(1.f + t * t);
                float s = t * c;
                float tau = s / (1.f + c);
#else
                float c = static_cast<float>(1. / std::sqrt(static_cast<double>(1.f + t * t)));
                float s = t * c;
                float tau = static_cast<float>(s / (1. + c));
#endif
                float change = t * off;
                diagonal[i] -= change;
                diagonal[j] += change;
                offset[i] -= change;
                offset[j] += change;
                off = 0;
                auto rotate = [&](float& x, float& y) {
                    float old = x;
                    x -= s * (y + tau * x);
                    y += s * (old - tau * y);
                };
                for (int k = 0; k < i; ++k) {
                    rotate(a[k][i], a[k][j]);
                }
                for (int k = i + 1; k < j; ++k) {
                    rotate(a[i][k], a[k][j]);
                }
                for (int k = j + 1; k < 3; ++k) {
                    rotate(a[i][k], a[j][k]);
                }
                for (auto& row : v) {
                    rotate(row[i], row[j]);
                }
            }
        }
        for (int i = 0; i < 3; ++i) {
            base[i] += offset[i];
            diagonal[i] = base[i];
        }
    }
    if (!root && iteration > 30) {
        return {};
    }
    int largest = diagonal[0] >= diagonal[2] ? 0 : 2;
    if (diagonal[largest] <= diagonal[1]) {
        largest = 1;
    }
    BoxAxes result;
    for (int j = 0; j < 3; ++j) {
        result.axis[j] = {v[0][j], v[1][j], v[2][j]};
    }
    std::swap(result.axis[0], result.axis[largest]);
    return result;
}

// Linux 0x0815f230 | Windows 0x0051ad50
BoxAxes triangleAxes(const FloatTriangle& t) {
    auto a = t[0] - t[1];
    auto b = t[1] - t[2];
    auto c = t[2] - t[0];
    auto longest = dot(a, a) > dot(b, b) ? a : b;
    if (dot(longest, longest) <= dot(c, c)) {
        longest = c;
    }
#ifdef _WIN32
    float inverseLength = 1.f / std::sqrt(dot(longest, longest));
#else
    float inverseLength = static_cast<float>(1. / std::sqrt(static_cast<double>(dot(longest, longest))));
#endif
    auto normal = cross(a, b);
    // ORIGINAL_BEHAVIOR: Zero-area triangles survive the hierarchy build with non-finite
    // leaf axes. The box separating-axis checks reject them during traversal.
    Float3 x = longest * inverseLength;
    Float3 z = normal * (1.f / std::sqrt(dot(normal, normal)));
    return {{{x, cross(z, x), z}}};
}

struct MomentSum {
    float area{};
    Float3 first{};
    Matrix second{};

    // Linux in 0x0815ca30, 0x0815d650 | Windows 0x00519590
    void add(const Moment& m) {
        area += m.area;
        first = first + m.centroid * m.area;
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                second[i][j] += m.second[i][j];
            }
        }
    }

    Matrix covariance() const {
        auto result = second;
        auto weighted = elements(first);
#ifdef _WIN32
        const float inverseArea = 1.f / area;
#endif
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
#ifdef _WIN32
                result[i][j] -= weighted[i] * weighted[j] * inverseArea;
#else
                result[i][j] -= weighted[i] * weighted[j] / area;
#endif
            }
        }
        return result;
    }
};

struct TreeBuilder {
    ModelCollision& model;
    std::vector<Moment> moments;
    CollisionTree& tree;

    // Linux 0x0815d650 | Windows 0x005196f0
    void split(std::size_t current, std::span<Word> ids, const MomentSum& sum, bool root = false) {
        auto& box = tree.boxes[current];
        Float3 mean{};
        if (ids.size() == 1) {
            box.triangle = ids[0];
            box.axes = triangleAxes(triangle(model, ids[0]));
        } else {
#ifdef _WIN32
            mean = sum.first * (1.f / sum.area);
#else
            mean = {sum.first.x / sum.area, sum.first.y / sum.area, sum.first.z / sum.area};
#endif
            box.axes = principalAxes(sum.covariance(), root);
        }
        Float3 lo = box.axes.inverseRotate(triangle(model, ids.front())[0]);
        Float3 hi = lo;
        auto pivot = dot(mean, box.axes.axis[0]);
        std::size_t positive = 0;
        MomentSum positiveSum;
        MomentSum negativeSum;
        for (std::size_t i = 0; i < ids.size(); ++i) {
            Word id = ids[i];
            for (auto p : triangle(model, id)) {
                auto v = box.axes.inverseRotate(p);
                lo = {std::min(lo.x, v.x), std::min(lo.y, v.y), std::min(lo.z, v.z)};
                hi = {std::max(hi.x, v.x), std::max(hi.y, v.y), std::max(hi.z, v.z)};
            }
            if (ids.size() == 1) {
                continue;
            }
            // Accumulate each half in encounter order, before partition swaps reorder
            // its triangle indices. Rounding the second moments later can change the tree.
            if (ids.size() == 2 ? i == 0 : dot(box.axes.axis[0], moments[id].centroid) < pivot) {
                positiveSum.add(moments[id]);
                std::swap(ids[i], ids[positive++]);
            } else {
                negativeSum.add(moments[id]);
            }
        }
        box.half = (hi - lo) * .5f;
        box.center = box.axes.rotate((hi + lo) * .5f);
        if (ids.size() == 1) {
            return;
        }
        if (positive == 0 || positive == ids.size()) {
            positive = ids.size() / 2;
            positiveSum = {};
            negativeSum = {};
            for (auto id : ids.first(positive)) {
                positiveSum.add(moments[id]);
            }
            for (auto id : ids.subspan(positive)) {
                negativeSum.add(moments[id]);
            }
        }
        auto first = tree.boxes.size();
        tree.boxes.resize(first + 2);
        box.positive = static_cast<Word>(first);
        box.negative = static_cast<Word>(first + 1);
        split(first, ids.first(positive), positiveSum);
        split(first + 1, ids.subspan(positive), negativeSum);
        // The two child boxes are initially fitted in model space, then made parent-relative.
        for (std::size_t index : {first, first + 1}) {
            auto& child = tree.boxes[index];
            child.center = box.axes.inverseRotate(child.center - box.center);
            for (auto& axis : child.axes.axis) {
                axis = box.axes.inverseRotate(axis);
            }
        }
    }
};

}

// Linux 0x0815ca30 | Windows 0x005190f0
void buildCollisionTree(ModelCollision& model) {

    auto tree = std::make_shared<CollisionTree>();
    if (!model.triangles.empty()) {
        TreeBuilder builder{model, {}, *tree};
        builder.moments.reserve(model.triangles.size());
        float smallest = 0.f;
        for (std::size_t i = 0; i < model.triangles.size(); ++i) {
            auto m = triangleMoment(triangle(model, i));
            if (m.area && (!smallest || m.area < smallest)) {
                smallest = m.area;
            }
            builder.moments.push_back(m);
        }
        // ORIGINAL_BEHAVIOR: Degenerate triangles inherit the smallest positive area but keep their
        // unweighted second moment. A model made entirely of them uses area one.
        for (auto& m : builder.moments) {
            if (!m.area) {
                m.area = smallest ? smallest : 1.f;
            }
        }
        std::vector<Word> ids(model.triangles.size());
        std::iota(ids.begin(), ids.end(), 0);
        tree->boxes.reserve(2 * ids.size());
        tree->boxes.emplace_back();
        MomentSum total;
        for (const auto& m : builder.moments) {
            total.add(m);
        }
        builder.split(0, ids, total, true);
        model.state = ModelCollision::State::Processed;
    }
    model.tree = std::move(tree);
}
} // namespace x3fl::engine3d
