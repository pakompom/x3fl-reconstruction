#include "runtime.hpp"

#include "story/commands/asset_commands.hpp"
#include "story/commands/file_commands.hpp"
#ifdef X3FL_STORY_AOT
#include "story/native/game_natives.hpp"
#endif
#include "story/commands/regexp.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <iterator>
#include <utility>

namespace x3fl::story {
namespace {
using enum Opcode;
using Integer = std::int32_t;
using UnsignedWord = std::uint32_t;

[[noreturn]] void invalidInstruction() {
    throw StoryFormatError("short story instruction");
}

[[noreturn]] void invalidStackSlot() {
    throw StoryFormatError("invalid story stack slot");
}

template <class T> T operand(const std::uint8_t* ip) {
    T result;
    static_assert(std::endian::native == std::endian::little);
    std::memcpy(&result, ip, sizeof(T));
    return result;
}

Value& fromTop(StackCursor& stack, std::size_t depth) {
    if (depth >= stack.size()) [[unlikely]] {
        invalidStackSlot();
    }
    return stack.cells()[depth];
}

Value& localSlot(StackCursor& stack, std::int16_t slot) {
    if (slot <= 0) [[unlikely]] {
        invalidStackSlot();
    }
    return stack.atDepth(slot - 1);
}

Value& objectSlot(ObjectIdentity& object, std::int16_t index) {
    if (std::size_t(index) * sizeof(Value) >= std::span(object.variables).size_bytes()) [[unlikely]] {
        invalidStackSlot();
    }
    return object.variables[index];
}

Integer signedWord(UnsignedWord value) {
    return std::bit_cast<Integer>(value);
}

ProgramCounter switchTarget(const Program& script, const Instruction& instruction, const Value& key) {
    const auto* bytes = script.code.data() + instruction.pc;
    auto read = [&](std::size_t at) { return operand<UnsignedWord>(bytes + at); };
    const auto integers = static_cast<std::uint16_t>(instruction.slot);
    auto integer = key.getIf<Integer>();
    if (instruction.opcode == SwitchRange) {
        if (integer) {
            const auto index = UnsignedWord(*integer) - read(3);
            if (index < integers) {
                return read(11 + 4 * index);
            }
        }
        return read(7);
    }

    // SWITCH_KEYS stores sorted integer pairs, then sorted string pairs.
    auto text = integer ? std::nullopt : stringValue(script, key);
    std::size_t first = integer ? 0 : integers;
    std::size_t count = integer ? integers : text ? instruction.argument >> 16 : 0;
    while (count) {
        const auto half = count / 2;
        const auto index = first + half;
        const auto candidate = read(9 + 8 * index);
        // ORIGINAL_BUG: The numeric switch comparator subtracts 32-bit keys with wraparound.
        const int cmp = integer ? signedWord(UnsignedWord(*integer) - candidate)
                                : text->compare(script.stringAt(candidate));
        if (!cmp) {
            return read(13 + 8 * index);
        }
        if (cmp < 0) {
            count = half;
        } else {
            first = index + 1;
            count -= half + 1;
        }
    }
    return read(5);
}

Integer asCount(const Value& value) {
    if (auto count = value.getIf<Integer>(); count && *count >= 0) {
        return *count;
    }
    throw StoryFormatError("invalid argument count in story frame");
}

bool inOpcodeRange(Opcode opcode, Opcode first, Opcode last) {
    return opcode >= first && opcode <= last;
}

[[gnu::always_inline]] inline std::optional<Integer> integerBinary(Opcode opcode, Integer left,
                                                                   Integer right) {
    const UnsignedWord leftBits = left;
    const UnsignedWord rightBits = right;
    switch (opcode) {
    // SV_Add/Subtract/Multiply. Linux 0x080ae840, 0x080af190, 0x080af480 | Windows 0x004c60d0, 0x004c6590, 0x004c6650
    case Add:
        return signedWord(leftBits + rightBits);
    case Sub:
        return signedWord(leftBits - rightBits);
    case Mul:
        return signedWord(leftBits * rightBits);
    // ORIGINAL_BEHAVIOR: DIV and MOD return zero for a zero divisor.
    case Div:
    case Mod:
        if (!right) {
            reportValueError(opcode == Div ? "*** DIV: DIVISION BY ZERO ***"
                                           : "*** MOD: DIVISION BY ZERO ***");
            return Integer{0};
        }
        // ORIGINAL_DEVIATION: Retail IDIV faults on INT_MIN / -1, even for MOD. Raise a Story format error.
        if (leftBits == 0x80000000u && right == -1) {
            throw StoryFormatError("story integer division overflow");
        }
        return opcode == Div ? left / right : left % right;
    case BitAnd:
        return signedWord(leftBits & rightBits);
    case BitOr:
        return signedWord(leftBits | rightBits);
    case BitXor:
        return signedWord(leftBits ^ rightBits);
    case Shl:
        return signedWord(leftBits << (rightBits & 31));
    case Sar:
        return Integer(left >> (rightBits & 31));
    case LogicalAnd:
        return left && right;
    case LogicalOr:
        return left || right;
    default:
        if (inOpcodeRange(opcode, Ne, Ge)) {
            return compareIntegers(opcode, left, right);
        }
        return std::nullopt;
    }
}

} // namespace

bool compareIntegers(Opcode opcode, Integer left, Integer right) {
    switch (opcode) {
    case Eq:
        return left == right;
    case Ne:
        return left != right;
    case Lt:
        return left < right;
    case Gt:
        return left > right;
    case Le:
        return left <= right;
    case Ge:
        return left >= right;
    default:
        return false;
    }
}

// Arithmetic and comparison arms of SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
std::optional<Value> binaryValue(const Program& program, Opcode opcode, const Value& leftOperand,
                                 const Value& rightOperand) {
    auto leftInteger = leftOperand.getIf<Integer>();
    auto rightInteger = rightOperand.getIf<Integer>();
    if (leftInteger && rightInteger) {
        return integerBinary(opcode, *leftInteger, *rightInteger);
    }
    if (opcode == Eq || opcode == Ne) {
        return Integer(equal(program, leftOperand, rightOperand) == (opcode == Eq));
    }
    if (opcode == LogicalAnd) {
        return Integer(truth(leftOperand) && truth(rightOperand));
    }
    if (opcode == LogicalOr) {
        return Integer(truth(leftOperand) || truth(rightOperand));
    }
    const auto leftNumber = numericValue(leftOperand);
    const auto rightNumber = numericValue(rightOperand);
    // SV_IsLessThan/SV_IsGreaterThan. Linux 0x080ae4a0, 0x080ae670 | Windows inlined in 0x004bf2e0
    if (inOpcodeRange(opcode, Lt, Ge)) {
        const bool testLess = opcode == Lt || opcode == Ge;
        bool strict = false;
        if (leftNumber && rightNumber) {
            strict = testLess ? *leftNumber < *rightNumber : *leftNumber > *rightNumber;
        } else {
            reportValueError(testLess ? "IsLessThan: cannot compare values: %s, %s"
                                      : "IsGreaterThan: cannot compare values: %s, %s",
                             {&leftOperand, &rightOperand});
        }
        // ORIGINAL_BUG: LE and GE negate the strict comparison, so both can
        // return true for NaN or invalid operands.
        return Integer(opcode == Le || opcode == Ge ? !strict : strict);
    }
    if (leftNumber && rightNumber) {
        switch (opcode) {
        case Add:
            return *leftNumber + *rightNumber;
        case Sub:
            return *leftNumber - *rightNumber;
        case Mul:
            return *leftNumber * *rightNumber;
        // SV_Divide. Linux 0x080af660 | Windows 0x004c6710
        case Div:
            if (*rightNumber != 0.0) {
                return *leftNumber / *rightNumber;
            }
            reportValueError("*** DIV: DIVISION BY ZERO ***");
            return 0.0;
        default:
            break;
        }
    }
    if (opcode == Add) {
        const auto leftString = stringValue(program, leftOperand);
        const auto rightString = stringValue(program, rightOperand);
        if (leftString && rightString) {
            // ORIGINAL_BEHAVIOR: Appending an empty string keeps the source tag, including a pool-string tag.
            if (leftString->empty()) {
                return rightOperand;
            }
            if (rightString->empty()) {
                return leftOperand;
            }
            return makeString(std::string(*leftString) + std::string(*rightString));
        }
        if (leftString && rightInteger) {
            return makeString(std::string(*leftString) + std::to_string(*rightInteger));
        }
        if (leftInteger && rightString) {
            return makeString(std::to_string(*leftInteger) + std::string(*rightString));
        }
        if (leftString && rightNumber) {
            return makeString(std::string(*leftString) +
                              formatAssetString(program, "%g", {&rightOperand, 1}));
        }
        if (leftNumber && rightString) {
            return makeString(formatAssetString(program, "%g", {&leftOperand, 1}) +
                              std::string(*rightString));
        }
    }
    // SV_Modulo, SV_BitwiseOr/And/Xor, SV_ShiftLeft/Right.
    // Linux 0x080afa20, 0x080afbe0, 0x080afd40, 0x080afea0, 0x080b0000, 0x080b0160 | Windows inlined in 0x004bf2e0
    static constexpr std::pair<Opcode, const char*> names[] = {
        {Add, "ADD"},  {Sub, "SUB"},    {Mul, "MUL"},    {Div, "DIV"}, {Mod, "MOD"},
        {BitOr, "OR"}, {BitAnd, "AND"}, {BitXor, "EOR"}, {Shl, "LSH"}, {Sar, "RSH"}};
    for (auto [op, name] : names) {
        if (opcode == op) {
            reportValueError(std::string("illegal operands to ") + name + ": %s, %s",
                             {&leftOperand, &rightOperand});
            return leftOperand;
        }
    }
    return std::nullopt;
}

namespace {
[[gnu::cold]] void applyNonIntegerBinary(const Program& program, Opcode opcode, Value& left,
                                         const Value& right) {
    left = *binaryValue(program, opcode, left, right);
}

[[gnu::always_inline]] inline void applyBinary(const Program& program, StackCursor& stack, Opcode op) {
    Value& left = stack.atDepth(1);
    const Value& right = stack.back();
    if (auto a = left.getIf<Integer>(), b = right.getIf<Integer>(); a && b) [[likely]] {
        left = *integerBinary(op, *a, *b);
    } else {
        applyNonIntegerBinary(program, op, left, right);
    }
    stack.pop_back();
}

// SV_ReadIndexedValue/SV_ArrayRead. Linux 0x080b4230, 0x080b1690 | Windows 0x004c8170, 0x004c7320
// Deferred cells and non-integers go through the full read for allocation and copy semantics.
[[gnu::always_inline]] inline std::optional<Integer> arrayInteger(const Value& container, Integer index) {
    auto array = container.getIf<ArrayRef>();
    auto* cell = array && *array ? (*array)->elements.storedCell(std::size_t(index)) : nullptr;
    return cell ? cell->getIf<Integer>() : std::nullopt;
}

[[gnu::always_inline]] inline void readIndexedValue(const Program& program, const Value& container,
                                                    Value& key) {
    if (auto index = key.getIf<Integer>()) {
        if (auto result = arrayInteger(container, *index)) {
            key = *result;
            return;
        }
    }
    replaceWithIndexedValue(program, container, key);
}

[[gnu::always_inline]] inline std::optional<bool> testInteger(Opcode op, unsigned source, int index,
                                                              unsigned literal, StackCursor& stack,
                                                              ObjectIdentity* receiver) {
    if (source == TestStack && stack.empty()) [[unlikely]] {
        return std::nullopt;
    }
    Value& slot = source == TestMember  ? objectSlot(*receiver, index)
                  : source == TestStack ? stack.back()
                                        : localSlot(stack, index);
    auto value = slot.getIf<Integer>();
    if (!value) {
        return std::nullopt;
    }
    if (source == TestPredecLocal) {
        *value = signedWord(UnsignedWord(*value) - 1);
        slot = *value;
    } else if (source == TestStack) {
        stack.pop_back();
    }
    const auto rhs = signedWord(literal);
    const auto comparison = static_cast<Opcode>(int(Ne) + int(op) - int(TestNe));
    const bool taken = op == TestInteger  ? *value != 0
                       : op == TestBitAnd ? (*value & rhs) != 0
                                          : compareIntegers(comparison, *value, rhs);
    return taken;
}

// SV_AddImmediate and SV_SubtractImmediate. Linux 0x080af010, 0x080af370 | Windows 0x004c64e0 and inlined in 0x004bf2e0
[[gnu::cold]] void applyNonIntegerImmediate(const Program& program, Value& value, Integer immediate,
                                            bool add) {
    if (auto* real = value.getIf<double>()) {
        value.setDouble(add ? *real + immediate : *real - immediate);
    } else if (add && stringValue(program, value)) {
        value = *binaryValue(program, Add, value, immediate);
    } else {
        auto operationName = add ? "ADD" : "SUB";
        reportValueError(std::string("illegal operand to ") + operationName + "*I #" +
                             std::to_string(immediate) + ": %s",
                         {&value});
    }
}

[[gnu::always_inline]] inline void applyImmediate(const Program& program, Value& value, Integer immediate,
                                                  bool add) {
    if (auto integer = value.getIf<Integer>()) {
        const UnsignedWord amount = immediate;
        value = signedWord(UnsignedWord(*integer) + (add ? amount : 0u - amount));
    } else {
        applyNonIntegerImmediate(program, value, immediate, add);
    }
}

} // namespace

void StackCursor::underflow() {
    throw StoryFormatError("story stack underflow");
}

void StackCursor::grow() {
    reserve(std::max<std::size_t>(Task::kStackGrowth, 2 * size()));
}

void StackCursor::growAndPushCopy(const Value& source) {
    // The source can live in the allocation that grow() is about to replace.
    emplace_back(copyValue(source));
}

std::vector<Value> Runtime::instantiateVariables(const Class& type) {
    std::vector<Value> slots;
    slots.reserve(type.initialVariables.size());
    for (const InitialValue& init : type.initialVariables) {
        std::visit(
            [&](const auto& value) {
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, NullArray>) {
                    slots.emplace_back(ArrayRef{});
                } else {
                    slots.emplace_back(value);
                }
            },
            init);
    }
    return slots;
}

