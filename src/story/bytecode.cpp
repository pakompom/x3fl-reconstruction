#include "bytecode.hpp"

#include "execution.hpp"
#include "program.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <unordered_map>

namespace x3fl::story {
namespace {

using enum Opcode;
using Bytes = std::span<std::uint8_t>;
using Code = std::span<const std::uint8_t>;
using Offset = std::size_t;

void require(Code code, Offset at, Offset length) {
    if (at > code.size() || length > code.size() - at) {
        throw StoryFormatError("short story instruction");
    }
}

template <class T> T operand(Code code, Offset at) {
    static_assert(std::endian::native == std::endian::little);
    require(code, at, sizeof(T));
    T value;
    std::memcpy(&value, code.data() + at, sizeof(T));
    return value;
}

void putTarget(Bytes code, Offset at, std::uint32_t target) {
    require(code, at, sizeof(target));
    std::memcpy(code.data() + at, &target, sizeof(target));
}

void reverseOperand(Bytes code, Offset at, Offset size) {
    require(code, at, size);
    std::reverse(code.begin() + at, code.begin() + at + size);
}

bool between(Opcode tag, Opcode first, Opcode last) {
    return tag >= first && tag <= last;
}

// Branch fusions leave a complete original instruction after the replacement byte.
// Only the execution decoder consumes both instructions together.
constexpr auto kLinkedWidths = [] {
    std::array<std::uint8_t, 256> widths;
    widths.fill(1);
    auto range = [&](Opcode first, Opcode last, std::uint8_t width) {
        std::fill(widths.begin() + unsigned(first), widths.begin() + unsigned(last) + 1, width);
    };
    for (auto op : {PushI8, AddI8, SubI8, FusedIndexDrop}) {
        widths[unsigned(op)] = 2;
    }
    for (auto op : {PushI16, DropN, MakeArray, MakeTable, CloneObjectImmediate, CheckObjectType, AddI16,
                    SubI16, ReserveStack}) {
        widths[unsigned(op)] = 3;
    }
    range(LoadLocal, LoadMember, 3);
    range(ReadIndexLocal, CopyToMember, 3);
    range(WriteIndexLocal, MoveToMember, 3);
    range(AssignIndexLocal, AssignIndexMember, 3);
    for (auto op : {PushI32, PushStaticString, AddI32, SubI32, CallNative}) {
        widths[unsigned(op)] = 5;
    }
    range(Jump, JumpGe, 5);
    range(CallRoot, CallAtPc, 5);
    widths[unsigned(PushDouble)] = 9;
    range(FusedIndexLocal, FusedStoreDropMember, 4);
    widths[unsigned(FusedStoreLocalDropN)] = 6;
    range(FusedIndexDropLocal, FusedIndexDropMember, 5);
    range(PreincLocalDrop, PredecLocalDrop, 9);
    range(PostincLocalDrop, PostdecLocalDrop, 11);
    range(PreincLocal, PredecLocal, 8);
    range(PostincLocal, PostdecLocal, 10);
    return widths;
}();

Offset linkedWidth(Code code, Offset pc, Opcode op) {
    if (op == SwitchRange) {
        return 11 + 4 * operand<std::uint16_t>(code, pc + 1);
    }
    if (op == SwitchKeys) {
        return 9 + 8 * (operand<std::uint16_t>(code, pc + 1) + operand<std::uint16_t>(code, pc + 3));
    }
    return kLinkedWidths[unsigned(op)];
}

Opcode peek(Code code, Offset pc) {
    return pc < code.size() ? static_cast<Opcode>(code[pc]) : static_cast<Opcode>(0);
}

void replaceOp(Bytes code, Offset pc, Opcode op) {
    code[pc] = static_cast<std::uint8_t>(op);
}

Opcode withStorageClass(Opcode first, Opcode original, Opcode originalFirst) {
    return static_cast<Opcode>(static_cast<int>(first) + static_cast<int>(original) -
                               static_cast<int>(originalFirst));
}

void foldBranch(Bytes code, Offset pc, bool value) {
    Opcode next = peek(code, pc + 1);
    const bool invert = next == LogicalNot;
    const auto branch = invert ? peek(code, pc + 2) : next;
    if (branch == JumpFalse || branch == JumpTrue) {
        const bool taken = (value != invert) == (branch == JumpTrue);
        replaceOp(code, pc, invert ? (taken ? FusedJump7 : FusedSkip7) : (taken ? FusedJump : FusedSkip6));
    } else if (next == Jump) {
        auto target = operand<std::uint32_t>(code, pc + 2);
        for (Offset hops = 0; peek(code, target) == Jump; ++hops) {
            if (hops >= code.size()) {
                throw StoryFormatError("cyclic story jump chain");
            }
            target = operand<std::uint32_t>(code, Offset(target) + 1);
        }
        auto branch = peek(code, target);
        if (branch == JumpTrue || branch == JumpFalse) {
            replaceOp(code, pc, value == (branch == JumpTrue) ? FusedFollowJump : FusedSkipTargetBranch);
        }
    }
}

void foldVariable(Bytes code, Offset pc, Opcode op) {
    Opcode next = peek(code, pc + 3);
    if (between(op, CopyToLocal, CopyToMember)) {
        if (next == Drop) {
            replaceOp(code, pc, withStorageClass(FusedStoreDropLocal, op, CopyToLocal));
        } else if (op == CopyToLocal && next == DropN) {
            replaceOp(code, pc, FusedStoreLocalDropN);
        }
        return;
    }
    if (next == Index) {
        replaceOp(code, pc, withStorageClass(FusedIndexLocal, op, LoadLocal));
    } else if (next == WriteIndex) {
        const auto first = peek(code, pc + 4) == Drop ? FusedIndexDropLocal : FusedWriteIndexLocal;
        replaceOp(code, pc, withStorageClass(first, op, LoadLocal));
    } else if (op == LoadLocal) {
        const int local = operand<std::int16_t>(code, pc + 1);
        if (local == 1 && next == CopyToLocal && operand<std::uint16_t>(code, pc + 4) == 2 &&
            peek(code, pc + 6) == Drop && peek(code, pc + 7) == Return) {
            // ORIGINAL_BEHAVIOR: All three bytes become return instructions, including the old operand.
            std::fill_n(code.begin() + pc, 3, static_cast<std::uint8_t>(Return));
        } else if (next == Push1 && peek(code, pc + 5) == CopyToLocal &&
                   operand<std::int16_t>(code, pc + 6) == local + 1) {
            const Opcode arith = peek(code, pc + 4);
            if (arith != Add && arith != Sub) {
                return;
            }
            const bool increment = arith == Add;
            Opcode tail = peek(code, pc + 8);
            const bool postfix = tail == Push1 && peek(code, pc + 9) == (increment ? Sub : Add);
            const bool discard = tail == Drop || (postfix && peek(code, pc + 10) == Drop);
            const Opcode first = discard ? PreincLocalDrop : PreincLocal;
            replaceOp(code, pc, static_cast<Opcode>(unsigned(first) + (postfix ? 2 : 0) + !increment));
        }
    }
}

ProgramCounter threadBranch(Code code, ProgramCounter target) {
    for (Offset hops = 0; hops <= code.size(); ++hops) {
        if (target >= code.size()) {
            throw StoryFormatError("branch outside story bytecode");
        }
        const auto op = peek(code, target);
        if (op != Jump && !between(op, FusedJump, FusedSkipTargetBranch) &&
            !between(op, FusedJump7, FusedSkip7)) {
            return target;
        }
        Instruction jump;
        const auto width = decodeInstruction(code, target, jump);
        if (jump.opcode == FusedFollowJump) {
            throw StoryFormatError("short story instruction");
        }
        target = jump.opcode == Nop ? target + static_cast<ProgramCounter>(width) : jump.argument;
    }
    throw StoryFormatError("cyclic story jump chain");
}

// Keep every suffix of a run executable, including entries reached by a jump.
void fuseInstructions(std::span<Instruction> ins) {
    Offset runEnd = 0;
    for (Offset i = 0; i + 1 < ins.size(); ++i) {
        auto& item = ins[i];
        const Opcode source = item.opcode;
        const auto& next = ins[i + 1];
        if (source == LoadLocal || source == PushI32) {
            if (next.opcode == ReadIndexLocal && next.slot > 1) {
                item.opcode = source == PushI32 ? IndexLiteral : IndexFromLocal;
                item.target = next.slot - 2; // The index would already be on the stack.
                item.flags = ins[i + 2].opcode == MoveToLocal && ins[i + 2].slot > 1;
                continue;
            }

            runEnd = std::max(runEnd, i);
            while (ins[runEnd].opcode == LoadLocal) {
                ++runEnd;
            }
            const auto loads = runEnd - i;
            const bool call = loads <= UINT8_MAX && ins[runEnd].opcode == PushI32 &&
                              ins[runEnd].argument <= INT32_MAX && ins[runEnd + 1].opcode == CallNative;
            if (call || loads >= 2) {
                item.opcode = call ? CallNativeArgs : LoadLocalRun;
                item.flags = static_cast<std::uint8_t>(std::min<Offset>(loads, UINT8_MAX));
                continue;
            }
        } else if (source != LoadMember && source != PredecLocal) {
            continue;
        }

        auto j = i + 1;
        Opcode test = TestInteger;
        if (source == PushI32 || next.opcode == PushI32) {
            j = source == PushI32 ? i + 1 : i + 2;
            const auto cmp = ins[j++].opcode;
            if (source == PushI32 && cmp == Add) {
                item.opcode = AddStackLiteral;
                continue;
            }
            if (source == LoadLocal && (cmp == Add || cmp == Sub)) {
                item.opcode = AddLocalLiteral;
                item.argument = cmp == Add ? next.argument : 0u - next.argument;
                continue;
            }
            if (cmp != BitAnd && !between(cmp, Ne, Ge)) {
                continue;
            }
            test = cmp == BitAnd ? TestBitAnd : static_cast<Opcode>(int(TestNe) + int(cmp) - int(Ne));
        }
        const auto& branch = ins[j];
        if ((branch.opcode == JumpTrue || branch.opcode == JumpFalse) && branch.target != UINT32_MAX) {
            item.flags = (source == LoadMember    ? TestMember
                          : source == PredecLocal ? TestPredecLocal
                          : source == PushI32     ? TestStack
                                                  : TestLocal) |
                         (branch.opcode == JumpFalse ? TestJumpFalse : 0);
            if (source != PushI32) {
                item.argument = next.argument;
            }
            item.target = branch.target;
            item.opcode = test;
        }
    }
}

// All transfers, including restored PCs in the middle of a folded sequence, use the
// original byte addresses. A sequential dispatch advances one decoded instruction.
void compileInstructions(Program& script) {
    auto& ins = script.instructions;
    script.codePages.resize(script.code.size() / 32 + 1);
    for (std::size_t pc = 1; pc < script.code.size();) {
        auto& page = script.codePages[pc / 32];
        if (!page.starts) {
            page.first = static_cast<std::uint32_t>(ins.size());
        }
        page.starts |= std::uint32_t{1} << (pc % 32);
        pc += decodeInstruction(script.code, static_cast<std::uint32_t>(pc), ins.emplace_back());
    }
    // Terminates sequence matches, even when the last instruction is part of a candidate.
    ins.push_back({static_cast<std::uint32_t>(script.code.size()), 0, UINT32_MAX, 0, DecodeAtPC});
    for (auto& item : ins) {
        if (between(item.opcode, Jump, JumpGe) || item.opcode == CallAtPc || item.opcode == CallRoot ||
            item.opcode == CallObjectAtPc) {
            item.target = script.instructionIndex(item.argument);
        }
    }
    fuseInstructions(ins);
}

} // namespace

std::size_t decodeInstruction(Code code, ProgramCounter pc, Instruction& out) {
    require(code, pc, 1);
    Opcode op = static_cast<Opcode>(code[pc]);
    auto width = between(op, FusedJump, FusedJumpFalse) ? 6
                 : between(op, FusedJump7, FusedSkip7)  ? 7
                                                        : linkedWidth(code, pc, op);
    require(code, pc, width);
    out = {pc, 0, UINT32_MAX, 0, op <= FusedSkip7 ? op : AbortTask};
    auto bytes = code.subspan(pc);
    if (width >= 3) {
        out.slot = operand<std::int16_t>(bytes, 1);
    }
    if (width >= 5) {
        out.argument = operand<std::uint32_t>(bytes, 1);
    }
    if (between(op, Push0, PushI32) || between(op, AddI8, AddOne) || between(op, SubI8, SubOne)) {
        out.opcode = op <= PushI32 ? PushI32 : op <= AddOne ? AddI32 : SubI32;
        if (width == 1) {
            out.argument = op <= Push3 ? int(op) - int(Push0) : 1;
        } else if (width < 5) {
            out.argument = width == 2 ? std::bit_cast<std::int8_t>(bytes[1]) : out.slot;
        }
    } else if (between(op, FusedIndexLocal, FusedIndexMember)) {
        out.opcode = withStorageClass(ReadIndexLocal, op, FusedIndexLocal);
    } else if (between(op, FusedWriteIndexLocal, FusedWriteIndexMember)) {
        out.opcode = withStorageClass(WriteIndexLocal, op, FusedWriteIndexLocal);
    } else if (between(op, FusedStoreDropLocal, FusedStoreDropMember)) {
        out.opcode = withStorageClass(MoveToLocal, op, FusedStoreDropLocal);
    } else if (between(op, FusedIndexDropLocal, FusedIndexDropMember)) {
        out.opcode = withStorageClass(AssignIndexLocal, op, FusedIndexDropLocal);
    } else if (op == FusedIndexDrop) {
        out.opcode = AssignIndex;
    } else if (op == FusedStoreLocalDropN) {
        out.argument = operand<std::uint16_t>(bytes, 4);
    } else if (op == FusedSkip6 || op == FusedSkip7) {
        out.opcode = Nop;
    } else if (between(op, FusedJump, FusedSkip7)) {
        out.argument = operand<ProgramCounter>(bytes, width - 4);
        out.opcode = op == FusedJumpFalse ? JumpFalse : op == FusedJumpTrue ? JumpTrue : Jump;
        if (op == FusedSkipTargetBranch) {
            out.argument += 5;
        } else if (op == FusedFollowJump) {
            const Offset target = out.argument;
            if (target < code.size() && code.size() - target >= 5) {
                out.argument = operand<ProgramCounter>(code, target + 1);
            } else {
                // An unreachable malformed branch need not prevent loading a location.
                out.opcode = FusedFollowJump;
            }
        }
    }
    return width;
}

// SB_PreProcessCode. Linux 0x0809f930 | Windows 0x004ba2c0
void Program::linkBytecode(const NativeGroups& groups, const LoadHooks& hooks) {
    std::unordered_map<std::string_view, std::uint32_t> natives;
    for (unsigned group = 1; group < groups.size(); ++group) {
        for (unsigned command = 0; command < groups[group].size(); ++command) {
            if (auto name = groups[group][command]; !name.empty()) {
                natives.try_emplace(name, group | (command << 16));
            }
        }
    }
    for (Offset pc = 1; pc < code.size();) {
        Opcode op = peek(code, pc);
        const auto start = pc + 1;
        // The raw stream has no operands for optimizer-only opcodes.
        Offset width = op >= FusedIndexLocal ? 1 : kLinkedWidths[unsigned(op)];
        if (op == SwitchRange || op == SwitchKeys) {
            reverseOperand(code, start, 2);
            if (op == SwitchKeys) {
                reverseOperand(code, start + 2, 2);
            }
            width = linkedWidth(code, pc, op);
            require(code, pc, width);
            for (auto at = start + (op == SwitchKeys ? 4 : 2); at < pc + width; at += 4) {
                reverseOperand(code, at, 4);
            }
        } else if (width >= 3) {
            reverseOperand(code, start, width - 1);
        } else {
            require(code, pc, width);
        }
        if (op == CallNative) {
            auto name = stringAt(operand<std::uint32_t>(code, start));
            auto it = natives.find(name);
            // ORIGINAL_BEHAVIOR: Unresolved calls are linked to group zero, command zero.
            if (it == natives.end() && hooks.unknownSystemCall) {
                hooks.unknownSystemCall(static_cast<ProgramCounter>(start), name);
            }
            putTarget(code, start, it == natives.end() ? 0 : it->second);
        }
        pc += width;
    }
}

// SB_OptimizeBytecode. Linux 0x0809fbd0 | Windows 0x004ba690
void Program::optimizeBytecode() {
    for (Offset pc = 1; pc < code.size();) {
        Opcode op = peek(code, pc);
        const auto length = linkedWidth(code, pc, op);
        if (op == Push0 || op == Push1) {
            foldBranch(code, pc, op == Push1);
        } else if (between(op, LoadLocal, LoadMember) || between(op, CopyToLocal, CopyToMember)) {
            foldVariable(code, pc, op);
        } else if (op == WriteIndex && peek(code, pc + 1) == Drop) {
            replaceOp(code, pc, FusedIndexDrop);
        } else if (op == LogicalNot) {
            const Opcode next = peek(code, pc + 1);
            if (next == JumpFalse || next == JumpTrue) {
                replaceOp(code, pc, next == JumpFalse ? FusedJumpTrue : FusedJumpFalse);
            }
        }
        // ORIGINAL_BEHAVIOR: Overlapping patterns are eligible. Advance by the original instruction.
        pc += length;
    }
    std::size_t instructionCount = 0;
    for (Offset pc = 1; pc < code.size(); ++instructionCount) {
        Opcode op = peek(code, pc);
        if (op == Jump || op == JumpTrue || op == JumpFalse) {
            putTarget(code, pc + 1, threadBranch(code, operand<ProgramCounter>(code, pc + 1)));
        }
        pc += linkedWidth(code, pc, op);
    }
#ifdef X3FL_STORY_AOT
    if (const auto key = aot::digest(*this)) {
        for (const auto& image : aot::images()) {
            if (image.digest == *key) {
                compiled = &image;
                return;
            }
        }
    }
#endif
    instructions.reserve(instructionCount + 1);
    prepareInterpreter();
}

void Program::prepareInterpreter() {
    compiled = nullptr;
    if (instructions.empty()) {
        compileInstructions(*this);
    }
}

} // namespace x3fl::story
