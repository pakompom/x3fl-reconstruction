#include "asset_commands.hpp"

#include "game/profile.hpp"
#include "story/native/native_commands.hpp"
#include "string_commands.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstdio>
#include <limits>
#include <set>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace x3::story {
namespace {

using Int = std::int32_t;

#ifndef _WIN32
std::string launchCommandLine;
#endif

struct Field {
    int width = -1;
    int precision = -1;
    bool alternate = false;
    bool left = false;
    bool zero = false;
    bool plus = false;
    bool space = false;
    char size = 0;
};

int decimalField(std::string_view format, std::size_t& cursor) {
    int result = 0;
    while (cursor < format.size() && format[cursor] >= '0' && format[cursor] <= '9') {
        const int digit = format[cursor++] - '0';
        if (result > (INT32_MAX - digit) / 10) {
            throw StoryFormatError("story format field is too large");
        }
        result = result * 10 + digit;
    }
    return result;
}

// Linux 0x080ab680 | Windows 0x004c4010
std::string floatingField(char letter, const Field& field, const Value* value) {
    const auto* number = value ? value->getIf<double>() : nullptr;
    // ORIGINAL_BEHAVIOR: Only '#', '-' and bounded width/precision reach the C runtime.
    // An integer argument formats as 0.0. The VM requires a double tag for this conversion.
    std::string spec = "%";
    if (field.alternate) {
        spec += '#';
    }
    if (field.width >= 0) {
        if (field.left) {
            spec += '-';
        }
        spec += std::to_string(std::min(20, field.width));
    }
    if (field.precision >= 0) {
        spec += "." + std::to_string(std::min(20, field.precision));
    }
    spec += letter;
    const auto d = number ? *number : 0.0;
    int length = std::snprintf(nullptr, 0, spec.c_str(), d);
    if (length < 0) {
        throw StoryFormatError("cannot format story floating-point value");
    }
    std::string out(static_cast<std::size_t>(length), '\0');
    std::snprintf(out.data(), out.size() + 1, spec.c_str(), d);
    return out;
}

// Linux 0x080ab8f0 (in SB_FormatString) | Windows 0x004c3dc0 (SB_FormatInteger)
std::string integerField(char letter, const Field& field, Int value) {
    const bool signedDecimal = letter == 'd' || letter == 'i';
    std::uint32_t magnitude = static_cast<std::uint32_t>(value);
    if (field.size == 'h') {
        const auto low = static_cast<std::uint16_t>(value);
        value = signedDecimal ? static_cast<Int>(std::bit_cast<std::int16_t>(low)) : low;
        magnitude = static_cast<std::uint32_t>(value);
    }
    if (signedDecimal && value < 0) {
        magnitude = 0u - magnitude;
    }
    const auto base = letter == 'o' ? 8 : (letter == 'x' || letter == 'X') ? 16 : 10;
    char buffer[32];
    const auto conv = std::to_chars(buffer, buffer + sizeof buffer, magnitude, base);
    std::string digits(buffer, conv.ptr);
    if (letter == 'X') {
        for (char& ch : digits) {
            if (ch >= 'a' && ch <= 'f') {
                ch -= ('a' - 'A');
            }
        }
    }
    const int precision = std::min(20, field.precision);
    if (precision > static_cast<int>(digits.size())) {
        digits.insert(0, static_cast<std::size_t>(precision) - digits.size(), '0');
    }

    std::string prefix;
    if (signedDecimal) {
        if (value < 0) {
            prefix = "-";
        } else if (field.plus) {
            prefix = "+";
        } else if (field.space) {
            prefix = " ";
        }
    }
    // ORIGINAL_BEHAVIOR: Alternate octal/hex prefix zero too; even uppercase hex uses lowercase 'x'.
    if (field.alternate && base == 8) {
        prefix += '0';
    }
    if (field.alternate && base == 16) {
        prefix += "0x";
    }
    const auto width = std::clamp(field.width, 0, 20);
    const auto padding =
        static_cast<std::size_t>(std::max(0, width - static_cast<int>(digits.size() + prefix.size())));
    if (field.left) {
        return prefix + digits + std::string(padding, ' ');
    }
    if (field.zero) {
        return prefix + std::string(padding, '0') + digits;
    }
    return std::string(padding, ' ') + prefix + digits;
}

// Linux 0x080b8ff8 | Windows 0x004cab28 (SE_ReadFile)
Value readAsset(const vfs::AssetStore& assets, int language, std::string_view path, bool user,
                std::uint8_t replaceNull, const std::filesystem::path* userDirectory) {
    // ORIGINAL_BEHAVIOR: PCK precedes an explicitly requested extension. The final dot
    // anywhere in the path marks the extension.
    const auto dot = path.rfind('.');
    auto stem = path.substr(0, dot);
    auto extensions = dot == path.npos ? std::string("pck txt") : "pck " + std::string(path.substr(dot + 1));
    if (user && !userDirectory) {
        throw StoryFormatError("SE_ReadFile requires the user directory");
    }
    auto bytes = assets.readPreferred(stem, extensions, language, user ? userDirectory : nullptr);
    if (!bytes) {
        return Int{0};
    }
    if (replaceNull) {
        std::replace(bytes->begin(), bytes->end(), std::uint8_t{0}, replaceNull);
    }
    auto end = std::find(bytes->begin(), bytes->end(), 0);
    return std::string(bytes->begin(), end);
}

// Linux 0x0809e250 | Windows 0x004b9360 (file selection in SB_LoadLocation)
Program loadConfig(const vfs::AssetStore& assets, int language) {
    auto object = assets.readPreferred(storyPath("x3config"), "obj", language);
    if (!object) {
        throw StoryFormatError("cannot open " + storyPath("x3config.obj"));
    }
    return Program::load(*object, "x3config", configurationNativeGroups());
}

} // namespace