// StoryVM_Init. Linux 0x0809dee0 | Windows 0x004b8ff0
Runtime::Runtime(const Program& program) : Runtime(program, true) {}

Runtime::Runtime(const Program& program, bool publishMemory)
    : files_(std::make_unique<FileCommands>()), regexps_(std::make_unique<RegexpRegistry>()) {
    heap_->memory = std::make_shared<StoryMemory>(publishMemory);
    // StoryVM_Init installs the SE group before any location can register game engine callbacks.
    setNativeReturns(NativeGroup::SE, {[this](Integer task, Integer value) { resume(task, value); },
                                       [this](Integer id, std::optional<std::string_view> text) {
                                           // SB_ReturnStringByTaskId. Linux 0x080a9520 | Windows 0x004c2000
                                           if (auto task = findTask(id)) {
                                               resume(*task,
                                                      text ? Value(std::string(*text)) : Value(Integer{0}));
                                           }
                                       },
                                       [this](Integer id, const Value& value) {
                                           // SB_ReturnValueByTaskId. Linux 0x080a9560 | Windows 0x004c2060
                                           if (auto task = findTask(id)) {
                                               resume(*task, copyValue(value));
                                           }
                                       }});
    loadProgram(program);
}

// Initial class-object state in SB_LoadLocation. Linux 0x0809e250 | Windows 0x004b9360
void Runtime::loadProgram(const Program& program) {
    unloadProgram();
    program_ = &program;
    memory()->addProgram(program.allocationFootprint);
    classObjects_.reserve(program.classes.size());
    for (const Class& type : program.classes) {
        auto object = ObjectIdentity::create(type.id, &type);
        object->variables = instantiateVariables(type);
        classObjects_.push_back(std::move(object));
    }
}

// SB_FindObjectById. Linux 0x080a0ff0 | Windows 0x004bb6f0
ObjectIdentity* Runtime::lookupObject(ClassId id) const {
    if (id < 0) {
        const auto* instance = instances_.find(~id);
        return instance ? instance->get() : nullptr;
    }
    if (!program_) {
        return nullptr;
    }
    const auto* type = program_->findClass(id);
    return type ? classObjects_[type - program_->classes.data()].get() : nullptr;
}

