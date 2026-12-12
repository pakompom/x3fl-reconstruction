#include "delta.hpp"
#include "engine3d/scene/scene_flags.hpp"

#include <cmath>

namespace x3fl::recording {
using namespace engine3d;

namespace {
float sceneScale(std::uint32_t fixedValue) {
    float scale = float(fixedValue) / 65536.f;
    if (scale >= 3000.f) {
        return scale;
    }
    if (scale > 300.f) {
        return 1000.f;
    }
    if (scale > 30.f) {
        return 100.f;
    }
    if (scale > 3.f) {
        return 10.f;
    }
    if (scale > 0.3) {
        return 1.f;
    }
    if (scale > 0.03) {
        return 0.1f;
    }
    if (scale > 0.003) {
        return 0.01f;
    }
    if (scale > 0.0003) {
        return 0.001f;
    }
    return scale > 0.00003 ? 0.0001f : scale;
}

template <class T> Word runtimeId(const system::HashTable<T>& table, int recorded) {
    auto* state = table.find(recorded);
    return state ? state->runtimeId : 0;
}
}

// RSCE in B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
void Recorder::State::replayScene(Word id, unsigned mask) {
    if (mask & RecordFlag::Erased) {
        // ORIGINAL_BUG: Scene deletion removes the matching INSTANCE snapshot. The scene lives to replay exit.
        instances.remove(id);
        return;
    }
    auto& state = entry(scenes, id);
    auto& graph = data.graph;
    auto* live = graph.findScene(state.runtimeId);
    if (!state.runtimeId) {
        live = graph.createScene();
        graph.setActive(*live, true);
        state.runtimeId = live->id;
    }
    readDelta(*in, mask, state);
    if (!live) {
        return;
    }
    if (mask & SceneField::Flags) {
        live->flags = state.flags;
    }
    if (mask & SceneField::SystemScale) {
        live->systemScale = sceneScale(state.systemScale);
    }
    if (mask & SceneField::Name) {
        live->name = state.name;
    }
}

// RINS in B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
void Recorder::State::replayInstance(Word id, unsigned mask) {
    auto& graph = data.graph;
    if (mask & RecordFlag::Erased) {
        if (auto removed = instances.remove(id)) {
            if (auto* node = graph.find(removed->runtimeId)) {
                graph.destroy(*node);
            }
        }
        return;
    }
    auto& snapshot = entry(instances, id);
    auto* node = graph.find(snapshot.runtimeId);
    if (snapshot.runtimeId && !node) {
        instances.remove(id);
        return;
    }
    if (!node) {
        node = (mask & RecordFlag::CreateLight) ? graph.createLight() : graph.createInstance();
        snapshot.runtimeId = node->id;
    }
    readDelta(*in, mask, snapshot);
    if (mask & InstanceField::Position) {
        node->position = snapshot.position;
    }
    if (mask & InstanceField::Rotation) {
        node->rotation = snapshot.rotation;
    }
    if (mask & InstanceField::Velocity) {
        node->velocity = snapshot.velocity;
    }
    if (mask & InstanceField::SoundPriority) {
        node->soundPriority = snapshot.soundPriority;
    }
    if (mask & InstanceField::SoundVolume) {
        node->soundVolume = snapshot.soundVolume;
    }
    if (mask & InstanceField::Flags) {
        node->flags = snapshot.flags & ~InstanceFlag::DeviceEnabled;
    }
    if (mask & InstanceField::Flags2) {
        node->flags2 = snapshot.flags2;
    }
    if (mask & InstanceField::Body) {
        bool rapidBox = (node->flags & InstanceFlag::CollisionBox) != 0;
        graph.setBody(*node, snapshot.body);
        if (rapidBox) {
            graph.makeCollisionBox(*node, 1);
        }
    }
    if (mask & InstanceField::Size) {
        node->size = snapshot.size;
    }
    if (mask & InstanceField::Scale) {
        graph.setScale(*node, snapshot.scale);
    }
    if (mask & InstanceField::Sound) {
        node->soundId = snapshot.sound;
    }
    if ((mask & InstanceField::BodyPart) && snapshot.bodyPart >= 0) {
        node->flags |= InstanceFlag::FixedBodyPart;
        node->bodyPartIndex = snapshot.bodyPart;
    }
    if (mask & InstanceField::LightColor) {
        node->lightColor = snapshot.lightColor;
        if (node->deviceLight && graph.jobs.updateDeviceLight) {
            graph.jobs.updateDeviceLight(*node);
        }
    }
    if (mask & InstanceField::LightAttenuation) {
        node->lightAttenuation = snapshot.lightAttenuation;
    }
    // ORIGINAL_BUG: Both ports read overrideEffect into the replay snapshot only.
    if (mask & InstanceField::LightRange) {
        node->lightRange = snapshot.lightRange;
    }
    if (mask & InstanceField::Flare) {
        node->lensflareType = snapshot.flare[0];
        node->lensflareAttenuation = snapshot.flare[1];
    }
    if (mask & InstanceField::Name) {
        node->name = snapshot.name ? system::GameString<0>(*snapshot.name, true) : system::GameString<0>{};
    }
    if (mask & InstanceField::Scene) {
        auto* scene = graph.findScene(runtimeId(scenes, snapshot.scene));
        if (scene && node->scene != scene) {
            graph.attach(*node, *scene);
        }
    }
    if (mask & InstanceField::Parent) {
        if (auto* parent = graph.find(runtimeId(instances, snapshot.parent))) {
            graph.attach(*node, *parent);
        }
    }
}

// RCAM in B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
void Recorder::State::replayCamera(Word id, unsigned mask) {
    auto& graph = data.graph;
    if (mask & RecordFlag::Erased) {
        if (auto removed = cameras.remove(id)) {
            if (auto* node = graph.find(removed->runtimeId)) {
                graph.destroy(*node);
            }
        }
        return;
    }
    auto& snapshot = entry(cameras, id);
    auto* node = graph.find(snapshot.runtimeId);
    if (snapshot.runtimeId && !node) {
        cameras.remove(id);
        return;
    }
    if (!node) {
        node = graph.createCamera();
        snapshot.runtimeId = node->id;
    }
    readDelta(*in, mask, snapshot);
    if (mask & CameraField::Position) {
        node->position = snapshot.position;
    }
    if (mask & CameraField::Rotation) {
        node->rotation = snapshot.rotation;
    }
    if (mask & CameraField::Priority) {
        node->priority = add(snapshot.priority, priority);
    }
    if (mask & CameraField::Flags) {
        node->cameraFlags = snapshot.flags & ~CameraFlag::Active;
    }
    if (mask & CameraField::Roll) {
        node->accumulatedRoll = snapshot.roll;
    }
    if (mask & CameraField::Viewport) {
        auto bound = [&](unsigned index) {
            auto axis = index & ~1u;
            return add(viewport[axis],
                       fixedMul(snapshot.viewport[index], sub(viewport[axis + 1], viewport[axis])));
        };
        graph.setViewportRect(*node, bound(2), bound(3), bound(0), bound(1));
    }
    if (mask & CameraField::Focus) {
        node->focus = snapshot.focus;
    }
    if (mask & CameraField::Background) {
        node->backgroundColor = snapshot.background;
    }
    if (mask & CameraField::DustScale) {
        node->dustScale = snapshot.dustScale;
    }
    if (mask & CameraField::DustRotation) {
        node->dustRotation = snapshot.dustRotation;
    }
    if (mask & CameraField::Aspect) {
        node->aspectX = snapshot.aspect[0];
        node->aspectY = snapshot.aspect[1];
    }
    if (mask & CameraField::Name) {
        node->name = snapshot.name ? system::GameString<0>(*snapshot.name, true) : system::GameString<0>{};
    }
    if (mask & CameraField::Scene) {
        if (auto* scene = graph.findScene(runtimeId(scenes, snapshot.scene))) {
            graph.attach(*node, *scene);
        }
    }
    if (snapshot.flags & CameraFlag::Active) {
        node->cameraFlags |= CameraFlag::Active;
    }
}

// RPGE in B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
void Recorder::State::replayGenerator(Word id, unsigned mask) {
    if (mask & RecordFlag::Erased) {
        // ORIGINAL_BUG: This drops only the recording's snapshot, as at the end of playback.
        generators.remove(id);
        return;
    }
    bool fresh = !generators.contains(id);
    auto& snapshot = entry(generators, id);
    if (fresh) {
        particles.createReplaySystem(id, gameTime);
    }
    auto* generator = particles.find(id);
    if (!generator) {
        return;
    }
    readDelta(*in, mask, snapshot);
    if (mask & GeneratorField::Type) {
        particles.setType(*generator, snapshot.type, gameTime);
    }
    if (mask & GeneratorField::Local) {
        generator->local = snapshot.local;
    }
    if (mask & GeneratorField::LocalRotation) {
        generator->localRotation = snapshot.localRotation;
    }
    if (mask & GeneratorField::RelativeSpeed) {
        generator->relativeSpeed = snapshot.relativeSpeed;
    }
    if (mask & GeneratorField::Scene) {
        generator->scene = data.graph.findScene(runtimeId(scenes, snapshot.scene));
    }
    if (mask & GeneratorField::EmitterTimes) {
        auto emitterCount = std::min(snapshot.emitterTimes.size(), generator->emitters.size());
        for (std::size_t i = 0; i < emitterCount; ++i) {
            generator->emitters[i].lastUpdate = add(snapshot.emitterTimes[i], timeOffset);
        }
    }
    // ORIGINAL_BEHAVIOR: The stored system timestamp stays in the snapshot. The emitter uses the scheduled frame time.
    auto velocity = snapshot.velocity;
    auto speed = truncateToWord(std::sqrt(float(velocity.x) * velocity.x + float(velocity.y) * velocity.y +
                                          float(velocity.z) * velocity.z));
    particles.emit(*generator, nextFrame, snapshot.position, snapshot.orientation, velocity, speed, 0);
}

// B3D_ReplayFrame. Linux 0x0806d790 | Windows 0x0048fa90
void Recorder::B3D_ReplayFrame() {
    auto& state = *state_;
    if (!isReplaying() || sub(state.gameTime, state.nextFrame) < 0) {
        return;
    }
    auto& in = *state.in;
    bool firstChunk = true;
    while (in.good()) {
        auto tagBytes = in.bytes(4);
        if (tagBytes.size() != 4) {
            break;
        }
        std::array<char, 4> cookie;
        std::copy_n(tagBytes.begin(), 4, cookie.begin());
        std::string_view tag(cookie.data(), cookie.size());
        if (firstChunk && tag == "RNAM") {
            if (!state.data.models.readDynamic(in)) {
                break;
            }
        } else if (tag == "RSCE" || tag == "RINS" || tag == "RCAM" || tag == "RPGE") {
            Word id = static_cast<Word>(in.u32());
            auto mask = in.u32();
            if (!id || !in.good()) {
                break;
            }
            if (tag == "RSCE") {
                state.replayScene(id, mask);
            } else if (tag == "RINS") {
                state.replayInstance(id, mask);
            } else if (tag == "RCAM") {
                state.replayCamera(id, mask);
            } else {
                state.replayGenerator(id, mask);
            }
        } else if (tag == "RFRA") {
            // ORIGINAL_BEHAVIOR: Each call plays at most one recorded frame even if the game clock has advanced past several.
            state.nextFrame = add(static_cast<Word>(in.u32()), state.timeOffset);
            state.particles.advance(state.gameTime);
            return;
        } else if (tag == "REND") {
            B3D_ExitReplay();
            return;
        } else if (!state.replayTexture(tag, canvas)) {
            // ORIGINAL_BEHAVIOR: An unknown tag consumes four bytes, advances particles and ends the current frame.
            state.particles.advance(state.gameTime);
            return;
        }
        firstChunk = false;
    }
    // ORIGINAL_DEVIATION: Retail leaves playback active at EOF without an end marker. Close the truncated replay.
    B3D_ExitReplay();
}

} // namespace x3fl::recording
