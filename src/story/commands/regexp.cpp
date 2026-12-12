#include "regexp.hpp"

#include "story/native/native_commands.hpp"

#include <algorithm>

namespace x3fl::story {
namespace {

using View = std::string_view;
using Byte = std::uint8_t;
using Code = std::vector<Byte>;

enum Node : Byte {
    End,
    BeginLine,
    EndLine,
    Any,
    OneOf,
    Except,
    Branch,
    Back,
    Exact,
    Nothing,
    Star,
    Plus,
    Open = 20,
    Close = 30
};

enum Flag { Width = 1, Simple = 2, StartsRepeat = 4 };

constexpr auto kMissing = View::npos;

View cstring(View s) {
    return s.substr(0, s.find('\0'));
}

bool quantifier(char c) {
    return c == '*' || c == '+' || c == '?';
}

View operand(const Code& code, std::size_t pc) {
    return reinterpret_cast<const char*>(code.data() + pc + 3);
}

// ERegexp_NextNode. Linux 0x080d62d0 | Windows 0x005044e0
std::size_t nextNode(const Code& code, std::size_t pc) {
    const unsigned distance = (unsigned(code[pc + 1]) << 8) | code[pc + 2];
    if (!distance) {
        return kMissing;
    }
    return code[pc] == Back ? pc - distance : pc + distance;
}

struct InvalidExpression {};

struct Fragment {
    std::size_t start;
    unsigned flags;
};

} // namespace

class RegexpCompiler {
public:
    explicit RegexpCompiler(View input) : input_(cstring(input)) {}

    Regexp build();

private:
    char peek(std::size_t ahead = 0) const {
        return ahead < input_.size() - pos_ ? input_[pos_ + ahead] : 0;
    }

    void append(Byte b) {
        if (code_.size() == 32766) {
            throw InvalidExpression{};
        }
        code_.push_back(b);
    }

    std::size_t emit(Byte op) {
        const auto start = code_.size();
        append(op);
        append(0);
        append(0);
        return start;
    }

    // ERegexp_InsertNode. Linux 0x080d5c40 | Windows 0x00503ea0
    void insert(Byte op, std::size_t pc) {
        if (code_.size() + 3 > 32766) {
            throw InvalidExpression{};
        }
        code_.insert(code_.begin() + pc, {op, 0, 0});
    }

    // ERegexp_PatchTail. Linux 0x080d5c90 | Windows 0x00503ef0
    void patch(std::size_t pc, std::size_t destination) {
        for (auto next = nextNode(code_, pc); next != kMissing; next = nextNode(code_, pc)) {
            pc = next;
        }
        const auto distance = code_[pc] == Back ? pc - destination : destination - pc;
        code_[pc + 1] = static_cast<Byte>(distance >> 8);
        code_[pc + 2] = static_cast<Byte>(distance);
    }

    Fragment expression(bool grouped);
    Fragment alternativesBranch();
    Fragment piece();
    Fragment atom();

