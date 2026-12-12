#include "runtime.hpp"

#include <bit>
#include <iterator>

namespace x3fl::story {

// SV_Release. Linux 0x080ad880 | Windows 0x004c56a0
void HeapBlock::release(HeapBlock* block) noexcept {
    if (block && !--block->strong) {
        block->destroy(block);
    }
}

void Value::replaceOwned(Cell next) noexcept {
    auto* previous = owner();
    cell_ = next;
    // Releasing a final reference can also destroy an array containing this cell.
    HeapBlock::release(previous);
}

std::int32_t inlineWord(const Value& value) {
    if (auto word = inlinePayload(value)) {
        return *word;
    }
    throw StoryFormatError("story operation uses a native address as an integer");
}

// SV_Copy. Linux 0x080adca0 | Windows 0x004c59b0
Value copyHeapValue(const Value& value) {
    if (auto object = value.getIf<ObjectRef>(); object && object->target && !object->target->alive) {
        return ObjectRef{};
    }
    if (auto text = value.getIf<std::string>()) {
        return makeString(*text);
    }
    Value copy = value;
    const auto tag = value.tag();
    if (tag == ValueTag::Array || tag == ValueTag::Table || tag == ValueTag::String) {
        auto* block = value.owner();
        auto* vm = Runtime::active_;
        if (block && vm && block->registeredWith != vm->memory().get()) {
            vm->registerValue(copy);
        }
    }
    return copy;
}

// SV_GetString. Linux 0x080b04e0 | Windows 0x004c6870
std::optional<std::string_view> stringValue(const Program& program, const Value& value) {
    if (auto text = value.getIf<PoolString>()) {
        return program.stringAt(text->offset);
    }
    if (auto str = value.getIf<HeapStringRef>(); str && *str) {
        return std::string_view((*str)->text.c_str());
    }
    if (auto* text = value.getIf<std::string>()) {
        return std::string_view(text->c_str());
    }
    return std::nullopt;
}

// SV_Negate. Linux 0x080b02c0 | Windows inlined in 0x004bf2e0 and 0x004cccb0
void negateValue(Value& value) {
    if (auto i = value.getIf<std::int32_t>()) {
        value = std::bit_cast<std::int32_t>(0u - std::uint32_t(*i));
    } else if (auto* d = value.getIf<double>()) {
        value.setDouble(-*d);
    }
    // ORIGINAL_BEHAVIOR: Unary minus on an object returns its id, or one for a null reference.
    else if (auto o = value.getIf<ObjectRef>()) {
        value = o->target ? o->target->id : 1;
    } else {
        reportValueError("illegal operand to MINUS: %s", {&value});
    }
}

// SV_BitwiseInvert. Linux 0x080b0400 | Windows inlined in 0x004bf2e0 and 0x004cccb0
void invertValue(Value& value) {
    if (auto i = value.getIf<std::int32_t>()) {
        value = ~*i;
    } else {
        reportValueError("illegal operand to INV: %s", {&value});
    }
}

// SV_IsTrue. Linux 0x080ae1f0 | Windows 0x004c5ef0
bool truth(const Value& value) {
    if (auto i = value.getIf<std::int32_t>()) {
        return *i != 0;
    }
    if (auto* d = value.getIf<double>()) {
        return *d != 0.0;
    }
    if (auto text = value.getIf<PoolString>()) {
        return text->offset != 0;
    }
    if (auto text = value.getIf<HeapStringRef>()) {
        return bool(*text);
    }
    if (auto* boxed = value.getIf<BoxedWord>()) {
        // ORIGINAL_BEHAVIOR: [port] The Linux QUAD box contains a single word. Windows tests all eight bytes.
#ifdef _WIN32
        return (boxed->word | boxed->high) != 0;
#else
        return boxed->word != 0;
#endif
    }
    if (auto array = value.getIf<ArrayRef>()) {
        return bool(*array);
    }
    if (auto table = value.getIf<TableRef>()) {
        return bool(*table);
    }
    if (auto object = value.getIf<ObjectRef>()) {
        return object->target && object->target->alive;
    }
    // ORIGINAL_BEHAVIOR: Undefined, return addresses and allocated zero-length strings are true.
    return true;
}

// SV_IsEqual. Linux 0x080ae260 | Windows 0x004c5f90
bool equal(const Program& program, const Value& left, const Value& right) {
    auto a = numericValue(left);
    auto b = numericValue(right);
    if (a && b) {
        return *a == *b;
    }
    auto s = stringValue(program, left);
    auto t = stringValue(program, right);
    if (s && t) {
        return *s == *t;
    }
    // ORIGINAL_BEHAVIOR: Unrelated tags compare equal when both values are false.
    if (valueTag(left) != valueTag(right)) {
        return !truth(left) && !truth(right);
    }
    if (auto array = left.getIf<ArrayRef>()) {
        return *array == right.get<ArrayRef>();
    }
    if (auto table = left.getIf<TableRef>()) {
        return *table == right.get<TableRef>();
    }
    if (auto object = left.getIf<ObjectRef>()) {
        return object->target == right.get<ObjectRef>().target;
    }
    reportValueError("IsEqual: cannot compare values: %s, %s", {&left, &right});
    return false;
}

// SV_ArrayRead/Write expand a deferred array on its first in-range access.
// Linux 0x080b1690, 0x080b1c00 | Windows 0x004c7320, 0x004c74a0
void ArrayCells::allocateDeferredCells(bool writing) const {
    values_.resize(deferredLength_, std::int32_t{0});
    // SV_ArrayRead sizes the cell block from length, SV_ArrayWrite from capacity.
    cells_.add(kValueCellBytes * (writing ? std::uint32_t(capacity_) : std::uint32_t(deferredLength_)));
    deferredLength_ = 0;
}

// SV_ArrayRead. Linux 0x080b1690 | Windows 0x004c7320
static Value* arrayCell(const Value& array, const Value& key, const Value* source = nullptr) {
    const auto index = key.getIf<std::int32_t>();
    if (!index) {
        reportValueError("Array index (%s) is not an integer!", {&key});
        return nullptr;
    }
    const auto& handle = array.get<ArrayRef>();
    if (handle) {
        if (auto* cell = handle->elements.findCell(std::size_t(*index), source != nullptr)) {
            return cell;
        }
    }
    const auto n = std::to_string(*index);
    std::string reason;
    if (handle) {
        const auto last = std::int64_t(handle->elements.size()) - 1;
        reason = "array index out of bounds [0.." + std::to_string(last) + "]";
    } else {
        reason = source ? "tried to write to nonexisting array" : "tried to read nonexisting array";
    }
    if (source) {
        reportValueError("%s.SV_ArrayWrite(" + n + ",%s) " + reason, {&array, source});
    } else {
        reportValueError("%s.SV_ArrayRead(" + n + ") " + reason, {&array});
    }
    return nullptr;
}

static bool validIndexKey(const Value& key) {
    auto tag = valueTag(key);
    if (tag == ValueTag::Integer || tag == ValueTag::String || tag == ValueTag::StaticString) {
        return true;
    }
    reportValueError("Table index (%s) is neither integer nor string!", {&key});
    return false;
}

// SV_ReadIndexedValue. Linux 0x080b4230 | Windows 0x004c8170
Value readIndex(const Program& program, const Value& container, const Value& key) {
    if (container.is<ArrayRef>()) {
        if (auto* cell = arrayCell(container, key)) {
            return copyValue(*cell);
        }
    } else if (auto text = stringValue(program, container)) {
        if (auto index = key.getIf<std::int32_t>()) {
            if (*index >= 0 && std::size_t(*index) < text->size()) {
                return std::int32_t(static_cast<unsigned char>((*text)[*index]));
            }
            reportValueError("Invalid string offset " + std::to_string(*index) + "!");
        } else {
            reportValueError("String offset (%s) is not an integer!", {&key});
        }
    } else if (validIndexKey(key)) {
        auto table = container.getIf<TableRef>();
        if (!table) {
            reportValueError("%s.SV_TableFind(%s) Trying to find value in nonexisting table!",
                             {&container, &key});
        } else if (*table) {
            if (auto* item = (*table)->find(program, key)) {
                return copyValue(*item);
            }
        }
    }
    return std::int32_t{0};
}

void replaceWithIndexedValue(const Program& program, const Value& container, Value& key) {
    key = readIndex(program, container, key);
}

namespace {
// SV_GetHashCode, SV_TableFindNode. Linux 0x080b37b0, 0x080b3440 | Windows 0x004c7ed0, 0x004c7cd0
struct LookupKey {
    std::optional<std::int32_t> integer;
    std::optional<std::string_view> text;

