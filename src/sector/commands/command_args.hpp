#pragma once

#include "sector_commands.hpp"
#include "story/runtime.hpp"

namespace x3fl::sector::detail {
using engine3d::Vec3;
using story::Array;
using story::ArrayRef;
using story::Value;

inline int word(const Value& v) {
    if (auto n = v.getIf<int>()) {
        return *n;
    }
    if (auto s = v.getIf<story::PoolString>()) {
        return int(s->offset);
    }
    if (auto o = v.getIf<story::ObjectRef>(); o && o->target) {
        return o->target->id;
    }
    return 0;
}

struct Arguments {
    std::span<const Value> values;

    int operator[](std::size_t i) const {
        return i < values.size() ? word(values[i]) : 0;
    }

    bool truth(std::size_t i) const {
        return i < values.size() && story::truth(values[i]);
    }

    Array* array(std::size_t i) const {
        if (i >= values.size()) {
            return nullptr;
        }
        auto p = values[i].getIf<ArrayRef>();
        return p ? p->get() : nullptr;
    }

    int cell(int i, std::size_t n) const {
        auto* a = array(i);
        return a && n < a->elements.size() ? word(a->elements[n]) : 0;
    }

    Vec3 triple(int i, std::size_t n) const {
        return {cell(i, n), cell(i, n + 1), cell(i, n + 2)};
    }
};
} // namespace x3fl::sector::detail
