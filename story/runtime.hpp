#pragma once

#include "../save/story_state.hpp"
#include "../system/hash_table.hpp"
#include "execution.hpp"
#include "program.hpp"
#include "value.hpp"

#include <forward_list>
#include <list>
#include <memory>
#include <optional>

namespace x3fl::story {

struct ObjectIdentity {
    HeapView<ObjectIdentity> self;

    static HeapRef<ObjectIdentity> create(ClassId id, const Class* type) {
        auto object = makeHeapRef<ObjectIdentity>(id, type);
        object->self = object;
        return object;
    }

    ObjectIdentity(ClassId id, const Class* type) : id(id), type(type) {}

    HeapRef<ObjectIdentity> reference() const {
        return self;
    }

    ClassId id;
    const Class* type;
    std::vector<Value> variables;
    bool alive = true;
    std::shared_ptr<StoryMemory> deletedMemory{};

    ~ObjectIdentity() {
        // ORIGINAL_BUG: Deferred release debits the 16-byte instance header from class data,
        // although allocation credits object data.
        if (deletedMemory) {
            deletedMemory->release(AllocationClass::ClassData, kInstanceHeaderBytes);
        }
    }
};

ArrayRef makeArray(std::initializer_list<Value> values = {});
TableRef makeTable();
Value makeString(std::string text);
AllocationStorage temporaryText(std::size_t bytes);

// SV_ArrayAlloc/Read/Resize. Linux 0x080b1590, 0x080b1690, 0x080b2130 | Windows 0x004c7270, 0x004c7320, 0x004c7590
class ArrayCells {
    mutable std::vector<Value> values_;
    mutable std::size_t deferredLength_ = 0;
    std::int32_t capacity_ = 0;
    mutable AllocationStorage cells_{AllocationClass::ArrayCells};

    void allocateDeferredCells(bool writing) const;

    void materialize(bool writing = false) const {
        if (deferredLength_) {
            allocateDeferredCells(writing);
        }
    }

public:
    ArrayCells() = default;

    ArrayCells(std::initializer_list<Value> initial) {
        assign(initial);
    }

    ArrayCells& operator=(std::initializer_list<Value> initial) {
        assign(initial);
        return *this;
    }

    void bindMemory(const std::shared_ptr<StoryMemory>& owner) {
        cells_.bind(owner);
    }

    std::size_t size() const {
        return deferredLength_ ? deferredLength_ : values_.size();
    }

    bool empty() const {
        return !size();
    }

    bool deferred() const {
        return deferredLength_ != 0;
    }

    std::int32_t capacity() const {
        return capacity_;
    }

    void restoreCapacity(std::int32_t value) {
        capacity_ = value;
        if (!deferredLength_ && !values_.empty() && value > 0) {
            cells_.build(kValueCellBytes * std::uint32_t(value));
        }
    }

    void allocateZeroes(std::size_t size) {
        values_.clear();
        cells_.clear();
        deferredLength_ = size;
        capacity_ = static_cast<std::int32_t>(size);
    }

    void resize(std::size_t size, const Value& fill = std::int32_t{0}) {
        if (!deferredLength_ && size == values_.size()) {
            return;
        }
        capacity_ = static_cast<std::int32_t>(size);
        const auto integer = fill.getIf<std::int32_t>();
        if (deferredLength_ && integer && *integer == 0) {
            deferredLength_ = size;
        } else {
            materialize();
            values_.resize(size, fill);
            if (size) {
                cells_.replace(kValueCellBytes * size);
            } else {
                cells_.clear();
            }
        }
    }

    void removeAt(std::size_t i) {
        if (deferredLength_) {
            capacity_ = static_cast<std::int32_t>(--deferredLength_);
        } else {
            values_.erase(values_.begin() + i);
        }
        if (empty()) {
            capacity_ = 0;
            cells_.clear();
        }
    }

    void reserve(std::size_t size) {
        materialize();
        values_.reserve(size);
    }

    void assign(std::initializer_list<Value> initial) {
        values_.assign(initial);
        for (auto& v : values_) {
            if (v.is<std::string>()) {
                v = makeString(v.takeString());
            }
        }
        cells_.clear();
        if (initial.size()) {
            cells_.add(kValueCellBytes * initial.size());
        }
        deferredLength_ = 0;
        capacity_ = static_cast<std::int32_t>(initial.size());
    }

    void push_back(Value value) {
        emplace_back(std::move(value));
    }

