#include "story_state.hpp"

#include "../game_profile.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace x3fl::save {
namespace {
constexpr std::uint32_t kStorySectionVersion = 4;

bool hasWord(ValueTag tag) {
    switch (tag) {
    case ValueTag::Integer:
    case ValueTag::PoolString:
    case ValueTag::ReturnAddress:
    case ValueTag::Array:
    case ValueTag::Table:
    case ValueTag::Object:
    case ValueTag::String:
    case ValueTag::Quad:
    case ValueTag::Real:
    case ValueTag::User:
        return true;
    default:
        return false;
    }
}

template <typename Container> void count(Writer& out, const Container& items) {
    out.u32(out.checkedCount(items.size()));
}

bool values(Reader& in, std::vector<SavedValue>& result, std::uint32_t size) {
    result.clear();
    for (std::uint32_t i = 0; i < size; ++i) {
        SavedValue v;
        if (!readValue(in, v)) {
            return false;
        }
        result.push_back(v);
    }
    return true;
}

void writeValues(Writer& out, const std::vector<SavedValue>& values) {
    for (const auto& v : values) {
        writeValue(out, v);
    }
}
}

// Linux 0x080a1690 | Windows 0x004bbd50 (SV_Save FLOAT)
SavedValue SavedValue::fromDouble(double value) {
    double truncated = std::trunc(value * 65536.0);
#ifdef _WIN32
    // TC 0x0049fe50, AP 0x0049f7c0. x87 FISTP truncates to 64 bits and XF_WriteBE32
    // takes the low 32 bits. Those bits are zero for the x87 indefinite result.
    if (gameEdition() != GameEdition::FL) {
        auto wide = truncated >= -0x1p63 && truncated < 0x1p63 ? static_cast<std::int64_t>(truncated) : 0;
        return {ValueTag::Real, static_cast<std::uint32_t>(wide)};
    }
#endif
    // ORIGINAL_BEHAVIOR: cvttsd2si returns the x86 integer-indefinite value on
    // overflow or NaN. An unguarded C++ floating-to-integer cast would be UB.
    constexpr auto kMinimum = std::numeric_limits<std::int32_t>::min();
    constexpr auto kMaximum = std::numeric_limits<std::int32_t>::max();
    auto word =
        truncated >= kMinimum && truncated <= kMaximum ? static_cast<std::int32_t>(truncated) : kMinimum;
    return {ValueTag::Real, static_cast<std::uint32_t>(word)};
}

// Linux 0x080a27d0 | Windows 0x004bce00 (SV_Load FLOAT)
double SavedValue::asDouble() const {
#ifdef _WIN32
    // TC 0x004a0cd0, AP 0x004a0640. FILD reads the signed 32-bit value at full precision.
    if (gameEdition() != GameEdition::FL) {
        return static_cast<std::int32_t>(bits) * (1.0 / 65536.0);
    }
#endif
    // ORIGINAL_BEHAVIOR: Round to single precision before promoting back to double.
    return static_cast<float>(static_cast<std::int32_t>(bits)) * (1.0f / 65536.0f);
}

// Linux 0x080a1690 | Windows 0x004bbd50 (SV_Save QUAD)
SavedValue SavedValue::fromQuad(std::int64_t value) {
    // ORIGINAL_BUG: Saving a 64-bit integer drops the entire high word.
    return {ValueTag::Quad, static_cast<std::uint32_t>(value)};
}

// Linux 0x080a27d0 | Windows 0x004bce00 (SV_Load QUAD)
std::int64_t SavedValue::asQuad() const {
    // ORIGINAL_DEVIATION: [port] Linux allocates four bytes on QUAD load. Use the sign-extended 64-bit
    // value produced by Windows on both paths.
    return static_cast<std::int32_t>(bits);
}

// Linux 0x080a1690 | Windows 0x004bbd50 (SV_Save)
void writeValue(Writer& out, SavedValue value) {
    out.u8(static_cast<std::uint8_t>(value.tag));
    if (hasWord(value.tag)) {
        out.u32(value.bits);
    }
}

// Linux 0x080a27d0 | Windows 0x004bce00 (SV_Load wire record)
bool readValue(Reader& in, SavedValue& value) {
    value.tag = static_cast<ValueTag>(in.u8());
    value.bits = hasWord(value.tag) ? in.u32() : 0;
    return in.good();
}