#ifndef _WIN32
// POSIX supplies argv after shell parsing. Quote it for scripts that read the Windows command line.
void setLaunchArguments(std::span<const char* const> argv) {
    launchCommandLine.clear();
    for (std::string_view arg : argv) {
        if (!launchCommandLine.empty()) {
            launchCommandLine += ' ';
        }
        if (!arg.empty() && arg.find_first_of(" \t\"") == arg.npos) {
            launchCommandLine += arg;
            continue;
        }
        launchCommandLine += '"';
        std::size_t slashes = 0;
        for (char ch : arg) {
            if (ch == '"') {
                launchCommandLine.append(slashes + 1, '\\');
            }
            launchCommandLine += ch;
            slashes = ch == '\\' ? slashes + 1 : 0;
        }
        launchCommandLine.append(slashes, '\\');
        launchCommandLine += '"';
    }
}
#endif

// Linux 0x080ca840 | Windows 0x0050a380 (configuration language in X_InitGeneral)
int gameLanguage(const vfs::AssetStore& assets) {
    int language = 44;
    auto bytes = assets.readPreferred(gamePath("lang"), "dat", language, &assets.rootPath());
    if (bytes) {
        const std::string text(bytes->begin(), bytes->end());
        int parsed;
        if (std::sscanf(text.c_str(), "%d", &parsed) == 1) {
            language = parsed;
        }
    }
    return language == 1 ? 44 : language;
}