    template <class... Args> Value& emplace_back(Args&&... args) {
        materialize();
        Value& result = values_.emplace_back(std::forward<Args>(args)...);
        if (result.is<std::string>()) {
            result = makeString(result.takeString());
        }
        capacity_ = std::max(capacity_, static_cast<std::int32_t>(values_.size()));
        cells_.build(kValueCellBytes * std::uint32_t(capacity_));
        return result;
    }

    void insertAt(std::size_t pos, Value value) {
        if (empty() || deferredLength_) {
            allocateZeroes(size() + 1);
            materialize();
            values_[pos] = std::move(value);
            return;
        }
        if (std::int64_t(size()) + 1 > capacity_) {
            capacity_ = static_cast<std::int32_t>(std::uint32_t(capacity_) + 8);
            cells_.replace(kValueCellBytes * std::uint32_t(capacity_));
        }
        values_.insert(values_.begin() + pos, std::move(value));
    }

    auto begin() {
        materialize();
        return values_.begin();
    }

    auto end() {
        materialize();
        return values_.end();
    }

    auto begin() const {
        materialize();
        return values_.cbegin();
    }

    auto end() const {
        materialize();
        return values_.cend();
    }

    auto data() {
        materialize();
        return values_.data();
    }

    const Value* data() const {
        materialize();
        return values_.data();
    }

    Value* storedCell(std::size_t index) {
        return index < values_.size() ? &values_[index] : nullptr;
    }

    Value* findCell(std::size_t index, bool writing = false) {
        if (auto* cell = storedCell(index)) {
            return cell;
        }
        if (index >= deferredLength_) {
            return nullptr;
        }
        allocateDeferredCells(writing);
        return values_.data() + index;
    }

    Value& writeCell(std::size_t i) {
        materialize(true);
        return values_[i];
    }

    Value& operator[](std::size_t i) {
        materialize();
        return values_[i];
    }

    const Value& operator[](std::size_t i) const {
        materialize();
        return values_[i];
    }

    Value& back() {
        materialize();
        return values_.back();
    }

    const Value& back() const {
        materialize();
        return values_.back();
    }
};

struct Array {
    ArrayCells elements;
    std::uint32_t id = 0;
    std::shared_ptr<HeapEntry> registration{};
};

class Table {
    struct Entry {
        Value value;
        Value key; // SV_TableRemoveAll releases the key before the value.
    };

    using Chain = std::forward_list<Entry>;
    std::vector<Chain> buckets_;
    std::size_t entryCount_ = 0;
    std::int32_t keyCursor_ = 1;
    AllocationStorage bucketMemory_{AllocationClass::TableBuckets};
    AllocationStorage entryMemory_{AllocationClass::TableEntries};

public:
    std::uint32_t id = 0;
    std::shared_ptr<HeapEntry> registration;

    std::size_t size() const {
        return entryCount_;
    }

    Table() = default;

    ~Table() {
        clear();
    }

    void bindMemory(const std::shared_ptr<StoryMemory>& memory) {
        bucketMemory_.bind(memory);
        entryMemory_.bind(memory);
    }

    Table(const Table&) = delete;
    Table& operator=(const Table&) = delete;
    void add(const Program& program, const Value& key, const Value& value);
    std::int32_t addWithNewKey(const Program& program, const Value& value);
    const Value* find(const Program& program, const Value& key) const;
    Value remove(const Program& program, const Value& key);
    const Value* nextKey(const Program& program, const Value* previous) const;
    void clear();

    auto keyCursor() const {
        return keyCursor_;
    }

    void restoreKeyCursor(std::int32_t cursor) {
        keyCursor_ = cursor;
    }

