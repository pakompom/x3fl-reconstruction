#include "scene_sound.hpp"

#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "sound_flags.hpp"

#include <algorithm>

namespace x3fl::audio {

using namespace engine3d;

namespace {
// Linux 0x08075550 | Windows inlined in 0x00495e50
Word soundRange(Word size) {
    return wrap(6LL * size + 37000);
}
}

// Linux 0x0809bd20 | Windows 0x004b77d0 (listener selection)
SpatialSource spatialSource(const SceneInstance& node) {
    SpatialSource result{node.position, {}};
    if (node.scene) {
        for (auto* camera : node.scene->cameras) {
            if (!(camera->cameraFlags & CameraFlag::Listener)) {
                continue;
            }
            if (camera != &node) {
                const auto& right = camera->rotation.rows[0];
                result.listener = SpatialSource::Listener{camera->position, {right[0], right[1], right[2]}};
            }
            break;
        }
    }
    return result;
}

// Linux 0x080840e0 | Windows 0x004a3db0
bool setBodySound(BodyStore& bodies, SceneInstance& node, int id) {
    auto* body = bodies.load(node.bodyId);
    if (!body) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: Changing one instance's sound also replaces the shared body's sound defaults.
    body->sound = static_cast<std::int16_t>(id);
    body->soundFlags = 1;
    body->outerCone = 180;
    body->innerCone = 60;
    body->soundDirection = {0, 0, -kFixedOne};
    body->soundRangeMin = body->soundRangeMax = -1;
    body->soundVolumeMin = body->soundVolumeMax = 255;
    node.soundId = id;
    return true;
}

// B3D_SortInstanceDrawList. Linux 0x08075370 | Windows 0x00495cd0
void SceneSound::sortByPriority(JobScene& scene) {
    auto& nodes = scene.instances;
    bool sawSound = false;
    std::size_t firstSound{};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        auto& node = *nodes[i];
        if (node.soundId <= 0) {
            // ORIGINAL_BEHAVIOR: Silent entries following the first sound are prepended in reverse
            // traversal order. This reorders the scene's actual instance list for future passes.
            if (sawSound) {
                std::rotate(nodes.begin(), nodes.begin() + i, nodes.begin() + i + 1);
            }
            ++firstSound;
            continue;
        }
        sawSound = true;
        Word distance = length(node.cameraPosition);
        Word size = node.totalSize < 0 ? graph_.totalSize(node) : node.totalSize;
        node.soundPriority = 0;
        if (size <= 0 || distance <= 0 || distance >= soundRange(size)) {
            continue;
        }
        Word band = distance / sub(-4500, size) + 1;
        if (band > 0) {
            node.soundPriority = node.soundVolume;
        } else {
            auto divisor = static_cast<Word>(1u << (std::uint32_t(-std::int64_t(band)) & 31));
            node.soundPriority = static_cast<Word>(std::int64_t(node.soundVolume) / divisor);
        }
    }
    std::stable_sort(nodes.begin() + firstSound, nodes.end(),
                     [](auto* a, auto* b) { return a->soundPriority > b->soundPriority; });
}

// Linux 0x08075590 | Windows 0x00495e50
void SceneSound::start(SceneInstance& node, std::int16_t& active) {
    sound_.loadSample(node.soundId, EffectFlag::Looping | EffectFlag::Control3D);
    node.soundChannel = sound_.playSample({}, node.soundId, -1, 0, 0, 255, 0).nativeValue;
    if (node.soundChannel < 0) {
        node.soundId = 0;
        return;
    }
    const auto* body = bodies_.load(node.bodyId);
    if (!body) {
        // ORIGINAL_BUG: The sample has claimed a channel before the missing body is detected.
        node.soundId = 0;
        return;
    }
    ++active;
    SoundCone cone{static_cast<std::uint32_t>(body->outerCone),
                   static_cast<std::uint32_t>(body->innerCone),
                   body->soundDirection,
                   add(node.soundReferenceDistanceOffset, 4500),
                   -1,
                   node.soundVolume};
    output_.configure(node.soundChannel, cone, sound_.volumes().effectsVolume);
    constexpr auto kLoopStateMask =
        SceneSoundFlag::FirstLoopUpdate | SceneSoundFlag::SecondLoopUpdate | SceneSoundFlag::LoopStarted;
    node.soundFlags = (node.soundFlags & ~kLoopStateMask) | SceneSoundFlag::ChannelAllocated;
    node.appliedSoundVolume = node.soundVolume;
}

void SceneSound::stop(SceneInstance& node) {
    if ((node.soundFlags & SceneSoundFlag::ChannelAllocated) && node.soundId && node.soundChannel >= 0) {
        sound_.stopChannel(node.soundId, node.soundChannel);
    }
    node.soundChannel = -1;
    node.soundFlags &= ~SceneSoundFlag::ChannelAllocated;
}