// Linux 0x080a27d0 | Windows 0x004bce00 (SV_Load destination)
bool restoreValue(SavedValue& destination, SavedValue source, const ReferenceExists& exists) {
    switch (source.tag) {
    case ValueTag::Array:
        if (source.bits != 0 && !exists(source.tag, source.bits)) {
            return false;
        }
        break;
    case ValueTag::Object:
        if (source.bits != 0xffffffff && !exists(source.tag, source.bits)) {
            return false;
        }
        break;
    case ValueTag::Table:
    case ValueTag::String:
        if (!exists(source.tag, source.bits)) {
            return false;
        }
        break;
    case ValueTag::Real:
        break; // asDouble() performs the native conversion.
    case ValueTag::Undefined:
    case ValueTag::NullValue:
    case ValueTag::Integer:
    case ValueTag::PoolString:
    case ValueTag::ReturnAddress:
    case ValueTag::Quad:
        break;
    default:
        // ORIGINAL_BEHAVIOR: USER consumes its payload but leaves the
        // destination intact. Unknown tags likewise report success.
        return true;
    }
    destination = source;
    return true;
}

// Linux 0x080a1930 | Windows 0x004bbe60 (SB_SaveGame)
bool writeStory(Writer& out, const StoryState& state) {
    out.cookie("STOR");
    out.u32(kStorySectionVersion);
    out.text(state.location, 1000);
    out.u32(state.compileMarker);
    out.u32(state.cursors.instance);
    out.u32(state.cursors.array);
    out.u32(state.cursors.table);
    out.u32(state.cursors.task);
    out.u32(state.cursors.string);
    out.cookie("STRG");
    count(out, state.strings);
    for (const auto& s : state.strings) {
        out.u32(s.id);
        out.text(s.text, UINT32_MAX - 1);
        out.u8(0);
    }

    out.cookie("ARRA");
    count(out, state.arrays);
    for (const auto& a : state.arrays) {
        out.u32(a.id);
        if (a.deferredLength && !a.cells.empty()) {
            return false;
        }
        out.u32(a.deferredLength ? 0u - out.checkedSize(a.deferredLength, 0x80000000u)
                                 : out.checkedCount(a.cells.size()));
        out.u32(a.capacity);
    }
    out.cookie("TABL");
    count(out, state.tables);
    for (const auto& t : state.tables) {
        out.u32(t.id);
    }
    out.cookie("INST");
    count(out, state.instances);
    for (const auto& o : state.instances) {
        out.u32(o.id);
    }

    out.cookie("ARRA");
    count(out, state.arrays);
    for (const auto& a : state.arrays) {
        out.u32(a.id);
        if (!a.deferredLength) {
            writeValues(out, a.cells);
        }
    }
    out.cookie("TABL");
    count(out, state.tables);
    for (const auto& t : state.tables) {
        out.u32(t.id);
        out.u32(t.lastIntegerKey);
        count(out, t.entries);
        for (const auto& [key, value] : t.entries) {
            writeValue(out, key);
            writeValue(out, value);
        }
    }

    auto objects = [&](auto& records, bool instances) {
        count(out, records);
        for (const auto& o : records) {
            out.u32(o.id);
            if (instances) {
                out.u32(o.classId);
            }
            count(out, o.variables);
            writeValues(out, o.variables);
        }
    };
    out.cookie("OBJE");
    objects(state.classes, false);
    out.cookie("INST");
    objects(state.instances, true);
    out.cookie("TASK");
    count(out, state.tasks);
    for (const auto& task : state.tasks) {
        std::uint32_t used = task.stackIndex < 0 ? 0u - std::uint32_t(task.stackIndex) : 0;
        if (used != task.stack.size()) {
            return false;
        }
        out.u32(task.id);
        out.u32(static_cast<std::int32_t>(task.taskField0c));
        out.u32(task.stackCapacity);
        out.u32(task.stackIndex);
        out.u32(task.pc);
        out.u32(task.callbackGroup);
        out.u32(task.callbackCookie);
        out.u16(task.resultKind);
        out.u16(task.state);
        out.u32(task.currentObject);
        writeValues(out, task.stack);
    }
    return out.good(); // STOR has no end cookie.
}

