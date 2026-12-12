#include "expressions.hpp"
#include "game/profile.hpp"
#include "input.hpp"
#include "sharing.hpp"
#include "story/execution.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <sstream>

namespace x3fl::story::aot {
namespace {
using enum Opcode;
namespace fs = std::filesystem;

template <class T> T read(const Program& p, PC at) {
    T value;
    std::memcpy(&value, p.code.data() + at, sizeof value);
    return value;
}

struct Layout {
    std::vector<PC> starts;
    std::vector<std::size_t> functions;

    void write(std::ostream& image, const Sharing& sharing, unsigned id) const {
        const auto prefix = "p" + std::to_string(id) + "_";
        image << "static const Region " << prefix << "regions[]={\n";
        for (auto index : functions) {
            image << sharing.reference(index) << ",\n";
        }
        image << "{nullptr," << starts.back() << ",nullptr}};\n";
        image << "static const PC " << prefix << "pages[]={\n";
        std::size_t r = 0;
        for (PC pc = 0; pc < starts.back(); pc += pageSize) {
            while (starts[r + 1] <= pc) {
                ++r;
            }
            image << r << ",\n";
        }
        image << "};\n";
    }
};

// Region boundaries bound the size of compiler-generated functions. Within
// a region transfers are ordinary branches. Only a cross-region transfer or
// dynamic continuation needs the PC-to-function table.
class Compiler {
    const Program& p;
    std::vector<Instruction> raw;
    // A branch within a region only needs a label. Dynamic transfers and
    // returns from other regions also need an entry in the PC switch.
    std::vector<bool> entry, external;
    std::vector<PC> interior;
    Expressions& expressions;
    std::vector<PC> region;
    PC base = 0;

    static std::string relocate(PC n) {
        return "@" + std::to_string(n) + "@";
    }

    std::string address(PC pc) const {
        return "base+" + std::to_string(pc - base);
    }

    void transfer(std::ostream& out, PC dest) const {
        if (region[dest] == base) {
            out << "goto L" << dest - base << ";\n";
        } else {
            out << "return " << relocate(dest) << ";\n";
        }
    }

    // Pack tiny methods together, keep ordinary methods intact. Huge event
    // handlers can be hundreds of KiB. Prefer cutting after a transfer with
    // the fewest loop backedges spanning it.
    std::vector<PC> partition() {
        std::vector<PC> methods{1, PC(p.code.size())};
        for (const auto& c : p.classes) {
            for (const auto& m : c.ownMethods) {
                if (p.instructionIndex(m.entry) != UINT32_MAX) {
                    methods.push_back(m.entry);
                }
            }
        }
        std::ranges::sort(methods);
        std::vector<int> loops(p.code.size() + 1);
        for (auto& i : raw) {
            if (i.opcode >= Jump && i.opcode <= JumpGe && i.argument < i.pc) {
                ++loops[i.argument + 1];
                --loops[i.pc + 1];
            }
        }
        for (unsigned pc = 1; pc < p.code.size(); ++pc) {
            loops[pc] += loops[pc - 1];
        }
        std::vector<PC> starts{1};
        for (std::size_t m = 1; m < methods.size(); ++m) {
            auto end = methods[m];
            if (end - starts.back() > 256 && methods[m - 1] != starts.back()) {
                starts.push_back(methods[m - 1]);
            }
            while (end - starts.back() > 6144) {
                auto i = p.instructionIndex(starts.back());
                if (i == UINT32_MAX) {
                    throw StoryFormatError("invalid region boundary");
                }
                PC best = 0;
                int score = INT32_MAX;
                while (i < raw.size() && raw[i].pc - starts.back() < 4608) {
                    auto pc = raw[i].pc;
                    if (pc - starts.back() >= 2304) {
                        auto op = raw[i - 1].opcode;
                        const int cost = 2 * loops[pc] + (op != Jump && op != Return && op != SwitchRange &&
                                                          op != SwitchKeys);
                        if (cost <= score) {
                            best = pc;
                            score = cost;
                        }
                    }
                    ++i;
                }
                if (!best) {
                    best = p.instructions[i].pc;
                }
                if (best >= end) {
                    break;
                }
                starts.push_back(best);
            }
        }
        starts.push_back(PC(p.code.size()));
        region.resize(p.code.size() + 1);
        for (std::size_t n = 1; n < starts.size(); ++n) {
            std::fill(region.begin() + starts[n - 1], region.begin() + starts[n], starts[n - 1]);
        }
        return starts;
    }

