#pragma once

#include "../save/timers.hpp"
#include "../sector/galaxy.hpp"
#include "../sector/native_commands.hpp"
#include "asset_commands.hpp"
#include "diagnostics.hpp"
#include "file_commands.hpp"
#include "regexp.hpp"
#include "signatures.hpp"

namespace x3fl::story {

// The runtime and game systems outlive this binding. Use the same timer queue for
// frame updates and the TIME save section. The fallback owns the remaining groups.
class GameNatives final : private save::TimerHost {
public:
    GameNatives(Runtime& runtime, const vfs::AssetStore& assets, text::TextDatabase& texts,
                sector::GalaxyRoutes& routes, sector::SectorNativeCommands& sectorCommands,
                save::ClockState& clock, save::TimerServices& timerServices, save::RandomABI abi,
                NativeDispatch remaining, std::optional<std::filesystem::path> userDirectory = {});
    GameNatives(Runtime& runtime, const vfs::AssetStore& assets, text::TextDatabase& texts,
                sector::GalaxyRoutes& routes, sector::SectorNativeCommands* sectorCommands,
                save::ClockState& clock, save::TimerServices& timerServices, save::RandomABI abi,
                NativeDispatch remaining, std::optional<std::filesystem::path> userDirectory = {});
    GameNatives(const GameNatives&) = delete;
    ~GameNatives();
    GameNatives& operator=(const GameNatives&) = delete;

    const NativeDispatch& dispatch() & {
        return dispatch_;
    }

    bool owns(const Runtime& vm) const {
        return &vm == &runtime_;
    }

    NativeResult operator()(std::uint16_t group, std::uint16_t command, std::span<Value> args);

    save::Timers& timers() {
        return timers_;
    }

    StatsSigner signGameStats;

    void useDiagnostics(Diagnostics& diagnostics) {
        diagnostics_ = &diagnostics;
    }

private:
    struct TimerCall {
        TaskId task;
        std::optional<std::int32_t> reply;
        TimerCall* outer;
    };

    void sendResult(std::int32_t engine, std::int32_t call, std::int32_t value) override;
    void returnToTask(std::int32_t task, std::int32_t value) override;

    void updateClock() override {
        timerServices_.updateClock();
    }

    void syncGameTime() override {
        timerServices_.syncGameTime();
    }

    std::int32_t readSystemClock() override {
        return timerServices_.readSystemClock();
    }

    int nextCRand() override {
        return timerServices_.nextCRand();
    }

    std::optional<NativeResult> dispatchStory(std::uint16_t command, std::span<Value> args);
    std::optional<NativeResult> dispatchTimer(std::uint16_t command, std::span<const Value> args);

    Runtime& runtime_;
    const vfs::AssetStore& assets_;
    text::TextDatabase& texts_;
    sector::GalaxyRoutes& routes_;
    sector::SectorNativeCommands* sector_;
    save::ClockState& clock_;
    save::TimerServices& timerServices_;
    NativeDispatch remaining_;
    std::optional<std::filesystem::path> userDirectory_;
    TimerCall* pending_ = nullptr;
    save::Timers timers_;
    Diagnostics localDiagnostics_;
    Diagnostics* diagnostics_ = &localDiagnostics_;
    NativeDispatch dispatch_{std::ref(*this)};
    std::function<int(int)> random_ = [this](int bound) { return timers_.random(bound); };
};

} // namespace x3fl::story
