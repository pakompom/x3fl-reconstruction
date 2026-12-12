#pragma once

#include "heap_string.hpp"
#include "program.hpp"

#include <array>
#include <bit>
#include <cassert>
#include <optional>
#include <tuple>
#include <type_traits>

namespace x3fl::story {

struct Array;
class Table;
struct ObjectIdentity;
using ArrayRef = HeapRef<Array>;
using TableRef = HeapRef<Table>;

struct ReturnAddress {
    ProgramCounter pc;
};

struct NullValue {};

struct BoxedWord {
    std::uint32_t word, high = 0;
};

struct NativeUserValue {
    std::shared_ptr<void> owner;
    std::uint32_t savedPayload = 0;
    std::uint8_t group = 0, type = 0;
};

struct ObjectRef {
    HeapRef<ObjectIdentity> target;
};

enum class ValueTag : std::uint8_t {
    Undefined = 0,
    Integer = 1,
    StaticString = 2,
    ReturnPC = 3,
    Null = 4,
    Array = 8,
    Table = 9,
    Object = 10,
    String = 11,
    Quad = 13,
    Double = 14,
    User = 15
};

// SV_Copy/SV_Release. Linux 0x080adca0, 0x080ad880 | Windows 0x004c59b0, 0x004c56a0
class Value {
    struct ObjectView {
        HeapView<ObjectIdentity> target;
    };

#if UINTPTR_MAX == UINT64_MAX
    // HeapStorage provides four free low address bits. Every other pointer bit
    // survives the round trip, including high address bits on arm64 and x86-64.
    struct Cell {
        static constexpr std::uintptr_t kTagMask = 0x0f;
        static_assert(static_cast<unsigned>(ValueTag::User) <= kTagMask);

        std::uintptr_t word = 0;

        Cell() = default;

        Cell(ValueTag tag, HeapBlock* block) noexcept : word(reinterpret_cast<std::uintptr_t>(block)) {
            assert((word & kTagMask) == 0);
            word |= static_cast<unsigned>(tag);
        }

        // Keep the complete 32-bit integer, pool offset or return PC in the high word.
        template <class T>
        Cell(ValueTag tag, T data) noexcept
            : word((std::uint64_t{std::bit_cast<std::uint32_t>(data)} << 32) | static_cast<unsigned>(tag)) {}

        ValueTag tag() const noexcept {
            return static_cast<ValueTag>(word & kTagMask);
        }

        HeapBlock* owner() const noexcept {
            return reinterpret_cast<HeapBlock*>(word & ~kTagMask);
        }

        void clear() noexcept {
            word = 0;
        }

        void setInteger(std::int32_t n) noexcept {
            *this = Cell(ValueTag::Integer, n);
        }

        template <class T> T load() const noexcept {
            return std::bit_cast<T>(static_cast<std::uint32_t>(word >> 32));
        }
    };
#else
    // The retail five-byte layout permits unaligned payloads on 32-bit targets.
    struct Cell {
        ValueTag type = ValueTag::Undefined;
        std::array<std::byte, sizeof(void*)> payload{};

        Cell() = default;

        template <class T>
        Cell(ValueTag tag, T data) noexcept : type(tag), payload(std::bit_cast<decltype(payload)>(data)) {}

        ValueTag tag() const noexcept {
            return type;
        }

        void clear() noexcept {
            type = ValueTag::Undefined;
        }

        void setInteger(std::int32_t n) noexcept {
            // Keep the five-byte cell's payload as one unaligned word store.
            if (type != ValueTag::Integer) {
                type = ValueTag::Integer;
            }
            payload = std::bit_cast<decltype(payload)>(n);
        }

        template <class T> T load() const noexcept {
            return std::bit_cast<T>(payload);
        }

        HeapBlock* owner() const noexcept {
            return load<HeapBlock*>();
        }
    };

    static_assert(offsetof(Cell, payload) == 1);
#endif
    Cell cell_;

