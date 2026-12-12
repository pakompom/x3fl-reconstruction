#include "string_commands.hpp"

#include "engine3d/fixed_math.hpp"
#include "story/native/native_commands.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <ctime>

namespace x3fl::story {
namespace {

using Int = std::int32_t;
using View = std::string_view;

bool continuation(char ch) {
    return (static_cast<unsigned char>(ch) & 0xc0) == 0x80;
}

// X_CountVisibleUTF8Chars. Linux 0x080cc890 | Windows inlined in 0x004c89e0
Int countVisible(View text) {
    Int count = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
        // ORIGINAL_BEHAVIOR: The escape byte and its following color byte count as no visible character.
        if (text[i] == '\x1b') {
            // ORIGINAL_DEVIATION: A trailing escape can make retail read past the terminator.
            // Stop at the end of the string.
            ++i;
        } else if (!continuation(text[i])) {
            ++count;
        }
    }
    return count;
}

// X_AdvanceToUTF8Boundary, X_PreviousUTF8Boundary. Linux 0x080cc8e0, 0x080cc920 | Windows 0x0050bfb0, in 0x004c89e0
Int boundary(View text, Int offset, bool forward) {
    // ORIGINAL_DEVIATION: Moving backward from a nonzero offset in an empty string can
    // make retail scan before the string. Return zero for an empty string.
    std::size_t pos = std::min<std::size_t>(static_cast<std::uint32_t>(offset), text.size());
    if (forward && pos < text.size()) {
        while (++pos < text.size() && continuation(text[pos])) {
        }
    } else if (!forward && pos) {
        do {
            --pos;
        } while (pos && continuation(text[pos]));
    }
    return static_cast<Int>(pos);
}

std::optional<unsigned> hexValue(View text, std::size_t pos, std::size_t count) {
    if (pos > text.size() || count > text.size() - pos) {
        return {};
    }
    const char* first = text.data() + pos;
    unsigned code;
    const auto [end, error] = std::from_chars(first, first + count, code, 16);
    if (error != std::errc{} || end != first + count) {
        return {};
    }
    return code;
}

// ORIGINAL_BUG: The %u escape encodes each 16-bit surrogate separately.
void appendCodeUnit(std::string& output, unsigned code) {
    if (code < 0x80) {
        output.push_back(static_cast<char>(code));
    } else {
        if (code >= 0x800) {
            output.push_back(static_cast<char>(0xe0 | (code >> 12)));
            output.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3f)));
        } else {
            output.push_back(static_cast<char>(0xc0 | (code >> 6)));
        }
        output.push_back(static_cast<char>(0x80 | (code & 0x3f)));
    }
}

// SB_EncodeXMLString and SB_EscapeXMLText. Linux 0x080aab80, 0x080aafd0 | Windows 0x004c3580, 0x004c3930
std::string escapeXML(View text, bool encode) {
    std::string output;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto ch = static_cast<unsigned char>(text[i]);
        if (encode && text.substr(i).starts_with("%u")) {
            if (auto code = hexValue(text, i + 2, 4)) {
                // ORIGINAL_BUG: This path writes the decoded character verbatim, even XML metacharacters.
                appendCodeUnit(output, *code);
                i += 5;
                continue;
            }
        }
        constexpr View entities[] = {"&quot;", "&amp;", "&lt;", "&gt;"};
        constexpr View escaped = "\"&<>";
        if (auto entity = escaped.find(static_cast<char>(ch)); entity != View::npos) {
            output += entities[entity];
        } else if (encode && (ch < 32 || ch > 127)) {
            output += "&#";
            if (ch < 10) {
                output += '0';
            }
            output += std::to_string(ch);
            output += ';';
        } else {
            output.push_back(static_cast<char>(ch));
        }
    }
    return output;
}

// SB_URLDecode and SB_URLDecodeToUTF8. Linux 0x080ab0c0, 0x080ab1d0 | Windows 0x004c3a00, 0x004c3ae0
std::string decodeQuery(View text, bool utf8) {
    std::string output;
    for (std::size_t i = 0; i < text.size(); ++i) {
        unsigned code = static_cast<unsigned char>(text[i]);
        if (code == '+') {
            code = ' ';
        } else if (code == '%') {
            auto wide = utf8 && text.substr(i).starts_with("%u") ? hexValue(text, i + 2, 4) : std::nullopt;
            if (wide) {
                code = *wide;
                i += 5;
            } else if (auto byte = hexValue(text, i + 1, 2)) {
                code = *byte;
                i += 2;
            } else if (text.substr(i).starts_with("%%")) {
                ++i;
            }
        }
        if (!code) {
            // ORIGINAL_BEHAVIOR: The command copies a C string, so a decoded NUL ends the result.
            break;
        }
        if (utf8) {
            appendCodeUnit(output, code);
        } else {
            output.push_back(static_cast<char>(code));
        }
    }
    return output;
}

