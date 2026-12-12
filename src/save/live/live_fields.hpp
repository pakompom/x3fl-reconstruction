#pragma once

#include "engine3d/fixed_math.hpp"
#include "save/scene_refs.hpp"

#include <concepts>

namespace x3fl::save::detail {

template <bool loading> struct LiveFields {
    template <std::integral A, std::integral B> static void field(A& saved, B& live) {
        if constexpr (loading) {
            live = static_cast<B>(saved);
        } else {
            saved = static_cast<A>(live);
        }
    }

    static void field(Vec3& saved, engine3d::Vec3& v) {
        field(saved[0], v.x);
        field(saved[1], v.y);
        field(saved[2], v.z);
    }

    static void field(Vec3& saved, engine3d::Euler& v) {
        field(saved[0], v.alpha);
        field(saved[1], v.beta);
        field(saved[2], v.gamma);
    }

    static void field(Matrix3& saved, engine3d::Basis& matrix) {
        for (unsigned row = 0; row < 3; ++row) {
            for (unsigned col = 0; col < 3; ++col) {
                field(saved[row][col], matrix.rows[row][col]);
            }
        }
    }
};

} // namespace x3fl::save::detail
