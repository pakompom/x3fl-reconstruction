#include "expressions.hpp"

#include <stdexcept>

namespace x3fl::story::aot {
namespace {
using enum Opcode;
using std::to_string;

bool binary(Opcode op) {
    return op == Add || op == Sub || (op >= Mul && op <= Ge);
}

bool indexRead(Opcode op) {
    return op >= ReadIndexLocal && op <= ReadIndexMember;
}

bool branch(Opcode op) {
    return op == JumpTrue || op == JumpFalse;
}

class Expression {
    std::ostream& out;
    unsigned serial = 0;
    unsigned consumed = 0;
    std::vector<std::string> values;

    // Virtual pushes and pops change the meaning of the next one-based
    // stack operand. Resolve it to an SSA temporary or an incoming cell.
    std::string source(Opcode op, const std::string& slot) const {
        if (op == LoadLocal || op == ReadIndexLocal) {
            return "local(s," + slot + "+" + to_string(consumed) + "-" +
                   to_string(values.size() + 1 + (op == ReadIndexLocal)) + ")";
        }
        const char* object = op == LoadGlobal || op == ReadIndexGlobal ? "s.globals" : "s.task.receiver";
        return std::string("field(") + object + "," + slot + ")";
    }

    std::string guard(const std::string& expr) {
        auto name = "v" + to_string(serial++);
        out << "auto " << name << "=" << expr << ";if(!" << name << ") [[unlikely]] goto slow;\n";
        return "*" + name;
    }

    std::string pop() {
        if (values.empty()) {
            return guard("integer(local(s," + to_string(consumed++) + "))");
        }
        auto top = std::move(values.back());
        values.pop_back();
        return top;
    }

    void assign(const std::string& expr) {
        auto name = "t" + to_string(serial++);
        out << "Word " << name << "=" << expr << ";\n";
        values.push_back(name);
    }

    void combine(Opcode op) {
        auto b = pop();
        auto a = pop();
        assign(binaryExpression(out, op, a, b, "slow"));
    }

    void lower(const Instruction& i, const std::string& param) {
        auto op = i.opcode;
        if (op == PushI32) {
            values.push_back(param);
        } else if (op == LoadLocal && unsigned(i.slot) <= values.size()) {
            values.push_back(values[values.size() - i.slot]);
        } else if (op >= LoadLocal && op <= LoadMember) {
            values.push_back(guard("integer(" + source(op, param) + ")"));
        } else if (indexRead(op)) {
            auto key = pop();
            values.push_back(guard("element(" + source(op, param) + "," + key + ")"));
        } else if (binary(op)) {
            combine(op);
        } else if (op == AddI32 || op == SubI32) {
            assign(pop() + (op == AddI32 ? "+" : "-") + param);
        } else {
            auto arg = pop();
            assign((op == Negate ? "0u-" : op == BitNot ? "~" : "!") + arg);
        }
    }

public:
    explicit Expression(std::ostream& out) : out(out) {}