    void visitStoredEntries(const std::function<void(Value&, Value&)>& visit);
    void visitEntries(std::size_t limit, const std::function<void(const Value&, const Value&)>& visit) const;
};

std::int32_t inlineWord(const Value& value);
void negateValue(Value& value);
void invertValue(Value& value);
void reportValueError(std::string_view format, std::initializer_list<const Value*> operands = {});
bool compareIntegers(Opcode, std::int32_t left, std::int32_t right);
std::optional<Value> binaryValue(const Program&, Opcode, const Value& left, const Value& right);
bool truth(const Value& value);
std::optional<std::string_view> stringValue(const Program& program, const Value& value);
bool equal(const Program& program, const Value& left, const Value& right);
Value readIndex(const Program& program, const Value& container, const Value& key);
void replaceWithIndexedValue(const Program& program, const Value& container, Value& key);

void writeIndex(const Program& program, Value& container, const Value& key, const Value& value);
void moveIndex(const Program& program, Value& container, const Value& key, Value& value);

enum class TaskState { Ready, WaitingForNative, StoppedByNative, Returned, Aborted, Unrecovered };
enum class NativeAction { Return, Wait, Stop };

struct NativeResult {
    NativeAction action;
    Value value = std::int32_t{0};
};

using TaskId = std::int32_t;
using Completion = std::function<void(TaskState, const Value&)>;
using IntegerCallback = std::function<void(std::int32_t cookie, std::int32_t result)>;
using StringCallback = std::function<void(std::int32_t cookie, std::optional<std::string_view> result)>;
using ValueCallback = std::function<void(std::int32_t cookie, const Value& result)>;

struct NativeReturns {
    IntegerCallback integer;
    StringCallback string;
    ValueCallback value;
};

using ResultHandler = std::variant<IntegerCallback, StringCallback, ValueCallback>;
Completion resultCallback(const Program& program, std::int32_t cookie, ResultHandler handler);

enum StoryResultKind : std::uint16_t {
    STORY_RESULT_INTEGER = 1,
    STORY_RESULT_STRING = 2,
    STORY_RESULT_VALUE = 3
};

struct TaskCaller {
    std::int32_t group = 0;
    std::int32_t cookie = 0;
    std::uint16_t resultKind = 0;
};

using RestoredCompletion = std::function<void(TaskCaller, TaskState, const Value&)>;
enum class ArgumentConvention { Integers, Values };

// SB_AllocTask, SB_GrowTaskStack. Slots grow down from the end of the allocation.
// Native calls receive the contiguous cells immediately following the argument count.
class StackCursor {
protected:
    [[noreturn]] static void underflow();
    void grow();
    void growAndPushCopy(const Value& source);
    std::allocator<Value> allocator_;
    Value* allocation_{};
    Value* top_{};
    Value* end_{};

    static constexpr std::size_t maxCells = SIZE_MAX / sizeof(Value);

    std::size_t usedBytes() const {
        return reinterpret_cast<std::uintptr_t>(end_) - reinterpret_cast<std::uintptr_t>(top_);
    }

public:
    std::size_t size() const {
        return end_ - top_;
    }

    bool hasDepth(std::size_t depth) const {
        return depth <= maxCells && depth * sizeof(Value) < usedBytes();
    }

    bool fits(std::size_t capacity, std::size_t extra) const {
        if (extra > capacity) {
            return false;
        }
        const auto limit = capacity - extra;
        return limit >= maxCells || usedBytes() <= limit * sizeof(Value);
    }

    [[gnu::always_inline]] Value& atDepth(std::uint16_t index = 0) {
        if (!hasDepth(index)) [[unlikely]] {
            underflow();
        }
        return top_[index];
    }

    bool empty() const {
        return top_ == end_;
    }

    std::span<Value> cells() {
        return {top_, size()};
    }

    Value& back() {
        return *top_;
    }

    const Value& back() const {
        return *top_;
    }

    Value& operator[](std::size_t i) {
        return end_[-1 - std::ptrdiff_t(i)];
    }

    const Value& operator[](std::size_t i) const {
        return end_[-1 - std::ptrdiff_t(i)];
    }

    auto rbegin() const {
        return top_;
    }

    auto rend() const {
        return end_;
    }

    auto begin() const {
        return std::make_reverse_iterator(end_);
    }

    auto end() const {
        return std::make_reverse_iterator(top_);
    }

    void reserve(std::size_t n) {
        if (n <= std::size_t(end_ - allocation_)) {
            return;
        }
        static_assert(std::is_nothrow_move_constructible_v<Value>);
        auto* data = allocator_.allocate(n);
        auto* first = data + (n - size());
        std::uninitialized_move(top_, end_, first);
        if (allocation_) {
            std::destroy(top_, end_);
            allocator_.deallocate(allocation_, end_ - allocation_);
        }
        allocation_ = data;
        top_ = first;
        end_ = data + n;
    }

    template <class T = std::monostate> [[gnu::always_inline]] Value& emplace_back(T value = {}) {
        if (top_ == allocation_) [[unlikely]] {
            grow();
        }
        auto* cell = std::construct_at(top_ - 1, std::move(value));
        return *(top_ = cell);
    }

    void push_back(Value v) {
        emplace_back(std::move(v));
    }

    [[gnu::always_inline]] void pushCopy(const Value& source) {
        if (top_ == allocation_) [[unlikely]] {
            growAndPushCopy(source);
        } else {
            // Construct SV_Copy's result in the destination slot before advancing the pointer.
            top_ = ::new (static_cast<void*>(top_ - 1)) Value(copyValue(source));
        }
    }

