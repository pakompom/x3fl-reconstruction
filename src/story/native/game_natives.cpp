#include "game_natives.hpp"

#include "native_commands.hpp"
#include "sector/commands/sector_commands.hpp"
#include "sector/galaxy_routes.hpp"
#include "story/commands/asset_commands.hpp"
#include "story/commands/collection_commands.hpp"
#include "story/commands/file_commands.hpp"
#include "story/commands/math_commands.hpp"
#include "story/commands/regexp.hpp"
#include "story/commands/string_commands.hpp"

#include <algorithm>
#include <bit>

namespace x3fl::story {
namespace {

unsigned timerOperands(system::TimerCommand command, std::size_t count) {
    using enum system::TimerCommand;
    switch (command) {
    case Delay:
        return count == 2 ? 2 : 1;
    case DelayRandom:
    case CmpTime:
    case WaitForInterrupt:
    case AddTime:
        return 2;
    case WaitRandomForInterrupt:
        return 3;
    case Interrupt:
    case SetTimeWarpFactor:
    case SetAbsTime:
        return 1;
    default:
        return 0;
    }
}

} // namespace

// Group registration in CL_GameMain. Linux 0x08052fd0 | Windows 0x00476c60
GameNatives::GameNatives(Runtime& runtime, const vfs::AssetStore& assets, text::TextDatabase& texts,
                         sector::GalaxyRoutes& routes, sector::SectorNativeCommands& sectorCommands,
                         system::ClockState& clock, system::TimerServices& timerServices,
                         system::RandomABI abi, NativeDispatch remaining,
                         std::optional<std::filesystem::path> userDirectory)
    : GameNatives(runtime, assets, texts, routes, &sectorCommands, clock, timerServices, abi,
                  std::move(remaining), std::move(userDirectory)) {}

GameNatives::GameNatives(Runtime& runtime, const vfs::AssetStore& assets, text::TextDatabase& texts,
                         sector::GalaxyRoutes& routes, sector::SectorNativeCommands* sectorCommands,
                         system::ClockState& clock, system::TimerServices& timerServices,
                         system::RandomABI abi, NativeDispatch remaining,
                         std::optional<std::filesystem::path> userDirectory)
    : runtime_(runtime), assets_(assets), texts_(texts), routes_(routes), sector_(sectorCommands),
      clock_(clock), timerServices_(timerServices), remaining_(std::move(remaining)),
      userDirectory_(std::move(userDirectory)), timers_(clock, *this, abi) {
    runtime_.report_ = [this](std::string_view message) {
        auto task = runtime_.currentTask();
        auto address = task ? diagnostics_->taskAddress(runtime_, *task) : std::string{};
        diagnostics_->report(assets_.rootPath(), clock_.gameTimeMs,
                             address + " " + std::string(message) + "\n");
    };
    texts_.setStringRegistration([this](const auto& string) { runtime_.registerString(string); },
                                 [this] { return runtime_.memory(); });
}

// SB_FreeLocation releases all text pages. Linux 0x080a0750 | Windows 0x004babf0
GameNatives::~GameNatives() {
    runtime_.report_ = {};
    texts_.clear();
    texts_.setStringRegistration({});
}

// SE_DispatchNativeCommand. Linux 0x080b5960 | Windows 0x004c89e0
std::optional<NativeResult> GameNatives::dispatchStory(std::uint16_t command, std::span<Value> args) {
    const auto* directory = userDirectory_ ? &*userDirectory_ : nullptr;
    switch (storyCommandHandler(command)) {
    case StoryCommandHandler::Asset:
        return dispatchAssetCommand(runtime_.program(), assets_, texts_, NativeGroup::SE, command, args,
                                    directory);
    case StoryCommandHandler::String:
        return dispatchStringCommand(runtime_.program(), command, args);
    case StoryCommandHandler::Xml:
        return dispatchXmlCommand(runtime_.program(), command, args);
    case StoryCommandHandler::Collection:
        return dispatchCollectionCommand(runtime_.program(), command, args, random_);
    case StoryCommandHandler::Runtime:
        return runtime_.dispatchVMCommand(command, args, dispatch());
    case StoryCommandHandler::Math:
        return dispatchMathCommand(command, args, random_);
    case StoryCommandHandler::Regexp:
        return runtime_.regexps_->dispatch(runtime_.program(), command, args);
    case StoryCommandHandler::File:
        return runtime_.files_->dispatch(runtime_.program(), assets_, texts_, command, args, directory);
    case StoryCommandHandler::Diagnostics:
        return diagnostics_->dispatch(runtime_, assets_, directory, clock_.gameTimeMs, command, args);
    case StoryCommandHandler::Signature:
        return dispatchSignatureCommand(runtime_.program(), assets_, command, args, signGameStats);
    case StoryCommandHandler::Unknown:
        break;
    }
    return std::nullopt;
}

// CALL_NATIVE in SB_ExecuteBytecode. Linux 0x080a59c0 | Windows 0x004bf2e0
NativeResult GameNatives::operator()(std::uint16_t group, std::uint16_t command, std::span<Value> args) {
    // Calls made directly by the host enter the same allocation context as interpreted calls.
    if (Runtime::active_ != &runtime_) [[unlikely]] {
        Runtime::Activation active(runtime_);
        return (*this)(group, command, args);
    }
    switch (group) {
    case NativeGroup::SE:
        if (auto result = dispatchStory(command, args)) {
            return std::move(*result);
        }
        break;
    case NativeGroup::TI:
        if (auto result = dispatchTimer(command, args)) {
            return std::move(*result);
        }
        break;
    case NativeGroup::GS:
        if (command < sector::GalaxyRoutes::commandNames().size()) {
            return nativeReturn(routes_.dispatch(static_cast<sector::GalaxyCommand>(command), args));
        }
        break;
    case NativeGroup::SA:
        if (sector_) {
            std::span<const Value> sectorArgs = args;
            if (command == SA_FireAhead && args.size() == 4) {
                // ORIGINAL_BUG: Retail reads the next live cell as the gun mask. Cycrow's
                // FireLasersAhead leaves its turret mask there. Host calls have no such cell.
                auto task = runtime_.currentTask();
                if (task && task->stack.hasDepth(5) && &task->stack.atDepth(1) == args.data()) {
                    sectorArgs = task->stack.cells().subspan(1, 5);
                }
            }
            if (auto result = sector_->dispatch(group, command, sectorArgs, clock_.gameTimeMs,
                                                clock_.frameDeltaMs, runtime_.currentTaskId())) {
                return std::move(*result);
            }
        }
        break;
    }
    if (remaining_) {
        return remaining_(group, command, args);
    }
    const auto& groups = shippedNativeGroups();
    if (group < groups.size() && command < groups[group].size()) {
        throw StoryFormatError("no native handler for " + std::string(groups[group][command]));
    }
    throw StoryFormatError("unknown native group/command " + std::to_string(group) + "/" +
                           std::to_string(command));
}

// TI_DispatchStoryCall and Timer_SysCall. Linux 0x0809db60, 0x0809dba0 | Windows 0x004ce480, 0x004ce4a0
std::optional<NativeResult> GameNatives::dispatchTimer(std::uint16_t command, std::span<const Value> args) {
    if (command >= shippedNativeGroups()[NativeGroup::TI].size()) {
        return std::nullopt;
    }
    auto task = runtime_.currentTask();
    if (!task) {
        throw std::logic_error("TI native called without an active story task");
    }
    const auto op = static_cast<system::TimerCommand>(command);
    std::array<std::int32_t, 3> words{};
    auto count = std::min(words.size(), args.size());
    for (std::size_t i = 0; i < std::min<std::size_t>(count, timerOperands(op, args.size())); ++i) {
        auto word = inlinePayload(args[i]);
        if (!word) {
            return std::nullopt;
        }
        words[i] = *word;
    }

    TimerCall call{task->id, {}, pending_};
    pending_ = &call;
    try {
        // The timer records the calling engine (SE) and task id. TI's own group is only the callee.
        timers_.dispatch(NativeGroup::SE, task->id, op, std::span(words).first(count));
    } catch (...) {
        pending_ = call.outer;
        throw;
    }
    pending_ = call.outer;
    if (call.reply) {
        return nativeReturn(*call.reply);
    }
    return NativeResult{NativeAction::Wait};
}

// SB_SendIntegerResult. Linux 0x080a1140 | Windows timer result callbacks in TI_UpdateTimers 0x004cdff0
void GameNatives::sendResult(std::int32_t engine, std::int32_t call, std::int32_t value) {
    if (engine == NativeGroup::SE) {
        returnToTask(call, value);
    } else {
        timerServices_.sendResult(engine, call, value);
    }
}

// SB_ReturnInteger and SB_ReturnIntegerByTaskId. Linux 0x080a92c0, 0x080a94e0 | Windows 0x004c1e90, 0x004c1f90
void GameNatives::returnToTask(std::int32_t task, std::int32_t value) {
    for (auto* call = pending_; call; call = call->outer) {
        if (call->task == task) {
            call->reply = value;
            return;
        }
    }
    runtime_.resume(task, value);
}

} // namespace x3fl::story