    View input_;
    std::size_t pos_ = 0;
    Byte group_ = 1;
    Code code_{0x9c};
};

// ERegexp_Compile. Linux 0x080d4df0 | Windows 0x00503580
Regexp RegexpCompiler::build() {
    const auto root = expression(false);
    Regexp result;
    auto& code = result.code_ = std::move(code_);
    if (code[nextNode(code, root.start)] == End) {
        const auto first = root.start + 3;
        if (code[first] == Exact) {
            result.first_ = static_cast<char>(code[first + 3]);
        }
        result.anchored_ = code[first] == BeginLine;
        if (root.flags & StartsRepeat) {
            for (auto pc = first; pc != kMissing; pc = nextNode(code, pc)) {
                if (code[pc] == Exact && operand(code, pc).size() >= result.required_.size()) {
                    result.required_ = operand(code, pc);
                }
            }
        }
    }
    return result;
}

// ERegexp_CompileExpression. Linux 0x080d4fc0 | Windows 0x005036d0
Fragment RegexpCompiler::expression(bool grouped) {
    Byte capture = 0;
    std::size_t start = kMissing;
    if (grouped) {
        if (group_ >= 10) {
            throw InvalidExpression{};
        }
        capture = group_++;
        start = emit(Open + capture);
    }
    unsigned flags = Width;
    for (;;) {
        auto arm = alternativesBranch();
        if (start == kMissing) {
            start = arm.start;
        } else {
            patch(start, arm.start);
        }
        if (!(arm.flags & Width)) {
            flags &= ~Width;
        }
        flags |= arm.flags & StartsRepeat;
        if (peek() != '|') {
            break;
        }
        ++pos_;
    }
    const auto tail = emit(grouped ? Close + capture : End);
    patch(start, tail);
    // ERegexp_PatchOperandTail. Linux 0x080d5ce0 | Windows 0x00503f50
    for (auto pc = start; pc != kMissing; pc = nextNode(code_, pc)) {
        if (code_[pc] == Branch) {
            patch(pc + 3, tail);
        }
    }
    if (peek() != (grouped ? ')' : 0)) {
        throw InvalidExpression{};
    }
    if (grouped) {
        ++pos_;
    }
    return {start, flags};
}

// ERegexp_CompileBranch. Linux 0x080d51a0 | Windows 0x00503880
Fragment RegexpCompiler::alternativesBranch() {
    const auto start = emit(Branch);
    std::size_t prev = kMissing;
    unsigned flags = 0;
    while (peek() && peek() != '|' && peek() != ')') {
        auto current = piece();
        flags |= current.flags & Width;
        if (prev == kMissing) {
            flags |= current.flags & StartsRepeat;
        } else {
            patch(prev, current.start);
        }
        prev = current.start;
    }
    if (prev == kMissing) {
        emit(Nothing);
    }
    return {start, flags};
}

// ERegexp_CompilePiece. Linux in 0x080d51a0 | Windows 0x00503950
Fragment RegexpCompiler::piece() {
    auto result = atom();
    auto op = peek();
    if (!quantifier(op)) {
        return result;
    }
    if ((op != '?' && !(result.flags & Width)) || quantifier(peek(1))) {
        throw InvalidExpression{};
    }
    ++pos_;
    const auto atom = result.start;
    if (op != '?' && (result.flags & Simple)) {
        insert(op == '+' ? Plus : Star, atom);
    } else if (op == '+') {
        auto again = emit(Branch);
        patch(atom, again);
        patch(emit(Back), atom);
        patch(again, emit(Branch));
        patch(atom, emit(Nothing));
    } else {
        insert(Branch, atom);
        if (op == '*') {
            patch(atom + 3, emit(Back));
            patch(atom + 3, atom);
        }
        patch(atom, emit(Branch));
        auto done = emit(Nothing);
        patch(atom, done);
        if (op == '?') {
            patch(atom + 3, done);
        }
    }
    return {atom, op == '+' ? Width : StartsRepeat};
}

// ERegexp_CompileAtom. Linux in 0x080d51a0 | Windows 0x00503b60
Fragment RegexpCompiler::atom() {
    char token = input_[pos_++];
    switch (token) {
    case '^':
        return {emit(BeginLine), 0};
    case '$':
        return {emit(EndLine), 0};
    case '.':
        return {emit(Any), Width | Simple};
    case '(':
        return expression(true);
    case '+':
    case '*':
    case '?':
        throw InvalidExpression{};
    case '[': {
        bool negated = peek() == '^';
        if (negated) {
            ++pos_;
        }
        auto start = emit(negated ? Except : OneOf);
        if (peek() == ']' || peek() == '-') {
            append(input_[pos_++]);
        }
        while (peek() && peek() != ']') {
            if (peek() == '-' && peek(1) && peek(1) != ']') {
                unsigned first = static_cast<Byte>(input_[pos_ - 1]);
                unsigned last = static_cast<Byte>(peek(1));
                if (first > last) {
                    throw InvalidExpression{};
                }
                for (unsigned ch = first + 1; ch <= last; ++ch) {
                    append(static_cast<Byte>(ch));
                }
                pos_ += 2;
            } else {
                append(input_[pos_++]);
            }
        }
        if (peek() != ']') {
            throw InvalidExpression{};
        }
        ++pos_;
        append(0);
        return {start, Width | Simple};
    }
    case '\\': {
        if (!peek()) {
            throw InvalidExpression{};
        }
        auto start = emit(Exact);
        append(input_[pos_++]);
        append(0);
        return {start, Width | Simple};
    }
    default: {
        --pos_;
        auto stop = input_.find_first_of("^$.[()|?+*\\", pos_);
        if (stop == kMissing) {
            stop = input_.size();
        }
        auto length = stop - pos_;
        if (length > 1 && stop < input_.size() && quantifier(input_[stop])) {
            --length;
        }
        auto start = emit(Exact);
        for (std::size_t n = 0; n < length; ++n) {
            append(input_[pos_++]);
        }
        append(0);
        return {start, Width | (length == 1 ? Simple : 0u)};
    }
    }
}

// ERegexp_Compile. Linux 0x080d4df0 | Windows 0x00503580
std::optional<Regexp> Regexp::compile(View expression) {
    try {
        return RegexpCompiler(expression).build();
    } catch (const InvalidExpression&) {
        return {};
    }
}

class RegexpMatch {
public:
    RegexpMatch(Regexp& regexp, View input) : regexp_(regexp), input_(input) {}

