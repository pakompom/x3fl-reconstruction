#include "collection_commands.hpp"

#include "story/native/native_commands.hpp"
#include "string_commands.hpp"
#include "system/native_sort.hpp"

#include <algorithm>
#include <bit>

namespace x3fl::story {
namespace {

using Int = std::int32_t;

// SV_ArrayRead and SV_Copy. Linux 0x080b1690, 0x080adca0 | Windows 0x004c7320, 0x004c59b0
const Value* cell(const ArrayRef& array, std::int64_t index) {
    if (!array || index < 0 || std::uint64_t(index) >= array->elements.size()) {
        return nullptr;
    }
    return &array->elements[static_cast<std::size_t>(index)];
}

Value copied(const Value* source) {
    return source ? copyValue(*source) : Value(Int{0});
}

// SE_ArrayCopy. Linux 0x080b5960 | Windows 0x004c89e0
void copyRange(ArrayRef destination, Int destStart, ArrayRef source, Int sourceStart, Int end) {
    const std::int64_t destSize = destination ? destination->elements.size() : 0;
    const std::int64_t sourceSize = source ? source->elements.size() : 0;
    const std::int64_t stop = end < 0 ? sourceSize : std::min<std::int64_t>(end, sourceSize);
    const auto count = std::min(stop - sourceStart, destSize - destStart);
    const auto firstWrite = std::max<std::int64_t>(0, -std::int64_t(destStart));
    // ORIGINAL_BEHAVIOR: The read precedes the destination bounds check. One
    // in-range read materializes a deferred source even if all writes fail.
    const auto firstRead = std::max<std::int64_t>(0, -std::int64_t(sourceStart));
    if (firstRead < firstWrite && firstRead < count) {
        cell(source, sourceStart + firstRead);
    }
    // ORIGINAL_BEHAVIOR: The last argument is an exclusive source endpoint. Copies go
    // forward even when the two ranges overlap and share an array.
    for (std::int64_t i = firstWrite; i < count; ++i) {
        const auto* from = cell(source, sourceStart + i);
        auto& target = destination->elements.writeCell(destStart + i);
        // SV_Copy clears its destination tag before reading its source tag.
        target = from == &target ? Value{} : copied(from);
    }
}

// SE_TableKeys, SE_TableData and SE_TableClone. Linux 0x080b5960 | Windows 0x004c89e0
Value collectTable(const Program& p, const TableRef& table, StoryEngineCommand cmd) {
    const bool clone = cmd == SE_TableClone;
    auto result = clone ? Value(makeTable()) : Value(makeArray());
    if (!table) {
        return result;
    }
    const Value* key = nullptr;
    auto count = table->size();
    if (!clone) {
        result.get<ArrayRef>()->elements.reserve(count);
    }
    for (std::size_t i = 0; i < count; ++i) {
        key = table->nextKey(p, key);
        const auto* value = key ? table->find(p, *key) : nullptr;
        if (clone && key) {
            result.get<TableRef>()->add(p, *key, copied(value));
        } else if (!clone) {
            result.get<ArrayRef>()->elements.push_back(copied(cmd == SE_TableKeys ? key : value));
        }
    }
    // ORIGINAL_DEVIATION: An unmatchable key makes the retail clone loop restart indefinitely.
    // Raise a Story format error when iteration fails to end.
    if (clone && table->nextKey(p, key)) {
        throw StoryFormatError("story table clone loops on an invalid key");
    }
    return result;
}

struct SortItem {
    std::string_view text;
    Int number;
    std::size_t source;
};

// SV_ArrayQSortByName / SV_ArrayQSortByNumber. Linux 0x080b2d30, 0x080b3090 | Windows 0x004c79d0, 0x004c7b60
void sortRange(const Program& p, const ArrayRef& values, const ArrayRef& keys, Int first, Int last,
               bool names, bool descending) {
    if (!values || !keys || first < 0 || first >= last || values->elements.deferred() ||
        keys->elements.deferred() ||
        std::size_t(last) >= std::min(values->elements.size(), keys->elements.size())) {
        return;
    }
    const auto size = std::size_t(last) - first + 1;
    std::vector<Value> saved;
    std::vector<SortItem> items;
    saved.reserve(size);
    items.reserve(size);
    for (std::size_t i = 0; i < size; ++i) {
        const auto& key = keys->elements[first + i];
        auto name = names ? stringValue(p, key).value_or("?") : std::string_view{};
        items.push_back({name, names ? 0 : inlineWord(key), i});
        saved.push_back(copyValue(values->elements[first + i]));
    }
    // ORIGINAL_BUG: SV_CompareSortNumbers uses wrapped subtraction, even for widely separated signed keys.
    system::nativeSort(std::span(items), [&](const SortItem& first, const SortItem& second) {
        const auto& a = descending ? second : first;
        const auto& b = descending ? first : second;
        return names ? compareStoryStrings(a.text, b.text, true)
                     : std::bit_cast<Int>(std::uint32_t(a.number) - std::uint32_t(b.number));
    });
    for (std::size_t i = 0; i < size; ++i) {
        values->elements[first + i] = std::move(saved[items[i].source]);
    }
}

} // namespace

// SE_DispatchNativeCommand, array and table arms. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> dispatchCollectionCommand(const Program& p, std::uint16_t command,
                                                      std::span<const Value> args,
                                                      const std::function<int(int)>& random) {
    const auto cmd = static_cast<StoryEngineCommand>(command);
    if ((cmd < SE_ArrayAlloc || cmd > SE_TableClear) && cmd != SE_QSortByName && cmd != SE_QSortByInt) {
        return {};
    }
    const Value missing = Int{0};
    auto arg = [&](std::size_t i) -> const Value& { return i < args.size() ? args[i] : missing; };
    if (cmd >= SE_TableAlloc && cmd <= SE_TableClear) {
        if (cmd == SE_TableAlloc) {
            return nativeReturn(makeTable());
        }
        TableRef table = arg(0).getIf<TableRef>().value_or(HeapView<Table>{});
        if (cmd == SE_TableKeys || cmd == SE_TableData || cmd == SE_TableClone) {
            return nativeReturn(collectTable(p, table, cmd));
        }
        if (!table) {
            return nativeReturn();
        }
        switch (command) {
        case SE_TableSize:
            return nativeReturn(Int(table->size()));
        case SE_TableNew:
            return nativeReturn(table->addWithNewKey(p, arg(1)));

        case SE_TableAdd:
            table->add(p, arg(1), args.size() == 2 ? arg(1) : arg(2));
            return nativeReturn(Int{1});
        case SE_TableFind:
            return nativeReturn(copied(table->find(p, arg(1))));
        case SE_TableExists:
            return nativeReturn(Int(table->find(p, arg(1)) != nullptr));
        case SE_TableNext:
            // ORIGINAL_BEHAVIOR: A false cursor restarts iteration. Passing the valid
            // integer key 0 back to this command can return the same key forever.
            return nativeReturn(copied(table->nextKey(p, truth(arg(1)) ? &arg(1) : nullptr)));
        case SE_TableRemove:
            return nativeReturn(table->remove(p, arg(1)));

        case SE_TableRandomKey:
        case SE_TableNumberedKey: {
            const auto size = Int(table->size());
            if (!size) {
                break;
            }
            const Int index = cmd == SE_TableRandomKey ? random(size) : nativeInteger(args, 1);
            if (index < 0 || index >= size) {
                break;
            }
            const Value* key = nullptr;
            for (Int i = 0; i <= index; ++i) {
                key = table->nextKey(p, key);
            }
            return nativeReturn(copied(key));
        }

        case SE_TableClear:
            table->clear();
            break;
        }
        return nativeReturn();
    }
    auto arrayAt = [&](std::size_t i) {
        auto a = arg(i).getIf<ArrayRef>();
        return a ? *a : ArrayRef{};
    };
    const auto array = arrayAt(0);
    // ORIGINAL_BEHAVIOR: The dispatcher passes the raw index word to the array
    // helpers. A static string contributes its pool offset.
    const auto index = nativeIntegerOrStringOffset(args, 1);
    const Int length = array ? static_cast<Int>(array->elements.size()) : 0;
    switch (command) {
    case SE_QSortByName:
    case SE_QSortByInt:
        sortRange(p, array, arrayAt(1), nativeInteger(args, 2), nativeInteger(args, 3), cmd == SE_QSortByName,
                  nativeInteger(args, 4) != 0);
        break;

    case SE_ArrayAlloc: {
        // SV_ArrayAlloc. Linux 0x080b1590 | Windows 0x004c7270
        if (nativeInteger(args, 0) < 0) {
            return nativeReturn(Value{});
        }
        auto a = makeArray();
        a->elements.allocateZeroes(nativeInteger(args, 0));
        return nativeReturn(std::move(a));
    }

    case SE_ArraySize:
        return nativeReturn(length);
    case SE_ArrayRead:
        return nativeReturn(copied(cell(array, index)));
    case SE_ArrayWrite:
        if (array && index >= 0 && index < length) {
            array->elements.writeCell(index) = copyValue(arg(2));
        }
        break;
    case SE_ArrayCopy:
        copyRange(array, index, arrayAt(2), nativeInteger(args, 3), nativeInteger(args, 4));
        break;

    case SE_ArrayClone:
    case SE_ArraySubClone: {
        const Int start = cmd == SE_ArrayClone ? 0 : index;
        const Int end = cmd == SE_ArrayClone || nativeInteger(args, 2) < 0
                            ? length
                            : std::min(nativeInteger(args, 2), length);
        // ORIGINAL_BEHAVIOR: A subclone with an empty range returns integer zero.
        if (cmd == SE_ArraySubClone && end <= start) {
            break;
        }
        auto a = makeArray();
        a->elements.reserve(static_cast<std::size_t>(std::int64_t(end) - start));
        for (std::int64_t i = start; i < end; ++i) {
            a->elements.push_back(copied(cell(array, i)));
        }
        return nativeReturn(std::move(a));
    }

    case SE_ArrayInsert:
    case SE_ArrayAppend: {
        // SV_ArrayInsert. Linux 0x080b2540 | Windows 0x004c7730
        const auto i = cmd == SE_ArrayAppend || index < 0 ? length : index;
        if (array && i <= length) {
            array->elements.insertAt(i, copyValue(arg(cmd == SE_ArrayAppend ? 1 : 2)));
        }
        break;
    }

    case SE_ArrayRemove:
        // SV_ArrayRemove. Linux 0x080b2960 | Windows 0x004c7860
        if (array && index >= 0 && index < length) {
            array->elements.removeAt(index);
        }
        break;

    case SE_ArrayResize:
        // SV_ArrayResize. Linux 0x080b2130 | Windows 0x004c7590
        if (array && index >= 0) {
            array->elements.resize(index, Int{0});
        }
        break;

    case SE_ArrayFind: {
        auto i = std::max(Int{0}, nativeInteger(args, 2));
        while (i < length && !equal(p, arg(1), array->elements[i])) {
            ++i;
        }
        return nativeReturn(i < length ? i : -1);
    }
    }
    return nativeReturn();
}

} // namespace x3fl::story
