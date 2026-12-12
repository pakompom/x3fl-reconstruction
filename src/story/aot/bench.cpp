#include "game/profile.hpp"
#include "input.hpp"
#include "save/story_state.hpp"
#include "story/commands/collection_commands.hpp"
#include "story/commands/math_commands.hpp"
#include "story/commands/string_commands.hpp"
#include "story/native/native_commands.hpp"
#include "vfs/asset_store.hpp"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <iostream>

namespace {
using namespace x3fl;
using namespace x3fl::story;

void require(bool ok, std::string_view where) {
    if (!ok) {
        throw std::runtime_error(std::string(where));
    }
}

// Exercise the engine's pure native handlers. Keep the sound and config file calls in memory.
struct Session {
    Runtime vm;
    NativeDispatch dispatch = [this](std::uint16_t group, std::uint16_t cmd,
                                     std::span<Value> args) -> NativeResult {
        if (group == SFX && cmd == SFX_PlaySound) {
            require(args.size() == 1 && nativeInteger(args[0]) == 42, "forked sound argument");
            return {NativeAction::Wait};
        }
        if (group == SE) {
            switch (storyCommandHandler(cmd)) {
            case StoryCommandHandler::Collection:
                return dispatchCollectionCommand(vm.program(), cmd, args, {}).value();
            case StoryCommandHandler::Math:
                return dispatchMathCommand(cmd, args, {}).value();
            case StoryCommandHandler::String:
                return dispatchStringCommand(vm.program(), cmd, args).value();
            case StoryCommandHandler::Runtime:
                return vm.dispatchVMCommand(cmd, args, dispatch).value();
            case StoryCommandHandler::Asset:
                if (cmd == SE_SPrintf) {
                    return nativeReturn("dummy.xml");
                }
                if (cmd == SE_ReadFile) {
                    return nativeReturn();
                }
                break;
            default:
                break;
            }
        }
        throw std::runtime_error("unexpected native command");
    };

    explicit Session(const Program& p) : vm(p) {}