    [[gnu::always_inline]] void pop_back() {
        if (empty()) [[unlikely]] {
            underflow();
        }
        std::destroy_at(top_);
        ++top_;
    }

    void drop(std::size_t n) {
        if (n > maxCells || n * sizeof(Value) > usedBytes()) [[unlikely]] {
            underflow();
        }
        std::destroy_n(top_, n);
        top_ += n;
    }

    // The original RETURN reuses the deepest argument, then releases the frame top-down.
    void returnValue(std::size_t aboveResult, Value&& source) {
        if (!hasDepth(aboveResult)) [[unlikely]] {
            underflow();
        }
        top_[aboveResult] = std::move(source);
        std::destroy_n(top_, aboveResult);
        top_ += aboveResult;
    }

    void clear() {
        drop(size());
    }

    void resize(std::size_t n) {
        if (n <= size()) {
            drop(size() - n);
        } else {
            reserve(n);
            auto* first = end_ - n;
            std::uninitialized_value_construct(first, top_);
            top_ = first;
        }
    }
};

class TaskStack : public StackCursor {
public:
    TaskStack() = default;
    TaskStack(const TaskStack&) = delete;
    TaskStack& operator=(const TaskStack&) = delete;

    ~TaskStack() {
        clear();
        if (allocation_) {
            allocator_.deallocate(allocation_, end_ - allocation_);
        }
    }
};

struct Task;
using TaskHandle = std::shared_ptr<Task>;

struct Task {
    static constexpr std::size_t kStackGrowth = 32;

    // SB_AllocTask rounds first and then allocates five bytes for each retail cell.
    static constexpr std::size_t roundedStackSlots(std::uint64_t depth) {
        constexpr unsigned kMaxSlots = UINT32_MAX / kValueCellBytes / kStackGrowth * kStackGrowth;
        if (depth > kMaxSlots) {
            throw StoryFormatError("Story stack exceeds the retail allocation size");
        }
        return (depth + kStackGrowth - 1) / kStackGrowth * kStackGrowth;
    }

    Task() = default;
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    TaskId id = 0;
    std::int16_t taskField0c = 0;
    ClassId object = 0;
    ObjectIdentity* receiver =
        nullptr; // SB_AllocTask borrows the current object; only stack references own it.

    void setReceiver(ObjectIdentity* next) {
        receiver = next;
        object = next ? next->id : -1;
    }

    ProgramCounter pc = 0;
    TaskState state = TaskState::Ready;
    TaskStack stack;
    std::size_t capacity = kStackGrowth;

    Value result;
    Completion onCompletion;
    TaskCaller caller;

    void allocateStack(const std::shared_ptr<StoryMemory>& memory, std::uint64_t minimum);
    bool growStack(std::size_t depth);

private:
    friend class Runtime;
    friend struct Execution;
    std::optional<std::list<TaskHandle>::iterator> queuePosition;
    bool nativeResultReady = false;
    bool stoppedScheduler = false;
    bool stepped = false;
    AllocationStorage headerMemory{AllocationClass::Task};
    AllocationStorage stackMemory{AllocationClass::TaskStack};

    void freeStorage() {
        stackMemory.clear();
        headerMemory.clear();
    }
};

class FileCommands;
class RegexpRegistry;

class Runtime {
public:
    explicit Runtime(const Program& program);
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    void loadProgram(const Program& program);
    void unloadProgram();
    save::StoryState saveState();
    bool restoreState(const save::StoryState& state, const RestoredCompletion& externalReply = {});

    TaskHandle start(ClassId object, std::string_view method, std::span<const Value> args = {},
                     Completion onCompletion = {}, TaskCaller caller = {},
                     ArgumentConvention convention = ArgumentConvention::Integers);
    TaskHandle launch(ClassId object, std::string_view method, std::span<const Value> args,
                      const NativeDispatch& dispatch, Completion onCompletion = {}, TaskCaller caller = {},
                      ArgumentConvention convention = ArgumentConvention::Integers);
    TaskHandle findTask(TaskId id) const;

    TaskId currentTaskId() const {
        return current_ ? current_->id : 0;
    }

    TaskHandle currentTask() const {
        return current_;
    }

    TaskState run(Task& task, const NativeDispatch& dispatch);
    void runRunnableTasks(const NativeDispatch& dispatch);
    void abort(TaskId id);
    TaskState step(Task& task, const NativeDispatch& dispatch);
    void resume(Task& task, Value value);
    void resume(TaskId id, Value value);

