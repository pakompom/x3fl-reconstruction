#include "program.hpp"

#include "../system/native_sort.hpp"

#include <algorithm>
#include <bit>
#include <type_traits>
#include <unordered_set>

namespace x3fl::story {
namespace {
constexpr std::uint32_t kSupportedObjectVersion = 801;
constexpr std::size_t kObjectHeaderBytes = 12;
constexpr std::size_t kDeclarationBytes = 16; // Both SYMB and VARS store four words per record.
constexpr std::size_t kMinimumClassRecordBytes = 20;
constexpr std::size_t kRuntimeClassBytes = 56;
constexpr std::size_t kRuntimePatchBytes = 12;
constexpr std::size_t kPatchRangeBytes = 8;

// The VM's method/class lookups return the matching midpoint, including duplicate keys.
// Linux 0x080a0ff0, 0x080bdeb0 | Windows 0x004cd710 (StoryVM_FindMethodByName)
template <class Record, class Compare>
const Record* findRecord(const std::vector<Record>& records, const Compare& compare) {
    std::span<const Record> remaining(records);
    while (!remaining.empty()) {
        const auto mid = remaining.size() / 2;
        const int order = compare(remaining[mid]);
        if (!order) {
            return &remaining[mid];
        }
        remaining = order < 0 ? remaining.first(mid) : remaining.subspan(mid + 1);
    }
    return nullptr;
}

class ObjectReader {
public:
    explicit ObjectReader(std::span<const std::uint8_t> input) : remaining_(input) {}

    std::span<const std::uint8_t> take(std::size_t count) {
        if (count > remaining_.size()) {
            throw StoryFormatError("truncated story object");
        }
        auto bytes = remaining_.first(count);
        remaining_ = remaining_.subspan(count);
        return bytes;
    }

    std::uint32_t word() {
        auto bytes = take(4);
        return (std::uint32_t(bytes[0]) << 24) | (std::uint32_t(bytes[1]) << 16) |
               (std::uint32_t(bytes[2]) << 8) | bytes[3];
    }

    std::int32_t integer() {
        return std::bit_cast<std::int32_t>(word());
    }

    std::string_view tag() {
        auto bytes = take(4);
        return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
    }

