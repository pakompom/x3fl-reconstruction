#include "engine3d/scene/scene_flags.hpp"
#include "frame_state.hpp"
#include "story/native/native_commands.hpp"

#include <cstdio>
#include <ctime>

namespace x3fl::recording {
using namespace engine3d;

Recorder::Recorder(GameData& data, effects::Particles& particles, std::filesystem::path directory)
    : state_(new State{data, particles, std::move(directory)}) {}

Recorder::~Recorder() {
    if (state_->data.graph.flags & SceneGraphFlag::Recording) {
        B3D_ExitRecording();
    }
    if (state_->data.graph.flags & SceneGraphFlag::Replay) {
        B3D_ExitReplay();
    }
}

void Recorder::setClock(int gameTime, int realTime) {
    state_->gameTime = gameTime;
    state_->realTime = realTime;
}

bool Recorder::isRecording() const {
    return state_->out && (state_->data.graph.flags & SceneGraphFlag::Recording);
}

bool Recorder::isReplaying() const {
    return state_->in && (state_->data.graph.flags & SceneGraphFlag::Replay);
}

void Recorder::State::close() {
    out.reset();
    in.reset();
    file.reset();
    scenes = {};
    instances = {};
    cameras = {};
    generators = {};
}

// B3D_InitRecording. Linux 0x08069980 | Windows 0x0048c360
bool Recorder::B3D_InitRecording(std::string_view name) {
    auto& state = *state_;
    if (state.data.graph.flags & (SceneGraphFlag::Recording | SceneGraphFlag::Replay)) {
        return false;
    }
    state.close();
    auto path = state.data.assets.resolvePath(std::string(name) + ".rec", &state.directory);
    state.file = std::make_unique<save::Gzip>(path, "wb");
    if (!*state.file) {
        state.close();
        return false;
    }
    state.data.graph.flags |= SceneGraphFlag::Recording;
    auto& out = state.out.emplace(state.file->writer());
    out.cookie("RECO");
    out.u32(1);
    out.u32(static_cast<std::uint32_t>(std::time(nullptr)));
    out.cookie("RNAM");
    if (!state.data.models.writeDynamic(out)) {
        return false;
    }
    state.bodyCount = state.data.models.dynamicBodyCount();
    state.cutCount = state.data.models.dynamicCutCount();
    out.cookie("RFRA");
    out.u32(state.realTime);
    return out.good();
}

// B3D_ExitRecording. Linux 0x08069bb0 | Windows 0x0048c620
void Recorder::B3D_ExitRecording() {
    auto& state = *state_;
    if (state.out) {
        state.out->cookie("REND");
    }
    state.close();
    state.data.graph.flags &= ~SceneGraphFlag::Recording;
}

// B3D_ReplayRecording. Linux 0x0806d090 | Windows 0x0048f4c0
bool Recorder::B3D_ReplayRecording(std::string_view name, int priority, int xmin, int xmax, int ymin,
                                   int ymax) {
    auto& state = *state_;
    if (state.data.graph.flags & (SceneGraphFlag::Recording | SceneGraphFlag::Replay)) {
        return false;
    }
    state.close();
    auto path = state.data.assets.resolvePath(std::string(name) + ".rec", &state.directory);
    state.file = std::make_unique<save::Gzip>(path, "rb");
    if (!*state.file) {
        state.close();
        return false;
    }
    state.priority = priority;
    state.viewport = {ymin, ymax, xmin, xmax};
    state.data.graph.flags |= SceneGraphFlag::Replay;
    auto& in = state.in.emplace(state.file->reader());
    // ORIGINAL_BUG: A wrong RECO or RNAM closes the file but leaves the replay flag set until B3D_ExitReplay.
    auto rejectHeader = [&] {
        state.in.reset();
        state.file.reset();
        return false;
    };
    if (!in.cookie("RECO")) {
        return rejectHeader();
    }
    in.u32();
    in.u32();
    if (!in.cookie("RNAM")) {
        return rejectHeader();
    }
    // ORIGINAL_BUG: A failed catalog load leaves the replay file open and the replay flag set.
    if (!state.data.models.readDynamic(in)) {
        return false;
    }
    if (!in.cookie("RFRA")) {
        B3D_ExitReplay();
        return false;
    }
    // ORIGINAL_BEHAVIOR: RFRA stores real time. Replay anchors the first frame to
    // game time and applies the same offset to subsequent frame timestamps.
    state.timeOffset = sub(state.gameTime, static_cast<Word>(in.u32()));
    state.nextFrame = state.gameTime;
    return in.good();
}

// B3D_ExitReplay. Linux 0x0806d430 | Windows 0x0048f7a0
void Recorder::B3D_ExitReplay() {
    auto& state = *state_;
    auto& graph = state.data.graph;
    auto destroyNodes = [&](auto& table) {
        for (auto id = table.nextKey(); id; id = table.nextKey(id)) {
            if (auto* node = graph.find(table.find(id)->runtimeId)) {
                graph.destroy(*node);
            }
        }
    };
    destroyNodes(state.instances);
    destroyNodes(state.cameras);
    for (auto id = state.scenes.nextKey(); id; id = state.scenes.nextKey(id)) {
        if (auto* scene = graph.findScene(state.scenes.find(id)->runtimeId)) {
            graph.destroy(*scene);
        }
    }
    // ORIGINAL_BUG: Exiting replay drops the generator snapshots but leaves their B3D systems allocated.
    state.close();
    graph.flags &= ~SceneGraphFlag::Replay;
}

// B3D_SysCall. Linux 0x080923e0 | Windows 0x004b0100
std::optional<story::NativeResult> Recorder::dispatch(const story::Program& program, std::uint16_t command,
                                                      std::span<const story::Value> args) {
    auto name = [&] {
        return args.empty() ? std::string_view{} : story::stringValue(program, args[0]).value_or("");
    };
    int result = 0;
    switch (command) {
    case story::B3D_MemStatistics:
        // ORIGINAL_BEHAVIOR: The release executables initialize all six B3D memory statistics to zero and never update them.
        // B3DB_InitState, Linux 0x0805f930 | Windows 0x00482ad0
        break;
    case story::B3D_InitRecording:
        B3D_InitRecording(name());
        break;
    case story::B3D_ExitRecording:
        if (state_->data.graph.flags & SceneGraphFlag::Recording) {
            B3D_ExitRecording();
        }
        break;
    case story::B3D_InitReplay:
        result = B3D_ReplayRecording(name(), story::nativeInteger(args, 1), story::nativeInteger(args, 2),
                                     story::nativeInteger(args, 3), story::nativeInteger(args, 4),
                                     story::nativeInteger(args, 5));
        break;
    case story::B3D_ExitReplay:
        if (state_->data.graph.flags & SceneGraphFlag::Replay) {
            B3D_ExitReplay();
        }
        break;
    case story::B3D_DumpUsedBodies: {
        auto& data = state_->data;
#ifdef _WIN32
        // The Windows build removed the developer trace loop after the flush.
        data.bodies.flushUnused(data.graph.jobs);
#else
        data.bodies.flushUnused(data.graph.jobs, [&](Word id, Word uses) {
            if (!data.bodies.report) {
                return;
            }
            char message[48];
            std::snprintf(message, sizeof(message), "%d %d", id, uses);
            data.bodies.report(message);
        });
#endif
        break;
    }
    default:
        return {};
    }
    return story::nativeReturn(result);
}

} // namespace x3fl::recording
