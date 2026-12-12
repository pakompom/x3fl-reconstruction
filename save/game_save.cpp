#include "game_save.hpp"

#include "gzip.hpp"
#include "system/timers.hpp"

#include <chrono>
#include <cstdio>
#include <utility>

namespace x3fl::save {
namespace {
namespace fs = std::filesystem;
constexpr int kFirstAutosaveFile = kManualSlotCount + 1;
constexpr int kTemporarySaveFile = 99;
constexpr std::uint32_t kMaxTitleBytes = 1000;
constexpr std::uint32_t kMaxStoryNameBytes = 100;

fs::path slotFile(const fs::path& directory, std::int64_t number) {
    char name[40];
    std::snprintf(name, sizeof(name), "X%02lld.sav", static_cast<long long>(number));
    return directory / name;
}

struct SlotHeader : SaveTitle {
    std::string storyLocation;
    std::int32_t compileMarker{};
};

bool readTitle(Reader& in, bool listing, SlotHeader& title) {
    if (!in.cookie("XSA3")) {
        return false;
    }
    // ORIGINAL_BUG: A 1000-byte title or 100-byte story name loads, but
    // X2_LoadSaveNames treats that same slot as empty.
    const auto nameLimit = listing ? kMaxTitleBytes - 1 : kMaxTitleBytes;
    const auto storyNameLimit = listing ? kMaxStoryNameBytes - 1 : kMaxStoryNameBytes;
    if (!in.text(title.gameName, nameLimit) || !in.text(title.secondName, nameLimit) ||
        !in.text(title.storyLocation, storyNameLimit)) {
        return false;
    }
    title.compileMarker = static_cast<std::int32_t>(in.u32());
    title.saveParameter = static_cast<std::int32_t>(in.u32());
    return in.good();
}

// Linux 0x080557c0 | Windows 0x00478b30 (TIME block within P_Save)
void writeScheduled(Writer& out, const system::Timers& timers) {
    out.cookie("TIME");
    // ORIGINAL_BEHAVIOR: The wait-for-start queue has no representation in saves.
    out.u32(out.checkedSize(timers.scheduledCount()));
    timers.forEachScheduled([&](const system::Delay& delay) {
        out.u32(delay.deadline);
        out.u32(static_cast<std::int32_t>(delay.engine));
        out.u32(delay.call);
        out.u32(delay.flags);
        out.u32(delay.id);
    });
}

// Linux 0x08055ef0 | Windows 0x00479550 (TIME block within P_Load)
bool readScheduled(Reader& in, system::Timers& timers, std::int32_t highestNativeGroup) {
    if (!in.cookie("TIME")) {
        return false;
    }
    auto count = in.u32();
    for (std::uint32_t i = 0; i < count && in.good(); ++i) {
        system::Delay delay;
        delay.deadline = static_cast<std::int32_t>(in.u32());
        delay.engine = static_cast<std::int16_t>(in.u32());
        delay.call = static_cast<std::int32_t>(in.u32());
        delay.flags = static_cast<std::uint16_t>(in.u32());
        delay.id = static_cast<std::int32_t>(in.u32());
        // ORIGINAL_BEHAVIOR: The engine checks the signed group only after linking this delay.
        if (!timers.restoreScheduled(delay) || delay.engine > highestNativeGroup) {
            return false;
        }
    }
    return in.good();
}

bool nonemptyFile(const fs::path& path) {
    std::error_code error;
    auto size = fs::file_size(path, error);
    return !error && size > 0;
}

// Linux 0x080557c0 | Windows 0x00478b30 (slot publication in P_Save)
bool publishSlot(const fs::path& directory, int slot) {
    std::error_code error;
    std::int64_t destination = std::int64_t(slot) + 1;
    if (slot >= kManualSlotCount) {
        // ORIGINAL_BEHAVIOR: Every slot >=10 requests autosave rotation. Empty
        // files count as holes.
        destination = kFirstAutosaveFile;
        for (int n = kFirstAutosaveFile; n <= kSlotCount; ++n) {
            auto old = slotFile(directory, n);
            if (!nonemptyFile(old)) {
                continue;
            }
            if (destination < n) {
                fs::rename(old, slotFile(directory, destination), error);
                if (error) {
                    return false;
                }
            }
            ++destination;
        }
        if (destination > kSlotCount) {
            for (int n = kFirstAutosaveFile + 1; n <= kSlotCount; ++n) {
                fs::rename(slotFile(directory, n), slotFile(directory, n - 1), error);
                if (error) {
                    return false;
                }
            }
            destination = kSlotCount;
        }
    }
    auto target = slotFile(directory, destination);
    // ORIGINAL_DEVIATION: Retail deletes the occupied destination before renaming the temporary file.
    // Replace the previous slot in a single rename.
    fs::rename(slotFile(directory, kTemporarySaveFile), target, error);
    return !error;
}
}

// Linux 0x080557c0 | Windows 0x00478b30 (P_Save)
bool saveSlot(const fs::path& directory, int slot, const SaveTitle& title, GameSaveState& state,
              GameSaveHost& host) {
    host.pauseMovies();
    host.clearEffects();
    host.freeActiveEffectObjects();
    host.evictUnusedBodies(true);
    std::error_code error;
    fs::create_directory(directory, error);
    Gzip file(slotFile(directory, kTemporarySaveFile), "wb");
    if (!file) {
        return false;
    }
    auto out = file.writer();
    host.captureStoryState(state.story);
    out.cookie("XSA3");
    // ORIGINAL_DEVIATION: Retail writes strings larger than its load limits. Reject those saves.
    out.text(title.gameName, kMaxTitleBytes);
    out.text(title.secondName, kMaxTitleBytes);
    out.text(state.story.location, kMaxStoryNameBytes);
    out.u32(state.story.compileMarker);
    out.u32(title.saveParameter);
    out.u32(state.locationObject);
    out.u32(state.locationParameter);
    out.cookie("SYSB");
    out.u32(state.clock.frameDeltaMs);
    out.u32(state.clock.gameTimeMs);
    out.u32(state.clock.realTimeMs);
    out.u32(state.clock.timeScale);
    out.u32(state.language);
    out.u32(state.systemTimer);
    writeScheduled(out, state.timers);
    if (!writeStory(out, state.story) || !writeSceneState(out, state.scene, state.catalog, host) ||
        !writeMovies(out, state.movies) || !writeGalaxy(out, state.galaxy) ||
        !writeSectors(out, state.sectors, host)) {
        return false;
    }

    // ORIGINAL_BUG: The save path ignores instrument and sound section failure returns.
    // The matching load failures abort the load. The final writer check still catches I/O errors.
    if (state.instruments) {
        writeInstruments(out, *state.instruments, host);
    }
    writeSound(out, state.sound);
    out.cookie("/XSA");
    // ORIGINAL_DEVIATION: Retail proceeds to publish after a failed footer write or close.
    // Keep the previous slot when writing or closing the temporary file fails.
    if (!file.close() || !out.good()) {
        return false;
    }
    bool renamed = publishSlot(directory, slot);
    host.resetFrameTimers();
    return renamed;
}

// Linux 0x08055ef0 | Windows 0x00479550 (P_Load)
bool loadSlot(const fs::path& directory, int slot, GameSaveState& state, GameSaveHost& host) {
    host.pauseMovies();
    auto path = slotFile(directory, std::int64_t(slot) + 1);
    auto fail = [&]() {
        state.timers.clear();
        host.leaveOnLoadFailure(path, 29);
        return false;
    };
    Gzip file(path, "rb");
    if (!file) {
        return fail();
    }
    auto in = file.reader();
    SlotHeader title;
    if (!readTitle(in, false, title)) {
        return fail();
    }
    // ORIGINAL_BEHAVIOR: Loading retains the current language, compile marker,
    // save parameter and system timer.
    state.storyLocation = std::move(title.storyLocation);
    state.locationObject = static_cast<std::int32_t>(in.u32());
    state.locationParameter = static_cast<std::int32_t>(in.u32());
    if (!in.cookie("SYSB")) {
        return fail();
    }
    state.clock.frameDeltaMs = static_cast<std::int32_t>(in.u32());
    state.clock.gameTimeMs = static_cast<std::int32_t>(in.u32());
    state.clock.realTimeMs = static_cast<std::int32_t>(in.u32());
    state.clock.timeScale = static_cast<std::int32_t>(in.u32());
    in.u32();
    in.u32();
    if (!readScheduled(in, state.timers, host.highestNativeGroup()) ||
        !readStory(in, state.story,
                   [&](std::string_view location) { return host.loadStoryLocation(location); }) ||
        !host.installStoryState(state.story) || !readSceneState(in, state.scene, state.catalog, host) ||
        !host.installSceneState(state.scene) || !loadMovies(in, host) || !loadGalaxy(in, state.galaxy) ||
        !readSectors(in, state.sectors, state.scene, host) || !host.installSectorState(state.sectors)) {
        return fail();
    }
    state.instruments = host.createInstruments();
    if ((state.instruments && !readInstruments(in, *state.instruments, state.sectors, state.scene, host)) ||
        !loadSound(in, state.sound != nullptr, host) || !in.cookie("/XSA")) {
        return fail();
    }
    finishLoadedInstances(state.scene, host);
    host.resetFrameTimers();
    return true;
}

// Linux 0x080565c0 | Windows 0x00479b50 (X2_LoadSaveNames)
std::array<std::optional<SlotInfo>, kSlotCount> listSlots(const fs::path& directory) {
    std::array<std::optional<SlotInfo>, kSlotCount> result;
    for (std::size_t i = 0; i < result.size(); ++i) {
        auto path = slotFile(directory, static_cast<int>(i) + 1);
        Gzip file(path, "rb");
        if (!file) {
            continue;
        }
        auto in = file.reader();
        SlotHeader title;
        if (!readTitle(in, true, title)) {
            continue;
        }
        std::error_code error;
        auto stamp = fs::last_write_time(path, error);
        std::int32_t seconds = 0;
        if (!error) {
            auto sys = decltype(stamp)::clock::to_sys(stamp);
            seconds = static_cast<std::int32_t>(
                std::chrono::floor<std::chrono::seconds>(sys).time_since_epoch().count());
        }
        result[i] = SlotInfo{std::move(title.gameName), std::move(title.secondName), title.saveParameter,
                             title.compileMarker, seconds};
    }
    return result;
}

} // namespace x3fl::save