const Runtime::MethodLookup& Runtime::resolveCall(const Class& type, StringOffset name) {
    // A call site often iterates over many subclasses. Reuse each resolution
    // across call sites instead of evicting it on every change of receiver.
    const auto key = name + 0x9e3779b9u * unsigned(type.id);
    auto& hit = methodCache_[key % methodCache_.size()];
    if (hit.type == &type && hit.name == name) [[likely]] {
        return hit;
    }
    hit = {&type, name, program().findMethod(type, name)};
    if (!hit.method) {
        return hit;
    }
    const auto& code = program().code;
    const auto entry = hit.method->entry;
    if (hit.method->argumentCount == 0 && entry <= code.size() && code.size() - entry >= 7) {
        const auto* p = code.data() + entry;
        if (Opcode(p[0]) == ReserveStack && operand<std::uint16_t>(p + 1) == 1 &&
            Opcode(p[3]) == LoadMember && Opcode(p[6]) == Return) {
            hit.getterMember = operand<std::int16_t>(p + 4);
        }
    }
#ifdef X3FL_STORY_AOT
    if (program_->compiled && hit.getterMember < 0 && unsigned(hit.method->argumentCount) <= 1) {
        hit.scalar = program_->compiled->scalar(entry);
    }
#endif
    return hit;
}

#ifdef X3FL_STORY_AOT
aot::Scalar aot::Image::scalar(PC entry) const {
    const auto it = std::ranges::lower_bound(scalars, entry, {}, &ScalarEntry::entry);
    return it != scalars.end() && it->entry == entry ? it->function : nullptr;
}

// Pure zero-argument subcalls borrow the receiver. An unsupported callee or a
// required stack growth exits to the complete compiled method.
std::optional<Execution::PC> Execution::query(PC id, PC name, unsigned space) {
    if (auto* object = vm.findObject(signedWord(id)); object && object->alive) {
        auto& hit = vm.resolveCall(*object->type, name);
        if (space >= 5 && unsigned(hit.getterMember) < object->variables.size() && hit.getterMember >= 0) {
            return object->variables[hit.getterMember].getIf<Integer>();
        }
        if (hit.scalar && !hit.method->argumentCount) {
            return hit.scalar(*this, object, space, 0);
        }
    }
    return {};
}
#endif

const Class* Runtime::classOf(ClassId id) const {
    const auto* object = findObject(id);
    return object ? object->type : nullptr;
}

// Object allocation in SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
ClassId Runtime::cloneClass(ClassId requested) {
    auto* type = program().findClass(requested);
    if (requested <= 0 || !type) {
        return 0;
    }
    // ORIGINAL_BEHAVIOR: The key cursor starts at one and advances before lookup. The first instance id is ~2.
    auto object = ObjectIdentity::create(0, type);
    auto key = instances_.allocateKey(object);
    if (!key) {
        return 0;
    }
    const ClassId id = ~key;
    object->id = id;
    object->variables = instantiateVariables(*type);
    memory()->allocate(AllocationClass::ObjectData, kInstanceHeaderBytes);
    if (!type->initialVariables.empty()) {
        memory()->allocate(AllocationClass::ObjectData, kValueCellBytes * type->initialVariables.size());
    }
    return id;
}

// SB_AllocTask. Linux 0x080a52e0 | Windows 0x004bed90
void Task::allocateStack(const std::shared_ptr<StoryMemory>& memory, std::uint64_t minimum) {
    capacity = std::max(kStackGrowth, roundedStackSlots(minimum));
    stack.reserve(capacity);
    headerMemory.bind(memory);
    stackMemory.bind(memory);
    constexpr unsigned kTaskHeaderBytes = 64;
    headerMemory.add(kTaskHeaderBytes);
    stackMemory.add(kValueCellBytes * capacity);
}

// SB_GrowTaskStack. Linux 0x080a5840 | Windows 0x004bf200
bool Task::growStack(std::size_t depth) {
    if (depth <= capacity) {
        return true;
    }
    // ORIGINAL_BEHAVIOR: The limit tests the old capacity, before rounding the new size up.
    constexpr std::size_t kLastGrowableCapacity = 0x3fff;
    if (capacity > kLastGrowableCapacity) {
        return false;
    }
    const auto slots = roundedStackSlots(depth);
    stack.reserve(slots);
    capacity = slots;
    stackMemory.replace(kValueCellBytes * capacity);
    return true;
}

// SB_AllocTask. Linux 0x080a52e0 | Windows 0x004bed90
TaskHandle Runtime::allocateTask(std::uint64_t minimum) {
    auto task = std::make_shared<Task>();
    task->allocateStack(memory(), minimum);
    const auto id = tasks_.allocateKey(task);
    if (!id) {
        throw StoryFormatError("story task ids exhausted");
    }
    task->id = id;
    task->queuePosition = runnable_.insert(runnable_.end(), task);
    return task;
}

// SE_PrepareRun and frame setup in SB_QueueStoryFunction/WithValues. The entry points execute this frame in launch().
// Linux 0x080bdc30, 0x080a12a0, 0x080a14c0 | Windows 0x004bb850, 0x004bba40, 0x004bbc00
TaskHandle Runtime::start(ClassId object, std::string_view name, std::span<const Value> args,
                          Completion completion, TaskCaller caller, ArgumentConvention convention) {
    Activation active(*this);
    if (!completion && caller.group) {
        completion = callerCompletion(caller);
    }
    auto* receiver = findObject(object);
    auto* method = receiver ? program().findMethod(*receiver->type, name) : nullptr;
    if (!method) {
        if (completion) {
            completion(TaskState::Aborted, Integer{0});
        }
        return {};
    }
    if (method->argumentCount < 0 || method->localCount < 0) {
        throw StoryFormatError("negative story frame size");
    }
    auto count = std::size_t(method->argumentCount);
    auto task = allocateTask(count + std::uint64_t(method->localCount) + 7);
    task->setReceiver(receiver);
    task->pc = method->entry;
    task->onCompletion = std::move(completion);
    task->caller = caller;
    // ORIGINAL_BEHAVIOR: Both entry points zero-pad to the declared size. The value-call entry
    // leaves the supplied count on the stack, while the integer entry reports the padded count.
    for (auto i = count; i > 0; --i) {
        if (i <= args.size()) {
            task->stack.pushCopy(args[i - 1]);
        } else {
            task->stack.emplace_back(Integer{0});
        }
    }
    task->stack.emplace_back(
        Integer(convention == ArgumentConvention::Values ? std::min(count, args.size()) : count));
    task->stack.emplace_back(ReturnAddress{0});
    task->stack.emplace_back(ObjectRef{});
    return task;
}

// Callback slots of StoryVM_RegisterNativeGroup. Linux 0x080b4b60 | Windows 0x004c8350
void Runtime::setNativeReturns(unsigned group, NativeReturns callbacks) {
    if (group >= nativeReturns_.size()) {
        throw StoryFormatError("invalid native Story group");
    }
    nativeReturns_[group] = std::move(callbacks);
}

// SB_SendIntegerResult. Linux 0x080a1140 | Windows 0x004c8470 (global wrapper)
void Runtime::sendInteger(Integer group, Integer cookie, Integer value) {
    if (program_ && unsigned(group) < nativeReturns_.size()) {
        if (const auto& callback = nativeReturns_[group].integer) {
            callback(cookie, value);
        }
    }
}

// SB_SendStringResult. Linux 0x080a1180 | Windows in SB_CompleteTask 0x004bee50
void Runtime::sendString(Integer group, Integer cookie, std::optional<std::string_view> value) {
    if (program_ && unsigned(group) < nativeReturns_.size()) {
        if (const auto& callback = nativeReturns_[group].string) {
            callback(cookie, value);
        }
    }
}

// SB_SendValueResult. Linux 0x080a11c0 | Windows in SB_CompleteTask 0x004bee50
void Runtime::sendValue(Integer group, Integer cookie, const Value& value) {
    if (program_ && unsigned(group) < nativeReturns_.size()) {
        if (const auto& callback = nativeReturns_[group].value) {
            callback(cookie, value);
        }
    }
}

