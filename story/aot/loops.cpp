#include "expressions.hpp"

#include <algorithm>
#include <set>
#include <sstream>

namespace x3fl::story::aot {
namespace {
using enum Opcode;
using std::string;
using std::to_string;

// Propagate a stack height at each join. Nonnegative slots are unboxed
// temporaries. Negative slots name incoming cells, promoted once on entry.
// Only successful exits change the Story frame, so a failed speculation can
// branch back to the original compiled loop with no state to reconstruct.
class ScalarGraph {
    std::span<const Instruction> code;
    PC base;
    std::map<unsigned, int> depths;
    std::vector<unsigned> pending;
    std::set<unsigned> backedges, exits;
    std::set<int> inputs, writes, borrowed;
    int peak = 0;
    bool valid = true;
    int arity = -1;
    bool returns = false;
    const std::map<PC, string>* direct = nullptr;
    std::ostringstream body;
    const string prefix;
    const string fail;

    string slot(int index) {
        if (index < 0) {
            inputs.insert(index);
            return "i" + to_string(-index);
        }
        peak = std::max(peak, index + 1);
        return "t" + to_string(index);
    }

    string cell(int index) {
        if (index >= 0) {
            valid = false;
        }
        borrowed.insert(index);
        return "local(s," + to_string(-index - 1) + ")";
    }

    string edge(unsigned i, int d) {
        if (i >= code.size() || d < 0 || d > 16) {
            valid = false;
            return {};
        }
        auto [it, fresh] = depths.try_emplace(i, d);
        if (fresh) {
            pending.push_back(i);
        } else if (it->second != d) {
            valid = false;
        }
        return prefix + to_string(i);
    }

    void lower(unsigned n) {
        auto [pc, arg, target, k, op, flags] = code[n];
        auto d = depths.at(n);
        auto local = d - k;
        auto next = n + 1;
        body << prefix << n << ":;\n";
        auto guarded = [&](const string& dest, const string& value) {
            body << "if(auto x=" << value << ") " << dest << "=*x;else goto " << fail << ";\n";
        };
        auto store = [&](int to, const string& expr) {
            if (to < 0) {
                writes.insert(to);
            }
            body << slot(to) << "=" << expr << ";\n";
        };
        if (arity >= 0 && op == Return && d == 1) {
            body << "return t0;\n";
            returns = true;
            return;
        }
        if (arity >= 0 && op == CallNamedObject && d >= 2 &&
            !(n >= 2 && code[n - 2].opcode == PushI32 && code[n - 2].argument != 0)) {
            auto count = slot(d - 2);
            body << "if(" << count << "!=0 || space<" << d + 1 << ") goto " << fail << ";\n";
            guarded(count,
                    "s.query(" + slot(d - 1) + "," + to_string(arg) + "u,space-" + to_string(d + 1) + ")");
            --d;
        } else if (arity >= 0 && op == CallAtPc && d >= 2 && direct->contains(arg)) {
            auto value = slot(d - 2);
            body << "if(" << slot(d - 1) << "!=1 || space<" << d + 2 << ") goto " << fail << ";\n";
            const auto& callee = direct->at(arg);
            body << "extern std::optional<PC> " << callee << "(Execution&,ObjectIdentity*,unsigned,Word);\n";
            guarded(value, callee + "(s,receiver,space-" + to_string(d + 2) + "," + value + ")");
            --d;
        } else if (op == Jump || op == JumpTrue || op == JumpFalse) {
            auto dest = std::ranges::lower_bound(code, arg, {}, &Instruction::pc);
            if (dest == code.end() || dest->pc != arg) {
                valid = false;
                return;
            }
            unsigned j = unsigned(dest - code.begin());
            if (j <= n) {
                backedges.insert(j);
            }
            if (op != Jump) {
                if (!d) {
                    valid = false;
                }
                body << "if(" << (op == JumpTrue ? "" : "!") << slot(--d) << ") ";
            }
            body << "goto " << edge(j, d) << ";\n";
            if (op == Jump) {
                return;
            }
        } else if (op == PushI32 || op == PushThis) {
            store(d++, op == PushI32 ? to_string(arg) + "u"
                       : arity >= 0  ? "Word(receiver->id)"
                                     : "Word(s.task.object)");
        } else if (op == LoadLocal && n + 3 < code.size() && code[n + 1].opcode == LoadLocal &&
                   code[n + 1].slot > 1 && code[n + 2].opcode == ReadIndexLocal &&
                   (code[n + 3].opcode == Eq || code[n + 3].opcode == Ne) && local < 0 &&
                   d + 2 < code[n + 2].slot) {
            const auto idx = slot(d + 1 - code[n + 1].slot);
            guarded(slot(d),
                    "equalElement(s," + cell(local) + "," + cell(d + 2 - code[n + 2].slot) + "," + idx + ")");
            if (code[n + 3].opcode == Ne) {
                store(d, "!" + slot(d));
            }
            ++d;
            next += 3;
        } else if (op == LoadLocal && k > 0) {
            store(d++, slot(local));
        } else if (op == LoadGlobal || op == LoadMember) {
            guarded(slot(d++), "integer(field(" +
                                   string(op == LoadGlobal ? "s.globals"
                                          : arity >= 0     ? "receiver"
                                                           : "s.task.receiver") +
                                   "," + to_string(k) + "))");
        } else if (op >= ReadIndexLocal && op <= ReadIndexMember && d > 0) {
            auto source = op == ReadIndexLocal ? cell(local)
                                               : "field(" +
                                                     string(op == ReadIndexGlobal ? "s.globals"
                                                            : arity >= 0          ? "receiver"
                                                                                  : "s.task.receiver") +
                                                     "," + to_string(k) + ")";
            auto key = slot(d - 1);
            guarded(key, "element(" + source + "," + key + ")");
        } else if ((op == MoveToLocal || op == CopyToLocal) && k > 1 && d > 0) {
            store(local, slot(d - 1));
            d -= op == MoveToLocal;
        } else if (op == FusedStoreLocalDropN && d > 0 && arg > 0 && arg <= unsigned(d) && k > 1) {
            store(local, slot(d - 1));
            d -= int(arg);
        } else if (op >= PreincLocalDrop && op <= PostdecLocal && k > 0) {
            auto v = unsigned(op) - unsigned(PreincLocalDrop);
            if ((v & 6) == 6) {
                store(d++, slot(local));
            }
            store(local, slot(local) + (v & 1 ? "-1u" : "+1u"));
            if ((v & 6) == 4) {
                store(d++, slot(local));
            }
        } else if (d >= 2 && (op == Add || op == Sub || (op >= Mul && op <= Ge))) {
            auto a = slot(d - 2), b = slot(d - 1);
            store(d - 2, binaryExpression(body, op, a, b, fail));
            --d;
        } else if (d > 0 && (op == AddI32 || op == SubI32)) {
            store(d - 1, slot(d - 1) + (op == AddI32 ? "+" : "-") + to_string(arg) + "u");
        } else if (d > 0 && (op == LogicalNot || op == BitNot || op == Negate)) {
            store(d - 1, (op == Negate ? "0u-" : op == BitNot ? "~" : "!") + slot(d - 1));
        } else if (d > 0 && op == Drop) {
            --d;
        } else if (op != Nop) {
            if (arity >= 0) {
                body << "goto " << fail << ";\n";
            } else {
                exits.insert(n);
                body << "goto " << prefix << "exit" << n << ";\n";
            }
            return;
        }
        body << "goto " << edge(next, d) << ";\n";
    }

public:
    ScalarGraph(std::span<const Instruction> span, PC base)
        : code(span), base(base), prefix("b" + to_string(span.front().pc - base) + "_"),
          fail(prefix + "slow") {}