    bool tryAt(std::size_t at);

private:
    struct Capture {
        std::size_t begin = kMissing;
        std::size_t end = kMissing;
    };

    using Captures = std::array<Capture, 10>;

    struct Choice {
        std::size_t pc;
        std::size_t minimum;
        std::size_t cursor;
        Captures captures;
    };

    bool run(std::size_t& cursor, Captures& captures) const;
    std::size_t repeat(std::size_t node, std::size_t cursor) const;

    Regexp& regexp_;
    View input_;
};

// ERegexp_RepeatSimple. Linux in 0x080d5eb0 | Windows 0x00504400
std::size_t RegexpMatch::repeat(std::size_t node, std::size_t cursor) const {
    const auto& code = regexp_.code_;
    if (code[node] == Any) {
        return input_.size();
    }
    auto chars = operand(code, node);
    while (cursor < input_.size()) {
        if (code[node] == Exact) {
            if (input_[cursor] != chars.front()) {
                break;
            }
        } else if ((chars.find(input_[cursor]) != kMissing) == (code[node] == Except)) {
            break;
        }
        ++cursor;
    }
    return cursor;
}

// ERegexp_Match. Linux 0x080d5eb0 | Windows 0x00504140
bool RegexpMatch::run(std::size_t& cursor, Captures& captures) const {
    const auto& code = regexp_.code_;
    std::size_t pc = 1;
    // The native recursion saves the input cursor at each alternative. Use a heap
    // stack so long successful repetitions do not consume a C++ call frame per byte.
    std::vector<Choice> alternatives;
    for (;;) {
        auto next = nextNode(code, pc);
        Byte op = code[pc];
        bool matched = true;
        switch (op) {
        case End:
            return true;
        case BeginLine:
            matched = cursor == 0;
            break;
        case EndLine:
            matched = cursor == input_.size();
            break;

        case Any:
            matched = cursor < input_.size();
            if (matched) {
                ++cursor;
            }
            break;

        case Exact: {
            auto text = operand(code, pc);
            matched = input_.substr(cursor).starts_with(text);
            if (matched) {
                cursor += text.size();
            }
            break;
        }

        case OneOf:
        case Except:
            matched = cursor < input_.size() &&
                      ((operand(code, pc).find(input_[cursor]) != kMissing) == (op == OneOf));
            if (matched) {
                ++cursor;
            }
            break;

        case Branch:
            if (code[next] == Branch) {
                alternatives.push_back({next, cursor, cursor, captures});
            }
            next = pc + 3;
            break;

        case Nothing:
        case Back:
            break;

        case Star:
        case Plus: {
            const auto minimum = cursor + (op == Plus);
            auto maximum = repeat(pc + 3, cursor);
            if (maximum < minimum) {
                matched = false;
                break;
            }
            if (maximum > minimum) {
                alternatives.push_back({next, minimum, maximum - 1, captures});
            }
            cursor = maximum;
            break;
        }

        default:
            if (op > Open && op < Open + 10) {
                captures[op - Open].begin = cursor;
            } else if (op > Close && op < Close + 10) {
                captures[op - Close].end = cursor;
            } else {
                throw StoryFormatError("invalid compiled regexp opcode");
            }
        }
        if (matched) {
            pc = next;
            continue;
        }
        if (alternatives.empty()) {
            return false;
        }
        auto& retry = alternatives.back();
        pc = retry.pc;
        cursor = retry.cursor;
        captures = retry.captures;
        if (retry.cursor == retry.minimum) {
            alternatives.pop_back();
        } else {
            --retry.cursor;
        }
    }
}

// ERegexp_TryMatch. Linux 0x080d5e50 | Windows 0x00504070
bool RegexpMatch::tryAt(std::size_t at) {
    Captures captures{};
    std::size_t cursor = at;
    bool matched = run(cursor, captures);
    for (auto& old : regexp_.captures_) {
        old.clear();
    }
    if (!matched) {
        return false;
    }
    captures[0] = {at, cursor};
    for (std::size_t i = 0; i < captures.size(); ++i) {
        auto [first, last] = captures[i];
        if (first != kMissing && last != kMissing) {
            regexp_.captures_[i] = input_.substr(first, last - first);
        }
    }
    regexp_.matchEnd_ = cursor;
    return true;
}

// ERegexp_Execute. Linux 0x080d5d10 | Windows 0x00503f70
bool Regexp::execute(View subject) {
    subject = cstring(subject);
    // ORIGINAL_BEHAVIOR: A failed fast substring/first-byte check preserves the previous captures.
    if (!required_.empty() && subject.find(required_) == kMissing) {
        return false;
    }
    RegexpMatch match(*this, subject);
    if (anchored_) {
        return match.tryAt(0);
    }
    if (first_) {
        for (auto at = subject.find(first_); at != kMissing; at = subject.find(first_, at + 1)) {
            if (match.tryAt(at)) {
                return true;
            }
        }
    } else {
        for (std::size_t at = 0; at <= subject.size(); ++at) {
            if (match.tryAt(at)) {
                return true;
            }
        }
    }
    return false;
}

// SB_MeasureRegexReplacement. Linux 0x080ab460 | Windows 0x004c3d20
std::size_t Regexp::measureReplacement(View replacement) const {
    replacement = cstring(replacement);
    std::size_t size = 0;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        if (replacement[i] == '&') {
            size += std::max<std::size_t>(1, captures_[0].size());
        } else if (replacement[i] == '\\' && i + 1 < replacement.size() && replacement[i + 1] >= '0' &&
                   replacement[i + 1] <= '9') {
            // ORIGINAL_BEHAVIOR: The measuring pass reserves at least two bytes for a backreference.
            size += std::max<std::size_t>(2, captures_[replacement[++i] - '0'].size());
        } else {
            ++size;
        }
    }
    return size;
}

