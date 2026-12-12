#include "diagnostics.hpp"

#include "story/commands/asset_commands.hpp"
#include "story/native/native_commands.hpp"
#include "system/settings_flags.hpp"

#include <algorithm>
#include <bit>
#include <cstdio>
#include <fstream>

namespace x3fl::story {
namespace {

using Int = std::int32_t;
using Line = std::function<void(std::string_view)>;

template <class... Args> std::string print(const char* format, Args... args) {
    const int size = std::snprintf(nullptr, 0, format, args...);
    if (size < 0) {
        return {};
    }
    std::string text(std::size_t(size), '\0');
    std::snprintf(text.data(), text.size() + 1, format, args...);
    return text;
}

// SB_FormatCallStack. Linux 0x080a4ba0 | Windows output elided from SE_CallStackDump 0x004bed10
std::string callFrame(const Runtime& vm, ProgramCounter pc, bool hasObject, bool alive, ClassId object,
                      ProgramCounter caller, const TaskStack& stack, std::size_t countSlot) {
    const auto& p = vm.program();
    const auto loc = p.symbolAt(pc);
    std::string line = print("[%06x]->[%06x]", caller, loc.symbol ? loc.symbol->entry : 0);
    if (!hasObject || !alive) {
        line += print("%s[%d].", hasObject ? "**deleted**" : "**invalid**", loc.classId);
    } else if (object < 0) {
        line += print("#%d(%d)[%d].", object, vm.classOf(object)->id, loc.classId);
    } else if (object) {
        line += print("#%d[%d].", object, loc.classId);
    }
    line += p.stringAt(loc.symbol ? loc.symbol->name : 0);
    line += '(';
    if (countSlot < stack.size()) {
        auto count = inlineWord(stack[countSlot]);
        if (count > 0 && std::size_t(count) > countSlot) {
            throw StoryFormatError("invalid debug call frame");
        }
        for (Int i = 1; i <= count; ++i) {
            if (i != 1) {
                line += ", ";
            }
            line += formatStoryValue(p, stack[countSlot - i], 1, 16);
        }
    }
    line += ")\n";
    return line;
}

// SE_CallStackDump. Linux 0x080a50a0 | Windows 0x004bed10
void dumpFrames(const Runtime& vm, const Task& task, const Line& write) {
    const auto& stack = task.stack;
    ProgramCounter caller = 0;
    auto countSlot = stack.size();
    for (std::size_t i = 0; i < stack.size(); ++i) {
        auto ret = stack[i].getIf<ReturnAddress>();
        if (!ret) {
            continue;
        }
        if (ret->pc && countSlot < stack.size()) {
            auto obj = i + 1 < stack.size() ? stack[i + 1].getIf<ObjectRef>() : std::nullopt;
            if (!obj) {
                write("SE_CallStackDump() invalid obj " +
                      (i + 1 < stack.size() ? formatStoryValue(vm.program(), stack[i + 1], 1, 16)
                                            : std::string("UNDEF")) +
                      "!\n");
                return;
            }
            write(callFrame(vm, ret->pc, bool(obj->target), obj->target && obj->target->alive,
                            obj->target ? obj->target->id : 0, caller, stack, countSlot));
        }
        caller = ret->pc;
        countSlot = i ? i - 1 : stack.size();
    }
    const bool hasReceiver = vm.classOf(task.object) != nullptr;
    write(callFrame(vm, task.pc, hasReceiver, hasReceiver, task.object, caller, stack, countSlot));
}

// SB_DumpTaskStackValues. Linux 0x080a4830 | Windows 0x004bec80
void dumpStack(const Program& p, const Task& task, const Line& write) {
    for (std::size_t i = 0; i < task.stack.size(); ++i) {
        const auto& value = task.stack[i];
        std::string line = print("%5d: ", -1 - Int(i));
        switch (valueTag(value)) {
        case ValueTag::Undefined:
            line += "Und";
            break;
        case ValueTag::Integer:
            line += print("Int %d", value.get<Int>());
            break;
        case ValueTag::StaticString:
            line +=
                print("Str '%s' (%d)", stringValue(p, value)->data(), Int(value.get<PoolString>().offset));
            break;

        case ValueTag::ReturnPC: {
            const auto pc = value.get<ReturnAddress>().pc;
            line += print("Adr %08x", pc);
            if (pc) {
                const auto loc = p.symbolAt(pc);
                line += print(" %d.%s()", loc.classId, p.stringAt(loc.symbol ? loc.symbol->name : 0).data());
            }
            break;
        }

        case ValueTag::Null:
            line += "Nul";
            break;

        case ValueTag::Array:
        case ValueTag::Table: {
            const auto a = value.getIf<ArrayRef>();
            const auto count = a ? a->use_count() : value.get<TableRef>().use_count();
            line +=
                print("%s %s Ref=%ld", a ? "Arr" : "Tab", formatStoryValue(p, value, 1, 16).c_str(), count);
            break;
        }

        case ValueTag::Object: {
            const auto& obj = value.get<ObjectRef>().target;
            line += print("Obj #%d", obj ? obj->id : 0);
            break;
        }

        case ValueTag::String: {
            const auto s = value.getIf<HeapStringRef>();
            line += print("Str \"%s\" Ref=%ld", stringValue(p, value).value_or("").data(),
                          s ? s->use_count() : 1L);
            break;
        }

        case ValueTag::Quad:
            line += "Qua " + formatStoryValue(p, value, 1, 16);
            break;
        case ValueTag::Double:
            line += print("Flt %f", value.get<double>());
            break;

        case ValueTag::User: {
            const auto& user = value.get<NativeUserValue>();
            line += print("Usr %u:%u:%d Ref=%ld", unsigned(user.group), unsigned(user.type),
                          std::bit_cast<Int>(user.savedPayload), user.owner.use_count());
            break;
        }
        }
        write(line + "\n");
    }
}

} // namespace

// SE_GetDebugAddress and StoryVM_FormatTaskAddress. Linux 0x080a4540, 0x080bdae0 | Windows 0x004bea20
std::string Diagnostics::taskAddress(const Runtime& vm, const Task& task, std::size_t bufferSize) const {
    if (!bufferSize) {
        return {};
    }
    std::string address;
    if (auto* cls = vm.classOf(task.object)) {
        address = print("#%d", task.object);
        if (task.object < 0) {
            address += print("(%d)", cls->id);
        }
    }
    address += print("[%06x]", task.pc);
    auto loc = vm.program().symbolAt(task.pc);
    if (loc.classId >= 0) {
        address += std::to_string(loc.classId) + ".";
    }
    address += loc.symbol && loc.symbol->name != 0 && loc.symbol->name < vm.program().strings.size()
                   ? vm.program().stringAt(loc.symbol->name)
                   : "**invalid string in SE_GetDebugAddress**";
    if (address.size() >= bufferSize) {
        address.resize(bufferSize - 1);
    }
    return address;
}

// X_AppendDebugOutput. Linux 0x080c6540 | Windows retail output compiled out
void Diagnostics::append(const std::filesystem::path& directory, std::uint32_t time, std::string_view line) {
    // ORIGINAL_BEHAVIOR: A new game tick reports the previous count before resetting it.
    // The report itself therefore passes through the old tick's saturated line counter.
    if (time != previousTime_) {
        previousTime_ = time;
        if (lines_ > 10000) {
            report(directory, time, print("%u lines of debug output dropped!\n", lines_ - 10000));
        }
        lines_ = 0;
    } else if (lines_++ > 10000) {
        return;
    }
    if (output_ && *output_ != "null") {
        std::ofstream file(directory / *output_, std::ios::app);
        file.write(line.data(), std::streamsize(line.size()));
        file.close();
        if (file) {
            return;
        }
    }
    if (!output_ && profilingFlags && (profilingFlags() & system::ProfilingFlag::ShowDiagnosticMessages) &&
        systemMessage) {
        systemMessage(line);
        return;
    }
    std::fwrite(line.data(), 1, line.size(), stderr);
}

// X_DebugReport and X_DebugVPrintf. Linux 0x080c6880, 0x080c67a0 | Windows retail output compiled out
void Diagnostics::report(const std::filesystem::path& directory, std::uint32_t time,
                         std::string_view message) {
#ifndef _WIN32
    constexpr auto kRule = "======================================\n";
    append(directory, time, kRule);
    append(directory, time, message);
    append(directory, time, kRule);
#else
    (void)directory;
    (void)time;
    (void)message;
#endif
}

void Diagnostics::trace(const vfs::AssetStore& assets, std::uint32_t time, std::uint32_t mask,
                        std::string_view message) {
#ifndef _WIN32
    if ((debugMask & mask) != mask) {
        return;
    }
    auto previous = debugMask;
    debugMask = 0;
    try {
        append(assets.rootPath(), time, message);
    } catch (...) {
        debugMask = previous;
        throw;
    }
    debugMask = previous;
#else
    (void)assets;
    (void)time;
    (void)mask;
    (void)message;
#endif
}

// SB_SaveProfileData. Linux 0x080a0110 | Windows retail image omits this diagnostic.
// StoryVM_Init leaves the per-bytecode-address hit buffer null in the shipped game.
void saveProfileData(const Program& p, std::span<const std::uint32_t> hits,
                     const std::filesystem::path& userDirectory) {
    if (p.code.empty() || hits.empty()) {
        return;
    }
    if (hits.size() != p.code.size()) {
        throw StoryFormatError("Story profile size differs from loaded code");
    }
    const auto end = static_cast<ProgramCounter>(hits.size());
    std::vector<std::uint32_t> prefix(hits.size() + 1);
    std::ofstream raw(userDirectory / "profile.dat", std::ios::binary);
    for (std::size_t i = 0; i < hits.size(); ++i) {
        const auto hit = hits[i];
        const std::array<char, 4> bytes{char(hit), char(hit >> 8), char(hit >> 16), char(hit >> 24)};
        if (raw) {
            raw.write(bytes.data(), bytes.size());
        }
        prefix[i + 1] = prefix[i] + hit;
    }
    // ORIGINAL_BEHAVIOR: The accumulators wrap at 32 bits and the reports print them as signed.
    const double total = prefix.back() ? std::bit_cast<Int>(prefix.back()) : 1;
    auto instructions = [&](ProgramCounter from, ProgramCounter to) -> double {
        return from < to ? std::bit_cast<Int>(prefix[to] - prefix[from]) : 0;
    };
    if (std::ifstream definitions{userDirectory / "profile-addrrange.def"}) {
        if (std::ofstream ranges{userDirectory / "profile-addrrange.dat"}) {
            ranges << print("Start address;End address;# instructions;%% of %g total\n", total);
            definitions >> std::hex;
            ProgramCounter first;
            ProgramCounter last;
            for (unsigned n = 0;
                 n < 1000 && (definitions >> first) && definitions.get() == ',' && (definitions >> last);
                 ++n) {
                last = std::min(end, last);
                const auto count = instructions(first, last);
                ranges << print("0x%06x;0x%06x;%g;%.4g\n", first, last, count, count / total * 100.0);
            }
        }
    }
    std::ofstream functions(userDirectory / "profile-functions.dat");
    if (!functions) {
        return;
    }
    functions << print(
        "Start address;End address;Class;Function;# instructions;%% of %g total;# calls;# insts/call avg\n",
        total);
    std::vector<ProgramCounter> entries{end};
    for (const auto& type : p.classes) {
        for (const auto& method : type.ownMethods) {
            if (method.entry < end) {
                entries.push_back(method.entry);
            }
        }
    }
    std::sort(entries.begin(), entries.end());
    for (const auto& type : p.classes) {
        for (const auto& method : type.ownMethods) {
            if (method.entry >= end) {
                continue;
            }
            const auto next = *std::upper_bound(entries.begin(), entries.end(), method.entry);
            const auto count = instructions(method.entry, next);
            if (!count) {
                continue;
            }
            const double calls = std::bit_cast<Int>(hits[method.entry]);
            const auto name = p.stringAt(method.name);
            functions << print("0x%06x;0x%06x;%d;%.*s;%g;%.4g;%g;%.0f\n", method.entry, next, type.id,
                               int(name.size()), name.data(), count, count / total * 100.0, calls,
                               count / (calls ? calls : 1.0));
        }
    }
}

// SE_DispatchNativeCommand. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> Diagnostics::dispatch(Runtime& vm, const vfs::AssetStore& assets,
                                                  const std::filesystem::path* userDirectory,
                                                  std::uint32_t time, std::uint16_t command,
                                                  std::span<const Value> args) {
    if (command < SE_DMprintf || command > SE_GetMemUsage) {
        return {};
    }
    const auto& p = vm.program();
    auto text = [&](std::size_t n) { return n < args.size() ? stringValue(p, args[n]) : std::nullopt; };
    auto task = vm.currentTask();
    auto line = [&](std::string_view message) { trace(assets, time, 0, message); };
    Value result = Int{0};
    switch (command) {
    case SE_DMprintf:
    case SE_Dprintf: {
        const std::size_t format = command == SE_DMprintf ? 1 : 0;
        if (command == SE_DMprintf && (debugMask & std::uint32_t(nativeInlineWord(args, 0))) !=
                                          std::uint32_t(nativeInlineWord(args, 0))) {
            break;
        }
        auto formatText = text(format);
        if (!formatText) {
            break;
        }
        // ORIGINAL_BEHAVIOR: [port] Windows still formats the message twice and
        // charges temporary memory even though it omits the output call.
        auto message = formatTemporaryAssetString(p, *formatText, args.subspan(format + 1));
        // Both retail log calls pass the formatted buffer through %s.
        if (auto end = message.find('\0'); end != message.npos) {
            message.resize(end);
        }
        if (command == SE_DMprintf) {
            trace(assets, time, nativeInlineWord(args, 0), message);
        } else {
            report(assets.rootPath(), time,
                   print("%d:%u.%03u: ", task ? task->id : 0, time / 1000, time % 1000) + message);
        }
        break;
    }

    case SE_MemStatistics: {
        Runtime::Activation active(vm);
        auto rows = makeArray();
        rows->elements.resize(20);
        for (unsigned i = 0; i < 20; ++i) {
            auto row = makeArray();
            rows->elements[i] = row;
            row->elements.resize(5);
            row->elements[0] = makeString({});
            const auto stats = storyAllocationClass ? storyAllocationClass(i) : vm.memory()->statistics(i);
            row->elements[1] = stats.currentBytes;
            row->elements[2] = stats.peakBytes;
            row->elements[3] = stats.currentCount;
            row->elements[4] = stats.peakCount;
        }
        result = std::move(rows);
        break;
    }

    case SE_StackDump:
    case SE_CallStackDump:
#ifndef _WIN32
        if (!args.empty()) {
            auto id = args[0].getIf<Int>();
            task = id ? vm.findTask(*id) : TaskHandle{};
        }
        if (task && command == SE_StackDump) {
            dumpStack(p, *task, line);
        }
        if (task && command == SE_CallStackDump) {
            dumpFrames(vm, *task, line);
        }
#endif
        break;
    case SE_ShowCallStack:
#ifndef _WIN32
        report(assets.rootPath(), time,
               std::string(text(0).value_or("(null)")) + " " +
                   (task ? taskAddress(vm, *task) : std::string{}) + "\n");
#endif
        break;
    case SE_DumpValues:
        line("No dump, because DEBUG disabled\n");
        break;

    case SE_AllocatedMem:
    case SE_AllocatedMemGeneral:
    case SE_GetMemUsage: {
        if (!memoryTotals) {
            return {};
        }
        auto totals = memoryTotals();
        Int bytes =
            std::bit_cast<Int>(command == SE_AllocatedMemGeneral ? totals.unclassified : totals.allocated);
        result = command == SE_GetMemUsage ? bytes / 0x100000 : bytes;
        break;
    }

    case SE_DumpAllocatedObjects: { // SE_DumpAllocatedObjects. Linux 0x080b57c0 | Windows array walk in 0x004c89e0
        auto dump = [&](Int cls) {
#ifndef _WIN32
            unsigned count = 0;
            for (Int key = vm.instances_.nextKey(); key; key = vm.instances_.nextKey(key)) {
                const auto& obj = *vm.instances_.find(key);
                const auto actual = obj->type->id;
                auto* base = obj->type;
                while (cls && base && base->id != cls)
                    base = p.findClass(base->parentId);
                if (!base)
                    continue;
                line(print("Object: %d\t Class: %d\t Refcnt: %ld\n", obj->id, actual, obj.use_count() - 1));
                ++count;
            }
            line(cls ? print("** TOTAL: %u objects of class %d allocated\n", count, cls)
                     : print("** TOTAL: %u objects allocated\n", count));
#else
            (void)cls;
#endif
        };
        line("*********************** OBJECT DUMP FOLLOWS ***********************\n");
        if (args.empty()) {
            dump(0);
        } else if (auto id = args[0].getIf<Int>()) {
            dump(*id);
        } else if (auto array = args[0].getIf<ArrayRef>()) {
            if (*array) {
                for (const auto& item : (*array)->elements) {
#ifndef _WIN32
                    if (auto id = inlinePayload(item)) {
                        dump(*id);
                    }
#else
                    (void)item;
#endif
                }
            }
        } else {
            report(assets.rootPath(), time, "Invalid argument to SE_DumpAllocatedObjects()!\n");
        }
        line("*********************** OBJECT DUMP FINISHED ***********************\n");
        break;
    }

    case SE_SetDebugOutputFile: {
        auto name = text(0);
        if (name) {
            if (output_) {
                break;
            }
            const bool user = args.size() > 1 && truth(args[1]);
            if (user && !userDirectory) {
                throw StoryFormatError("debug output requires a user directory");
            }
            std::string path(*name);
            std::replace(path.begin(), path.end(), '\\', '/');
            output_ = user ? *userDirectory / std::filesystem::path(path).relative_path()
                           : std::filesystem::path(path);
        } else {
            output_.reset();
        }
        lines_ = 0;
        result = Int{1};
        break;
    }

    case SE_GetFramerate:
        if (!averageFrameRate) {
            return {};
        }
        result = std::bit_cast<Int>(averageFrameRate());
        break;

    default:
        return {};
    }
    return nativeReturn(std::move(result));
}

} // namespace x3fl::story