    explicit Value(Cell cell) noexcept : cell_(cell) {}

    HeapBlock* owner() const noexcept {
        return cell_.owner();
    }

    bool ownsPayload() const noexcept {
        return cell_.tag() >= ValueTag::Array;
    }

    template <class T> static HeapBlock* take(HeapRef<T>&& ref) noexcept {
        return std::exchange(ref.block, nullptr);
    }

    // The unused native type codes have no payload alternative.
    using Types =
        std::tuple<std::monostate, std::int32_t, PoolString, ReturnAddress, NullValue, void, void, void,
                   ArrayRef, TableRef, ObjectRef, HeapStringRef, void, BoxedWord, double, NativeUserValue>;

    template <class T, std::size_t I = 0> static consteval ValueTag typeTag() {
        if constexpr (std::is_same_v<T, std::tuple_element_t<I, Types>>) {
            return static_cast<ValueTag>(I);
        } else {
            return typeTag<T, I + 1>();
        }
    }
    template <class T>
    static constexpr bool boxed = std::is_same_v<T, double> || std::is_same_v<T, BoxedWord> ||
                                  std::is_same_v<T, NativeUserValue> || std::is_same_v<T, std::string>;

    template <class T> auto inlineOrHandle() const noexcept {
        if constexpr (std::is_same_v<T, ObjectRef>) {
            return ObjectView{{owner()}};
        } else if constexpr (requires { typename T::Element; }) {
            return HeapView<typename T::Element>{owner()};
        } else if constexpr (std::is_empty_v<T>) {
            return T{};
        } else {
            return cell_.load<T>();
        }
    }

    void replaceOwned(Cell next) noexcept;

    friend Value copyValue(const Value& value);
    friend Value copyHeapValue(const Value& value);
    friend std::optional<std::int32_t> inlinePayload(const Value& value);

public:
    Value() noexcept = default;

    Value(std::monostate) noexcept {}

    Value(std::int32_t n) noexcept : cell_(ValueTag::Integer, n) {}

    Value(PoolString s) noexcept : cell_(ValueTag::StaticString, s) {}

    Value(ReturnAddress pc) noexcept : cell_(ValueTag::ReturnPC, pc) {}

    Value(NullValue) noexcept : cell_(ValueTag::Null, 0u) {}

    Value(ArrayRef a) noexcept : cell_(ValueTag::Array, take(std::move(a))) {}

    Value(TableRef t) noexcept : cell_(ValueTag::Table, take(std::move(t))) {}

    Value(ObjectRef o) noexcept : cell_(ValueTag::Object, take(std::move(o.target))) {}

    explicit Value(HeapView<ObjectIdentity> receiver) noexcept : Value(ObjectRef{receiver}) {}

    Value(HeapStringRef s) noexcept : cell_(ValueTag::String, take(std::move(s))) {}

    Value(BoxedWord q) : cell_(ValueTag::Quad, take(makeHeapRef<BoxedWord>(q))) {}

    Value(double d) : cell_(ValueTag::Double, take(makeHeapRef<double>(d))) {}

    Value(NativeUserValue u) : cell_(ValueTag::User, take(makeHeapRef<NativeUserValue>(std::move(u)))) {}

    Value(std::string s) : cell_(ValueTag::String, take(makeHeapRef<std::string>(std::move(s)))) {}

    Value(const char* s) : Value(std::string(s)) {}

    Value(const Value& other) : cell_(other.cell_) {
        if (ownsPayload()) {
            if (cell_.tag() == ValueTag::User) {
                // Each USER cell retains the opaque native owner supplied by its command group.
                auto copy = makeHeapRef<NativeUserValue>(*HeapView<NativeUserValue>{owner()});
                cell_ = Cell(ValueTag::User, take(std::move(copy)));
            } else if (auto* p = owner()) {
                ++p->strong;
            }
        }
    }

    Value(Value&& other) noexcept : cell_(other.cell_) {
        other.cell_.clear();
    }

