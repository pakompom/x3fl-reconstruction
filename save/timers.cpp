#include "timers.hpp"

#include "../engine3d/fixed_math.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <new>

namespace x3fl::save {
namespace {

namespace DelayFlag {
constexpr std::uint16_t Pooled = 1u << 1;
constexpr std::uint16_t Named = 1u << 2;
} // namespace DelayFlag

constexpr int kTimerLookaheadMs = 40;
constexpr int kWarpSlowdownThreshold = 1000;
constexpr int kWarpRecoveryThreshold = 200;
// TI_UpdateTimers scales the warp multiplier in Q16.16.
constexpr int kNormalWarp = 65536;
constexpr int kMinimumWarp = 19660;
constexpr int kWarpDecay = 45875;
constexpr int kWarpGrowth = 78643;
}

// Linux 0x0809d9b0 | Windows 0x004ce2a0 (Timer_Init pool)
Timers::Timers(ClockState& clock, TimerHost& host, RandomABI abi)
    : clock_(clock), host_(host), abi_(abi), free_(5000) {}

// Linux 0x0809d950 | Windows 0x004ce240
Delay* Timers::allocate(Queue& queue) {
    if (!free_.empty()) {
        queue.splice(queue.end(), free_, free_.begin());
        // ORIGINAL_BUG: Acquisition resets only the flags. An unnamed delay
        // can carry the previous occupant's ID into the TIME save record.
        queue.back().flags = DelayFlag::Pooled;
    } else {
        try {
            queue.emplace_back();
        } catch (const std::bad_alloc&) {
            return nullptr;
        }
    }
    return &queue.back();
}

// Linux 0x0809d900 | Windows inlined in TI_ClearDelays 0x004cdeb0
Timers::Queue::iterator Timers::release(Queue& queue, Queue::iterator entry) {
    auto next = std::next(entry);
    if (entry->flags & DelayFlag::Pooled) {
        free_.splice(free_.end(), queue, entry);
    } else {
        queue.erase(entry);
    }
    return next;
}

// Linux 0x080cc300 | Windows 0x0050bb50 (X_LongRandom)
int Timers::random(int exclusiveMaximum) {
    if (exclusiveMaximum <= 0) {
        return 0;
    }
    int draw = host_.nextCRand();
    // ORIGINAL_BEHAVIOR: [port] Both ports consume one CRT draw. Windows scales it, and Linux takes the remainder.
    if (abi_ == RandomABI::WindowsCRT) {
        return static_cast<int>(std::int64_t(draw) * exclusiveMaximum / 32768);
    }
    return draw % exclusiveMaximum;
}

// Linux 0x0809d4b0 | Windows 0x004cdbf0
void Timers::waitForStart(int engine, int call) {
    if (auto* delay = allocate(waiting_)) {
        delay->engine = static_cast<std::int16_t>(engine);
        delay->call = call;
    } else {
        host_.sendResult(engine, call, 0);
    }
}

// Linux 0x0809d510 | Windows 0x004cdca0 (TI_Delay)
void Timers::addDelay(int engine, int call, int delayMs, const int* id) {
    auto start = clock_.gameTimeMs;
    // ORIGINAL_BEHAVIOR: Even a plain delay requests jitter. A zero delay still
    // advances rand(), because a bound of one is positive.
    auto bound = static_cast<std::int16_t>(delayMs < 4096 ? delayMs / 16 + 1 : 256);
    auto jitter = static_cast<std::int16_t>(random(bound));
    if (auto* delay = allocate(scheduled_)) {
        delay->deadline = engine3d::add(engine3d::add(start, delayMs), jitter);
        delay->engine = static_cast<std::int16_t>(engine);
        delay->call = call;
        if (id) {
            delay->flags |= DelayFlag::Named;
            delay->id = *id;
        }
        if (indexLastDelay()) {
            return;
        }
    }
    host_.sendResult(engine, call, 0);
}

void Timers::schedule(int engine, int call, int delayMs) {
    addDelay(engine, call, delayMs, nullptr);
}

// Linux 0x0809d5b0 | Windows 0x004cddb0
void Timers::scheduleNamed(int engine, int call, int delayMs, int id) {
    addDelay(engine, call, delayMs, &id);
}

bool Timers::indexLastDelay() {
    auto it = std::prev(scheduled_.end());
    it->order = nextOrder_++;
    it->byDeadline = deadlines_.end();
    try {
        it->byDeadline = deadlines_.emplace(it->deadline, it);
        if (it->flags & DelayFlag::Named) {
            it->byName = names_.emplace(it->id, it);
        }
        return true;
    } catch (const std::bad_alloc&) {
        if (it->byDeadline != deadlines_.end()) {
            deadlines_.erase(it->byDeadline);
        }
        release(scheduled_, it);
        return false;
    }
}

Timers::Queue::iterator Timers::deliver(Queue::iterator entry, int value) {
    host_.sendResult(entry->engine, entry->call, value);
    deadlines_.erase(entry->byDeadline);
    if (entry->flags & DelayFlag::Named) {
        names_.erase(entry->byName);
    }
    return release(scheduled_, entry);
}

// Linux 0x0809d5f0 | Windows 0x004cdde0
void Timers::cancelNamed(int id) {
    // Locate the first match again after every reply since a callback can schedule another named timer.
    for (auto it = names_.lower_bound(id); it != names_.end() && it->first == std::uint32_t(id);
         it = names_.lower_bound(id)) {
        auto entry = it->second;
        // ORIGINAL_BEHAVIOR: Each matching delay replies with its signed remaining time,
        // which can be negative if the deadline has already passed.
        deliver(entry, engine3d::sub(entry->deadline, clock_.gameTimeMs));
    }
}

void Timers::wakeWaiting() {
    while (!waiting_.empty()) {
        auto& delay = waiting_.front();
        host_.sendResult(delay.engine, delay.call, 0);
        release(waiting_, waiting_.begin());
    }
}

// Linux 0x0809d670 | Windows 0x004cdeb0
void Timers::clear() {
    wakeWaiting();
    while (!scheduled_.empty()) {
        deliver(scheduled_.begin(), 0);
    }
}

// Linux 0x0809d720 | Windows 0x004cdff0
void Timers::update() {
    host_.updateClock();
    auto now = clock_.gameTimeMs;
    if (!waitingForStart) {
        wakeWaiting();
    }

    auto lookaheadMs = engine3d::fixedMul(kTimerLookaheadMs, clock_.timeScale);
    // Start at the most negative signed remaining time and wrap once through unsigned deadlines.
    // This also handles TI_SetAbsTime moving the clock backwards.
    // Large batches can be delivered directly in queue order with a single traversal.
    std::array<Queue::iterator, 256> ready;
    auto end = ready.begin();
    auto it = deadlines_.lower_bound(static_cast<std::uint32_t>(now) ^ 0x80000000u);
    for (auto left = deadlines_.size(); left && end != ready.end(); --left, ++it) {
        if (it == deadlines_.end()) {
            it = deadlines_.begin();
        }
        auto remaining = engine3d::sub(static_cast<int>(it->first), now);
        if (remaining > 0 && remaining >= lookaheadMs) {
            break;
        }
        *end++ = it->second;
    }
    // Resumed Story tasks run newest first, making the original insertion order observable.
    bool scan = end == ready.end();
    if (!scan) {
        std::sort(ready.begin(), end, [](auto a, auto b) { return a->order < b->order; });
    }
    auto candidate = ready.begin();
    auto cursor = scheduled_.begin();
    int upcomingTimers = 0;
    while (scan ? cursor != scheduled_.end() : candidate != end) {
        auto entry = scan ? cursor : *candidate++;
        auto remaining = engine3d::sub(entry->deadline, now);
        if (remaining > 0) {
            upcomingTimers += remaining < lookaheadMs;
            cursor = std::next(entry);
        } else {
            auto order = nextOrder_;
            auto count = scheduled_.size();
            cursor = deliver(entry, 0);
            // A reply can change other timers. Resume from the delivered entry in the live queue.
            if (order != nextOrder_ || scheduled_.size() + 1 < count) {
                scan = true;
            }
        }
    }
    if (clock_.timeScale < clock_.previousScale) {
        clock_.warpMultiplier = kNormalWarp;
    } else if (upcomingTimers > kWarpSlowdownThreshold) {
        clock_.warpMultiplier = std::max(kMinimumWarp, engine3d::fixedMul(kWarpDecay, clock_.warpMultiplier));
    } else if (upcomingTimers < kWarpRecoveryThreshold && clock_.warpMultiplier < kNormalWarp) {
        clock_.warpMultiplier = std::min(kNormalWarp, engine3d::fixedMul(kWarpGrowth, clock_.warpMultiplier));
    }
    clock_.previousScale = clock_.timeScale;
}

// Linux 0x0809dba0 | Windows 0x004ce4a0
void Timers::dispatch(int engine, int task, TimerCommand command, std::span<const std::int32_t> args) {
    auto arg = [&](std::size_t i) { return i < args.size() ? args[i] : 0; };
    int value = 0;
    switch (command) {
    case TimerCommand::Delay:
        schedule(engine, task,
                 args.size() == 2
                     ? engine3d::add(static_cast<std::int32_t>(std::uint32_t(arg(0)) * 1000), arg(1))
                     : arg(0));
        return;

    case TimerCommand::DelayRandom:
        schedule(engine, task, engine3d::add(arg(0), random(arg(1))));
        return;
    case TimerCommand::GetAbsTime:
        value = clock_.gameTimeMs;
        break;
    case TimerCommand::CmpTime:
        value = engine3d::sub(arg(0), arg(1));
        break;
    case TimerCommand::WaitForStart:
        waitForStart(engine, task);
        return;
    case TimerCommand::WaitForInterrupt:
        scheduleNamed(engine, task, arg(0), arg(1));
        return;
    case TimerCommand::WaitRandomForInterrupt:
        scheduleNamed(engine, task, engine3d::add(arg(0), random(arg(1))), arg(2));
        return;
    case TimerCommand::Interrupt:
        cancelNamed(arg(0));
        break;
    case TimerCommand::GetLastFrameDelay:
        value = clock_.frameDeltaMs;
        break;
    case TimerCommand::SetTimeWarpFactor:
        clock_.timeScale = arg(0);
        host_.syncGameTime();
        value = 1;
        break;
    case TimerCommand::GetTimeWarpFactor:
        value = clock_.timeScale;
        break;
    case TimerCommand::GetTimeWarpMultiplier:
        value = clock_.warpMultiplier;
        break;
    case TimerCommand::AddTime:
        value = engine3d::add(arg(0), arg(1));
        break;

    case TimerCommand::SetAbsTime:
        clock_.frameDeltaMs = 0;
        value = arg(0);
        clock_.gameTimeMs = value;
        host_.syncGameTime();
        break;

    case TimerCommand::GetRealTime:
        value = clock_.realTimeMs;
        break;
    case TimerCommand::ReadSystemClock:
        value = host_.readSystemClock();
        break;
    }
    host_.returnToTask(task, value);
}

// Linux 0x080557c0 | Windows 0x00478b30 (TIME block within P_Save)
void Timers::writeScheduled(Writer& out) const {
    out.cookie("TIME");
    // ORIGINAL_BEHAVIOR: The wait-for-start queue has no representation in saves.
    out.u32(out.checkedSize(scheduled_.size()));
    for (const auto& delay : scheduled_) {
        out.u32(delay.deadline);
        out.u32(static_cast<std::int32_t>(delay.engine));
        out.u32(delay.call);
        out.u32(delay.flags);
        out.u32(delay.id);
    }
}

// P_Load reads TIME before SB_LoadGame reopens the location. The queue outlives that VM.
void Timers::transferScheduledTo(Timers& destination) {
    if (this == &destination) {
        return;
    }
    for (auto& entry : scheduled_) {
        entry.order = destination.nextOrder_++;
        entry.byDeadline = destination.deadlines_.insert(deadlines_.extract(entry.byDeadline));
        if (entry.flags & DelayFlag::Named) {
            entry.byName = destination.names_.insert(names_.extract(entry.byName));
        }
        if (!(entry.flags & DelayFlag::Pooled)) {
            continue;
        }
        if (destination.free_.empty()) {
            entry.flags &= ~DelayFlag::Pooled;
        } else {
            free_.splice(free_.end(), destination.free_, destination.free_.begin());
        }
    }
    destination.scheduled_.splice(destination.scheduled_.end(), scheduled_);
}

// Linux 0x08055ef0 | Windows 0x00479550 (TIME block within P_Load)
bool Timers::readScheduled(Reader& in, std::int32_t highestNativeGroup) {
    if (!in.cookie("TIME")) {
        return false;
    }
    auto count = in.u32();
    for (std::uint32_t i = 0; i < count && in.good(); ++i) {
        auto* delay = allocate(scheduled_);
        if (!delay) {
            return false;
        }
        delay->deadline = static_cast<std::int32_t>(in.u32());
        delay->engine = static_cast<std::int16_t>(in.u32());
        delay->call = static_cast<std::int32_t>(in.u32());
        // ORIGINAL_BEHAVIOR: The current allocation supplies the pool bit. The
        // engine checks the signed group only after linking this delay.
        delay->flags |= static_cast<std::uint16_t>(in.u32()) & ~DelayFlag::Pooled;
        delay->id = static_cast<std::int32_t>(in.u32());
        if (!indexLastDelay() || delay->engine > highestNativeGroup) {
            return false;
        }
    }
    return in.good();
}

} // namespace x3fl::save