    void mark(PC pc, bool dispatch = true) {
        if (pc >= p.code.size()) {
            throw StoryFormatError("invalid Story target " + std::to_string(pc));
        }
        if (dispatch) {
            external[pc] = true;
        }
        if (!entry[pc]) {
            entry[pc] = true;
            if (p.instructionIndex(pc) == UINT32_MAX) {
                interior.push_back(pc);
            }
        }
    }

    void targets(const Instruction& i, PC next) {
        auto op = i.opcode;
        if ((op >= Jump && op <= JumpGe) || op == CallRoot || op == CallAtPc || op == CallObjectAtPc) {
            mark(i.argument, op == CallObjectAtPc || region.at(i.argument) != region[i.pc]);
        }
        if ((op >= CallNative && op <= CallAtPc && op != Return) || op == Fork ||
            region[i.pc] != region[next]) {
            if (next < p.code.size()) {
                mark(next);
            }
        }
        if (op == SwitchKeys || op == SwitchRange) {
            bool keys = op == SwitchKeys;
            unsigned count = std::uint16_t(i.slot) + (keys ? i.argument >> 16 : 0);
            PC table = i.pc + (keys ? 5 : 7);
            for (unsigned j = 0; j <= count; ++j) {
                PC dest = read<PC>(p, table + j * (keys ? 8 : 4));
                mark(dest, keys || region.at(dest) != region[i.pc]);
            }
        }
    }

    void emit(std::ostream& out, const Instruction& i, PC next) const {
        const auto [pc, arg, target, slot, op, flags] = i;
        auto jump = [&](PC dest) { transfer(out, dest); };
        auto invoke = [&](const char* name, auto... args) {
            out << "s." << name << '(';
            unsigned index = 0;
            ((out << (index++ ? "," : "") << args), ...);
            out << ");\n";
        };
        auto checked = [&](const char* name) {
            out << "if(!s." << name << '(' << address(pc) << ")) return stopped;\n";
        };
        const auto count = std::uint16_t(slot);
        if (op >= LoadLocal && op <= AssignIndexMember && op != Index) {
            out << "s.variable<Opcode(" << unsigned(op) << ")>(";
            if (slot >= 0 && (op == LoadMember || op == ReadIndexMember || op == CopyToMember ||
                              op == WriteIndexMember || op == MoveToMember || op == AssignIndexMember)) {
                out << relocate(slot);
            } else {
                out << slot;
            }
            out << ");\n";
        } else if (op == Add || op == Sub || (op >= Mul && op <= Ge)) {
            out << "s.binary<Opcode(" << unsigned(op) << ")>();\n";
        } else if (op >= PreincLocalDrop && op <= PostdecLocal) {
            out << "adjust<" << unsigned(op) - unsigned(PreincLocalDrop) << ">(s," << slot << ");\n";
        } else {
            switch (op) {
            case PushI32:
                invoke("push", arg);
                break;
            case PushStaticString:
                invoke("pushString", relocate(arg));
                break;
            case PushDouble0:
            case PushDouble1:
                invoke("pushDouble", op == PushDouble1);
                break;
            case PushDouble:
                out << "s.pushDouble(std::bit_cast<double>(" << read<std::uint64_t>(p, pc + 1) << "ull));\n";
                break;
            case PushThis:
                invoke("pushThis");
                break;
            case Dup:
                invoke("dup");
                break;
            case Drop:
            case DropN:
                invoke("drop", op == Drop ? 1 : count);
                break;
            case Index:
                invoke("index");
                break;
            case Length:
                invoke("length");
                break;
            case Negate:
                invoke("negate");
                break;
            case BitNot:
                invoke("bitNot");
                break;
            case LogicalNot:
                invoke("logicalNot");
                break;
            case MakeArray:
                invoke("makeArray", count);
                break;
            case MakeTable:
                invoke("makeTable", count);
                break;
            case FusedStoreLocalDropN:
                invoke("storeDrop", slot, arg);
                break;
            case AddI32:
            case SubI32:
                invoke("immediate", arg, op == AddI32);
                break;
            case Jump:
                jump(arg);
                break;
            case JumpTrue:
            case JumpFalse:
                out << (op == JumpTrue ? "if(s.condition()) " : "if(!s.condition()) ");
                jump(arg);
                break;
            case JumpNe:
            case JumpEq:
            case JumpLt:
            case JumpGt:
            case JumpLe:
            case JumpGe:
                out << "s.binary<Opcode(" << unsigned(Ne) + unsigned(op) - unsigned(JumpNe)
                    << ")>();\nif(s.condition()) ";
                jump(arg);
                break;
            case SwitchRange: {
                auto base = read<PC>(p, pc + 3), otherwise = read<PC>(p, pc + 7);
                out << "if(auto key=popWord(s))switch(*key-" << base << "u){\n";
                for (unsigned j = 0; j < count; ++j) {
                    const auto dest = read<PC>(p, pc + 11 + 4 * j);
                    if (dest != otherwise) {
                        out << "case " << j << ": ";
                        jump(dest);
                    }
                }
                out << "}\n";
                jump(otherwise);
                break;
            }
            case SwitchKeys:
                out << "return s.select(" << address(pc) << ",Opcode(" << unsigned(op) << ")," << arg
                    << "u);\n";
                break;
            case CallNative:
                out << "if(!s.nativeStack(" << address(pc) << ',' << arg << ")) return stopped;\n";
                break;
            case CallRoot:
            case CallAtPc:
                invoke("call", address(next), op == CallRoot);
                jump(arg);
                break;
            case CallNamedThis:
            case CallNamedObject:
            case CallObjectAtPc:
                out << "if(auto t=s.callMethod(" << address(pc) << ",Opcode(" << unsigned(op) << "),"
                    << relocate(arg) << "); t!=" << address(next) << ") return t;\n";
                break;
            case Return:
                out << "return s.returnToCaller(" << address(pc) << ");\n";
                break;
            case AbortTask:
                out << "return s.abort(" << address(next) << ");\n";
                break;
            case Fork:
                checked("fork");
                break;
            case CloneObject:
                invoke("clone");
                break;
            case CloneObjectImmediate:
                invoke("cloneImmediate", slot);
                break;
            case FreeObject:
                checked("freeObject");
                break;
            case IsA:
                invoke("isA");
                break;
            case ReserveStack:
                out << "if(!s.reserve(" << address(pc) << ',' << count << ")) return stopped;\n";
                break;
            case Nop:
            case CheckObjectType:
                break;
            default:
                throw StoryFormatError("unsupported Story instruction at " + std::to_string(pc));
            }
        }
    }

