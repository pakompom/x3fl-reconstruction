#include "client_state.hpp"

#include "../engine3d/fixed_math.hpp"

#include <algorithm>
#include <cstdio>

namespace x3fl::client {

// CL_InitReplyContext and CL_AllocateReplyContext. Linux 0x08051e50, 0x08051ca0.
// Windows initializes the client's lookup tables in CL_InitClientState 0x00475e70.
ReplyContext* ClientState::CL_AllocateReplyContext(int objectId) {
    auto entry = std::make_unique<ReplyContext>();
    auto* reply = entry.get();
    reply->objectId = objectId;
    const int id = byId_.allocateKey(std::move(entry));
    if (!id) {
        return nullptr;
    }
    reply->id = id;
    byObject_.add(objectId, reply);
    return reply;
}

// Linux 0x08051d30 | Windows uses the integer-key table lookup at 0x00482710.
ReplyContext* ClientState::CL_FindReplyContextByObject(int objectId) {
    auto p = byObject_.find(objectId);
    return p ? *p : nullptr;
}

// Linux 0x08051d80 | Windows in CL_SetReplyValue 0x00478a30
ReplyContext* ClientState::CL_FindReplyContextById(int id) {
    auto p = byId_.find(id);
    return p ? p->get() : nullptr;
}

// Linux 0x08051e90 | Windows table removal 0x0050d5c0
void ClientState::CL_UnregisterReplyContext(ReplyContext& reply) {
    auto keepAlive = byId_.remove(reply.id);
    byObject_.remove(reply.objectId);
}

// Linux 0x080556b0 | Windows 0x00478a30
void ClientState::CL_SetReplyValue(int cookie, int value) {
    if (!cookie) {
        received = true;
        replyValue = value;
    } else if (auto* reply = CL_FindReplyContextById(cookie)) {
        reply->received = true;
        reply->value = value;
    }
}

// Linux 0x08055720 | Windows 0x00478ac0
void ClientState::CL_SetReplyString(int cookie, std::optional<std::string_view> text) {
    story::Value value = text ? story::Value(std::string(*text)) : story::Value(0);
    if (!cookie) {
        received = true;
        replyValue = std::move(value);
    } else if (auto* reply = CL_FindReplyContextById(cookie)) {
        reply->received = true;
        reply->value = std::move(value);
    }
}

// Linux 0x08051e10 | Windows in X2_SysCall 0x0047b680
bool ClientState::CL_IsGameModified(bool storyModified) const {
    return modified || storyModified;
}

// X2_StartBenchmarkScene and X2_StopBenchmarkScene in X2_SysCall. Linux 0x08058bc0 | Windows 0x0047b680
void Benchmark::start(int id, int gameTime, std::uint32_t& profilingFlags) {
    if (!(profilingFlags & system::ProfilingFlag::Benchmark)) {
        return;
    }
    startTime = gameTime;
    active = true;
    frameCount = 0;
    scene = id;
    profilingFlags |= system::ProfilingFlag::BenchmarkSceneActive;
}

void Benchmark::stop(int gameTime, std::uint32_t& profilingFlags) {
    if (!(profilingFlags & system::ProfilingFlag::Benchmark)) {
        return;
    }
    auto& sample = samples[scene];
    if (active) {
        const float elapsed = engine3d::fixedDiv(engine3d::sub(gameTime, startTime), 1000) / 65536.f;
        sample.average = static_cast<float>(frameCount) / elapsed;
        active = false;
        profilingFlags &= ~system::ProfilingFlag::BenchmarkSceneActive;
    }
    // ORIGINAL_BUG: Both executables immediately erase the average they have just calculated.
    sample = {};
}

// Benchmark block in CL_GameLoop. Linux 0x08054150 | Windows 0x00477c60
void Benchmark::frame(int gameTime, unsigned averageFps, std::uint32_t profilingFlags) {
    if (!active) {
        return;
    }
    ++frameCount;
    auto& sample = samples[scene];
    const auto fps = static_cast<float>(averageFps);
    if (!(profilingFlags & system::ProfilingFlag::ExcludeFromMinimumFps)) {
        if (sample.minimum != 0) {
            sample.minimum = std::min(sample.minimum, fps);
        } else if (averageFps > 1) {
            sample.minimum = fps;
        }
    }
    sample.maximum = std::max(sample.maximum, fps);
    const int ms = engine3d::add(engine3d::sub(gameTime, startTime), 3000);
    char text[800]{};
    std::snprintf(
        text, sizeof(text),
        "timecode:\t%02d:%02d:%03d\n\navg FPS:\t%3d\n\nmin FPS:\t%02.1f\nmax FPS:\t%02.1f\n\ntriangles processed:\t%d",
        ms / 60000 % 60, ms / 1000 % 60, ms % 1000, static_cast<int>(averageFps), sample.minimum,
        sample.maximum, 0);
    display = text;
}

} // namespace x3fl::client