    void generate(std::span<const Instruction> code, const std::vector<std::string>& operands) {
        const auto& last = code.back();
        bool store = last.opcode == MoveToLocal;
        bool condition = branch(last.opcode);
        out << "{\n";
        for (std::size_t n = 0; n < code.size() - (store || condition); ++n) {
            lower(code[n], operands[n]);
        }
        auto result = pop();
        if (store) {
            out << "s.stack.atDepth(" << operands.back() << "+" << consumed << "-2)=asSigned(" << result
                << ");\n";
        }
        if (consumed) {
            out << "s.stack.drop(" << consumed << ");\n";
        }
        if (condition) {
            out << "return " << result << "!=0;\n";
        } else {
            if (!store) {
                out << "s.stack.emplace_back(asSigned(" << result << "));\n";
            }
            out << "return;\n";
        }
        out << "}\n";
        if (!serial && !consumed) {
            return;
        }
        out << "slow:;\n";
        for (std::size_t n = 0; n < code.size(); ++n) {
            auto op = code[n].opcode;
            const auto& arg = operands[n];
            if (op == PushI32) {
                out << "s.push(" << arg << ");";
            } else if (op >= LoadLocal && op <= MoveToMember) {
                out << "s.variable<Opcode(" << unsigned(op) << ")>(" << arg << ");";
            } else if (binary(op)) {
                out << "s.binary<Opcode(" << unsigned(op) << ")>();";
            } else if (op == AddI32 || op == SubI32) {
                out << "s.immediate(" << arg << "," << (op == AddI32) << ");";
            } else if (branch(op)) {
                out << "return s.condition();";
            } else {
                out << "s." << (op == Negate ? "negate" : op == BitNot ? "bitNot" : "logicalNot") << "();";
            }
        }
        out << "\n";
    }
};

std::size_t expressionLength(std::span<const Instruction> block) {
    unsigned depth = 0;
    std::size_t best = 0;
    for (std::size_t n = 0; n < block.size(); ++n) {
        const auto& i = block[n];
        auto op = i.opcode;
        if (op == PushI32 || (op >= LoadLocal && op <= LoadMember)) {
            if (op == LoadLocal && i.slot <= 0) {
                break;
            }
            ++depth;
        } else if (binary(op)) {
            depth = depth > 1 ? depth - 1 : 1;
        } else if (op == Negate || op == BitNot || op == LogicalNot || op == AddI32 || op == SubI32 ||
                   indexRead(op)) {
            if (op == ReadIndexLocal && i.slot <= int(depth)) {
                break;
            }
            if (!depth) {
                depth = 1;
            }
        } else {
            if (depth == 1 && (branch(op) || (op == MoveToLocal && i.slot > 1))) {
                best = n + 1;
            }
            break;
        }
        if (depth == 1 && n > 0) {
            best = n + 1;
        }
    }
    return best;
}

}

std::string binaryExpression(std::ostream& out, Opcode op, const std::string& a, const std::string& b,
                             const std::string& failure) {
    using enum Opcode;
    auto x = "asSigned(" + a + ")", y = "asSigned(" + b + ")";
    switch (op) {
    case Add:
        return a + "+" + b;
    case Sub:
        return a + "-" + b;
    case Mul:
        return a + "*" + b;
    case Div:
    case Mod:
        // Let the general path handle diagnostics and the IDIV overflow case.
        out << "if(!" << b << "||(" << a << "==2147483648u&&" << b << "==4294967295u)) [[unlikely]] goto "
            << failure << ";\n";
        return x + (op == Div ? "/" : "%") + y;
    case BitAnd:
        return a + "&" + b;
    case BitOr:
        return a + "|" + b;
    case BitXor:
        return a + "^" + b;
    case LogicalAnd:
        return a + "&&" + b;
    case LogicalOr:
        return a + "||" + b;
    case Shl:
        return a + "<<(" + b + "&31)";
    case Sar:
        return x + ">>(" + b + "&31)";
    case Ne:
        return a + "!=" + b;
    case Eq:
        return a + "==" + b;
    case Lt:
        return x + "<" + y;
    case Gt:
        return x + ">" + y;
    case Le:
        return x + "<=" + y;
    case Ge:
        return x + ">=" + y;
    default:
        throw std::logic_error("unexpected binary operator");
    }
}

unsigned Expressions::emit(std::ostream& out, std::span<const Instruction> block) {
    auto n = expressionLength(block);
    if (!n) {
        return 0;
    }
    const auto code = block.first(n);
    const auto condition = branch(code.back().opcode);
    std::string shape, args;
    std::vector<std::string> operands(n);
    unsigned depth = 0, arity = 0;
    for (unsigned j = 0; j < n; ++j) {
        auto [pc, arg, target, slot, op, flags] = code[j];
        shape += char(branch(op) ? JumpTrue : op);
        const bool literal = op == PushI32 || op == AddI32 || op == SubI32;
        if (op == LoadLocal && unsigned(slot) <= depth) {
            // A reference to a temporary needs a compile-time stack index.
            shape += char(slot);
            operands[j] = to_string(slot);
        } else if (literal || (op >= LoadLocal && op <= MoveToMember)) {
            if (!literal && slot < 0) {
                return 0;
            }
            if (op == LoadLocal) {
                shape += char(0);
            }
            if (++arity > 4) {
                return 0;
            }
            if (op == LoadMember || op == ReadIndexMember) {
                args += ",@" + to_string(slot) + "@";
            } else {
                args += "," + to_string(literal ? arg : unsigned(slot)) + "u";
            }
            operands[j] = "a" + to_string(arity);
        }
        if (op == PushI32 || (op >= LoadLocal && op <= LoadMember)) {
            ++depth;
        } else if (binary(op)) {
            depth = depth > 1 ? depth - 1 : 1;
        } else if (!depth) {
            depth = 1;
        }
    }
    const auto [it, fresh] = functions.try_emplace(shape, unsigned(functions.size()));
    const auto name = "e" + to_string(it->second);
    if (fresh) {
        std::string signature = (condition ? "bool " : "void ") + name + "(Execution& s";
        for (unsigned j = 1; j <= arity; ++j) {
            signature += ",Word a" + to_string(j);
        }
        header << signature << ");\n";
        source << signature << "){\n";
        Expression(source).generate(code, operands);
        source << "}\n";
    }
    if (condition) {
        out << (code.back().opcode == JumpTrue ? "if(" : "if(!");
    }
    out << name << "(s" << args << ")" << (condition ? ") " : ";\n");
    return n;
}
} // namespace x3fl::story::aot