// SV_FormatValue. Linux 0x080b0670 | Windows 0x004c69a0
static Value formattedValue(const Program& program, const Value& value, int depth, int limit) {
    // ORIGINAL_BEHAVIOR: %a requests unlimited depth. A bounded debug dump can render a cycle
    // repeatedly until it reaches the requested depth.
    // ORIGINAL_DEVIATION: Retail recurses through cycles during unbounded formatting.
    // Detect them and raise a Story format error.
    const bool checkCycles = depth == INT32_MAX;
    std::set<const void*> active;
    const auto render = [&](auto&& self, const Value& item, int levels) -> Value {
        std::vector<Value> children;
        std::string out;
        std::size_t bufferSize = 0;
        auto appendChild = [&](const Value& child) {
            children.push_back(self(self, child, levels - 1));
            out += *stringValue(program, children.back());
        };
        if (auto n = item.getIf<Int>()) {
            out = std::to_string(*n);
        } else if (item.is<double>()) {
            out = floatingField('g', {}, &item);
        } else if (auto text = stringValue(program, item)) {
            const char quote = item.is<PoolString>() ? '\'' : '"';
            out += quote;
            out += *text;
            out += quote;
        } else if (auto address = item.getIf<ReturnAddress>()) {
            char pc[16];
            std::snprintf(pc, sizeof pc, "[%06x]", address->pc);
            out = pc;
            if (address->pc) {
                auto loc = program.symbolAt(address->pc);
                if (loc.classId) {
                    out += std::to_string(loc.classId) + ".";
                }
                out += program.stringAt(loc.symbol ? loc.symbol->name : 0);
                out += "()";
                bufferSize = out.size() + 2;
            }
        } else if (auto object = item.getIf<ObjectRef>()) {
            if (object->target) {
                out = "<object " + std::to_string(object->target->id) + ">";
                bufferSize = 101;
            } else {
                out = "<object null>";
            }
        } else if (auto* boxed = item.getIf<BoxedWord>()) {
            auto bits = (std::uint64_t(boxed->high) << 32) | boxed->word;
            out = std::to_string(std::bit_cast<std::int64_t>(bits));
            bufferSize = 101;
        } else if (auto array = item.getIf<ArrayRef>()) {
            if (!*array)
                out = "NULLa";
            else if ((*array)->elements.empty())
                out = "{}";
            else if (levels <= 0 || limit <= 0)
                out = "{...}";
            else {
                if (checkCycles && !active.insert(array->get()).second)
                    throw StoryFormatError("cycle in story value formatting");
                const auto& elements = (*array)->elements;
                out += '{';
                const auto count = std::min(elements.size(), std::size_t(limit));
                for (std::size_t i = 0; i < count; ++i) {
                    if (i)
                        out += ',';
                    if (elements.deferred())
                        out += '0';
                    else
                        appendChild(elements[i]);
                }
                if (count < elements.size())
                    out += ",...";
                out += '}';
                if (checkCycles)
                    active.erase(array->get());
            }
        } else if (auto table = item.getIf<TableRef>()) {
            const auto count = *table ? (*table)->size() : 0;
            // ORIGINAL_BEHAVIOR: A zero limit yields [] for a populated table, but {...} for an array.
            if (!count || !limit)
                out = "[]";
            else if (levels <= 0 || limit < 0)
                out = "[...]";
            else {
                if (checkCycles && !active.insert(table->get()).second)
                    throw StoryFormatError("cycle in story value formatting");
                out += '[';
                const Value* key = nullptr;
                for (std::size_t i = 0; i < std::min(count, std::size_t(limit)); ++i) {
                    key = (*table)->nextKey(program, key);
                    auto* entry = key ? (*table)->find(program, *key) : nullptr;
                    if (!entry)
                        throw StoryFormatError("unmatchable key in Story table formatting");
                    if (i)
                        out += ',';
                    appendChild(*key);
                    out += ':';
                    appendChild(*entry);
                }
                if (count > std::size_t(limit))
                    out += ",...";
                out += ']';
                if (checkCycles)
                    active.erase(table->get());
            }
        } else {
            out = "<type " + std::to_string(unsigned(valueTag(item))) + ">";
            bufferSize = 101;
        }
        auto temporary = temporaryText(bufferSize ? bufferSize : out.size() + 1);
        children.clear();
        return makeString(std::move(out));
    };
    return render(render, value, depth);
}

std::string formatStoryValue(const Program& program, const Value& value, int depth, int limit) {
    auto result = formattedValue(program, value, depth, limit);
    return std::string(*stringValue(program, result));
}