    LookupKey(const Program& program, const Value& key)
        : integer(key.getIf<std::int32_t>()), text(integer ? std::nullopt : stringValue(program, key)) {}

    std::size_t bucket(std::size_t count) const {
        auto hash = std::uint32_t(integer.value_or(0));
        if (text) {
            // stringValue already stops at the first NUL.
            for (unsigned char ch : *text) {
                hash = 2 * hash + ch;
            }
        }
        return hash & (count - 1);
    }

    // On a miss the predecessor is the tail, where native insertion appends.
    template <class Chain> auto predecessor(const Program& program, Chain& chain) const {
        auto previous = chain.before_begin();
        for (auto node = chain.begin(); node != chain.end(); previous = node++) {
            if (integer ? integer == node->key.template getIf<std::int32_t>()
                        : text && text == stringValue(program, node->key)) {
                break;
            }
        }
        return previous;
    }
};
} // namespace

// SV_InsertOrAssignTableEntry, SV_TableAdd. Linux 0x080ac710, 0x080b3880 | Windows 0x004c4a30, 0x004c7f80
void Table::add(const Program& program, const Value& key, const Value& value) {
    if (buckets_.empty()) {
        buckets_.resize(4);
        bucketMemory_.add(4 * buckets_.size());
    }
    const LookupKey lookup(program, key);
    auto& chain = buckets_[lookup.bucket(buckets_.size())];
    auto previous = lookup.predecessor(program, chain);
    if (auto entry = std::next(previous); entry != chain.end()) {
        // ORIGINAL_BEHAVIOR: Replacing a value keeps the first key, including its native string tag.
        entry->value = &entry->value == &value ? Value{} : copyValue(value);
        return;
    }
    // ORIGINAL_BUG: Keys other than integers or strings enter bucket zero but can never match.
    auto copiedKey = copyValue(key);
    chain.insert_after(previous, Entry{copyValue(value), std::move(copiedKey)});
    entryMemory_.add(16);
    if (++entryCount_ < 4 * buckets_.size()) {
        return;
    }

    // SV_ResizeTableBuckets. Linux 0x080ac8a0 | Windows 0x004c4c00
    // ORIGINAL_BUG: Rehash prepends each old entry, reversing collisions. Mutable text keys
    // move to the bucket for their current spelling only when this rehash takes place.
    std::vector<Chain> grown(2 * buckets_.size());
    for (auto& old : buckets_) {
        while (!old.empty()) {
            auto& target = grown[LookupKey(program, old.front().key).bucket(grown.size())];
            target.splice_after(target.before_begin(), old, old.before_begin());
        }
    }
    bucketMemory_.replace(4 * grown.size());
    buckets_ = std::move(grown);
}

// SV_TableNew. Linux 0x080b3500 | Windows 0x004c7db0
std::int32_t Table::addWithNewKey(const Program& program, const Value& value) {
    // ORIGINAL_BEHAVIOR: Creation and SE_TableClear both set the cursor to 1.
    // SE_TableNew increments before searching, so its first key in an empty table is 2.
    const auto start = keyCursor_;
    do {
        keyCursor_ = keyCursor_ >= 0x7ffffffe ? 1 : keyCursor_ + 1;
        const Value key = keyCursor_;
        if (!find(program, key)) {
            add(program, key, value);
            return keyCursor_;
        }
    } while (keyCursor_ != start);
    return 0;
}

// SV_TableFindNode. Linux 0x080b3440 | Windows 0x004c7cd0
const Value* Table::find(const Program& program, const Value& key) const {
    if (buckets_.empty()) {
        return nullptr;
    }
    const LookupKey lookup(program, key);
    const auto& chain = buckets_[lookup.bucket(buckets_.size())];
    auto entry = std::next(lookup.predecessor(program, chain));
    return entry == chain.end() ? nullptr : &entry->value;
}

// SV_TableRemove. Linux 0x080b3e60 | Windows 0x004c80a0
Value Table::remove(const Program& program, const Value& key) {
    if (buckets_.empty()) {
        return std::int32_t{0};
    }
    const LookupKey lookup(program, key);
    auto& chain = buckets_[lookup.bucket(buckets_.size())];
    auto previous = lookup.predecessor(program, chain);
    auto entry = std::next(previous);
    if (entry == chain.end()) {
        return std::int32_t{0};
    }
    Value result = copyValue(entry->value);
    chain.erase_after(previous);
    --entryCount_;
    entryMemory_.remove(16);
    return result;
}

// SV_TableNext. Linux 0x080b3c60 | Windows 0x004c8020
const Value* Table::nextKey(const Program& program, const Value* previous) const {
    std::size_t bucket = 0;
    if (previous && !buckets_.empty()) {
        const LookupKey lookup(program, *previous);
        const auto current = lookup.bucket(buckets_.size());
        const auto& chain = buckets_[current];
        auto entry = std::next(lookup.predecessor(program, chain));
        if (entry != chain.end()) {
            if (++entry != chain.end()) {
                return &entry->key;
            }
            bucket = current + 1;
        }
    }
    // ORIGINAL_BEHAVIOR: A missing previous key restarts iteration at the first bucket.
    for (; bucket < buckets_.size(); ++bucket) {
        if (!buckets_[bucket].empty()) {
            return &buckets_[bucket].front().key;
        }
    }
    return nullptr;
}

// SV_TableRemoveAll. Linux 0x080adae0 | Windows 0x004c58b0
void Table::clear() {
    for (auto& chain : buckets_) {
        chain.clear();
    }
    std::vector<Chain>().swap(buckets_);
    entryMemory_.clear();
    bucketMemory_.clear();
    entryCount_ = 0;
    keyCursor_ = 1;
}

// Linux 0x080b3c60 | Windows 0x004c8020 (SV_TableNext traversal)
void Table::visitEntries(std::size_t limit,
                         const std::function<void(const Value&, const Value&)>& visit) const {
    for (const auto& chain : buckets_) {
        for (const auto& entry : chain) {
            if (!limit) {
                return;
            }
            --limit;
            visit(entry.key, entry.value);
        }
    }
}

void Table::visitStoredEntries(const std::function<void(Value&, Value&)>& visit) {
    for (auto& chain : buckets_) {
        for (auto& entry : chain) {
            visit(entry.key, entry.value);
        }
    }
}

// SV_WriteIndexedValue. Linux 0x080b4660 | Windows fused arms in 0x004bf2e0
void writeIndex(const Program& program, Value& container, const Value& key, const Value& value) {
    if (container.is<ArrayRef>()) {
        if (auto* cell = arrayCell(container, key, &value)) {
            *cell = cell == &value ? Value{} : copyValue(value);
        }
    } else if (validIndexKey(key)) {
        auto table = container.getIf<TableRef>();
        if (table && *table) {
            (*table)->add(program, key, value);
        } else {
            reportValueError(table ? "%s.SV_TableAdd(%s,%s) Trying to add new value to unallocated table!"
                                   : "%s.SV_TableAdd(%s,%s) Trying to add new value to nonexisting table!",
                             {&container, &key, &value});
        }
    }
}

// SV_MoveIndexedValue. Linux 0x080b4800 | Windows fused arms in 0x004bf2e0
void moveIndex(const Program& program, Value& container, const Value& key, Value& value) {
    if (container.is<ArrayRef>()) {
        // ORIGINAL_BEHAVIOR: Array assignment transfers the payload unchanged through SV_ArrayRead.
        // An expired object reference is nulled by a copying write, but survives a moving write.
        if (auto* cell = arrayCell(container, key); cell && cell != &value) {
            *cell = std::move(value);
        }
    } else {
        writeIndex(program, container, key, value);
    }
    value = {};
}

} // namespace x3fl::story