// ERegexp_Substitute. Linux 0x080d6300 | Windows 0x00504510
std::string Regexp::substitute(View replacement) const {
    replacement = cstring(replacement);
    std::string result;
    for (std::size_t i = 0; i < replacement.size(); ++i) {
        char ch = replacement[i];
        if (ch == '&') {
            result += captures_[0];
            continue;
        }
        if (ch == '\\' && i + 1 < replacement.size()) {
            char quoted = replacement[i + 1];
            if (quoted >= '0' && quoted <= '9') {
                result += captures_[quoted - '0'];
                ++i;
                continue;
            }
            if (quoted == '&' || quoted == '\\') {
                ch = quoted;
                ++i;
            }
        }
        result += ch;
    }
    return result;
}

// SE_RegSubGlobal in SE_DispatchNativeCommand. Linux 0x080b5960 | Windows 0x004c89e0
std::string Regexp::substituteGlobal(View subject, View replacement) {
    subject = cstring(subject);
    std::size_t size = 0;
    auto suffix = subject;
    while (execute(suffix)) {
        if (!matchEnd_) {
            throw StoryFormatError("zero-length SE_RegSubGlobal match cannot advance");
        }
        size += measureReplacement(replacement);
        suffix.remove_prefix(matchEnd_);
    }
    auto buffer = temporaryText(size + 1);
    std::string result;
    while (execute(subject)) {
        // ORIGINAL_BEHAVIOR: Only replacements are emitted. Each suffix is a new subject for '^'.
        // ORIGINAL_DEVIATION: A zero-length match at the start stalls the retail
        // loop on that suffix. Raise a Story format error.
        if (!matchEnd_) {
            throw StoryFormatError("zero-length SE_RegSubGlobal match cannot advance");
        }
        result += substitute(replacement);
        subject.remove_prefix(matchEnd_);
    }
    return result;
}

// SE_DispatchNativeCommand. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> RegexpRegistry::dispatch(const Program& p, std::uint16_t command,
                                                     std::span<const Value> args) {
    if (command < SE_RegComp || command > SE_RegFree) {
        return {};
    }
    auto string = [&](std::size_t i) { return i < args.size() ? stringValue(p, args[i]) : std::nullopt; };
    Value result = std::int32_t(0);
    if (command == SE_RegComp) {
        if (auto pattern = string(0)) {
            if (auto regexp = Regexp::compile(*pattern)) {
                result = programs_.allocateKey(std::move(*regexp));
            }
        }
    } else {
        auto key = args.empty() ? std::nullopt : args[0].getIf<std::int32_t>();
        auto* regexp = key ? programs_.find(*key) : nullptr;
        auto text = string(1);
        switch (command) {
        case SE_RegExec:
            result = std::int32_t(regexp && text && regexp->execute(*text));
            break;
        case SE_RegSub:
            if (regexp && text) {
                auto buffer = temporaryText(regexp->measureReplacement(*text) + 1);
                result = makeString(regexp->substitute(*text));
            } else {
                result = std::string{};
            }
            break;
        case SE_RegSubGlobal: {
            auto replacement = string(2);
            result =
                regexp && text && replacement ? regexp->substituteGlobal(*text, *replacement) : std::string{};
            break;
        }
        case SE_RegFree:
            if (regexp) {
                programs_.remove(*key);
            }
            break;
        }
    }
    return nativeReturn(std::move(result));
}

} // namespace x3fl::story
