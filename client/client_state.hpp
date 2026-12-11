#pragma once

#include "../story/runtime.hpp"
#include "../system/hash_table.hpp"
#include "input.hpp"
#include "startup.hpp"

namespace x3fl::client {

struct ReplyContext {
    int id{};
    int objectId{};
    bool received{};
    story::Value value;
};

struct Benchmark {
    bool active{};
    int scene{};
    int startTime{};
    std::uint32_t frameCount{};

    struct Sample {
        float average{};
        float minimum{};
        float maximum{};
    };

    std::map<int, Sample> samples;
    std::string display;
    void start(int scene, int gameTime, std::uint32_t& profilingFlags);
    void stop(int gameTime, std::uint32_t& profilingFlags);
    void frame(int gameTime, unsigned averageFps, std::uint32_t profilingFlags);
};

struct ClientState {
    enum Flag : std::uint32_t { Paused = 1, SuppressResumeKey = 2, SaveRequested = 4 };

    LocationRequest current;
    LocationRequest next;
    std::string locationName;
    std::optional<std::string> storyString;
    std::uint32_t flags{};
    bool modified{true};
    bool exitLocation{};
    bool screenshotPending{};
    bool received{};
    int saveSlot{};
    int saveParameter{};
    int saveOptions{};
    std::string gameName;
    std::string secondName;
    story::Value replyValue;
    ControlMatrix matrix;
    CursorSteering cursor;
    Benchmark benchmark;

    ReplyContext* CL_AllocateReplyContext(int objectId);
    ReplyContext* CL_FindReplyContextByObject(int objectId);
    ReplyContext* CL_FindReplyContextById(int id);
    void CL_UnregisterReplyContext(ReplyContext& reply);
    void CL_SetReplyValue(int cookie, int value);
    void CL_SetReplyString(int cookie, std::optional<std::string_view> value);
    bool CL_IsGameModified(bool storyModified) const;

private:
    system::HashTable<std::unique_ptr<ReplyContext>> byId_;
    system::HashTable<ReplyContext*> byObject_;
};

struct LeaveGame {
    std::int16_t reason;
    std::string context;
};

[[noreturn]] inline void P_Leave(int reason, std::string context = {}) {
    throw LeaveGame{static_cast<std::int16_t>(reason), std::move(context)};
}

} // namespace x3fl::client