// Operand reports in SV_Add and SV_IsEqual. Linux 0x080ae840, 0x080ae260 | Windows retail diagnostics compiled out
void reportValueError(std::string_view format, std::initializer_list<const Value*> operands) {
#ifndef _WIN32
    auto* vm = Runtime::active_;
    if (!vm) {
        return;
    }
    // The right operand is formatted first. Both owning strings survive until X_DebugReport returns.
    std::vector<Value> labels;
    labels.reserve(operands.size());
    for (auto i = operands.end(); i != operands.begin();) {
        labels.push_back(formattedValue(vm->program(), **--i, 1, 16));
    }
    if (!vm->report_) {
        return;
    }
    std::string message;
    for (auto i = labels.rbegin(); i != labels.rend(); ++i) {
        auto pos = format.find("%s");
        if (pos == format.npos) {
            break;
        }
        message.append(format.substr(0, pos));
        message.append(*stringValue(vm->program(), *i));
        format.remove_prefix(pos + 2);
    }
    message.append(format);
    vm->report_(message);
#else
    (void)format;
    (void)operands;
#endif
}

// Linux 0x080ab8f0 | Windows 0x004c4150
static std::string formatAssetString(const Program& program, std::string_view format,
                                     std::span<const Value> values, std::size_t deferredZeros) {
    format = format.substr(0, format.find('\0'));
    std::string out;
    std::size_t cursor = 0;
    std::size_t nextArgument = 0;
    const Value zero = Int{0};
    const auto take = [&](std::size_t n) -> const Value* {
        if (n < deferredZeros) {
            return &zero;
        }
        return n < values.size() ? &values[n] : nullptr;
    };
    while (cursor < format.size()) {
        char ch = format[cursor++];
        if (ch != '%') {
            out += ch;
            continue;
        }

        std::optional<unsigned> selected;
        // ORIGINAL_BEHAVIOR: %!N addresses one zero-based argument without advancing the sequential cursor.
        if (cursor + 1 < format.size() && format[cursor] == '!' && format[cursor + 1] >= '0' &&
            format[cursor + 1] <= '9') {
            selected = static_cast<unsigned>(format[cursor + 1] - '0');
            cursor += 2;
        }
        Field f;
        while (cursor < format.size() && std::string_view("#0+- ").find(format[cursor]) != format.npos) {
            switch (format[cursor++]) {
            case '#':
                f.alternate = true;
                break;
            case '0':
                f.zero = true;
                break;
            case '+':
                f.plus = true;
                break;
            case '-':
                f.left = true;
                break;
            case ' ':
                f.space = true;
                break;
            }
        }
        if (cursor < format.size() && format[cursor] == '*') {
            ++cursor;
            f.width = nativeInteger(values, nextArgument++);
            if (f.width < 0) {
                f.left = true;
                f.width = f.width == INT32_MIN ? INT32_MAX : -f.width;
            }
        } else if (cursor < format.size() && format[cursor] >= '0' && format[cursor] <= '9') {
            f.width = decimalField(format, cursor);
        }
        if (cursor < format.size() && format[cursor] == '.') {
            ++cursor;
            if (cursor < format.size() && format[cursor] == '*') {
                ++cursor;
                f.precision = std::max(0, nativeInteger(values, nextArgument++));
            } else {
                f.precision = decimalField(format, cursor);
            }
        }
        if (cursor < format.size() &&
            (format[cursor] == 'h' || format[cursor] == 'l' || format[cursor] == 'L')) {
            f.size = format[cursor++];
        }
        if (cursor == format.size()) {
            out += '%';
            break;
        }
        ch = format[cursor++];
        if (ch == '%') {
            out += '%';
            continue;
        }
        if (std::string_view("diuoxXcsaeEfFgG").find(ch) == format.npos) {
            out += '%';
            out += ch;
            continue;
        }
        const auto argumentIndex = selected ? *selected : nextArgument++;
        const auto* arg = take(argumentIndex);
        auto appendField = [&](std::string_view part) {
            // ORIGINAL_BEHAVIOR: A precision of zero keeps all of the string.
            if (f.precision > 0) {
                part = part.substr(0, f.precision);
            }
            const auto width = std::size_t(std::max(0, f.width));
            const auto padding = width > part.size() ? width - part.size() : 0;
            if (!f.left) {
                out.append(padding, ' ');
            }
            out += part;
            if (f.left) {
                out.append(padding, ' ');
            }
        };
        if (ch == 's') {
            appendField(arg ? stringValue(program, *arg).value_or("<invalid>") : "<invalid>");
        } else if (ch == 'a') {
            appendField(arg ? formatStoryValue(program, *arg, INT32_MAX, INT32_MAX) : "[NULL]");
        } else if (ch == 'c') {
            const auto c = static_cast<char>(nativeInteger(values, argumentIndex));
            appendField({&c, 1});
        } else if (std::string_view("eEfFgG").find(ch) != format.npos) {
            out += floatingField(ch, f, arg);
        } else {
            out += integerField(ch, f, nativeInteger(values, argumentIndex));
        }
    }
    return out;
}

