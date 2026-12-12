#include "runtime.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <bit>

namespace x3fl::story {
namespace {
using Int = std::int32_t;

bool payloadNonzero(const Value& value) {
    // The MSCI numeric truth test reads the payload, so every non-null native address is true.
    return inlinePayload(value).value_or(1) != 0;
}

constexpr Int kNumberKind = 4;
constexpr Int kStringKind = 5;
constexpr Int kOperatorKind = 15;
constexpr Int kObjectFlag = 0x10000;
// The postfix command numbers are distinct from the corresponding bytecode opcodes.
constexpr Opcode kBinaryOperators[] = {Opcode::Eq,     Opcode::Ne,         Opcode::Gt,        Opcode::Lt,
                                       Opcode::Ge,     Opcode::Le,         Opcode::BitAnd,    Opcode::BitOr,
                                       Opcode::BitXor, Opcode::LogicalAnd, Opcode::LogicalOr, Opcode::Add,
                                       Opcode::Sub,    Opcode::Mul,        Opcode::Div,       Opcode::Mod};
enum class UnaryOperator : Int { Invert = 0x10012, Negate, Not };

} // namespace

// SV_IsLiveObject. Linux 0x080b4a00 | Windows 0x004c8280
bool Runtime::liveObject(const Value& value) const {
    if (auto ref = value.getIf<ObjectRef>()) {
        return ref->target && ref->target->alive;
    }
    auto id = value.getIf<Int>();
    return id && *id != 0 && classOf(*id);
}

// StoryVM_ObjectHasClassRecord. Linux 0x080b4a70 | Windows in SE_DispatchNativeCommand 0x004c89e0
bool Runtime::objectHasClass(const Class* type, ClassId wanted) const {
    while (type) {
        if (type->id == wanted) {
            return true;
        }
        type = type->parentId < 0 ? nullptr : classOf(type->parentId);
    }
    return false;
}

// SE_EvaluateExpression. Linux 0x080bcbb0 | Windows 0x004cccb0
void Runtime::evaluateExpression(Array& expression, Int count, const NativeDispatch& dispatch) {
    // Each input token and each operand consists of an MSCI datatype and a StoryValue.
    auto& input = expression.elements;
    if (input.size() < 2 || std::int64_t(count) * 2 > std::int64_t(input.size()) || input.deferred()) {
        throw StoryFormatError("invalid postfix expression array");
    }
    const auto callingTask = currentTask();
    std::size_t used = 0;
    auto boolean = [](bool value) { return ExpressionOperand{value ? kNumberKind : 0, Int(value)}; };
    auto isTrue = [&](const ExpressionOperand& x) {
        if (x.kind == kNumberKind) {
            return payloadNonzero(x.value);
        }
        if (x.kind & kObjectFlag) {
            return liveObject(x.value);
        }
        return x.kind != 0;
    };

    for (Int token = 0; token < count; ++token) {
        const auto kind = inlineWord(input[2 * std::size_t(token)]);
        const auto& value = input[2 * std::size_t(token) + 1];
        if (kind != kOperatorKind) {
            if (used == expressionStack_.size()) {
                throw StoryFormatError("postfix expression stack overflow");
            }
            expressionStack_[used++] = {kind, copyValue(value)};
            continue;
        }

        const auto operatorId = std::uint32_t(inlineWord(value));
        if (operatorId & kObjectFlag) {
            const auto op = static_cast<UnaryOperator>(operatorId);
            if (!used) {
                throw StoryFormatError("unary expression without an operand");
            }
            auto& x = expressionStack_[used - 1];
            if (op == UnaryOperator::Not) {
                x = boolean(!isTrue(x));
            } else if (op == UnaryOperator::Negate && x.kind == kNumberKind) {
                negateValue(x.value);
            } else if (op == UnaryOperator::Invert && x.kind == kNumberKind) {
                invertValue(x.value);
            } else {
                x = boolean(false);
            }
            continue;
        }
        if (!used) {
            continue;
        }
        if (used < 2) {
            throw StoryFormatError("binary expression without two operands");
        }
        auto& b = expressionStack_[--used];
        auto& a = expressionStack_[used - 1];
        const auto op = operatorId < std::size(kBinaryOperators) ? kBinaryOperators[operatorId] : Opcode{};
        if (op >= Opcode::Ne && op <= Opcode::Ge) {
            Int comparison = 1;
            bool ordered = false;
            if (a.kind == b.kind) {
                ordered = a.kind == kNumberKind || a.kind == kStringKind;
                if (a.kind == kStringKind) {
                    auto left = stringValue(program(), a.value);
                    auto right = stringValue(program(), b.value);
                    if (left && right) {
                        comparison = left->compare(*right);
                    }
                } else if (a.kind == kNumberKind || (a.value.is<Int>() && b.value.is<Int>())) {
                    // ORIGINAL_BUG: A wrapping 32-bit subtraction can reverse the result
                    // when comparing widely separated signed integers.
                    comparison = std::bit_cast<Int>(std::uint32_t(inlineWord(a.value)) -
                                                    std::uint32_t(inlineWord(b.value)));
                }
            }
            const bool comparable = ordered || op == Opcode::Eq || op == Opcode::Ne;
            a = boolean(comparable && compareIntegers(op, comparison, 0));
        } else if (op == Opcode::LogicalAnd) {
            a = boolean(isTrue(a) && isTrue(b));
        } else if (op == Opcode::LogicalOr) {
            a = boolean(isTrue(a) || isTrue(b));
        } else if (op == Opcode::Add && (a.kind != kNumberKind || b.kind != kNumberKind)) {
            if (!callingTask) {
                throw StoryFormatError("expression addition without a calling task");
            }
            const std::array<Value, 4> args{a.kind, a.value, b.kind, b.value};
            // The script owns coercion and concatenation. It runs as a nested task
            // with normal Story callbacks, including a possible delayed completion.
            const auto target = callingTask->id;
            callingTask->result = {};
            launch(
                702, "__scriptOpAddString", args, dispatch,
                [this, target](TaskState state, const Value& result) {
                    if (auto caller = findTask(target)) {
                        Value reply = state == TaskState::Returned ? copyValue(result) : Value(Int{0});
                        if (caller->state == TaskState::WaitingForNative) {
                            resume(*caller, std::move(reply));
                        } else {
                            caller->result = std::move(reply);
                        }
                    }
                },
                {NativeGroup::SE, target, STORY_RESULT_VALUE}, ArgumentConvention::Values);
            if (callingTask->queuePosition) {
                current_ = callingTask;
            }
            if (stringValue(program(), callingTask->result)) {
                a = {kStringKind, std::move(callingTask->result)};
            } else {
                a = boolean(false);
            }
            callingTask->result = {};
        } else if (op == Opcode{} || a.kind != kNumberKind || b.kind != kNumberKind ||
                   ((op == Opcode::Div || op == Opcode::Mod) && !payloadNonzero(b.value))) {
            a = boolean(false);
        } else {
            a.value = *binaryValue(program(), op, a.value, b.value);
        }
        b = {};
    }
    // ORIGINAL_BEHAVIOR: False is the pair (0,0), true is (4,1). The return value of
    // the native itself is always zero; the first token receives the result pair.
    const auto result = used == 1 ? expressionStack_.front() : boolean(false);
    input[0] = result.kind;
    input[1] = copyValue(result.value);
    expressionStack_.front() = {};
}

// SE_DispatchNativeCommand, task and object arms. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> Runtime::dispatchVMCommand(std::uint16_t command, std::span<Value> args,
                                                       const NativeDispatch& dispatch) {
    const Value missing = Int{0};
    const auto& arg = args.empty() ? missing : args[0];
    const auto& other = args.size() < 2 ? missing : args[1];
    auto receiverClass = [&]() -> const Class* {
        if (auto o = arg.getIf<ObjectRef>()) {
            return o->target && o->target->alive ? o->target->type : nullptr;
        }
        if (auto id = arg.getIf<Int>()) {
            return classOf(*id);
        }
        return nullptr;
    };
    switch (command) {
    case SE_GetTaskID:
        return nativeReturn(currentTaskId());
    case SE_TaskExists:
        return nativeReturn(Int(tasks_.contains(inlineWord(arg))));

    case SE_KillTask: {
        auto caller = currentTask();
        abort(inlineWord(arg));
        // ORIGINAL_BEHAVIOR: Killing the task issuing SE_KillTask ends the current SB_RunRunnableTasks sweep.
        if (caller && !tasks_.contains(caller->id)) {
            return NativeResult{NativeAction::Stop};
        }
        break;
    }

    case SE_ObjectExists:
        return nativeReturn(Int(liveObject(arg)));

    case SE_ObjectFunctionExists: { // ObjectFunctionExists takes a numerical id.
        const auto id = arg.getIf<Int>();
        const auto* type = id ? classOf(*id) : nullptr;
        const auto name = stringValue(program(), other);
        return nativeReturn(Int(type && name && program().findMethod(*type, *name)));
    }

    case SE_GetClass:
        if (auto* type = receiverClass()) {
            return nativeReturn(type->id);
        }
        break;

    case SE_IsClass: {
        if (!truth(arg)) {
            break;
        }
        Int id = 0;
        if (auto obj = other.getIf<ObjectRef>()) {
            if (!obj->target || !obj->target->alive || !program().findClass(obj->target->id)) {
                break;
            }
            id = obj->target->id;
        } else if (auto i = other.getIf<Int>()) {
            id = *i;
        } else {
            break;
        }
        return nativeReturn(Int(objectHasClass(receiverClass(), id)));
    }

    case SE_GetSuperClass:
        if (auto* type = receiverClass(); type && type->parentId != -1) {
            return nativeReturn(type->parentId);
        }
        break;
    case SE_GetExprType:
        return nativeReturn(Int(valueTag(arg)));
    case SE_IsString:
        return nativeReturn(
            Int(valueTag(arg) == ValueTag::String || valueTag(arg) == ValueTag::StaticString));

    case SE_ScriptComputeExpression: {
        const auto a = arg.getIf<ArrayRef>();
        if (!a || !*a) {
            throw StoryFormatError("SE_ScriptComputeExpression needs a token array");
        }
        evaluateExpression(**a, inlineWord(other), dispatch);
        break;
    }
    // ORIGINAL_BEHAVIOR: These registered operations return zero immediately in both shipped retail builds.
    case SE_Assert:
    case SE_Trace:
    case SE_SetProfiling:
    case SE_SignData:
    case SE_UpdateStory:
        break;

    case SE_ExportPrivateInfo: // SB_ExportPrivateInfo. Linux 0x080ac600 | Windows 0x004c49e0
        switch (static_cast<std::uint16_t>(inlineWord(arg))) {
        case 401:
            return nativeReturn(Int(tasks_.count()));
        case 402:
            return nativeReturn(Int{5000});
        case 403:
            return nativeReturn(Int(instances_.count() + program().classes.size()));
        }
        break;

    case SE_GetTaskPC:
        if (auto* t = tasks_.find(inlineWord(arg))) {
            return nativeReturn(std::bit_cast<Int>((*t)->pc));
        }
        break;

    case SE_TaskList: { // TaskList returns three parallel columns, runnable tasks first.
        auto list = makeArray();
        auto objects = makeArray();
        auto classes = makeArray();
        auto names = makeArray();
        for (const auto* queue : {&runnable_, &suspended_}) {
            for (const auto& t : *queue) {
                const auto* cls = classOf(t->object);
                auto loc = cls ? program().objectLocationAt(*cls, t->pc, true) : SymbolLocation{};
                objects->elements.emplace_back(cls ? t->object : 0);
                classes->elements.emplace_back(loc.symbol ? loc.classId : cls ? t->object : 0);
                names->elements.emplace_back(
                    loc.symbol ? Value(PoolString{loc.symbol->name})
                               : Value(std::string(cls ? "unknown function" : "unknown object")));
            }
        }
        list->elements.assign({objects, classes, names});
        return nativeReturn(std::move(list));
    }

    case SE_CallerNumber:
        return nativeReturn(current_ ? current_->caller.cookie : 0);
    case SE_CallerEngine:
        return nativeReturn(current_ ? current_->caller.group : 0);
    // ORIGINAL_BUG: AutoDoc signals successful dispatch but supplies no reply, leaving the task suspended.
    case SE_AutoDoc:
        return NativeResult{NativeAction::Wait};
    // GetNum tests (vm->flags & 6) != 2. Neither retail executable sets bits 1 or 2.
    case SE_GetNum:
        return nativeReturn(Int{1});
    case SE_SetMaxOpCount:
        // ORIGINAL_BEHAVIOR: Both retail dispatchers store the limit, but neither
        // SB_ExecuteBytecode loop checks it or yields when the limit is reached.
        maxOpCount_ = inlineWord(arg);
        break;
    case SE_GetStoryTasks:
        return nativeReturn(Int(tasks_.count()));
    case SE_Enable:
    case SE_Disable:
        return nativeReturn(inlineWord(arg));
    default:
        return {};
    }
    return nativeReturn();
}

} // namespace x3fl::story
