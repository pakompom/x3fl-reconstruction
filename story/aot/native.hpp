#pragma once

#include "story/runtime.hpp"

namespace x3fl::story::aot {

// Unsigned arithmetic implements the VM's wrapping words. Relational operators,
// division, remainder and right shift use the signed interpretation.
using Word = std::uint32_t;

inline std::int32_t asSigned(Word bits) {
    return std::bit_cast<std::int32_t>(bits);
}

inline const Value* field(const ObjectIdentity* object, unsigned index) {
    return object && index < object->variables.size() ? &object->variables[index] : nullptr;
}

inline const Value* local(Execution& frame, unsigned depth) {
    return frame.stack.hasDepth(depth) ? &frame.stack.cells()[depth] : nullptr;
}

inline std::optional<Word> integer(const Value* cell) {
    return cell ? cell->getIf<std::int32_t>() : std::nullopt;
}

inline std::optional<Word> popWord(Execution& frame) {
    auto key = frame.stack.atDepth().getIf<std::int32_t>();
    frame.stack.pop_back();
    return key;
}

template <unsigned variant> inline void adjust(Execution& frame, int slot) {
    auto& cell = frame.stack.atDepth(slot - 1);
    if (auto value = cell.getIf<std::int32_t>()) {
        const auto next = asSigned(Word(*value) + ((variant & 1) ? -1u : 1u));
        cell = next;
        if constexpr (variant & 4) {
            frame.stack.emplace_back((variant & 2) ? *value : next);
        }
    } else {
        frame.adjust(slot, variant);
    }
}

// Reading an already materialized integer has no allocation or ownership effects.
inline std::optional<Word> element(const Value* cell, Word index) {
    if (cell) {
        if (auto array = cell->getIf<ArrayRef>(); array && *array) {
            return integer((*array)->elements.storedCell(index));
        }
    }
    return {};
}

inline std::optional<Word> equalElement(Execution& frame, const Value* left, const Value* container,
                                        Word index) {
    if (!container || !left) {
        return {};
    }
    auto array = container->getIf<ArrayRef>();
    auto right = array && *array ? (*array)->elements.storedCell(index) : nullptr;
    if (!right) {
        return {};
    }
    if (auto a = left->getIf<std::int32_t>(), b = right->getIf<std::int32_t>(); a && b) {
        return *a == *b;
    }
    // Borrowing avoids two temporary reference-count updates. A first copy
    // of an unregistered string has observable heap bookkeeping.
    auto a = left->getIf<HeapStringRef>(), b = right->getIf<HeapStringRef>();
    if (a && *a && b && *b && a->block->registeredWith == frame.vm.memory().get() &&
        b->block->registeredWith == frame.vm.memory().get()) {
        return std::string_view((*a)->text.c_str()) == std::string_view((*b)->text.c_str());
    }
    return {};
}
} // namespace x3fl::story::aot