// SB_SendDefaultResult and SB_CompleteTask. Linux 0x080a1080, 0x080a5420 | Windows 0x004bb740, 0x004bee50
Completion Runtime::callerCompletion(TaskCaller caller) {
    return [this, caller](TaskState state, const Value& value) {
        const bool completed = state == TaskState::Returned;
        switch (caller.resultKind) {
        case STORY_RESULT_STRING:
            sendString(caller.group, caller.cookie, completed ? stringValue(program(), value) : std::nullopt);
            break;
        case STORY_RESULT_VALUE:
            sendValue(caller.group, caller.cookie, completed ? value : Value(Integer{0}));
            break;
        default:
            // ORIGINAL_BEHAVIOR: Unknown result kinds receive the default integer on failure only.
            if (completed && caller.resultKind != STORY_RESULT_INTEGER) {
                break;
            }
            auto number = value.getIf<Integer>();
            sendInteger(caller.group, caller.cookie, completed && number ? *number : 0);
        }
    };
}

// SB_SendDefaultResult and SB_CompleteTask. Linux 0x080a1080, 0x080a5420 | Windows 0x004bb740, 0x004bee50
Completion resultCallback(const Program& program, Integer cookie, ResultHandler handler) {
    return [&program, cookie, handler = std::move(handler)](TaskState state, const Value& value) {
        const bool completed = state == TaskState::Returned;
        if (const auto* integer = std::get_if<IntegerCallback>(&handler)) {
            const auto n = value.getIf<Integer>();
            if (*integer) {
                (*integer)(cookie, completed&& n ? *n : 0);
            }
        } else if (const auto* string = std::get_if<StringCallback>(&handler)) {
            if (*string) {
                (*string)(cookie, completed ? stringValue(program, value) : std::nullopt);
            }
        } else if (const auto& callback = std::get<ValueCallback>(handler)) {
            callback(cookie, completed ? value : Value(Integer{0}));
        }
    };
}

// SB_StartPreparedTask. Linux 0x080a1200 | Windows 0x004bb9b0
TaskHandle Runtime::launch(ClassId object, std::string_view name, std::span<const Value> args,
                           const NativeDispatch& dispatch, Completion completion, TaskCaller caller,
                           ArgumentConvention convention) {
    auto task = start(object, name, args, std::move(completion), caller, convention);
    if (task) {
        run(*task, dispatch);
    }
    return task;
}

// SB_FindTaskById. Linux 0x080a9250 | Windows 0x0041e420 (folded lookup), inlined in 0x004bf1c0
TaskHandle Runtime::findTask(TaskId id) const {
    auto it = tasks_.find(id);
    return it ? *it : TaskHandle{};
}

// SB_CompleteTask and SB_AbortTask. Linux 0x080a5420, 0x080a5620 | Windows 0x004bee50, 0x004bf050
TaskState Runtime::finish(Task& task, TaskState state, Value result) {
    if (!task.queuePosition || task.state == TaskState::Aborted || task.state == TaskState::Returned) {
        return task.state;
    }
    auto keepAlive = **task.queuePosition;
    auto callback = std::move(task.onCompletion);
    task.result = std::move(result);
    if (callback) {
        callback(state, task.result);
    }
    if (!task.queuePosition) {
        return task.state;
    }
    auto& list = task.state == TaskState::WaitingForNative ? suspended_ : runnable_;
    auto at = *task.queuePosition;
    if (current_.get() == &task) {
        current_ = at == list.begin() ? TaskHandle{} : *std::prev(at);
    }
    list.erase(at);
    task.queuePosition.reset();
    task.state = state;
    task.receiver = nullptr;
    task.stack.clear();
    task.freeStorage();
    tasks_.remove(task.id);
    return state;
}

// SB_AbortTaskById. Linux 0x080a5800 | Windows 0x004bf1c0
void Runtime::abort(TaskId id) {
    if (auto task = findTask(id)) {
        finish(*task, TaskState::Aborted, Integer{0});
    }
}

// FREE_OBJECT and SB_AbortObjectTasks. Linux 0x080a59c0, 0x080a5770 | Windows 0x004bf2e0, 0x004bf150
void Runtime::freeObject(ClassId id) {
    auto removed = instances_.remove(~id);
    if (!removed) {
        return;
    }
    objectCache_[UnsignedWord(id) % objectCache_.size()] = {};
    auto record = std::move(*removed);
    if (!record->variables.empty()) {
        memory()->release(AllocationClass::ObjectData, kValueCellBytes * record->variables.size());
    }
    std::vector<Value>().swap(record->variables);
    // Aborting invokes result callbacks. They are allowed to change either list.
    for (const auto* queue : {&runnable_, &suspended_}) {
        for (;;) {
            auto task = std::find_if(queue->begin(), queue->end(), [&](const TaskHandle& candidate) {
                return candidate->receiver == record.get();
            });
            if (task == queue->end()) {
                break;
            }
            abort((*task)->id);
        }
    }
    record->id = -1;
    record->alive = false;
    record->type = nullptr;
    if (record.use_count() == 1) {
        memory()->release(AllocationClass::ObjectData, kInstanceHeaderBytes);
    } else {
        record->deletedMemory = memory();
    }
}

void Runtime::setNativeResult(Task& task, Value&& value) {
    if (value.tag() >= ValueTag::Array) {
        registerValue(value);
    }
    task.result = std::move(value);
    task.nativeResultReady = true;
}

// SB_ReturnTaskValue and SB_ResumeTaskWithNativeResult. Linux 0x080a9490, 0x080bdb50 | Windows inlined in 0x004c2060, 0x004c1dd0
void Runtime::resume(Task& task, Value value) {
    if (!task.queuePosition || findTask(task.id).get() != &task) {
        return;
    }
    setNativeResult(task, std::move(value));
    // A group can reply synchronously through another engine while its own dispatch is still on the stack.
    if (task.state != TaskState::WaitingForNative) {
        return;
    }
    // ORIGINAL_BEHAVIOR: Delayed completion rereads the signed low word of the count on the stack.
    const auto count = static_cast<std::int16_t>(asCount(fromTop(task.stack, 0)));
    if (count < 0) {
        throw StoryFormatError("invalid deferred argument count");
    }
    task.stack.returnValue(count, std::move(task.result));
    // ORIGINAL_BEHAVIOR: Waking two tasks puts the most recently woken task first.
    runnable_.splice(runnable_.begin(), suspended_, *task.queuePosition);
    task.state = TaskState::Ready;
}

// SB_ReturnValueByTaskId. Linux 0x080a9560 | Windows 0x004c2060
void Runtime::resume(TaskId id, Value value) {
    if (auto task = findTask(id)) {
        resume(*task, std::move(value));
    }
}

// SB_ExecuteBytecode instruction loop. Linux 0x080a59c0 | Windows 0x004bf2e0
TaskState Runtime::run(Task& task, const NativeDispatch& dispatch) {
    task.stoppedScheduler = false;
    if (task.state == TaskState::StoppedByNative) {
        task.state = TaskState::Ready;
    }
    return execute<false>(task, dispatch);
}

// SB_RunRunnableTasks. Linux 0x080a1650 | Windows scheduling loop in CL_GameMain 0x00476c60
void Runtime::runRunnableTasks(const NativeDispatch& dispatch) {
    while (!runnable_.empty()) {
        auto task = runnable_.front();
        auto state = run(*task, dispatch);
        if (task->stoppedScheduler || state == TaskState::Unrecovered) {
            break;
        }
    }
}

// FORK in SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
TaskState Runtime::fork(Task& parent, const NativeDispatch& dispatch) {
    const auto returnAddress = std::find_if(parent.stack.rbegin(), parent.stack.rend(),
                                            [](const Value& value) { return value.is<ReturnAddress>(); });
    if (returnAddress == parent.stack.rend()) {
        throw StoryFormatError("fork outside a story frame");
    }
    const std::size_t returnDepth = static_cast<std::size_t>(returnAddress - parent.stack.rbegin());
    const std::size_t argumentCount = asCount(fromTop(parent.stack, returnDepth + 1));
    const std::size_t frameSize = returnDepth + argumentCount + 2;
    if (frameSize > parent.stack.size()) {
        throw StoryFormatError("invalid fork argument area");
    }
    const auto* type = parent.receiver ? parent.receiver->type : nullptr;
    auto* method = type ? program().objectSymbolAt(*type, parent.pc + 1) : nullptr;
    if (!method || method->localCount < 0) {
        throw StoryFormatError("fork outside a story method");
    }
    auto child = allocateTask(argumentCount + std::uint64_t(method->localCount) + 7);
    child->pc = ++parent.pc;
    child->setReceiver(parent.receiver);
    // ORIGINAL_BEHAVIOR: FORK copies just the innermost frame and clears its return address.
    for (auto slot = parent.stack.end() - frameSize; slot != parent.stack.end(); ++slot) {
        if (slot->is<ReturnAddress>()) {
            child->stack.emplace_back(ReturnAddress{0});
        } else {
            child->stack.pushCopy(*slot);
        }
    }
    child->stack.emplace_back(Integer{0});
    parent.stack.emplace_back(child->id);
    // The child runs immediately. Its native callbacks can destroy the parent's receiver.
    run(*child, dispatch);
    if (parent.queuePosition) {
        current_ = **parent.queuePosition;
    }
    return parent.state;
}

// SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
TaskState Runtime::step(Task& task, const NativeDispatch& dispatch) {
    task.stepped = true;
    return execute<true>(task, dispatch);
}

// SB_ExecuteBytecode keeps its stack pointer local and publishes it on calls out of the VM.
struct SavePosition {
    StackCursor& to;
    const StackCursor& from;

    ~SavePosition() {
        to = from;
    }
};

template <class F> decltype(auto) Execution::withTask(PC pc, F call) {
    task.pc = pc;
    static_cast<StackCursor&>(task.stack) = stack;
    SavePosition reload{stack, task.stack};
    return call();
}

bool Execution::reserve(PC pc, unsigned count) {
    const auto extra = std::size_t(count) + 4;
    if (!stack.fits(task.capacity, extra) &&
        !withTask(pc, [&] { return task.growStack(stack.size() + extra); })) [[unlikely]] {
        abort(pc + 1);
        return false;
    }
    return true;
}

bool Execution::fork(PC pc) {
    withTask(pc, [&] { vm.fork(task, dispatch); });
    return task.state == TaskState::Ready;
}

bool Execution::freeObject(PC pc) {
    if (auto ref = stack.atDepth().getIf<ObjectRef>()) {
        if (ref->target) {
            withTask(pc, [&] { return vm.freeObject(ref->target->id); });
        }
    } else if (auto id = inlinePayload(stack.atDepth())) {
        withTask(pc, [&] { return vm.freeObject(*id); });
    }
    if (task.state != TaskState::Ready) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: Delete produces an undefined value without popping the operand.
    stack.atDepth() = std::monostate{};

    return true;
}

void Execution::clone() {
    const auto id = inlinePayload(stack.atDepth());
    stack.atDepth() = id ? vm.cloneClass(*id) : Integer{0};
}

void Execution::cloneImmediate(int id) {
    stack.emplace_back(vm.cloneClass(id));
}

void Execution::isA() {
    const auto wanted = stack.atDepth().getIf<Integer>();
    const auto object = stack.atDepth(1).getIf<Integer>();
    const bool matches = object && wanted && *object != 0 && *object != -1 && *wanted > 0 &&
                         vm.objectHasClass(vm.classOf(*object), *wanted);
    stack.drop(2);
    stack.emplace_back(Integer(matches));
}

void Execution::makeArray(unsigned count) {
    auto array = story::makeArray();
    array->elements.resize(count);
    for (unsigned i = 0; i < count; ++i) {
        array->elements[i] = std::move(stack.atDepth(i));
    }
    stack.drop(count);
    stack.push_back(std::move(array));
}

void Execution::makeTable(unsigned count) {
    auto table = story::makeTable();
    for (unsigned i = 0; i < count; ++i) {
        table->add(script, fromTop(stack, 2 * i), fromTop(stack, 2 * i + 1));
    }
    stack.drop(2 * count);
    stack.push_back(std::move(table));
}

void Execution::length() {
    std::size_t length = 0;
    if (auto text = stringValue(script, stack.atDepth())) {
        length = text->size();
    } else if (auto array = stack.atDepth().getIf<ArrayRef>(); array && *array) {
        length = (*array)->elements.size();
    } else if (auto table = stack.atDepth().getIf<TableRef>(); table && *table) {
        length = (*table)->size();
    }
    stack.atDepth() = Integer(length);
}

bool Execution::native(PC pc, unsigned id, std::size_t argumentCount) {
    const auto group = static_cast<std::uint16_t>(id);
    const auto command = static_cast<std::uint16_t>(id >> 16);
    if (!stack.hasDepth(argumentCount)) {
        throw StoryFormatError("truncated native argument list");
    }
    if (group && !dispatch) {
        task.pc = pc;
        task.state = TaskState::Unrecovered;
        return false;
    }

    std::span<Value> arguments{&stack.back() + 1, argumentCount};
    task.nativeResultReady = false;
    NativeResult reply =
        withTask(pc + 5, [&] { return group ? dispatch(group, command, arguments) : nativeReturn(); });
    task.stoppedScheduler = reply.action == NativeAction::Stop;
    if (!task.queuePosition) {
        return false;
    }

    if (vm.current_.get() != &task) {
        vm.current_ = **task.queuePosition;
    }
    if (task.stoppedScheduler) {
        task.state = TaskState::StoppedByNative;
        return false;
    }
    if (reply.action == NativeAction::Return) {
        vm.setNativeResult(task, std::move(reply.value));
    }
    if (!task.nativeResultReady) {
        auto at = *task.queuePosition;
        vm.current_ = at == vm.runnable_.begin() ? TaskHandle{} : *std::prev(at);
        vm.suspended_.splice(vm.suspended_.end(), vm.runnable_, at);
        task.state = TaskState::WaitingForNative;
        return false;
    }
    stack.returnValue(argumentCount, std::move(task.result));
    return task.state == TaskState::Ready;
}

#ifdef X3FL_STORY_AOT
void Execution::finishQuery(PC pc) {
    task.pc = pc + 5;
    task.stoppedScheduler = false;
    task.nativeResultReady = true;
    task.result = {};
}

// The table iteration idiom borrows both arguments and pushes just the
// integer result. Preserve the normal call when a copy could register data.
bool Execution::nextKey(PC pc, unsigned key, unsigned table) {
    if (engineDispatch && table < task.receiver->variables.size() && stack.hasDepth(key - 1)) {
        const auto& previous = stack.atDepth(key - 1);
        auto prev = previous.getIf<Integer>();
        auto t = task.receiver->variables[table].getIf<TableRef>();
        if (prev && t && *t && t->block->registeredWith == vm.memory().get()) {
            auto result = (*t)->nextKey(script, *prev ? &previous : nullptr);
            if (!result || result->is<Integer>()) {
                finishQuery(pc);
                stack.emplace_back(result ? result->get<Integer>() : Integer{0});
                return true;
            }
        }
    }
    variable<LoadLocal>(key);
    variable<LoadMember>(table);
    return nativeArgs(pc, SE | (SE_TableNext << 16), 2);
}
#endif

bool Execution::nativeArgs(PC pc, unsigned id, unsigned count) {
#ifdef X3FL_STORY_AOT
    // These engine queries cannot suspend or re-enter Story. A custom
    // dispatcher still gets every call, even for the same command IDs.
    if (engineDispatch && std::uint16_t(id) == SE && (count == 1 || count == 2) &&
        stack.hasDepth(count - 1)) {
        const auto cmd = id >> 16;
        const auto& arg = stack.back();
        Integer result;
        if (count == 1 && cmd == SE_ObjectExists) {
            result = vm.liveObject(arg);
        } else if (count == 1 && cmd == SE_ArraySize) {
            auto a = arg.getIf<ArrayRef>();
            result = a && *a ? Integer((*a)->elements.size()) : 0;
        } else if (count == 1 && cmd == SE_TableSize) {
            auto t = arg.getIf<TableRef>();
            result = t && *t ? Integer((*t)->size()) : 0;
        } else if (count == 1 && cmd == SE_GetExprType) {
            result = Integer(arg.tag());
        } else if (count == 2 && cmd == SE_IsClass && arg.is<Integer>() && stack.atDepth(1).is<Integer>()) {
            auto obj = arg.get<Integer>();
            result = obj && vm.objectHasClass(vm.classOf(obj), stack.atDepth(1).get<Integer>());
        } else if (count == 2 && cmd == SE_TableNext && stack.atDepth(1).is<Integer>()) {
            auto table = arg.getIf<TableRef>();
            const auto& prev = stack.atDepth(1);
            auto key =
                table && *table ? (*table)->nextKey(script, prev.get<Integer>() ? &prev : nullptr) : nullptr;
            if (key && !key->is<Integer>()) {
                goto general;
            }
            result = key ? key->get<Integer>() : 0;
        } else {
            goto general;
        }
        finishQuery(pc);
        stack.returnValue(count - 1, result);
        return true;
    }
general:
#endif
    stack.emplace_back(Integer(count));
    return native(pc, id, count);
}