    unsigned sequence(std::ostream& out, std::span<const Instruction> block, std::size_t index) const {
        if (block.size() >= 4 && block[0].opcode == LoadLocal && block[1].opcode == LoadMember &&
            block[0].slot > 0 && block[1].slot >= 0 && block[2].opcode == PushI32 && block[2].argument == 2 &&
            block[3].opcode == CallNative && block[3].argument == (SE | (SE_TableNext << 16))) {
            out << "if(!s.nextKey(" << address(block[3].pc) << ',' << block[0].slot << ','
                << relocate(block[1].slot) << ")) return stopped;\n";
            return 4;
        }
        if (const auto n = expressions.emit(out, block)) {
            const auto& last = block[n - 1];
            if (last.opcode == JumpTrue || last.opcode == JumpFalse) {
                transfer(out, last.argument);
            }
            return n;
        }
        const auto& op = block.front();
        if (block.size() >= 2) {
            const auto& second = block[1];
            if (op.opcode == PushI32 && second.opcode == CallNative && op.argument <= INT32_MAX) {
                out << "if(!s.nativeArgs(" << address(second.pc) << ',' << second.argument << ','
                    << op.argument << ")) return stopped;\n";
                return 2;
            }
            if (op.opcode == LoadLocal && second.opcode == LoadLocal) {
                out << "s.loadPair(" << op.slot << ',' << second.slot << ");\n";
                return 2;
            }
            if (op.opcode == PushI32 && second.opcode == PushI32) {
                auto count = 2u;
                while (count < block.size() && block[count].opcode == PushI32) {
                    ++count;
                }
                if (count <= 3) {
                    out << "s.pushPair(" << op.argument << "u," << second.argument << "u);\n";
                    return 2;
                }
                out << "{static constexpr Word words[]={";
                for (auto& literal : block.first(count)) {
                    out << literal.argument << "u,";
                }
                out << "};s.pushWords(words," << count << ");}\n";
                return count;
            }
        }
        emit(out, op, p.instructions[index + 1].pc);
        return 1;
    }

public:
    Compiler(const Program& program, Expressions& expr)
        : p(program), entry(p.code.size()), external(p.code.size()), expressions(expr) {}

