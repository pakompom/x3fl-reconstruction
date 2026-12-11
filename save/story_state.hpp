#pragma once

#include "stream.hpp"

#include <functional>
#include <string>
#include <utility>
#include <variant>

namespace x3fl::save {

// Serialized IDs survive object relocation. The table/array/instance directories
// are written ahead of their contents so values can refer forward and form cycles.
enum class ValueTag : std::uint8_t {
    Undefined = 0,
    Integer = 1,
    PoolString = 2,
    ReturnAddress = 3,
    NullValue = 4,
    Array = 8,
    Table = 9,
    Object = 10,
    String = 11,
    Quad = 13,
    Real = 14,
    User = 15
};

struct SavedValue {
    ValueTag tag{};
    // All IDs and the low word of QUAD are exact on-disk bits. A real is the
    // signed Q16.16 word until SV_Load converts it to a runtime double.
    std::uint32_t bits{};
    static SavedValue fromDouble(double value);
    static SavedValue fromQuad(std::int64_t value);
    double asDouble() const;
    std::int64_t asQuad() const;
};

struct SavedString {
    std::uint32_t id{};
    std::string text;
};

struct SavedArray {
    std::uint32_t id{};
    std::int32_t capacity{};
    std::vector<SavedValue> cells;
    std::uint32_t deferredLength{}; // Untouched zero arrays store their negative length and no cells.
};

struct SavedTable {
    std::uint32_t id{};
    std::uint32_t lastIntegerKey{};
    std::vector<std::pair<SavedValue, SavedValue>> entries;
};

struct SavedObject {
    std::int32_t id{};
    std::int32_t classId{};
    std::vector<SavedValue> variables;
};

struct SavedTask {
    std::int32_t id{};
    std::int16_t taskField0c{};
    std::int32_t stackCapacity{};
    std::int32_t stackIndex{};
    std::uint32_t pc{};
    std::int32_t callbackGroup{};
    std::int32_t callbackCookie{};
    std::uint16_t resultKind{};
    std::uint16_t state{};
    std::int32_t currentObject{-1};
    std::vector<SavedValue> stack; // stackEnd[stackIndex] through stackEnd[-1]
};

struct StoryState {
    std::string location;
    std::uint32_t compileMarker{};

    struct {
        std::uint32_t instance{};
        std::uint32_t array{};
        std::uint32_t table{};
        std::uint32_t task{};
        std::uint32_t string{};
    } cursors;

    std::vector<SavedString> strings;
    std::vector<SavedArray> arrays;
    std::vector<SavedTable> tables;
    std::vector<SavedObject> classes;
    std::vector<SavedObject> instances;
    std::vector<SavedTask> tasks;
};

using ReferenceExists = std::function<bool(ValueTag, std::uint32_t)>;
void writeValue(Writer&, SavedValue);
bool readValue(Reader&, SavedValue&);
// Apply the tag's load behavior to a destination that can already hold a value.
bool restoreValue(SavedValue& destination, SavedValue source, const ReferenceExists& referenceExists);
bool writeStory(Writer&, const StoryState&);
// Decodes the version-4 STOR records including all tasks. Live VM restoration
// additionally resolves IDs, patches bytecode PCs and requeues eligible tasks.
using LoadStoryLocation = std::function<bool(std::string_view)>;
bool readStory(Reader&, StoryState&, const LoadStoryLocation& loadLocation = {});

} // namespace x3fl::save