    Value& operator=(const Value& other) {
        return *this = Value(other);
    }

    [[gnu::always_inline]] Value& operator=(Value&& other) noexcept {
        auto next = other.cell_;
        other.cell_.clear();
        if (ownsPayload()) {
            replaceOwned(next);
        } else {
            cell_ = next;
        }
        return *this;
    }

    template <class T>
        requires std::is_same_v<T, std::int32_t>
    [[gnu::always_inline]] Value& operator=(T n) noexcept {
        if (ownsPayload()) {
            replaceOwned({ValueTag::Integer, n});
        } else {
            cell_.setInteger(n);
        }
        return *this;
    }

    ~Value() {
        if (ownsPayload()) {
            HeapBlock::release(owner());
        }
    }

    ValueTag tag() const noexcept {
        return cell_.tag();
    }

    template <class T> bool is() const noexcept {
        if constexpr (std::is_same_v<T, std::string> || std::is_same_v<T, HeapStringRef>) {
            if (cell_.tag() != ValueTag::String) {
                return false;
            }
            // A host may supply text before a VM is active. It has the native STRING tag
            // and becomes a registered StoryString when it enters a runtime.
            auto* p = owner();
            const bool hostText = p && p->destroy == HeapStorage<std::string>::destroyValue;
            return hostText == std::is_same_v<T, std::string>;
        } else {
            return cell_.tag() == typeTag<T>();
        }
    }

    template <class T> auto getIf() const noexcept {
        if constexpr (boxed<T>) {
            return is<T>() ? static_cast<const T*>(HeapView<T>{owner()}.get()) : nullptr;
        } else {
            return is<T>() ? std::optional{inlineOrHandle<T>()} : std::nullopt;
        }
    }

    template <class T> decltype(auto) get() const {
        if (!is<T>()) {
            throw std::bad_variant_access{};
        }
        if constexpr (boxed<T>) {
            return static_cast<const T&>(*HeapView<T>{owner()});
        } else {
            return inlineOrHandle<T>();
        }
    }

    void setDouble(double d) {
        if (is<double>() && owner()->strong == 1) {
            *HeapView<double>{owner()} = d;
        } else {
            *this = d;
        }
    }

    std::string takeString() {
        const HeapView<std::string> s{owner()};
        return s.use_count() == 1 ? std::move(*s) : *s;
    }
};

static_assert(sizeof(void*) == 8 ? (sizeof(Value) == 8 && alignof(Value) == 8)
                                 : (sizeof(Value) == 5 && alignof(Value) == 1));

inline ValueTag valueTag(const Value& v) noexcept {
    return v.tag();
}

// SB_ExecuteBytecode and SE_DispatchNativeCommand. Linux 0x080a59c0, 0x080b5960 | Windows 0x004bf2e0, 0x004c89e0
// Non-null native addresses have no portable integer identity.
inline std::optional<std::int32_t> inlinePayload(const Value& value) {
    if (value.tag() >= ValueTag::Integer && value.tag() <= ValueTag::ReturnPC) {
        return value.cell_.load<std::int32_t>();
    }
    if (!value.ownsPayload() || !value.owner()) {
        return 0;
    }
    if (const auto* user = value.getIf<NativeUserValue>(); user && !user->owner) {
        return 0;
    }
    return std::nullopt;
}

inline std::optional<double> numericValue(const Value& value) {
    if (auto integer = value.getIf<std::int32_t>()) {
        return *integer;
    }
    if (auto* real = value.getIf<double>()) {
        return *real;
    }
    return std::nullopt;
}

std::int32_t inlineWord(const Value& value);
std::optional<std::string_view> stringValue(const Program& program, const Value& value);
Value copyHeapValue(const Value& value);

// SV_Copy. Linux 0x080adca0 | Windows 0x004c59b0
inline Value copyValue(const Value& value) {
    if (!value.ownsPayload()) {
        return Value(value.cell_);
    }
    return copyHeapValue(value);
}

} // namespace x3fl::story