// SE_StringSplit and SE_StringSubst. Linux 0x080b5960 | Windows 0x004c89e0
Value splitOrSubstitute(View text, View separator, std::optional<View> replacement) {
    // ORIGINAL_DEVIATION: Retail stalls on an empty delimiter. Reject it with a Story format error.
    if (separator.empty()) {
        throw StoryFormatError("empty delimiter in story string operation");
    }
    ArrayRef parts = replacement ? nullptr : makeArray();
    std::string joined;
    for (;;) {
        auto end = text.find(separator);
        auto part = text.substr(0, end);
        if (parts) {
            parts->elements.emplace_back(std::string(part));
        } else {
            joined += part;
        }
        if (end == View::npos) {
            break;
        }
        if (replacement) {
            joined += *replacement;
        }
        text.remove_prefix(end + separator.size());
    }
    return parts ? Value(std::move(parts)) : makeString(std::move(joined));
}

// SE_CTime and SE_TimeString. Linux 0x080b5960 | Windows 0x004c89e0
std::time_t explicitEpoch(Int value) {
    // ORIGINAL_BEHAVIOR: [port] Windows clears the high word before calling the
    // 64-bit CRT. Linux interprets the same Story word as signed time_t.
#ifdef _WIN32
    return static_cast<std::uint32_t>(value);
#else
    return value;
#endif
}

std::string timestamp(std::time_t value, std::optional<View> format) {
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &value)) {
        return {};
    }
#else
    if (!localtime_r(&value, &local)) {
        return {};
    }
#endif
    char buffer[50]{};
    if (format) {
        // ORIGINAL_DEVIATION: Retail ignores strftime failure and terminates byte 49.
        // Return an empty string when the formatted timestamp does not fit.
        if (!std::strftime(buffer, sizeof(buffer) - 1, std::string(*format).c_str(), &local)) {
            return {};
        }
    } else {
        // ctime uses the C-locale day and month names even when strftime has another locale.
#ifdef _WIN32
        if (asctime_s(buffer, sizeof(buffer), &local)) {
            return {};
        }
#else
        if (!asctime_r(&local, buffer)) {
            return {};
        }
#endif
        if (auto newline = std::string_view(buffer).find('\n'); newline != View::npos) {
            buffer[newline] = 0;
        }
    }
    return buffer;
}

} // namespace

// SE_strcmp and SE_stricmp. Linux 0x080b5960 | Windows 0x004c89e0
std::int32_t compareStoryStrings(std::string_view a, std::string_view b, bool foldCase) {
    const auto size = std::max(a.size(), b.size());
    for (std::size_t i = 0; i < size; ++i) {
        int x = i < a.size() ? static_cast<unsigned char>(a[i]) : 0;
        int y = i < b.size() ? static_cast<unsigned char>(b[i]) : 0;
        if (foldCase) {
            x = std::tolower(x);
            y = std::tolower(y);
        }
        if (x == y) {
            continue;
        }
#ifdef _WIN32
        if (!foldCase) {
            // ORIGINAL_BEHAVIOR: [port] Windows reduces strcmp to its sign. Linux returns the CRT result.
            return x < y ? -1 : 1;
        }
#endif
        return x - y;
    }
    return 0;
}