    void analyze() {
        edge(0, 0);
        while (valid && !pending.empty()) {
            auto n = pending.back();
            pending.pop_back();
            lower(n);
        }
    }

    string method(int args, unsigned reserve, const string& name, const std::map<PC, string>& targets) {
        direct = &targets;
        arity = args;
        analyze();
        if (!valid || !returns || !borrowed.empty() || !writes.empty() || !backedges.empty() ||
            depths.size() < 3 || depths.size() > 45) {
            return {};
        }
        for (auto index : inputs) {
            if (index != -4 || args != 1) {
                return {};
            }
        }
        std::ostringstream result;
        result << "std::optional<PC> " << name
               << "(Execution& s,ObjectIdentity* receiver,unsigned space,Word i4){\n";
        result << "if(space<" << reserve + 4 << ")return {};\n";
        for (int i = 0; i < peak; ++i) {
            result << "Word " << slot(i) << ";\n";
        }
        result << body.str() << fail << ":return {};\n}\n";
        return result.str();
    }

    bool emit(std::ostream& out, std::vector<bool>& entry, std::vector<bool>& candidates) {
        analyze();
        if (!valid || backedges.empty() || exits.empty() || exits.size() > 3 || depths.size() < 6) {
            return false;
        }
        for (auto index : borrowed) {
            if (writes.contains(index)) {
                return false;
            }
        }
        out << "{\n";
        for (auto idx : inputs) {
            out << "auto g" << -idx << "=integer(local(s," << -idx - 1 << "));if(!g" << -idx << ")goto "
                << fail << ";\n";
            out << "Word " << slot(idx) << "=*g" << -idx << ";\n";
        }
        for (int i = 0; i < peak; ++i) {
            out << "Word " << slot(i) << ";\n";
        }
        out << body.str();
        for (auto n : exits) {
            out << prefix << "exit" << n << ":;\n";
            for (auto idx : writes) {
                out << "s.stack.atDepth(" << -idx - 1 << ")=asSigned(" << slot(idx) << ");\n";
            }
            for (int i = 0; i < depths.at(n); ++i) {
                out << "s.stack.emplace_back(asSigned(" << slot(i) << "));\n";
            }
            entry[code[n].pc] = true;
            out << "goto L" << code[n].pc - base << ";\n";
        }
        out << "}\n" << fail << ":;\n";
        for (auto n : backedges) {
            candidates[code[n].pc] = false;
        }
        return true;
    }
};
} // namespace

bool emitLoop(std::ostream& out, std::span<const Instruction> code, PC base, std::vector<bool>& entry,
              std::vector<bool>& candidates) {
    return ScalarGraph(code, base).emit(out, entry, candidates);
}

std::string scalarMethod(std::span<const Instruction> code, unsigned arity, const std::string& name,
                         const std::map<PC, std::string>& direct) {
    if (code.size() < 4 || code.size() > 55 || arity > 1 || code[0].opcode != Opcode::ReserveStack) {
        return {};
    }
    return ScalarGraph(code.subspan(1), code.front().pc)
        .method(arity, std::uint16_t(code.front().slot), name, direct);
}
} // namespace x3fl::story::aot
