#pragma once

#include "../save/timers.hpp"

#include <functional>
#include <optional>

namespace x3fl::system {

enum class ClockPlatform { LinuxRealtime, WindowsPerformanceCounter };

// Supplies the native clock in its own ticks. A missing value represents a failed QPC read.
using Counter = std::function<std::optional<std::int64_t>()>;

class GameClock {
public:
    explicit GameClock(save::ClockState& clock);
    GameClock(save::ClockState& clock, ClockPlatform platform, Counter counter, std::int64_t frequency);

    void S_InitGameClocks();
    std::int32_t S_UpdateGameClocks();
    void S_ResetFrameTimers();

    void S_OverrideNextGameTimeStep(std::int32_t step) {
        nextStep_ = step;
    }

    std::int32_t S_AdvanceGameFrameTimer();
    std::int32_t S_AdvanceRealFrameTimer();
    void S_updateFpsTimer();
    void X_UpdateClock();

    std::function<void()> timeChanged;
    std::int32_t realFrameDelta{};
    std::uint32_t frameNumber{};
    std::uint32_t averageFps{};
    std::uint32_t instantaneousFps{};

private:
    save::ClockState& state_;
    ClockPlatform platform_;
    Counter counter_;
    std::int64_t divisor_;
    std::int64_t baseline_{};
    std::int32_t nextStep_{};
    std::int32_t previousGame_{};
    std::int32_t previousReal_{};
    std::uint32_t lastFpsFrame_{};
    std::uint32_t fpsStartFrame_{};
    std::uint32_t fpsElapsed_{};
};

} // namespace x3fl::system