    std::uint32_t count(std::size_t minRecordSize) {
        auto count = word();
        if (count > remaining_.size() / minRecordSize) {
            throw StoryFormatError("truncated story record list");
        }
        return count;
    }

private:
    std::span<const std::uint8_t> remaining_;
};

void nearestMethod(SymbolLocation& location, const Class& type, ProgramCounter pc, bool includeTies = false) {
    for (const Symbol& method : type.ownMethods) {
        ProgramCounter best = location.symbol ? location.symbol->entry : 0;
        if ((method.entry > best || (includeTies && method.entry == best)) && method.entry <= pc) {
            location = {type.id, &method};
        }
    }
}

} // namespace

// SB_LoadLocation. Linux 0x0809e250 | Windows 0x004b9360
Program Program::load(std::span<const std::uint8_t> object, std::string_view name, const NativeGroups& groups,
                      const LoadHooks& hooks) {
    ObjectReader file(object);
    if (object.size() <= kObjectHeaderBytes || file.tag() != "STOR") {
        throw StoryFormatError("missing STOR header");
    }

    Program program;
    if (name == "x3story") {
        // ORIGINAL_BEHAVIOR: The signed image has every embedded NUL replaced by a space.
        program.verificationImage.assign(object.begin(), object.end());
        std::replace(program.verificationImage.begin(), program.verificationImage.end(), std::uint8_t{0},
                     std::uint8_t{' '});
        if (hooks.verifyStory) {
            program.verified = hooks.verifyStory(program.verificationImage);
        }
    }

    program.version = file.word();
    if (program.version != kSupportedObjectVersion) {
        throw StoryFormatError("unsupported story object version");
    }
    program.compileMarker = file.word();

    Class root;
    auto& memory = program.allocationFootprint;
    memory.allocate(AllocationClass::ClassData, kRuntimeClassBytes);
    auto readDeclarations = [&]<class T>(std::vector<T>& records) {
        records.resize(file.count(kDeclarationBytes));
        if (!records.empty()) {
            memory.allocate(AllocationClass::ClassData, kDeclarationBytes * records.size());
        }
        for (auto& record : records) {
            if constexpr (std::is_same_v<T, Symbol>) {
                record = {file.word(), file.word(), file.integer(), file.integer()};
            } else {
                record = {file.word(), file.word(), static_cast<VariableType>(file.word()), file.word()};
            }
        }
    };
    bool hasCode = false, hasClasses = false, hasMethods = false, hasVariables = false, hasStrings = false;

    for (;;) {
        auto tag = file.tag();
        if (tag == "/STO") {
            break;
        }
        auto length = file.word();
        if (tag == "CODE" || tag == "STRG" || tag == "STRU") {
            auto payload = file.take(length);
            memory.allocate(AllocationClass::ProgramData, length);
            if (tag == "CODE") {
                program.code.assign(payload.begin(), payload.end());
                hasCode = true;
            } else {
                program.strings.assign(payload.begin(), payload.end());
                if (tag == "STRG") {
                    decodeStringPool(program.strings);
                }
                hasStrings = true;
            }
        } else if (tag == "SYMB") {
            // ORIGINAL_BEHAVIOR: Counted sections consume their records; their length word is ignored.
            readDeclarations(root.ownMethods);
            hasMethods = true;
        } else if (tag == "VARS") {
            readDeclarations(root.ownVariables);
            hasVariables = true;
        } else if (tag == "CLAS") {
            const auto classCount = file.count(kMinimumClassRecordBytes);
            program.classes.clear();
            program.classes.reserve(std::size_t(classCount) + 1);
            memory.allocate(AllocationClass::ClassData, kRuntimeClassBytes * (std::size_t(classCount) + 1));
            program.classes.emplace_back(); // Root declarations live in SYMB and VARS.
            for (std::uint32_t i = 0; i < classCount; ++i) {
                Class type;
                type.id = file.integer();
                type.parentId = file.integer();
                type.introducedAt = file.word();
                readDeclarations(type.ownMethods);
                readDeclarations(type.ownVariables);
                // ORIGINAL_BEHAVIOR: Inherited storage is sized from classes already read in file order.
                if (type.parentId >= 0) {
                    auto parent = std::ranges::find(program.classes, type.parentId, &Class::id);
                    if (parent != program.classes.end()) {
                        type.inheritedVariableCount =
                            parent->inheritedVariableCount + parent->ownVariables.size();
                    }
                }
                program.classes.push_back(std::move(type));
            }
            hasClasses = true;
        } else if (tag == "PTCH") {
            const auto patchCount = file.integer();
            for (std::int32_t i = 0; i < patchCount; ++i) {
                Patch patch{file.word(), {}};
                patch.ranges.resize(file.count(kPatchRangeBytes));
                memory.allocate(AllocationClass::Patch, kRuntimePatchBytes);
                if (!patch.ranges.empty()) {
                    memory.allocate(AllocationClass::Patch, kPatchRangeBytes * patch.ranges.size());
                }
                for (auto& range : patch.ranges) {
                    range = {file.word(), file.word()};
                }
                // ORIGINAL_BEHAVIOR: The patch hash table reserves key zero.
                program.patches.insert_or_assign(patch.compileMarker ? patch.compileMarker : 1u,
                                                 std::move(patch));
            }
        } else {
            throw StoryFormatError("unknown story object section");
        }
    }
    if (!(hasCode && hasClasses && hasMethods && hasVariables && hasStrings)) {
        throw StoryFormatError("incomplete story object");
    }

    program.classes.front() = std::move(root);
    memory.release(AllocationClass::ClassData, kRuntimeClassBytes);
    system::nativeSort(std::span(program.classes), [](const Class& left, const Class& right) {
        return int(left.id > right.id) - int(left.id < right.id);
    });
    for (Class& type : program.classes) {
        type.initialVariables.resize(type.ownVariables.size() + type.inheritedVariableCount);
        if (!type.initialVariables.empty()) {
            memory.allocate(AllocationClass::ClassData, kValueCellBytes * type.initialVariables.size());
        }
        std::size_t depth = 0;
        for (const Class* base = &type; base; base = program.findClass(base->parentId)) {
            if (++depth > program.classes.size()) {
                throw StoryFormatError("cyclic story class hierarchy");
            }
            if (base->inheritedVariableCount + base->ownVariables.size() > type.initialVariables.size()) {
                throw StoryFormatError("inconsistent inherited variable count");
            }
            std::ranges::transform(base->ownVariables,
                                   type.initialVariables.begin() + base->inheritedVariableCount,
                                   initialValue);
        }
    }

    program.buildInheritedSymbols();
    program.linkBytecode(groups, hooks);
    program.optimizeBytecode();
    program.location = name;
    return program;
}

// SV_InitFromVariable. Linux 0x080ae130 | Windows 0x004c5e40
InitialValue initialValue(const Variable& var) {
    switch (var.type) {
    case VariableType::Integer:
        return std::bit_cast<std::int32_t>(var.initializer);
    case VariableType::StaticString:
        return PoolString{var.initializer};
    case VariableType::Array:
        return NullArray{};
    case VariableType::Double:
        return static_cast<double>(std::bit_cast<float>(var.initializer));
    case VariableType::Undefined:
    case VariableType::Table:
        // ORIGINAL_BEHAVIOR: Both declarations start as the integer zero. An array gets a typed null.
        return std::int32_t{0};
    }
    return std::monostate{};
}

// SB_BuildInheritedSymbolTables. Linux 0x0809f6a0 | Windows 0x004ba080
void Program::buildInheritedSymbols() {
    for (Class& type : classes) {
        system::nativeSort(std::span(type.ownMethods), [&](const Symbol& left, const Symbol& right) {
            return stringAt(left.name).compare(stringAt(right.name));
        });

        type.resolvedMethods = type.ownMethods;
        auto reservedMethodCount = type.ownMethods.size();
        std::unordered_set<StringOffset> visibleNameOffsets;
        for (const Symbol& method : type.ownMethods) {
            visibleNameOffsets.insert(method.name);
        }

        for (const Class* base = findClass(type.parentId); base; base = findClass(base->parentId)) {
            const bool hasResolvedMethods = !base->resolvedMethods.empty();
            const auto& inheritedMethods = hasResolvedMethods ? base->resolvedMethods : base->ownMethods;
            reservedMethodCount += inheritedMethods.size();
            for (const Symbol& method : inheritedMethods) {
                // ORIGINAL_BEHAVIOR: Overrides compare pool offsets, even if two offsets hold equal text.
                if (visibleNameOffsets.insert(method.name).second) {
                    type.resolvedMethods.push_back(method);
                }
            }
            if (hasResolvedMethods) {
                break;
            }
        }

        if (reservedMethodCount) {
            allocationFootprint.allocate(AllocationClass::ClassData, kDeclarationBytes * reservedMethodCount);
        }
        if (reservedMethodCount > type.resolvedMethods.size()) {
            allocationFootprint.allocate(AllocationClass::ClassData,
                                         kDeclarationBytes * type.resolvedMethods.size());
            allocationFootprint.release(AllocationClass::ClassData, kDeclarationBytes * reservedMethodCount);
        }
        system::nativeSort(std::span(type.resolvedMethods), [](const Symbol& left, const Symbol& right) {
            return std::bit_cast<std::int32_t>(left.name - right.name);
        });
    }
}

// SB_String. Linux 0x080a0f60 | Windows 0x004bb690
std::string_view Program::stringAt(StringOffset offset) const {
    // ORIGINAL_BEHAVIOR: Offset zero and out-of-range offsets each have distinct printable fallbacks.
    if (offset == 0) {
        return "SB_String(0)";
    }
    if (offset >= strings.size()) {
        return " ";
    }
    const char* text = reinterpret_cast<const char*>(strings.data() + offset);
    const char* end = std::char_traits<char>::find(text, strings.size() - offset, '\0');
    if (!end) {
        throw StoryFormatError("unterminated static story string");
    }
    return {text, static_cast<std::size_t>(end - text)};
}

// SB_FindObjectById, class lookup arm. Linux 0x080a0ff0 | Windows 0x004bb6f0
const Class* Program::findClass(ClassId id) const {
    if (id < 0) {
        return nullptr;
    }
    return findRecord(classes, [id](const Class& type) { return int(id > type.id) - int(id < type.id); });
}

// SB_ObjectHasMethod / StoryVM_FindMethodByName. Linux 0x080a15b0, 0x080bdeb0 | Windows 0x004bbcb0, 0x004cd710
const Symbol* Program::findMethod(const Class& type, std::string_view name) const {
    name = name.substr(0, name.find('\0'));
    for (auto* base = &type; base; base = findClass(base->parentId)) {
        auto* method = findRecord(base->ownMethods,
                                  [&](const Symbol& entry) { return name.compare(stringAt(entry.name)); });
        if (method) {
            return method;
        }
    }
    return nullptr;
}

// Name-offset dispatch inside SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
const Symbol* Program::findMethod(const Class& type, StringOffset name) const {
    return findRecord(type.resolvedMethods, [name](const Symbol& symbol) {
        return std::bit_cast<std::int32_t>(name - symbol.name);
    });
}

// SB_FindSymbolByPC. Linux 0x080a4410 | Windows 0x004be9a0
SymbolLocation Program::symbolAt(ProgramCounter pc) const {
    SymbolLocation location;
    for (const Class& type : classes) {
        nearestMethod(location, type, pc);
    }
    return location;
}

// SB_FindObjectSymbolByPC. Linux 0x080a44c0 | Windows inlined in SB_GetRequiredFrameDepth 0x004beb40
SymbolLocation Program::objectLocationAt(const Class& type, ProgramCounter pc, bool includeTies) const {
    SymbolLocation location;
    for (auto* base = &type; base; base = findClass(base->parentId)) {
        nearestMethod(location, *base, pc, includeTies);
    }
    return location;
}

const Symbol* Program::objectSymbolAt(const Class& type, ProgramCounter pc) const {
    return objectLocationAt(type, pc).symbol;
}

// SB_RelocateSavedPC. Linux 0x080a47b0 | Windows in SB_LoadGame 0x004bd050
ProgramCounter Patch::relocate(ProgramCounter pc, bool allowFallback) const {
    if (ranges.empty() || pc < ranges.front().oldPC) {
        return pc;
    }
    std::size_t index = 0;
    while (index + 1 < ranges.size() && pc >= ranges[index + 1].oldPC) {
        ++index;
    }
    if (!ranges[index].newPC) {
        if (!allowFallback) {
            return 0;
        }
        // ORIGINAL_BEHAVIOR: A removed block falls back to its start in the preceding mapping,
        // discarding the saved instruction's displacement within that block.
        pc = ranges[index].oldPC;
        if (!index) {
            return pc;
        }
        --index;
    }
    return ranges[index].newPC + (pc - ranges[index].oldPC);
}

// SB_EncodeStringPool. Linux 0x080ac6a0 | Windows counterpart unresolved
void encodeStringPool(std::span<std::uint8_t> bytes) {
    std::uint8_t previous = 0;
    for (auto& byte : bytes) {
        byte = static_cast<std::uint8_t>(~(byte + previous));
        previous = byte;
    }
}

// SB_DecodeStringPool. Linux 0x080ac6d0 | Windows inline at 0x004b9c00 in SB_LoadLocation
void decodeStringPool(std::span<std::uint8_t> bytes) {
    for (std::size_t i = bytes.size(); i != 0; --i) {
        const int previous = i > 1 ? bytes[i - 2] : 0;
        bytes[i - 1] = static_cast<std::uint8_t>(~bytes[i - 1] - previous);
    }
}

} // namespace x3fl::story
