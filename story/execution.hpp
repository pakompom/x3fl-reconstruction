#pragma once

#include "bytecode.hpp"

#include <array>
#include <functional>
#include <optional>

namespace x3fl::story {

class Runtime;
struct Task;
struct Program;
class StackCursor;
class Value;
struct ObjectIdentity;
struct NativeResult;

using NativeDispatch =
    std::function<NativeResult(std::uint16_t group, std::uint16_t command, std::span<Value> arguments)>;

// Shared by the interpreter and compiled regions. Calls that may re-enter
// the engine publish the cursor and original byte PC via withTask.
struct Execution {
    using PC = std::uint32_t;
    Runtime& vm;
    Task& task;
    const NativeDispatch& dispatch;
    const Program& script;
    ObjectIdentity* globals;
    StackCursor& stack;
    bool engineDispatch = false;

    template <class F> decltype(auto) withTask(PC pc, F call);
    bool reserve(PC pc, unsigned count);
    bool fork(PC pc);
    bool freeObject(PC pc);
    bool native(PC pc, unsigned command, std::size_t count);
    void finishQuery(PC pc);
    bool nextKey(PC pc, unsigned key, unsigned table);
    bool nativeArgs(PC pc, unsigned command, unsigned count);
    bool nativeStack(PC pc, unsigned command);
    void call(PC next, bool root);
    std::optional<PC> query(PC id, PC name, unsigned space);
    PC callMethod(PC pc, Opcode op, unsigned argument, bool stepping = false);
    PC returnToCaller(PC pc);
    PC abort(PC next);
    PC select(PC pc, Opcode op, unsigned counts);
    void clone();
    void cloneImmediate(int id);
    void isA();
    void makeArray(unsigned count);
    void makeTable(unsigned count);
    void length();

    void push(unsigned bits);
    void pushString(unsigned offset);
    void pushDouble(double number);
    void pushThis();
    void dup();
    void drop(unsigned count);
    void index();
    void negate();
    void bitNot();
    void logicalNot();
    bool condition();
    void storeDrop(int slot, unsigned count);
    void adjust(int slot, unsigned variant);
    void immediate(unsigned bits, bool add);
    template <Opcode op> void binary();
    template <Opcode op> void variable(int slot);

    void pushPair(unsigned first, unsigned second);
    void pushWords(const unsigned* words, unsigned count);
    void loadPair(int first, int second);
};

namespace aot {
using PC = Execution::PC;

struct Region {
    PC (*run)(Execution&, PC offset, PC base, const PC* constants);
    PC base;
    const PC* constants;
};

inline constexpr PC pageSize = 256;
inline constexpr PC stopped = UINT32_MAX;
inline constexpr PC missing = UINT32_MAX - 1;

using Digest = std::array<std::uint8_t, 32>;
std::optional<Digest> digest(const Program& program);

using Scalar = std::optional<PC> (*)(Execution&, ObjectIdentity*, unsigned space, PC arg);

struct ScalarEntry {
    PC entry;
    Scalar function;
};

struct Image {
    const Region* regions;
    const PC* pages;
    std::span<const ScalarEntry> scalars;
    Digest digest;

    Scalar scalar(PC entry) const;

    PC run(Execution& frame, PC pc) const {
        auto* r = regions + pages[pc / pageSize];
        while (r[1].base <= pc) {
            ++r;
        }
        return r->run(frame, pc - r->base, r->base, r->constants);
    }
};

std::span<const Image> images();
} // namespace aot
} // namespace x3fl::story
