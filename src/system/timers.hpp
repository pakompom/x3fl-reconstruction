#pragma once

#include "game_clock.hpp"
#include "random.hpp"

#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <span>

namespace x3fl::system {

struct Delay {
    std::int32_t deadline{};
    std::int32_t call{};
    std::int32_t id{};
    std::int16_t engine{};
    std::uint16_t flags{};
};

enum class TimerCommand {
    Delay,
    DelayRandom,
    GetAbsTime,
    CmpTime,
    WaitForStart,
    WaitForInterrupt,
    WaitRandomForInterrupt,
    Interrupt,
    GetLastFrameDelay,
    SetTimeWarpFactor,
    GetTimeWarpFactor,
    GetTimeWarpMultiplier,
    AddTime,
    SetAbsTime,
    GetRealTime,
    ReadSystemClock
};

class TimerServices {
public:
    virtual ~TimerServices() = default;
    virtual void sendResult(std::int32_t engine, std::int32_t call, std::int32_t value) = 0;
    virtual void updateClock() = 0; // X_UpdateClock

    virtual void syncGameTime() {}

    virtual std::int32_t readSystemClock() = 0; // S_UpdateGameClocks
    virtual int nextCRand() = 0;                // Shared with all other users of the target CRT's rand().
};

class TimerHost : public TimerServices {
public:
    virtual void returnToTask(std::int32_t task, std::int32_t value) = 0;
};

class Timers {
public:
    Timers(ClockState& clock, TimerHost& host, RandomABI abi);
    Timers(const Timers&) = delete;
    bool waitingForStart{};
    void waitForStart(int engine, int call);

    void schedule(int engine, int call, int delayMs);
    void scheduleNamed(int engine, int call, int delayMs, int id);
    void cancelNamed(int id);
    void clear();
    void update();
    int random(int exclusiveMaximum); // X_LongRandom shares the CRT stream with the story engine.
    void dispatch(int engine, int task, TimerCommand command, std::span<const std::int32_t> args);
    void transferScheduledTo(Timers& destination);
    bool restoreScheduled(Delay delay);

    std::size_t scheduledCount() const {
        return scheduled_.size();
    }

    void forEachScheduled(auto&& visit) const {
        for (const Delay& delay : scheduled_) {
            visit(delay);
        }
    }

private:
    struct Entry;
    using Queue = std::list<Entry>;
    using Index = std::multimap<std::uint32_t, Queue::iterator>;

    struct Entry : Delay {
        std::uint64_t order{};
        Index::iterator byDeadline, byName;
    };

    void addDelay(int engine, int call, int delayMs, const int* id);
    bool indexLastDelay();
    Queue::iterator deliver(Queue::iterator entry, int value);
    void wakeWaiting();
    Delay* allocate(Queue& queue);
    Queue::iterator release(Queue& queue, Queue::iterator entry);
    ClockState& clock_;
    TimerHost& host_;
    RandomABI abi_;
    Queue free_;
    Queue scheduled_;
    Queue waiting_;
    Index deadlines_;
    Index names_;
    std::uint64_t nextOrder_{};
};

} // namespace x3fl::system