std::string formatAssetString(const Program& program, std::string_view format,
                              std::span<const Value> values) {
    return formatAssetString(program, format, values, 0);
}

// SE_FPrintf, SE_DMprintf and SE_Dprintf. Linux 0x080b5960 | Windows 0x004c89e0
std::string formatTemporaryAssetString(const Program& program, std::string_view format,
                                       std::span<const Value> values) {
    const auto size = formatAssetString(program, format, values).size() + 1;
    auto buffer = temporaryText(size);
    return formatAssetString(program, format, values);
}

// Linux 0x080b5960 | Windows 0x004c89e0 (SE_DispatchNativeCommand, asset and text arms)
std::optional<NativeResult> dispatchAssetCommand(const Program& program, const vfs::AssetStore& assets,
                                                 text::TextDatabase& texts, std::uint16_t group,
                                                 std::uint16_t command, std::span<Value> args,
                                                 const std::filesystem::path* userDirectory) {
    if (group != NativeGroup::SE) {
        return std::nullopt;
    }
    switch (storyCommandHandler(command)) {
    case StoryCommandHandler::String:
        return dispatchStringCommand(program, command, args);
    case StoryCommandHandler::Xml:
        return dispatchXmlCommand(program, command, args);
    case StoryCommandHandler::Asset:
        break;
    default:
        // x3config bootstraps a table before the full game installs its collection commands.
        if (command != SE_TableAlloc) {
            return std::nullopt;
        }
        break;
    }
    const auto asString = [&](std::size_t i) -> std::optional<std::string_view> {
        return i < args.size() ? stringValue(program, args[i]) : std::nullopt;
    };
    Value value = Int{0};
    const auto cmd = static_cast<StoryEngineCommand>(command);
    if (cmd == SE_XMLImportText) {
        if (auto xml = asString(0)) {
            value = Int{texts.importXml(*xml)};
        }
    } else if (cmd == SE_GetLanguage) {
        value = Int{texts.language()};
    } else if (cmd == SE_FreeText) {
        texts.clear();
    } else if (cmd == SE_LoadText || cmd == SE_LoadTextPage) {
        // ORIGINAL_BEHAVIOR: Both commands remain registered but return integer zero in FL.
    } else if (cmd == SE_ReadText || cmd == SE_ExistsText) {
        const std::array ids{nativeInteger(args, 0), nativeInteger(args, 1), nativeInteger(args, 2)};
        // More than three arguments selects the one-ID overload.
        const auto count = args.size() > ids.size() ? 1 : args.size();
        // ORIGINAL_BEHAVIOR: Both commands return a reference to the stored string, including an empty one.
        if (auto text = texts.commandString(std::span(ids).first(count), cmd == SE_ReadText)) {
            value = std::move(text);
        }
    } else if (cmd == SE_ReadFile) {
        if (auto path = asString(0)) {
            value = readAsset(assets, texts.language(), *path, nativeInteger(args, 1) != 0,
                              static_cast<std::uint8_t>(nativeInteger(args, 2)), userDirectory);
        }
    } else if (cmd == SE_TableAlloc) {
        // Linux 0x080ae090 | Windows 0x004c5d80 (SV_SetTable with a null source)
        value = makeTable();
    } else if (cmd == SE_SPrintf || cmd == SE_VSPrintf) {
        auto pattern = asString(0).value_or("");
        std::span<const Value> values;
        std::size_t deferredZeros = 0;
        if (cmd == SE_SPrintf) {
            if (!args.empty()) {
                values = args.subspan(1);
            }
        } else if (args.size() > 1) {
            if (auto a = args[1].getIf<ArrayRef>(); a && *a) {
                // ORIGINAL_BEHAVIOR: VSPrintf borrows the backing pointer without
                // materializing the array, even for a format containing only literals.
                // ORIGINAL_DEVIATION: If a conversion needs a deferred cell, read
                // its logical zero instead of dereferencing a null backing pointer.
                if ((*a)->elements.deferred()) {
                    deferredZeros = (*a)->elements.size();
                } else {
                    values = (*a)->elements;
                }
            }
        }
        // The measuring pass can itself allocate transient Story strings through %a.
        auto measured = formatAssetString(program, pattern, values, deferredZeros);
        value = makeString(std::move(measured));
        auto result = formatAssetString(program, pattern, values, deferredZeros);
        result.resize(std::min(result.size(), result.find('\0')));
        if (auto string = value.getIf<HeapStringRef>()) {
            (*string)->text = std::move(result);
        } else {
            value = std::move(result);
        }
    } else if (cmd == SE_StringCat) {
        // ORIGINAL_BEHAVIOR: StringCat ignores its arguments and returns the process command line.
        // Windows TC 0x004ad054, AP 0x004aca7b, FL 0x004c9ab9
#ifdef _WIN32
        value = std::string(GetCommandLineA());
#else
        value = launchCommandLine;
#endif
    } else if (cmd == SE_ConvertFormatString) {
        if (auto s = asString(0)) {
            value = s->find('{') == s->npos ? args[0] : Value(texts.expand(*s));
        }
    } else if (cmd == SE_ConvertTextString) {
        if (auto s = asString(0)) {
            value = texts.convert(std::string(*s));
        }
    } else {
        return std::nullopt;
    }
    return nativeReturn(std::move(value));
}