    void methods(std::vector<std::ostringstream>& parts, std::ostream& image, unsigned id) const {
        std::map<PC, unsigned> entries;
        for (auto& c : p.classes) {
            for (auto& m : c.ownMethods) {
                if (p.instructionIndex(m.entry) != UINT32_MAX) {
                    entries.emplace(m.entry, unsigned(m.argumentCount));
                }
            }
        }
        auto prefix = "p" + std::to_string(id) + "_";
        std::ostringstream table;
        unsigned total = 0;
        // Discover leaf targets before emitting their callers. A failed
        // specialization always retains the ordinary compiled call.
        auto methodCode = [&](auto it) {
            auto next = std::next(it);
            auto first = p.instructionIndex(it->first);
            auto end = next == entries.end() ? raw.size() : p.instructionIndex(next->first);
            return std::span(raw).subspan(first, end - first);
        };
        std::map<PC, std::string> direct;
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            const auto [pc, args] = *it;
            if (args == 1 && !scalarMethod(methodCode(it), args, "", {}).empty()) {
                direct.emplace(pc, prefix + "q" + std::to_string(pc));
            }
        }
        for (auto it = entries.begin(); it != entries.end(); ++it) {
            const auto [pc, args] = *it;
            auto name = prefix + "q" + std::to_string(pc);
            auto code = methodCode(it);
            auto body = scalarMethod(code, args, name, direct);
            if (body.empty() && direct.contains(pc)) {
                body = scalarMethod(code, args, name, {});
            }
            if (!body.empty()) {
                image << "std::optional<PC> " << name << "(Execution&,ObjectIdentity*,unsigned,PC);\n";
                parts[total++ % std::min<std::size_t>(8, parts.size())] << body;
                table << "{" << pc << "," << name << "},\n";
            }
        }
        image << "static constexpr std::array<ScalarEntry," << total << "> " << prefix << "scalars={{\n"
              << table.str() << "}};\n";
        std::cout << total << " scalar method paths, ";
    }