// SE_DispatchNativeCommand, text and conversion arms. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> dispatchStringCommand(const Program& p, std::uint16_t command,
                                                  std::span<const Value> args) {
    const Value missing = Int{0};
    auto arg = [&](std::size_t i) -> const Value& { return i < args.size() ? args[i] : missing; };
    auto string = [&](std::size_t i) { return stringValue(p, arg(i)); };
    const auto source = string(0);
    const auto text = source.value_or("");
    switch (command) {
    case SE_StringLen:
        return nativeReturn(Int(text.size()));
    case SE_StringNumChars:
        return nativeReturn(countVisible(text));
    case SE_StringNextCharPos:
    case SE_StringPrevCharPos:
        return nativeReturn(boundary(text, nativeInteger(args, 1), command == SE_StringNextCharPos));

    case SE_StringReadChar: {
        const auto i = nativeInteger(args, 1);
        return nativeReturn(i >= 0 && std::size_t(i) < text.size() ? Int(static_cast<unsigned char>(text[i]))
                                                                   : 0);
    }

    case SE_StringWriteChar: {
        auto buffer = temporaryText(text.size() + 1);
        std::string changed(text);
        // ORIGINAL_DEVIATION: Retail reads a missing character cell with one argument and a missing
        // offset cell with two. Reject both calls with a Story format error.
        if (args.size() < 3) {
            throw StoryFormatError("missing character or offset in SE_StringWriteChar");
        }
        const auto pos = nativeInteger(args, 2);
        if (pos >= 0 && std::size_t(pos) < changed.size()) {
            if (char ch = static_cast<char>(nativeInteger(args, 1))) {
                changed[pos] = ch;
            } else {
                changed.resize(pos);
            }
        }
        return nativeReturn(makeString(std::move(changed)));
    }

    case SE_StringStr:
    case SE_StringChr:
    case SE_StringRChr: {
        const auto offset =
            args.size() < 3 || command == SE_StringRChr ? 0u : std::uint32_t(nativeInteger(args, 2));
        std::size_t found = View::npos;
        if (source && (args.size() < 3 || command == SE_StringRChr || offset < text.size())) {
            if (command == SE_StringStr) {
                if (auto needle = string(1)) {
                    found = text.find(*needle, offset);
                }
            } else if (char ch = static_cast<char>(nativeInteger(args, 1))) {
                found = command == SE_StringRChr ? text.rfind(ch) : text.find(ch, offset);
            } else {
                found = text.size(); // strchr matches the terminator.
            }
        }
        return nativeReturn(found == View::npos ? -1 : static_cast<Int>(found));
    }

    case SE_StringSub: {
        const std::size_t pos = std::uint32_t(nativeInteger(args, 1));
        const std::size_t length = std::uint32_t(nativeInteger(args, 2));
        if (pos >= text.size()) {
            return nativeReturn(std::string{});
        }
        auto end = args.size() < 3 ? text.size() : pos + std::min(length, text.size() - pos);
        // ORIGINAL_BEHAVIOR: Only the end of a nonempty substring advances to a UTF-8 boundary.
        while (length && end < text.size() && continuation(text[end])) {
            ++end;
        }
        return nativeReturn(std::string(text.substr(pos, end - pos)));
    }

    case SE_StringToInt:
    case SE_ToInt:
        if (source) {
            return nativeReturn(Int(std::clamp<long long>(
                std::strtoll(std::string(text).c_str(), nullptr, 10), INT32_MIN, INT32_MAX)));
        }
        if (auto* d = arg(0).getIf<double>(); command == SE_ToInt && d) {
            return nativeReturn(engine3d::truncateToWord(*d));
        }
        // ORIGINAL_BUG: ToInt(integer) returns zero. StringToInt also rejects doubles.
        break;

    case SE_StringSplit:
        return nativeReturn(splitOrSubstitute(text, string(1).value_or(""), {}));

    case SE_StringSubst: {
        auto needle = string(1);
        auto repl = string(2);
        if (source && needle && repl && text.find(*needle) != View::npos) {
            const auto n = std::uint32_t(text.size());
            const auto bound = std::bit_cast<Int>(n * std::uint32_t(repl->size() - needle->size() + 1));
            auto buffer = temporaryText(std::uint32_t(std::max(bound, std::bit_cast<Int>(n))) + 1u);
            return nativeReturn(splitOrSubstitute(text, *needle, *repl));
        }
        // ORIGINAL_BEHAVIOR: A miss copies the original cell. SE_GetExprType can
        // distinguish a static string returned here from a newly allocated match.
        return nativeReturn(copyValue(arg(0)));
    }

    case SE_strcmp:
    case SE_stricmp:
        if (!source) {
            return nativeReturn(Int{-2});
        }
        if (auto other = string(1)) {
            return nativeReturn(compareStoryStrings(text, *other, command == SE_stricmp));
        }
        return nativeReturn(2);

    case SE_CTime:
        return nativeReturn(
            timestamp(args.empty() ? std::time(nullptr) : explicitEpoch(nativeInteger(args, 0)), {}));
    case SE_TimeString:
        return nativeReturn(
            timestamp(args.size() == 1 ? std::time(nullptr) : explicitEpoch(nativeInteger(args, 1)), text));
    case SE_Time:
        return nativeReturn(static_cast<Int>(std::time(nullptr)));

    case SE_StringXMLEncode:
    case SE_StringXMLEscape: {
        auto encoded = escapeXML(text, command == SE_StringXMLEncode);
        auto buffer = temporaryText(encoded.size() + 1);
        // ORIGINAL_BEHAVIOR: %u0000 ends the returned C string, but the encoder
        // still measures and writes the suffix into the temporary buffer.
        if (auto end = encoded.find('\0'); end != encoded.npos) {
            encoded.resize(end);
        }
        return nativeReturn(makeString(std::move(encoded)));
    }

    case SE_StringXMLQueryDecode:
    case SE_StringXMLQueryToUTF8: {
        auto buffer = temporaryText((command == SE_StringXMLQueryToUTF8 ? 2 : 1) * text.size() + 1);
        return nativeReturn(makeString(decodeQuery(text, command == SE_StringXMLQueryToUTF8)));
    }

    case SE_StringMul: {
        // ORIGINAL_BEHAVIOR: This command XORs bytes in [first,last).
        const auto first = nativeInteger(args, 1);
        const auto last = nativeInteger(args, 2);
        if (args.size() == 3 && last > first) {
            if (first < 0 || std::size_t(last) > text.size() + 1) {
                throw StoryFormatError("SE_StringMul offsets outside string storage");
            }
            Int checksum = 0;
            for (auto ch : text.substr(first, last - first)) {
                checksum ^= static_cast<unsigned char>(ch);
            }
            return nativeReturn(checksum);
        }
        break;
    }

    default:
        return {};
    }
    return nativeReturn();
}

} // namespace x3fl::story
