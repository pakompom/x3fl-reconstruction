#pragma once

#include "bytecode.hpp"
#include "memory.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace x3fl::story {

namespace aot {
struct Image;
}

using ProgramCounter = std::uint32_t;
using StringOffset = std::uint32_t;
using ClassId = std::int32_t;
using NativeGroups = std::array<std::span<const std::string_view>, 32>;

const NativeGroups& shippedNativeGroups();
const NativeGroups& configurationNativeGroups();

struct LoadHooks {
    std::function<bool(std::span<const std::uint8_t>)> verifyStory;
    std::function<void(ProgramCounter, std::string_view)> unknownSystemCall;
};

class StoryFormatError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct Symbol {
    ProgramCounter entry;
    StringOffset name;
    std::int32_t localCount;
    std::int32_t argumentCount;
};

enum class VariableType : std::uint32_t {
    Undefined = 0,
    Integer = 1,
    StaticString = 2,
    Array = 8,
    Table = 9,
    Double = 14
};

struct Variable {
    std::uint32_t declaredIndex;
    std::uint32_t initializer;
    VariableType type;
    std::uint32_t introducedAt;
};

struct PoolString {
    StringOffset offset;
};

struct NullArray {};

using InitialValue = std::variant<std::monostate, std::int32_t, PoolString, NullArray, double>;

struct Class {
    ClassId id = 0;
    ClassId parentId = -1;
    std::uint32_t introducedAt = 0;
    std::size_t inheritedVariableCount = 0;
    std::vector<Variable> ownVariables;
    std::vector<InitialValue> initialVariables;

    std::vector<Symbol> ownMethods;
    std::vector<Symbol> resolvedMethods;
};

struct PatchRange {
    ProgramCounter oldPC;
    ProgramCounter newPC;
};

struct Patch {
    std::uint32_t compileMarker;
    std::vector<PatchRange> ranges;
    ProgramCounter relocate(ProgramCounter pc, bool allowFallback) const;
};

struct SymbolLocation {
    ClassId classId = -1;
    const Symbol* symbol = nullptr;
};

struct Program {
    static Program load(std::span<const std::uint8_t> object, std::string_view location,
                        const NativeGroups& groups, const LoadHooks& hooks = {});

    std::string_view stringAt(StringOffset offset) const;
    const Class* findClass(ClassId id) const;
    const Symbol* findMethod(const Class& type, std::string_view name) const;
    const Symbol* findMethod(const Class& type, StringOffset name) const;
    SymbolLocation symbolAt(ProgramCounter pc) const;
    SymbolLocation objectLocationAt(const Class& type, ProgramCounter pc, bool includeTies = false) const;
    const Symbol* objectSymbolAt(const Class& type, ProgramCounter pc) const;

    // Each bit marks a decoded instruction start in a 32-byte page of the original code.
    // Interior byte addresses can still be entered through the single-instruction decoder.
    struct CodePage {
        std::uint32_t first = 0, starts = 0;
    };

    std::uint32_t instructionIndex(ProgramCounter pc) const {
        if (pc / 32 < codePages.size()) {
            const auto& page = codePages[pc / 32];
            const auto bit = std::uint32_t{1} << (pc % 32);
            if (page.starts & bit) {
                return page.first + std::popcount(page.starts & (bit - 1));
            }
        }
        return UINT32_MAX;
    }

    std::uint32_t version = 0;
    std::uint32_t compileMarker = 0;
    std::string location;
    bool verified = false;
    std::vector<std::uint8_t> verificationImage;

    const aot::Image* compiled = nullptr;
    void prepareInterpreter();

    std::vector<std::uint8_t> code;
    std::vector<Instruction> instructions;
    std::vector<CodePage> codePages;
    std::vector<std::uint8_t> strings;
    std::vector<Class> classes;
    std::map<std::uint32_t, Patch> patches;
    StoryMemory allocationFootprint;

private:
    void buildInheritedSymbols();
    void linkBytecode(const NativeGroups& groups, const LoadHooks& hooks);
    void optimizeBytecode();
};

InitialValue initialValue(const Variable& variable);
void encodeStringPool(std::span<std::uint8_t> bytes);
void decodeStringPool(std::span<std::uint8_t> bytes);

} // namespace x3fl::story