    Layout generate(Sharing& sharing, std::vector<std::ostringstream>& parts, std::ostream& image,
                    unsigned id) {
        raw.resize(p.instructions.size() - 1);
        for (std::size_t n = 0; n < raw.size(); ++n) {
            decodeInstruction(p.code, p.instructions[n].pc, raw[n]);
        }
        methods(parts, image, id);
        Layout layout{partition(), {}};
        mark(1);
        for (const auto& c : p.classes) {
            for (const auto& method : c.ownMethods) {
                mark(method.entry);
            }
        }
        for (std::size_t n = 0; n < raw.size(); ++n) {
            targets(raw[n], p.instructions[n + 1].pc);
        }
        // Linked folds overlap. Decode additional paths separately so their
        // instructions never become fallthroughs of the outer sequence.
        for (std::size_t n = 0; n < interior.size(); ++n) {
            Instruction i;
            PC pc = interior[n];
            PC next = pc + decodeInstruction(p.code, pc, i);
            targets(i, next);
            if (next < p.code.size()) {
                mark(next);
            }
        }
        std::ranges::sort(interior);
        std::vector<bool> candidates(p.code.size());
        for (auto& i : raw) {
            if (i.opcode >= Jump && i.opcode <= JumpFalse && i.argument < i.pc &&
                region[i.argument] == region[i.pc]) {
                candidates[i.argument] = true;
            }
        }
        unsigned loops = 0;
        const auto prefix = "p" + std::to_string(id) + "_";
        std::size_t index = 0;
        for (std::size_t r = 0; r + 1 < layout.starts.size(); ++r) {
            base = layout.starts[r];
            auto end = layout.starts[r + 1];
            const auto before = loops;
            std::ostringstream out;
            out << "{\nswitch(pc){\n";
            for (PC pc = base; pc < end; ++pc) {
                if (external[pc]) {
                    out << "case " << pc - base << ": goto L" << pc - base << ";\n";
                }
            }
            out << "default: return missing;\n}\n";
            while (p.instructions[index].pc < end) {
                const auto& i = p.instructions[index];
                if (entry[i.pc]) {
                    out << "L" << i.pc - base << ":;\n";
                }
                auto block = std::span(raw).subspan(index);
                if (candidates[i.pc] || (index && raw[index - 1].opcode == ReserveStack)) {
                    auto len = std::min<std::size_t>(block.size(), 128);
                    while (len && block[len - 1].pc >= end) {
                        --len;
                    }
                    if (len && emitLoop(out, block.first(len), base, entry, candidates)) {
                        ++loops;
                    }
                }
                auto limit = 1u;
                while (limit < block.size() && limit < 32 && !entry[block[limit].pc]) {
                    ++limit;
                }
                index += sequence(out, block.first(limit), index);
            }
            out << "return " << address(p.instructions[index].pc) << ";\n";
            for (auto it = std::lower_bound(interior.begin(), interior.end(), base);
                 it != interior.end() && *it < end; ++it) {
                Instruction i;
                PC next = *it + decodeInstruction(p.code, *it, i);
                out << "L" << *it - base << ":;\n";
                emit(out, i, next);
                out << "return " << address(next) << ";\n";
            }
            out << "}\n";
            layout.functions.push_back(
                sharing.add(prefix + std::to_string(r), std::move(out).str(), base, loops != before));
        }
        std::cout << p.location << ": " << raw.size() << " instructions, " << interior.size()
                  << " interior entries, " << layout.functions.size() << " regions, " << loops
                  << " scalar loops\n";
        return layout;
    }
};

void writeSource(const fs::path& path, std::ostringstream& body) {
    body << "}\n";
    std::string source = std::move(body).str();
    std::ifstream old(path, std::ios::binary);
    if (old && std::equal(source.begin(), source.end(), std::istreambuf_iterator<char>(old), {})) {
        return;
    }
    old.close();
    std::ofstream out;
    out.exceptions(std::ios::failbit | std::ios::badbit);
    out.open(path, std::ios::binary);
    out << source;
    out.close();
}

void compile(const std::vector<fs::path>& roots, const fs::path& output, unsigned count) {
    // All images share a code generator and are matched by the existing program
    // digest at load time. An installation may contain both expansions.
    std::vector<Program> programs;
    for (const auto& game : kGames) {
        auto root = std::ranges::find_if(roots, [&](const auto& path) { return gameInstalled(path, game); });
        if (root == roots.end()) {
            continue;
        }
        selectGame(*root, game.code());
        std::cout << "Loading " << game.name << " from " << *root << '\n';
        for (auto& program : loadPrograms(*root)) {
            programs.push_back(std::move(program));
        }
    }
    if (programs.empty()) {
        throw std::invalid_argument("No X3 catalogs found for Story compilation");
    }
    std::vector<std::ostringstream> parts(count);
    std::ostringstream image, header, source;
    header << "#pragma once\n#include \"story/aot/native.hpp\"\nnamespace x3fl::story::aot {\n";
    source << "#include \"fused.hpp\"\nnamespace x3fl::story::aot {\n";
    Expressions expressions(header, source);
    Sharing sharing;
    std::vector<Layout> layouts;
    image << "#include \"story/execution.hpp\"\nnamespace x3fl::story::aot {\n";
    for (auto& part : parts) {
        part << "#include \"fused.hpp\"\nnamespace x3fl::story::aot {\n";
    }
    for (unsigned n = 0; n < programs.size(); ++n) {
        layouts.push_back(Compiler(programs[n], expressions).generate(sharing, parts, image, n));
    }
    sharing.emit(parts, image);
    std::cout << sharing.functionCount() << " distinct native functions\n";
    for (unsigned n = 0; n < programs.size(); ++n) {
        layouts[n].write(image, sharing, n);
    }
    image << "std::span<const Image> images(){\nstatic constexpr Image data[]={\n";
    for (unsigned n = 0; n < programs.size(); ++n) {
        const auto key = digest(programs[n]);
        if (!key) {
            throw std::runtime_error("cannot compute SHA-256 for " + programs[n].location);
        }
        image << "{p" << n << "_regions,p" << n << "_pages,p" << n << "_scalars,{";
        for (auto byte : *key) {
            image << unsigned(byte) << ',';
        }
        image << "}},\n";
    }
    image << "};return data;}\n";
    fs::create_directories(output);
    for (unsigned n = 0; n < parts.size(); ++n) {
        writeSource(output / ("part" + std::to_string(n) + ".cpp"), parts[n]);
    }
    writeSource(output / "image.cpp", image);
    writeSource(output / "fused.hpp", header);
    writeSource(output / "fused.cpp", source);
}
} // namespace
} // namespace x3fl::story::aot

int main(int argc, char** argv) try {
    const auto parts = argc >= 4 ? std::stoul(argv[3]) : 0;
    if (!parts || parts > 1024) {
        throw std::invalid_argument("usage: x3fl_storyc ASSETS OUTPUT PARTS [MORE_ASSETS...]");
    }
    std::vector<std::filesystem::path> roots{argv[1]};
    for (int i = 4; i < argc; ++i) {
        roots.emplace_back(argv[i]);
    }
    x3fl::story::aot::compile(roots, argv[2], static_cast<unsigned>(parts));
} catch (const std::exception& e) {
    std::cerr << "x3fl_storyc: " << e.what() << '\n';
    return 1;
}