// I3D_Make3DSound, already allocated channel. Linux 0x08075590 | Windows 0x00495e50
void SceneSound::updatePlaying(SceneInstance& node, const SceneInstance& camera, Word size) {
    Vec3 forward = forwardAxis(node.worldRotation);
    if (node.soundFlags & SceneSoundFlag::LineSource) {
        auto offset = dot(node.worldPosition - camera.position, forward);
        offset = std::min(size, std::max(sub(0, size), offset));
        auto closest = node.worldPosition - scale(forward, offset);
        output_.position(node.soundChannel, transformByRows(closest - camera.position, camera.rotation));
        output_.velocity(node.soundChannel, node.soundVelocity);
    } else {
        output_.position(node.soundChannel, node.cameraPosition);
        output_.velocity(node.soundChannel, node.soundVelocity);
        Basis relative;
        multiplyTransposed(node.worldRotation, camera.rotation, relative);
        output_.direction(node.soundChannel, Vec3{} - forwardAxis(relative));
    }
    if (node.appliedSoundVolume != node.soundVolume) {
        output_.channelVolume(node.soundChannel, static_cast<std::int16_t>(node.soundVolume),
                              sound_.volumes().effectsVolume);
    }
    node.appliedSoundVolume = node.soundVolume;
    // ORIGINAL_BEHAVIOR: The first two updates only arm the channel. The third starts the loop.
    if (!(node.soundFlags & SceneSoundFlag::FirstLoopUpdate)) {
        node.soundFlags |= SceneSoundFlag::FirstLoopUpdate;
    } else if (!(node.soundFlags & SceneSoundFlag::SecondLoopUpdate)) {
        node.soundFlags |= SceneSoundFlag::SecondLoopUpdate;
    } else if (!(node.soundFlags & SceneSoundFlag::LoopStarted)) {
        node.soundFlags |= SceneSoundFlag::LoopStarted;
        output_.startLooping(node.soundChannel);
    }
}

// Linux 0x08075590 | Windows 0x00495e50
void SceneSound::updateInstance(SceneInstance& node, const SceneInstance& camera, std::int16_t& active,
                                int limit) {
    if (node.soundId > 0) {
        auto size = node.totalSize < 0 ? graph_.totalSize(node) : node.totalSize;
        auto range = soundRange(size);
        auto distance = engine3d::distance(node.worldPosition, camera.position);
        bool enabled = !(node.soundFlags & SceneSoundFlag::Muted) && active < limit;
        // ORIGINAL_BEHAVIOR: At exactly the range an active sound survives and a new sound stays silent.
        if (node.soundFlags & SceneSoundFlag::ChannelAllocated) {
            if (!enabled || distance > range) {
                stop(node);
            } else {
                ++active;
                updatePlaying(node, camera, size);
            }
        } else if (enabled && distance < range) {
            start(node, active);
        }
    }
    for (auto* child : node.children) {
        updateInstance(*child, camera, active, limit);
    }
}

bool SceneSound::listening(const SceneInstance& camera) const {
    return (soundFlags_ & DeviceFlag::SceneSoundEnabled) && (camera.cameraFlags & CameraFlag::Listener);
}

// B3D_BeginDrawObjects. Linux 0x080749f0 | Windows 0x00495b90
void SceneSound::beginView(const SceneInstance& camera) {
    // ORIGINAL_BEHAVIOR: A failed listener update disables further setup and commits for the rest of the game.
    if (listenerAvailable_ && listening(camera)) {
        listenerAvailable_ = output_.resetListener();
    }
}

// B3D_EndDrawObjects. Linux 0x08074b70 | Windows inlined in 0x0048bbf0
void SceneSound::endView(const SceneInstance& camera) {
    if (listenerAvailable_ && listening(camera)) {
        listenerAvailable_ = output_.commitListener();
    }
}

// Sound phase of SC3D_UpdateVisibility. Linux 0x08077b60 | Windows 0x00497c40
void SceneSound::update(JobScene& scene, const SceneInstance& camera, int maxChannels) {
    if (!listening(camera)) {
        return;
    }
    sortByPriority(scene);
    std::int16_t active{};
    for (auto* node : scene.instances) {
        updateInstance(*node, camera, active, maxChannels);
    }
}

// Linux 0x080863f0 | Windows 0x004a60f0
void SceneSound::stopSceneChannels() {
    for (auto* scene : graph_.jobs.scenes) {
        // ORIGINAL_BEHAVIOR: The first inactive scene terminates the entire walk.
        if (!(scene->flags & SceneFlag::Active)) {
            break;
        }
        constexpr auto kActiveListener = CameraFlag::Active | CameraFlag::Listener;
        bool listening = std::ranges::any_of(scene->cameras, [](const auto* camera) {
            return (camera->cameraFlags & kActiveListener) == kActiveListener;
        });
        if (listening) {
            for (auto* node : scene->instances) {
                stop(*node);
            }
        }
    }
}
} // namespace x3fl::audio