bool Execution::nativeStack(PC pc, unsigned id) {
    return native(pc, id, asCount(stack.atDepth()));
}

void Execution::call(PC next, bool root) {
    stack.emplace_back(ReturnAddress{next});
    stack.emplace_back(task.receiver->self);
    if (root) {
        task.setReceiver(globals);
    }
}

// A missing method or cached getter continues at the call's successor.
Execution::PC Execution::callMethod(PC pc, Opcode opcode, unsigned argument, bool singleStep) {
    const bool explicitObject = opcode != CallNamedThis;
    auto* receiver = task.receiver;
    if (explicitObject) {
        const auto id = inlinePayload(stack.atDepth());
        receiver = id ? vm.findObject(*id) : nullptr;
    }
    const auto* receiverClass = receiver ? receiver->type : nullptr;
    const auto* lookup =
        receiverClass && opcode != CallObjectAtPc ? &vm.resolveCall(*receiverClass, argument) : nullptr;
    const Symbol* method = lookup ? lookup->method : nullptr;
    const auto argumentCount = std::size_t(asCount(stack.atDepth(explicitObject ? 1 : 0)));
    if (!receiverClass || (!method && opcode != CallObjectAtPc)) {
        if (explicitObject) {
            stack.pop_back();
        }
        stack.returnValue(argumentCount, Integer{0});
        return pc + 5;
    }

    // A zero-argument integer field getter cannot suspend. Keep the actual call frame
    // for stepping and whenever its ReserveStack 1 would grow the modeled allocation.
    if (!singleStep && method && lookup->getterMember >= 0 && !argumentCount &&
        stack.fits(task.capacity, explicitObject ? 6 : 7) &&
        std::size_t(lookup->getterMember) < receiver->variables.size()) {
        const Value& member = receiver->variables[lookup->getterMember];
        if (auto n = member.getIf<Integer>()) {
            if (explicitObject) {
                stack.pop_back();
            }
            stack.back() = *n;
            return pc + 5;
        }
    }

#ifdef X3FL_STORY_AOT
    if (!singleStep && method && lookup->scalar && argumentCount == unsigned(method->argumentCount) &&
        receiver->alive && task.receiver && task.receiver->alive &&
        stack.fits(task.capacity, explicitObject ? 1 : 2)) {
        const auto arg = argumentCount ? stack.atDepth(explicitObject ? 2 : 1).getIf<Integer>()
                                       : std::optional<Integer>{0};
        const auto space = task.capacity - stack.size() - (explicitObject ? 1 : 2);
        // Limit speculative recursion even for tasks with a huge allocated
        // stack. Nested queries may overwrite this cache line, so the slow
        // call below uses the saved method pointer.
        if (arg) {
            if (auto value = lookup->scalar(*this, receiver, std::min(64u, unsigned(space)), *arg)) {
                if (explicitObject) {
                    stack.pop_back();
                }
                stack.returnValue(argumentCount, signedWord(*value));
                return pc + 5;
            }
        }
    }
#endif
    const auto target = method ? method->entry : argument;

    if (!explicitObject) {
        stack.emplace_back(std::monostate{});
    }
    if (method && argumentCount < std::size_t(method->argumentCount)) {
        auto missingArgumentCount = std::size_t(method->argumentCount) - argumentCount;
        if (argumentCount + 2 > stack.size()) {
            throw StoryFormatError("truncated story call frame");
        }
        // ORIGINAL_DEVIATION: Retail moves the count and supplied arguments and clears their old slots.
        // A larger shortage leaves stale slots between them. Here those slots start undefined.
        const auto receiverSlot = stack.size() - 1;
        stack.resize(stack.size() + missingArgumentCount);
        for (std::size_t i = 1; i <= argumentCount + 1; ++i) {
            const auto sourceSlot = receiverSlot - i;
            stack[sourceSlot + missingArgumentCount] = std::move(stack[sourceSlot]);
            stack[sourceSlot] = Integer{0};
        }
        stack.atDepth(1) = Integer(method->argumentCount);
    }

    stack.atDepth() = ReturnAddress{pc + 5};
    stack.emplace_back(task.receiver->self);
    task.setReceiver(receiver);
    if (target >= script.code.size()) {
        invalidInstruction();
    }
    return target;
}

Execution::PC Execution::abort(PC next) {
    withTask(next, [&] { vm.finish(task, TaskState::Aborted, Integer{0}); });
    return aot::stopped;
}

Execution::PC Execution::returnToCaller(PC pc) {
    auto returnAddress = stack.atDepth(2).getIf<ReturnAddress>();
    auto callerObject = stack.atDepth(1).getIf<ObjectRef>();
    if (!returnAddress || !callerObject) {
        throw StoryFormatError("invalid story return frame");
    }
    if (returnAddress->pc && (!callerObject->target || !callerObject->target->alive)) {
        // ORIGINAL_BEHAVIOR: A callee whose caller was deleted unwinds past dead receivers,
        // returning integer zero to the first surviving ancestor.
        stack.drop(1);
        while (stack.size() >= 2) {
            auto ancestor = stack.atDepth().getIf<ObjectRef>();
            auto ancestorAddress = stack.atDepth(1).getIf<ReturnAddress>();
            if (ancestor && ancestorAddress &&
                (!ancestorAddress->pc || (ancestor->target && ancestor->target->alive))) {
                break;
            }
            stack.drop(1);
        }
        if (stack.size() < 2) {
            return abort(pc);
        }
        stack.emplace_back(Integer{0});
        returnAddress = stack.atDepth(2).getIf<ReturnAddress>();
        callerObject = stack.atDepth(1).getIf<ObjectRef>();
    }

    if (!returnAddress->pc) {
        withTask(pc + 1, [&] { vm.finish(task, TaskState::Returned, stack.atDepth()); });
        return aot::stopped;
    }
    const auto argumentCount = std::size_t(asCount(stack.atDepth(3)));
    task.setReceiver(callerObject->target.get());
    auto next = returnAddress->pc;
    if (next >= script.code.size()) {
        invalidInstruction();
    }
    stack.returnValue(argumentCount + 3, std::move(stack.back()));
    return next;
}

Execution::PC Execution::select(PC pc, Opcode op, unsigned counts) {
    const auto target = switchTarget(script, {pc, counts, UINT32_MAX, static_cast<std::int16_t>(counts), op},
                                     stack.atDepth());
    stack.pop_back();
    return target;
}

void Execution::push(unsigned bits) {
    stack.emplace_back(signedWord(bits));
}

void Execution::pushString(unsigned offset) {
    stack.emplace_back(PoolString{offset});
}

void Execution::pushDouble(double number) {
    stack.emplace_back(number);
}

void Execution::pushThis() {
    stack.emplace_back(task.object);
}

void Execution::dup() {
    stack.pushCopy(stack.atDepth());
}

void Execution::drop(unsigned count) {
    stack.drop(count);
}

void Execution::index() {
    readIndexedValue(script, stack.atDepth(), stack.atDepth(1));
    stack.pop_back();
}

void Execution::negate() {
    negateValue(stack.atDepth());
}

void Execution::bitNot() {
    invertValue(stack.atDepth());
}

void Execution::logicalNot() {
    stack.atDepth() = Integer(!truth(stack.atDepth()));
}

bool Execution::condition() {
    const Value& value = stack.atDepth();
    auto integer = value.getIf<Integer>();
    const bool taken = integer ? *integer != 0 : truth(value);
    stack.pop_back();
    return taken;
}

void Execution::immediate(unsigned bits, bool add) {
    applyImmediate(script, stack.atDepth(), signedWord(bits), add);
}

void Execution::adjust(int index, unsigned variant) {
    const bool increment = (variant & 1u) == 0;
    const bool postfix = (variant & 2u) != 0;
    const bool keepResult = (variant & 4u) != 0;
    Value& slot = localSlot(stack, index);
    applyImmediate(script, slot, 1, increment);
    if (keepResult) {
        auto result = copyValue(slot);
        // ORIGINAL_BEHAVIOR: Postincrement computes its expression from the updated value using the inverse operation.
        if (postfix) {
            applyImmediate(script, result, 1, !increment);
        }
        stack.push_back(std::move(result));
    }
}