// Linux 0x080a2cd0 | Windows 0x004bd050 (SB_LoadGame on-disk records)
bool readStory(Reader& in, StoryState& state, const LoadStoryLocation& loadLocation) {
    if (!in.cookie("STOR") || in.u32() != kStorySectionVersion) {
        return false;
    }
    state = {};
    if (!in.text(state.location, 1000)) {
        return false;
    }
    if (loadLocation && !loadLocation(state.location)) {
        return false;
    }
    state.compileMarker = in.u32();
    auto& cursors = state.cursors;
    cursors.instance = in.u32();
    cursors.array = in.u32();
    cursors.table = in.u32();
    cursors.task = in.u32();
    cursors.string = in.u32();

    if (!in.cookie("STRG")) {
        return false;
    }
    auto number = [&]() { return static_cast<std::int32_t>(in.u32()); };
    for (int left = number(); left > 0; --left) {
        SavedString s;
        s.id = in.u32();
        // STRG forcibly NUL-terminates after consuming this byte.
        if (!in.text(s.text) || in.bytes(1).empty()) {
            return false;
        }
        state.strings.push_back(std::move(s));
    }

    struct ArraySlot {
        std::size_t index;
        std::uint32_t size;
    };

    std::unordered_map<std::uint32_t, ArraySlot> arrayIds;
    if (!in.cookie("ARRA")) {
        return false;
    }
    for (int left = number(); left > 0 && in.good(); --left) {
        auto id = in.u32();
        auto size = number();
        auto capacity = number();
        arrayIds[id] = {state.arrays.size(), static_cast<std::uint32_t>(std::max(0, size))};
        // ORIGINAL_BUG: The capacity check uses the negative length of a deferred array.
        // Its capacity can remain smaller than its eventual length.
        std::uint32_t deferred = size < 0 ? 0u - static_cast<std::uint32_t>(size) : 0;
        state.arrays.push_back({id, std::max(size, capacity), {}, deferred});
    }
    std::unordered_map<std::uint32_t, std::size_t> tableIds;
    std::unordered_map<std::uint32_t, std::size_t> instanceIds;
    if (!in.cookie("TABL")) {
        return false;
    }
    for (int left = number(); left > 0 && in.good(); --left) {
        auto id = in.u32();
        tableIds[id] = state.tables.size();
        state.tables.push_back({id, 0, {}});
    }
    if (!in.cookie("INST")) {
        return false;
    }
    for (auto left = in.u32(); left && in.good(); --left) {
        auto id = in.u32();
        instanceIds[id] = state.instances.size();
        state.instances.push_back({static_cast<std::int32_t>(id), 0, {}});
    }

    if (!in.cookie("ARRA")) {
        return false;
    }
    for (auto left = in.u32(); left && in.good(); --left) {
        auto it = arrayIds.find(in.u32());
        // ORIGINAL_BUG: A missing array is skipped without consuming its cells.
        if (it == arrayIds.end()) {
            continue;
        }
        auto [index, size] = it->second;
        if (!values(in, state.arrays[index].cells, size)) {
            return false;
        }
    }
    if (!in.cookie("TABL")) {
        return false;
    }
    for (int left = number(); left > 0 && in.good(); --left) {
        auto it = tableIds.find(in.u32());
        auto lastKey = in.u32();
        auto entries = number();
        // ORIGINAL_BUG: An unknown table ID skips even its entry payload.
        if (it == tableIds.end()) {
            continue;
        }
        auto& table = state.tables[it->second];
        table.lastIntegerKey = lastKey;
        for (int j = 0; j < entries; ++j) {
            SavedValue key;
            SavedValue value;
            if (!readValue(in, key) || !readValue(in, value)) {
                return false;
            }
            table.entries.emplace_back(key, value);
        }
    }
    if (!in.cookie("OBJE")) {
        return false;
    }
    for (int left = number(); left > 0 && in.good(); --left) {
        auto id = number();
        SavedObject o{id, id, {}};
        if (!values(in, o.variables, in.u32())) {
            return false;
        }
        state.classes.push_back(std::move(o));
    }
    if (!in.cookie("INST")) {
        return false;
    }
    for (auto left = in.u32(); left && in.good(); --left) {
        auto it = instanceIds.find(in.u32());
        if (it == instanceIds.end()) {
            return false;
        }
        auto& o = state.instances[it->second];
        o.classId = number();
        if (!values(in, o.variables, in.u32())) {
            return false;
        }
    }
    if (!in.cookie("TASK")) {
        return false;
    }
    for (int left = number(); left > 0 && in.good(); --left) {
        SavedTask t;
        t.id = number();
        t.taskField0c = static_cast<std::int16_t>(in.u32());
        t.stackCapacity = number();
        t.stackIndex = number();
        t.pc = in.u32();
        t.callbackGroup = number();
        t.callbackCookie = number();
        t.resultKind = in.u16();
        t.state = in.u16();
        t.currentObject = number();
        auto used = t.stackIndex < 0 ? 0u - std::uint32_t(t.stackIndex) : 0;
        if (!values(in, t.stack, used)) {
            return false;
        }
        state.tasks.push_back(std::move(t));
    }
    return in.good();
}

} // namespace x3fl::save