    TaskHandle call(std::string_view method, std::initializer_list<Value> args = {}, ClassId id = 0) {
        auto task = vm.launch(id, method, args, dispatch);
        require(task && task->state == TaskState::Returned, method);
        return task;
    }
};

std::vector<std::uint8_t> encode(const save::StoryState& state) {
    std::vector<std::uint8_t> data;
    save::Writer out(data);
    require(save::writeStory(out, state), "write Story state");
    return data;
}

void checkFork(Session& interpreter, Session& compiled) {
    // PlaySample forks, waits for SFX_PlaySound in the child and returns from the parent.
    auto suspend = [](Session& session) {
        session.call("PlaySample", {42}, 200);
        auto state = session.vm.saveState();
        require(state.tasks.size() == 1, "forked task count");
        return state;
    };
    auto a = suspend(interpreter);
    auto b = suspend(compiled);
    require(encode(a) == encode(b), "suspended Story state");
    auto finish = [](Session& session, const save::StoryState& state) {
        require(session.vm.restoreState(state), "restore Story state");
        auto child = session.vm.findTask(state.tasks.front().id);
        require(child && child->state == TaskState::WaitingForNative, "suspended child");
        session.vm.resume(*child, 1);
        session.vm.runRunnableTasks(session.dispatch);
        require(child->state == TaskState::Aborted, "PlaySample child did not reach AbortTask");
    };
    finish(compiled, a);
    finish(interpreter, b);
}

// Preserve location, marker and object length while changing _Init's return value.
void checkReplacement(const std::filesystem::path& root) {
    auto image = vfs::AssetStore(root).readPreferred(storyPath("x3config"), "obj").value();
    // Redirect _Init to its Push0/Return epilogue without changing a single code byte.
    // The first SYMB entry PC follows the section tag, length and record count.
    auto symbols = std::ranges::search(image, std::string_view("SYMB")).begin();
    require(image.end() - symbols >= 16 && symbols[15] == 1, "x3config _Init entry");
    symbols[15] = 25;
    auto redirect = Program::load(image, "x3config", configurationNativeGroups());
    require(!redirect.compiled, "replacement method PC matched stale compiled code");
    Runtime vm(redirect);
    auto task = vm.launch(0, "_Init", {}, {});
    require(task && task->state == TaskState::Returned && task->result.get<int>() == 0, "redirected _Init");
    symbols[15] = 1;

    constexpr std::uint8_t tail[] = {std::uint8_t(Opcode::Drop), std::uint8_t(Opcode::Push0),
                                     std::uint8_t(Opcode::Return)};
    auto match = std::ranges::search(image, tail);
    require(!match.empty(), "missing x3config _Init tail");
    match[1] = std::uint8_t(Opcode::Push1);
    auto replacement = Program::load(image, "x3config", configurationNativeGroups());
    require(!replacement.compiled, "replacement matched stale compiled code");
    Session session(replacement);
    require(session.call("_Init", {44})->result.get<int>() == 1, "replacement return value");
}

void measure(Session& interpreter, Session& compiled, std::string_view method,
             std::initializer_list<Value> args, int count, ClassId id = 0) {
    auto time = [&](Session& session) {
        using Clock = std::chrono::steady_clock;
        const auto start = Clock::now();
        for (int i = 0; i < count; ++i) {
            session.call(method, args, id);
        }
        return std::chrono::duration<double, std::nano>(Clock::now() - start).count() / count;
    };
    std::array<double, 7> before{}, after{};
    for (std::size_t i = 0; i < before.size(); ++i) {
        if (i % 2) {
            after[i] = time(compiled);
            before[i] = time(interpreter);
        } else {
            before[i] = time(interpreter);
            after[i] = time(compiled);
        }
    }
    std::ranges::sort(before);
    std::ranges::sort(after);
    const auto mid = before.size() / 2;
    std::cout << std::left << std::setw(32) << method << std::right << std::fixed << std::setprecision(1)
              << std::setw(12) << before[mid] << std::setw(12) << after[mid] << std::setprecision(2)
              << std::setw(9) << before[mid] / after[mid] << "x\n";
}

// Exercise the frameless calling convention directly. When a path returns an
// integer, running the same method in the interpreter must agree without
// requiring any native handler or changing persistent Story state.
void checkScalarCalls(const Program& program, const Program& reference) {
    if (program.compiled->scalars.empty()) {
        return;
    }
    Runtime vm(program), oracle(reference);
    Task task;
    NativeDispatch none;
    Execution frame{vm, task, none, program, vm.findObject(0), task.stack};
    unsigned checked = 0;
    for (const auto& type : program.classes) {
        auto* receiver = vm.findObject(type.id);
        if (!receiver) {
            continue;
        }
        for (const auto& method : type.ownMethods) {
            auto path = program.compiled->scalar(method.entry);
            if (!path) {
                continue;
            }
            const auto name = program.stringAt(method.name);
            if (program.findMethod(type, name) != &method) {
                continue;
            }
            require(!path(frame, receiver, 0, 0), "scalar call skipped required stack growth");
            for (int arg : {0, 1, -1, 31, INT32_MIN, INT32_MAX}) {
                if (auto result = path(frame, receiver, 64, arg)) {
                    const Value value = arg;
                    auto original =
                        oracle.launch(type.id, name, {&value, std::size_t(method.argumentCount)}, none);
                    require(original && original->state == TaskState::Returned &&
                                original->result.getIf<int>() == std::bit_cast<int>(*result),
                            name);
                    ++checked;
                }
                if (!method.argumentCount) {
                    break;
                }
            }
        }
    }
    require(checked != 0, "no scalar return exercised");
    std::cout << program.location << " checked " << checked << " scalar returns\n";
}

void exercise(const Program& program, bool timing) {
    require(program.compiled && program.instructions.empty(), "expected compiled Story image");
    auto reference = program;
    reference.prepareInterpreter();
    require(!reference.compiled, "interpreter still uses AOT");
    checkScalarCalls(program, reference);
    Session interpreter(reference), compiled(program);
    auto compare = [&](std::string_view name, std::initializer_list<Value> args = {}, ClassId id = 0) {
        auto a = interpreter.call(name, args, id);
        auto b = compiled.call(name, args, id);
        require(a->pc == b->pc && a->result.tag() == b->result.tag(), name);
        if (a->result.is<ArrayRef>()) {
            auto x = a->result.get<ArrayRef>();
            auto y = b->result.get<ArrayRef>();
            auto sameInteger = [](const Value& l, const Value& r) { return l.get<int>() == r.get<int>(); };
            require(x && y && std::ranges::equal(x->elements, y->elements, sameInteger), name);
        } else {
            require(equal(program, a->result, b->result), name);
        }
        return b;
    };
    if (program.location == "x3config") {
        require(compare("_Init", {44})->result.get<int>() == 0, "x3config return");
    } else {
        checkFork(interpreter, compiled);
        compare("SetIdleFaceState", {23}, 200);
        require(compare("GetIdleFaceState", {}, 200)->result.get<int>() == 23, "member round trip");
        compare("GetVersionString", {int(program.compileMarker)});
        compare("GetVersionString", {0});
        compare("TrimWhitespace", {"  abc def  "});
    }

    if (program.location == "x3story" || program.location == "x3galedit") {
        compare("InitRankingValues");
        const bool fl = gameEdition() == GameEdition::FL;
        if (fl) {
            compare("InitDefaultShipBoardingTable");
        }
        for (int level = -6; level <= 11; ++level) {
            for (int pct : {0, 1, 99, 100, 101, 255}) {
                compare("AdvanceNotorietyByPercent", {500, level, pct});
            }
        }
        for (int score : {INT32_MIN, -1, 0, 1, 10, 999999, 1000000, INT32_MAX}) {
            compare("GetTitleFromFightRanking", {score});
            compare("NormalizeAngleMeasure", {score});
        }
        compare("GetTitleFromFightRanking", {9.5});
        compare("GetTypeCode", {}, 1000);
        for (int id = 2000; id <= 2150; ++id) {
            compare("GetDefaultGSubTypeFromShipClass", {id});
        }
        if (program.location == "x3story") {
            // A live object makes GetObject jump inside a folded conditional.
            for (auto* session : {&interpreter, &compiled}) {
                auto* object = session->vm.findObject(309);
                require(object, "GetObject receiver");
                object->variables.at(1) = 1000;
                require(session->call("GetObject", {}, 309)->result.get<int>() == 1000, "GetObject");
            }
        }
        compare("NormalizeAngleMeasure", {-180000});
        compare("NormalizeAngleMeasure", {180000.25});

        // GetKnownRaceMask reads a global race map, then the receiver's array by mapped ID.
        // Reverse the map so the first ten known entries set the highest ten bits.
        const int races = fl ? 31 : 20;
        const int knownSlot = gameEdition() == GameEdition::TC ? 14 : 15;
        const int fullMask = 0x3ff << (races - 10);
        for (auto* session : {&interpreter, &compiled}) {
            auto ids = makeArray(), known = makeArray();
            for (int i = 0; i < races; ++i) {
                ids->elements.emplace_back(races - 1 - i);
                known->elements.emplace_back(int(i < 10));
            }
            auto& vm = session->vm;
            vm.findObject(0)->variables.at(7) = ids;
            vm.findObject(402)->variables.at(knownSlot) = known;
            auto task = vm.start(402, "GetKnownRaceMask");
            require(task && vm.step(*task, session->dispatch) == TaskState::Ready, "single step");
            // A saved PC can be inside a compiled region. The debugger's step flag is transient.
            Session restored(vm.program());
            require(restored.vm.restoreState(vm.saveState()), "restore mid-block task");
            auto resumed = restored.vm.findTask(task->id);
            require(resumed && restored.vm.run(*resumed, restored.dispatch) == TaskState::Returned &&
                        resumed->result.get<int>() == fullMask,
                    "resume mid-block from save");
            require(vm.run(*task, session->dispatch) == TaskState::Returned &&
                        task->result.get<int>() == fullMask,
                    "resume mid-block after stepping");
        }
        require(compare("GetKnownRaceMask", {}, 402)->result.get<int>() == fullMask, "race mask");

        // Miss the integer guard on the last iteration, after the mask and
        // induction variable have both changed. The dynamic path restarts
        // from the original values and must not apply any update twice.
        for (auto* session : {&interpreter, &compiled}) {
            session->vm.findObject(402)->variables.at(knownSlot).get<ArrayRef>()->elements[0] = 0.0;
        }
        require(compare("GetKnownRaceMask", {}, 402)->result.get<int>() == (fullMask & ~(1 << (races - 1))),
                "late loop guard");
        for (auto* session : {&interpreter, &compiled}) {
            session->vm.findObject(402)->variables.at(knownSlot).get<ArrayRef>()->elements[0] = 1;
        }

        auto names = makeArray();
        auto amounts = makeArray();
        for (int i = 0; i < 256; ++i) {
            names->elements.emplace_back("Ship " + std::to_string(i));
            amounts->elements.emplace_back(makeArray({i, i % 2 ? 800000000 : -250000000}));
        }
        require(compare("FindStringInArray", {names, "Ship 255"})->result.get<int>() == 255, "last hit");
        require(compare("FindStringInArray", {names, "absent"})->result.get<int>() == -1, "search miss");
        if (fl) {
            compare("AddLargeNumbers", {amounts});
        }
        if (timing && program.location == "x3story") {
            std::cout << "Median ns per x3story launch    Interpreter         AOT  Speedup\n";
            measure(interpreter, compiled, "GetTitleFromFightRanking", {10}, 90000);
            measure(interpreter, compiled, "GetKnownRaceMask", {}, 30000, 402);
            measure(interpreter, compiled, "AdvanceNotorietyByPercent", {500, 2, 255}, 90000);
            measure(interpreter, compiled, "FindStringInArray", {names, "Ship 255"}, 4000);
            if (fl) {
                measure(interpreter, compiled, "AddLargeNumbers", {amounts}, 600);
                measure(interpreter, compiled, "InitDefaultShipBoardingTable", {}, 4000);
            }
        }
    }
    require(encode(interpreter.vm.saveState()) == encode(compiled.vm.saveState()), "final Story state");
    std::cout << program.location << " parity passed\n";
}
} // namespace

int main(int argc, char** argv) try {
    if (argc < 2 || argc > 3 || (argc == 3 && std::string_view(argv[2]) != "--check")) {
        std::cerr << "Usage: " << argv[0] << " GAME_ROOT [--check]\n";
        return 2;
    }
    const bool checkAll = argc == 3;
    x3fl::story::LoadHooks hooks;
    hooks.unknownSystemCall = [](auto pc, std::string_view name) {
        throw std::runtime_error("unknown native " + std::string(name) + " at PC " + std::to_string(pc));
    };
    x3fl::selectGame(argv[1]);
    for (const auto& game : x3fl::kGames) {
        if (checkAll ? !x3fl::gameInstalled(argv[1], game) : game.edition != x3fl::gameEdition()) {
            continue;
        }
        x3fl::selectGame(argv[1], game.code());
        std::cout << game.name << '\n';
        for (auto& program : x3fl::story::aot::loadPrograms(argv[1], hooks)) {
            exercise(program, !checkAll);
        }
        checkReplacement(argv[1]);
        std::cout << "x3config replacement passed\n";
    }
} catch (const std::exception& e) {
    std::cerr << "Story check failed at " << e.what() << '\n';
    return 1;
}