namespace {
void moveVariable(StackCursor& stack, Value& destination) {
    Value& source = stack.atDepth();
    if (&source == &destination) {
        destination = Value{};
    } else {
        destination = std::move(source);
    }
}
}

void Execution::storeDrop(int slot, unsigned count) {
    moveVariable(stack, localSlot(stack, slot));
    stack.drop(count);
}

template <Opcode op> void Execution::variable(int slot) {
    // Variable opcodes come in consecutive local, global, member triples.
    auto location = [&](Opcode base) -> Value& {
        if (op == base) {
            return localSlot(stack, slot);
        }
        return objectSlot(unsigned(op) - unsigned(base) == 1 ? *globals : *task.receiver, slot);
    };
    if constexpr (op <= LoadMember) {
        stack.pushCopy(location(LoadLocal));
    } else if constexpr (op <= ReadIndexMember) {
        readIndexedValue(script, location(ReadIndexLocal), stack.atDepth());
    } else if constexpr (op <= CopyToMember) {
        Value& destination = location(CopyToLocal);
        const Value& source = stack.atDepth();
        // ORIGINAL_BUG: SV_Copy clears its destination first, including on self-assignment.
        destination = &source == &destination ? Value{} : copyValue(source);
    } else if constexpr (op >= MoveToLocal && op <= MoveToMember) {
        moveVariable(stack, location(MoveToLocal));
        stack.pop_back();
    } else {
        const bool discard = op >= AssignIndex;
        const unsigned keyDepth = op == WriteIndex || op == AssignIndex;
        Value& container =
            keyDepth ? stack.atDepth() : location(discard ? AssignIndexLocal : WriteIndexLocal);
        Value& key = stack.atDepth(keyDepth);
        Value& value = stack.atDepth(keyDepth + 1);
        if (discard) {
            moveIndex(script, container, key, value);
        } else {
            writeIndex(script, container, key, value);
        }
        stack.drop(keyDepth + (discard ? 2 : 1));
    }
}

template void Execution::variable<LoadLocal>(int);
template void Execution::variable<LoadGlobal>(int);
template void Execution::variable<LoadMember>(int);
template void Execution::variable<CopyToLocal>(int);
template void Execution::variable<CopyToGlobal>(int);
template void Execution::variable<CopyToMember>(int);
template void Execution::variable<MoveToLocal>(int);
template void Execution::variable<MoveToGlobal>(int);
template void Execution::variable<MoveToMember>(int);
template void Execution::variable<ReadIndexLocal>(int);
template void Execution::variable<ReadIndexGlobal>(int);
template void Execution::variable<ReadIndexMember>(int);
template void Execution::variable<WriteIndex>(int);
template void Execution::variable<AssignIndex>(int);
template void Execution::variable<WriteIndexLocal>(int);
template void Execution::variable<WriteIndexGlobal>(int);
template void Execution::variable<WriteIndexMember>(int);
template void Execution::variable<AssignIndexLocal>(int);
template void Execution::variable<AssignIndexGlobal>(int);
template void Execution::variable<AssignIndexMember>(int);

#ifdef X3FL_STORY_AOT
template <Opcode op> void Execution::binary() {
    applyBinary(script, stack, op);
}

template void Execution::binary<Add>();
template void Execution::binary<Sub>();
template void Execution::binary<Mul>();
template void Execution::binary<Div>();
template void Execution::binary<Mod>();
template void Execution::binary<BitAnd>();
template void Execution::binary<BitOr>();
template void Execution::binary<BitXor>();
template void Execution::binary<LogicalAnd>();
template void Execution::binary<LogicalOr>();
template void Execution::binary<Shl>();
template void Execution::binary<Sar>();
template void Execution::binary<Ne>();
template void Execution::binary<Eq>();
template void Execution::binary<Lt>();
template void Execution::binary<Gt>();
template void Execution::binary<Le>();
template void Execution::binary<Ge>();

void Execution::loadPair(int first, int second) {
    variable<LoadLocal>(first);
    variable<LoadLocal>(second);
}

void Execution::pushPair(unsigned first, unsigned second) {
    push(first);
    push(second);
}

void Execution::pushWords(const unsigned* words, unsigned count) {
    for (unsigned n = 0; n < count; ++n) {
        push(words[n]);
    }
}
#endif

