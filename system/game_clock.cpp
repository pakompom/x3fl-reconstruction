#include "game_clock.hpp"

#include "../engine3d/fixed_math.hpp"

#include <algorithm>
#include <ctime>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace x3fl::system {
namespace {
using engine3d::add;
using engine3d::fixedMul;
using engine3d::sub;

#ifdef _WIN32
std::optional<std::int64_t> performanceCounter() {
    LARGE_INTEGER tick;
    if (!QueryPerformanceCounter(&tick)) {
        return {};
    }
    return tick.QuadPart;
}

std::int64_t performanceFrequency() {
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    return frequency.QuadPart;
}
#else
std::optional<std::int64_t> realtimeMilliseconds() {
    timespec now{};
    if (clock_gettime(CLOCK_REALTIME, &now) != 0) {
        return {};
    }
    // ORIGINAL_BEHAVIOR: [port] Linux multiplies realtime seconds in a 32-bit register before widening.
    // Windows measures elapsed time with its performance counter.
    auto secondsMs = static_cast<std::int32_t>(static_cast<std::uint32_t>(now.tv_sec) * 1000u);
    return std::int64_t(secondsMs) + now.tv_nsec / 1000000;
}
#endif

int advance(int now, int& previous) {
    const auto delta = sub(now, previous);
    previous = now;
    return delta > 0 && delta <= 32767 ? delta : 1;
}
}

GameClock::GameClock(save::ClockState& clock)
#ifdef _WIN32
    : GameClock(clock, ClockPlatform::WindowsPerformanceCounter, performanceCounter, performanceFrequency()){}
#else
    : GameClock(clock, ClockPlatform::LinuxRealtime, realtimeMilliseconds, 1000) {
}
#endif

      GameClock::GameClock(save::ClockState & clock, ClockPlatform platform, Counter counter,
                           std::int64_t frequency)
    : state_(clock), platform_(platform), counter_(std::move(counter)), divisor_(frequency / 1000) {
    if (!counter_ || divisor_ < 1) {
        throw std::invalid_argument("game clock requires a millisecond counter");
    }
}

// Linux 0x08168560 | Windows 0x00500530
void GameClock::S_InitGameClocks() {
    state_.timeScale = 65536;
    if (auto tick = counter_()) {
        baseline_ = *tick;
        S_ResetFrameTimers();
    }
}

// Linux 0x081683e0 | Windows 0x005003a0
std::int32_t GameClock::S_UpdateGameClocks() {
    auto tick = counter_();
    if (!tick) {
        return 0;
    }
    auto elapsed = *tick - baseline_;
    if (platform_ == ClockPlatform::WindowsPerformanceCounter) {
        while (elapsed / divisor_ == 0) {
            tick = counter_();
            if (!tick) {
                return 0;
            }
            elapsed = *tick - baseline_;
        }
    }
    const auto ms = static_cast<std::int32_t>(elapsed / divisor_);
    baseline_ = *tick - elapsed % divisor_;
    state_.realTimeMs = add(state_.realTimeMs, ms);
    if (nextStep_) {
        state_.gameTimeMs = add(state_.gameTimeMs, std::exchange(nextStep_, 0));
    } else {
        // ORIGINAL_BEHAVIOR: [port] Linux advances game time on repeated calls in one wall-clock millisecond.
        // Windows waits for a new millisecond and applies TI's adaptive warp multiplier.
        int scale = state_.timeScale;
        if (platform_ == ClockPlatform::WindowsPerformanceCounter) {
            scale = fixedMul(scale, state_.warpMultiplier);
        }
        state_.gameTimeMs = add(state_.gameTimeMs, fixedMul(std::clamp(ms, 1, 200), scale));
    }
    if (timeChanged) {
        timeChanged();
    }
    return state_.realTimeMs;
}

// Linux 0x08168620 | Windows inlined in X_UpdateClock 0x0050bb80
std::int32_t GameClock::S_AdvanceGameFrameTimer() {
    S_UpdateGameClocks();
    return advance(state_.gameTimeMs, previousGame_);
}

// Linux 0x08168660 | Windows inlined in X_UpdateClock 0x0050bb80
std::int32_t GameClock::S_AdvanceRealFrameTimer() {
    return advance(state_.realTimeMs, previousReal_);
}

// Linux 0x08168540 | Windows 0x00500500
void GameClock::S_ResetFrameTimers() {
    S_AdvanceGameFrameTimer();
    previousReal_ = state_.realTimeMs;
}

// Linux 0x081686e0 | Windows 0x005005b0
void GameClock::S_updateFpsTimer() {
    if (frameNumber <= lastFpsFrame_) {
        return;
    }
    if (realFrameDelta) {
        instantaneousFps = 1000 / realFrameDelta;
        fpsElapsed_ += realFrameDelta;
    }
    if (fpsElapsed_ >= 1000) {
        averageFps = static_cast<std::uint32_t>(static_cast<float>(1000u * (frameNumber - fpsStartFrame_)) /
                                                static_cast<float>(fpsElapsed_));
        fpsStartFrame_ = frameNumber;
        fpsElapsed_ = 0;
    }
    lastFpsFrame_ = frameNumber;
}

// Linux 0x080cc410 | Windows 0x0050bb80
void GameClock::X_UpdateClock() {
    state_.frameDeltaMs = S_AdvanceGameFrameTimer();
    realFrameDelta = S_AdvanceRealFrameTimer();
    S_updateFpsTimer();
    if (timeChanged) {
        timeChanged();
    }
}

} // namespace x3fl::system