    void setNativeReturns(unsigned group, NativeReturns callbacks);
    void sendInteger(std::int32_t group, std::int32_t cookie, std::int32_t value);
    void sendString(std::int32_t group, std::int32_t cookie, std::optional<std::string_view> value);
    void sendValue(std::int32_t group, std::int32_t cookie, const Value& value);

    const Program& program() const {
        if (!program_) {
            throw StoryFormatError("no active Story program");
        }
        return *program_;
    }

    ObjectIdentity* findObject(ClassId id) const {
        auto& slot = objectCache_[std::uint32_t(id) % objectCache_.size()];
        if (slot.id != id) [[unlikely]] {
            slot.object = lookupObject(id);
            slot.id = slot.object ? id : -1;
        }
        return slot.object;
    }

    const Class* classOf(ClassId objectId) const;

    const std::shared_ptr<StoryMemory>& memory() const {
        return heap_->memory;
    }

    void registerString(const HeapStringRef& string);
    bool liveObject(const Value& value) const;
    std::optional<NativeResult> dispatchVMCommand(std::uint16_t command, std::span<Value> args,
                                                  const NativeDispatch& dispatch);

    const std::vector<Value>& classVariables(ClassId id) const {
        if (const auto* object = findObject(id)) {
            return object->variables;
        }
        throw std::out_of_range("missing Story object");
    }

private:
    friend class Diagnostics;
    friend struct Execution;
    friend void reportValueError(std::string_view, std::initializer_list<const Value*>);
    std::function<void(std::string_view)> report_;
    Runtime(const Program& program, bool publishMemory);
    bool objectHasClass(const Class* type, ClassId wanted) const;
    bool transferredProgram_ = false;
    friend Value copyHeapValue(const Value&);
    friend class GameNatives;
    friend ArrayRef makeArray(std::initializer_list<Value>);
    friend TableRef makeTable();
    friend Value makeString(std::string);
    friend AllocationStorage temporaryText(std::size_t);

    static inline thread_local Runtime* active_ = nullptr;

    class Activation {
        Runtime* previous_;

    public:
        explicit Activation(Runtime& runtime) : previous_(std::exchange(active_, &runtime)) {}

        ~Activation() {
            active_ = previous_;
        }
    };

    Completion callerCompletion(TaskCaller caller);
    std::array<NativeReturns, std::tuple_size_v<NativeGroups>> nativeReturns_{};
    const Program* program_ = nullptr;
    std::unique_ptr<FileCommands> files_;
    std::unique_ptr<RegexpRegistry> regexps_;
    static std::vector<Value> instantiateVariables(const Class& type);
    TaskHandle allocateTask(std::uint64_t minimum);
    TaskState finish(Task& task, TaskState state, Value result);
    TaskState fork(Task& parent, const NativeDispatch& dispatch);
    void freeObject(ClassId id);
    void setNativeResult(Task& task, Value&& value);
    template <bool singleStep> TaskState execute(Task& task, const NativeDispatch& dispatch);
    void registerValue(Value& value);
    void evaluateExpression(Array& expression, std::int32_t tokenCount, const NativeDispatch& dispatch);

    struct ExpressionOperand {
        std::int32_t kind{};
        Value value;
    };

    std::array<ExpressionOperand, 50> expressionStack_{};
    std::int32_t maxOpCount_ = 10000000;
    ClassId cloneClass(ClassId requestedClass);
    std::vector<HeapRef<ObjectIdentity>> classObjects_;
    system::HashTable<HeapRef<ObjectIdentity>> instances_;

    struct ObjectLookup {
        ClassId id = -1;
        ObjectIdentity* object{};
    };

    mutable std::array<ObjectLookup, 256> objectCache_{};
    ObjectIdentity* lookupObject(ClassId id) const;

    struct MethodLookup {
        const Class* type{};
        StringOffset name{};
        const Symbol* method{};
        std::int16_t getterMember = -1;
        aot::Scalar scalar = nullptr;
    };

    std::array<MethodLookup, 512> methodCache_{};
    const MethodLookup& resolveCall(const Class& type, StringOffset name);

    struct Heap {
        std::shared_ptr<StoryMemory> memory = std::make_shared<StoryMemory>();
        system::HashTable<WeakHeapRef<Array>> arrays;
        system::HashTable<WeakHeapRef<Table>> tables;
        system::HashTable<WeakHeapRef<HeapString>> strings;
    };

    std::shared_ptr<Heap> heap_ = std::make_shared<Heap>();

    TaskHandle current_;
    system::HashTable<TaskHandle> tasks_;
    std::list<TaskHandle> runnable_;
    std::list<TaskHandle> suspended_;
};

} // namespace x3fl::story