template <bool singleStep> TaskState Runtime::execute(Task& task, const NativeDispatch& dispatch) {
    if (task.state != TaskState::Ready) {
        return task.state;
    }
    Activation active(*this);
    current_ = task.queuePosition ? **task.queuePosition : TaskHandle{};
    const Program& script = program();

    const auto globals = classObjects_.empty() ? nullptr : classObjects_.front().get();
    StackCursor stack = task.stack;
    SavePosition saveOnExit{task.stack, stack};
    Execution frame{*this, task, dispatch, script, globals, stack};
#ifdef X3FL_STORY_AOT
    // A debugger can stop between two operations folded into one native
    // expression. Finish that run with the single-instruction decoder.
    if (!singleStep && script.compiled && !std::exchange(task.stepped, false)) {
        auto engine = dispatch.target<std::reference_wrapper<GameNatives>>();
        frame.engineDispatch = engine && engine->get().owns(*this);
        auto pc = task.pc;
        for (;;) {
            if (pc >= script.code.size()) {
                invalidInstruction();
            }
            auto next = script.compiled->run(frame, pc);
            if (next == aot::stopped) {
                return task.state;
            }
            if (next == aot::missing) {
                // ORIGINAL_BEHAVIOR: Same-version saves can resume at an instruction
                // inside a compiled region. Decode from that PC just as after a step.
                task.pc = pc;
                break;
            }
            pc = next;
        }
    }
#endif
    Instruction scratch[2];
    scratch[1].opcode = DecodeAtPC;
    auto decode = [&](ProgramCounter pc) -> const Instruction* {
        auto width = decodeInstruction(script.code, pc, scratch[0]);
        scratch[1].pc = pc + static_cast<ProgramCounter>(width);
        return scratch;
    };
    const auto* first = script.instructions.data();
    auto address = [&](ProgramCounter pc) -> const Instruction* {
        if (!singleStep) {
            auto index = script.instructionIndex(pc);
            if (index != UINT32_MAX) {
                return first + index;
            }
        }
        if (pc >= script.code.size()) [[unlikely]] {
            invalidInstruction();
        }
        // The jump validates the address. Fetch its operands after the current opcode completes.
        scratch[1].pc = pc;
        return scratch + 1;
    };
    const auto* ip = singleStep ? decode(task.pc) : address(task.pc);
    do {
        const Instruction& instruction = *ip++;
        Opcode opcode = instruction.opcode;
        auto jump = [&] {
            return instruction.target != UINT32_MAX ? first + instruction.target
                                                    : address(instruction.argument);
        };
        auto local = [&]() -> Value& { return localSlot(stack, instruction.slot); };
        auto opcodeOffset = [&](Opcode base) { return unsigned(opcode) - unsigned(base); };
    dispatch:
        switch (opcode) {
        case DecodeAtPC:
            ip = decode(instruction.pc);
            continue;
        case TestInteger:
        case TestBitAnd:
        case TestNe:
        case TestEq:
        case TestLt:
        case TestGt:
        case TestLe:
        case TestGe: {
            const auto source = instruction.flags & TestSourceMask;
            if (auto taken = testInteger(opcode, source, instruction.slot, instruction.argument, stack,
                                         task.receiver)) {
                if (*taken != bool(instruction.flags & TestJumpFalse)) {
                    ip = first + instruction.target;
                } else {
                    ip += opcode == TestInteger ? 1 : source == TestStack ? 2 : 3;
                }
                break;
            }
            static constexpr Opcode sourceOpcodes[] = {LoadLocal, LoadMember, PredecLocal, PushI32};
            opcode = sourceOpcodes[instruction.flags & TestSourceMask];
            goto dispatch;
        }
        case AddStackLiteral:
            if (!stack.empty()) {
                if (auto n = stack.back().getIf<Integer>()) {
                    stack.back() = signedWord(UnsignedWord(*n) + instruction.argument);
                    ++ip;
                    break;
                }
            }
            opcode = PushI32;
            goto dispatch;
        case AddLocalLiteral:
            if (auto n = local().template getIf<Integer>()) {
                stack.emplace_back(signedWord(UnsignedWord(*n) + instruction.argument));
                ip += 2;
                break;
            }
            opcode = LoadLocal;
            goto dispatch;
        case IndexLiteral:
        case IndexFromLocal: {
            auto key = opcode == IndexLiteral ? std::optional{signedWord(instruction.argument)}
                                              : local().template getIf<Integer>();
            if (key && stack.hasDepth(instruction.target)) {
                if (auto value = arrayInteger(stack.atDepth(instruction.target), *key)) {
                    if (instruction.flags && stack.hasDepth(ip[1].slot - 2)) {
                        stack.atDepth(ip[1].slot - 2) = *value;
                        ip += 2;
                    } else {
                        stack.emplace_back(*value);
                        ++ip;
                    }
                    break;
                }
            }
            opcode = opcode == IndexLiteral ? PushI32 : LoadLocal;
            goto dispatch;
        }
        case PushI32:
            frame.push(instruction.argument);
            break;
        case LoadLocal:
            frame.variable<LoadLocal>(instruction.slot);
            break;
        case LoadGlobal:
            frame.variable<LoadGlobal>(instruction.slot);
            break;
        case LoadMember:
            frame.variable<LoadMember>(instruction.slot);
            break;
        case CopyToLocal:
            frame.variable<CopyToLocal>(instruction.slot);
            break;
        case CopyToGlobal:
            frame.variable<CopyToGlobal>(instruction.slot);
            break;
        case CopyToMember:
            frame.variable<CopyToMember>(instruction.slot);
            break;
        case MoveToLocal:
            frame.variable<MoveToLocal>(instruction.slot);
            break;
        case MoveToGlobal:
            frame.variable<MoveToGlobal>(instruction.slot);
            break;
        case MoveToMember:
            frame.variable<MoveToMember>(instruction.slot);
            break;
        case ReadIndexLocal:
            frame.variable<ReadIndexLocal>(instruction.slot);
            break;
        case ReadIndexGlobal:
            frame.variable<ReadIndexGlobal>(instruction.slot);
            break;
        case ReadIndexMember:
            frame.variable<ReadIndexMember>(instruction.slot);
            break;
        case WriteIndex:
            frame.variable<WriteIndex>(instruction.slot);
            break;
        case AssignIndex:
            frame.variable<AssignIndex>(instruction.slot);
            break;
        case WriteIndexLocal:
            frame.variable<WriteIndexLocal>(instruction.slot);
            break;
        case WriteIndexGlobal:
            frame.variable<WriteIndexGlobal>(instruction.slot);
            break;
        case WriteIndexMember:
            frame.variable<WriteIndexMember>(instruction.slot);
            break;
        case AssignIndexLocal:
            frame.variable<AssignIndexLocal>(instruction.slot);
            break;
        case AssignIndexGlobal:
            frame.variable<AssignIndexGlobal>(instruction.slot);
            break;
        case AssignIndexMember:
            frame.variable<AssignIndexMember>(instruction.slot);
            break;
        case FusedStoreLocalDropN:
            frame.storeDrop(instruction.slot, instruction.argument);
            break;
        case JumpNe:
        case JumpEq:
        case JumpLt:
        case JumpGt:
        case JumpLe:
        case JumpGe: {
            const auto comparison = static_cast<Opcode>(unsigned(Ne) + opcodeOffset(JumpNe));
            const auto result = binaryValue(script, comparison, stack.atDepth(1), stack.atDepth());
            stack.drop(2);
            ip = result->get<Integer>() ? jump() : ip;
            break;
        }
        case Add:
        case Sub:
        case Mul:
        case Div:
        case Mod:
        case BitAnd:
        case BitOr:
        case BitXor:
        case LogicalAnd:
        case LogicalOr:
        case Shl:
        case Sar:
        case Ne:
        case Eq:
        case Lt:
        case Gt:
        case Le:
        case Ge:
            applyBinary(script, stack, opcode);
            break;
        case AddI32:
        case SubI32:
            applyImmediate(script, stack.atDepth(), signedWord(instruction.argument), opcode == AddI32);
            break;
        case PreincLocalDrop:
        case PredecLocalDrop:
        case PostincLocalDrop:
        case PostdecLocalDrop:
        case PreincLocal:
        case PredecLocal:
        case PostincLocal:
        case PostdecLocal:
            frame.adjust(instruction.slot, opcodeOffset(PreincLocalDrop));
            break;
        case Nop:
            break;
        case PushDouble0:
        case PushDouble1:
            stack.emplace_back(opcode == PushDouble1 ? 1.0 : 0.0);
            break;
        case PushDouble:
            stack.emplace_back(operand<double>(script.code.data() + instruction.pc + 1));
            break;
        case PushStaticString:
            frame.pushString(instruction.argument);
            break;
        case PushThis:
            frame.pushThis();
            break;
        case Dup:
            frame.dup();
            break;
        case Drop:
            stack.pop_back();
            break;
        case DropN:
            stack.drop(static_cast<std::uint16_t>(instruction.slot));
            break;

        case Index:
            frame.index();
            break;

        case MakeArray:
            frame.makeArray(static_cast<std::uint16_t>(instruction.slot));
            break;
        case MakeTable:
            frame.makeTable(static_cast<std::uint16_t>(instruction.slot));
            break;
        case Length:
            frame.length();
            break;
        case Negate:
            frame.negate();
            break;
        case BitNot:
            frame.bitNot();
            break;
        case LogicalNot:
            frame.logicalNot();
            break;
        case Jump:
            ip = jump();
            break;
        case FusedFollowJump:
            invalidInstruction();
        case JumpTrue:
        case JumpFalse:
            if (frame.condition() == (opcode == JumpTrue)) {
                ip = jump();
            }
            break;
        case SwitchRange:
        case SwitchKeys:
            ip = address(frame.select(instruction.pc, opcode, instruction.argument));
            break;
        case Fork:
            if (!frame.fork(instruction.pc)) {
                return task.state;
            }
            ip = address(task.pc);
            break;
        case FreeObject:
            if (!frame.freeObject(instruction.pc)) {
                return task.state;
            }
            break;
        case CloneObject:
            frame.clone();
            break;
        case CloneObjectImmediate:
            frame.cloneImmediate(instruction.slot);
            break;
        case IsA:
            frame.isA();
            break;
        case CheckObjectType:
            // ORIGINAL_BEHAVIOR: FL's release build walks the class chain but never uses the result.
            break;
        case ReserveStack:
            if (!frame.reserve(instruction.pc, static_cast<std::uint16_t>(instruction.slot))) {
                return task.state;
            }
            break;
        case LoadLocalRun:
        case CallNativeArgs:
        case CallNative: {
            std::size_t argumentCount;
            if (opcode != CallNative) {
                const auto* count = &instruction + instruction.flags;
                for (auto* load = &instruction; load != count; ++load) {
                    stack.pushCopy(localSlot(stack, load->slot));
                }
                if (opcode == LoadLocalRun) {
                    ip = count;
                    break;
                }
                argumentCount = count->argument;
                stack.emplace_back(Integer(argumentCount));
                ip = count + 2;
            } else {
                argumentCount = std::size_t(asCount(stack.atDepth()));
            }
            const auto& call = ip[-1];

            if (!frame.native(call.pc, call.argument, argumentCount)) {
                return task.state;
            }
            break;
        }
        case CallRoot:
        case CallAtPc:
            frame.call(ip->pc, opcode == CallRoot);
            ip = jump();
            break;
        case CallNamedThis:
        case CallNamedObject:
        case CallObjectAtPc:
            if (auto target = frame.callMethod(instruction.pc, opcode, instruction.argument, singleStep);
                target != ip->pc) {
                ip = address(target);
            }
            break;
        case Return: {
            auto next = frame.returnToCaller(instruction.pc);
            if (next == aot::stopped) {
                return task.state;
            }
            ip = address(next);
            break;
        }
        case AbortTask:
        default:
            frame.abort(ip->pc);
            return task.state;
        }
    } while (!singleStep);
    task.pc = ip->pc;
    return task.state;
}

} // namespace x3fl::story