// Linux 0x08052fd0, 0x0805e850, 0x0809e250 | Windows 0x00476c60, 0x004b35c0, 0x004b9360 (config location startup)
GameConfig::GameConfig(const vfs::AssetStore& assets, std::optional<int> languageOverride,
                       const std::filesystem::path* userDirectory)
    : texts_(languageOverride ? (*languageOverride == 1 ? 44 : *languageOverride) : gameLanguage(assets)),
      program_(loadConfig(assets, texts_.language())), runtime_(program_) {
    texts_.setStringRegistration([this](const auto& string) { runtime_.registerString(string); },
                                 [this] { return runtime_.memory(); });
    const std::array<Value, 1> args{Int{texts_.language()}};
    const NativeDispatch dispatch = [&](auto group, auto command, std::span<Value> values) {
        auto result = dispatchAssetCommand(program_, assets, texts_, group, command, values, userDirectory);
        if (!result) {
            throw StoryFormatError("unsupported x3config native " + std::to_string(group) + "/" +
                                   std::to_string(command));
        }
        return *result;
    };
    init_ = runtime_.launch(0, "_Init", args, dispatch);
    if (!init_) {
        throw StoryFormatError("x3config has no root _Init");
    }
    if (init_->state != TaskState::Returned) {
        throw StoryFormatError("x3config _Init stopped at PC " + std::to_string(init_->pc));
    }
}

} // namespace x3::story
