#include "live_scene.hpp"

#include "../audio/scene_sound.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../game_data.hpp"
#include "live_fields.hpp"

#include <algorithm>
#include <unordered_set>

namespace x3fl::save {
namespace {
using LiveInstance = engine3d::SceneInstance;
using JobScene = engine3d::JobScene;

template <class T> int id(const T* entry) {
    return entry ? entry->id : 0;
}

template <bool loading> struct GraphFields : detail::LiveFields<loading> {
    using detail::LiveFields<loading>::field;
    GameData& data;

    explicit GraphFields(GameData& game) : data(game) {}

    void field(Uv& uv, engine3d::Vec3& vector) {
        field(uv[0], vector.x);
        field(uv[1], vector.y);
    }

    void field(std::array<SceneWord, 4>& values, engine3d::Vec4& vector) {
        field(values[0], vector.x);
        field(values[1], vector.y);
        field(values[2], vector.z);
        field(values[3], vector.w);
    }

    void scene(SavedScene& record, JobScene& live) {
        field(record.flags, live.flags);
        field(record.ambientColor, live.ambientColor);
        if constexpr (loading) {
            live.systemScale = record.systemScale;
        } else {
            record.systemScale = live.systemScale;
        }
    }

    // TC_WriteAnimations and TC_ReadAnimations. Linux 0x080cfa30, 0x080cf780 | Windows 0x00514460, 0x00514240
    void texture(TextureAnimation& record, engine3d::InstanceTexture& animation) {
        field(record.definition, animation.definition);
        field(record.activeTexture, animation.activeTexture);
        field(record.startUv, animation.start);
        field(record.endUv, animation.end);
        field(record.rotationPivot, animation.pivot);
        field(record.translationDuration, animation.duration);
        field(record.rotationPeriod, animation.period);
        field(record.uvTransform, animation.uv);
        field(record.flags, animation.flags);
        field(record.startTime, animation.startTime);
        field(record.lastUpdate, animation.lastUpdate);
        field(record.frameStartOffset, animation.frameStartOffset);
        field(record.frameStopTime, animation.frameStopTime);
        field(record.activeMovie, animation.activeMovie);
        field(record.frameIndex, animation.frameIndex);
    }

    // B3D_SaveInst and B3D_LoadInst. Linux 0x08070b30, 0x08071c40 | Windows 0x00491cf0, 0x00493000
    void node(SceneInstance& record, LiveInstance& instance) {
        field(record.field08, instance.field08);
        field(record.field180, instance.field180);
        field(record.position, instance.position);
        field(record.rotation, instance.rotation);
        field(record.size, instance.size);
        field(record.scale, instance.scale);
        field(record.motionAngles, instance.motionAngles);
        field(record.scaledSize, instance.scaledSize);
        field(record.worldPosition, instance.worldPosition);
        field(record.worldRotation, instance.worldRotation);
        field(record.cameraPosition, instance.cameraPosition);
        field(record.cameraVelocity, instance.velocity);
        field(record.soundVelocity, instance.soundVelocity);
        field(record.soundPriority, instance.soundPriority);
        field(record.soundVolume, instance.soundVolume);
        field(record.appliedSoundVolume, instance.appliedSoundVolume);
        field(record.flags, instance.flags);
        field(record.flags2, instance.flags2);
        field(record.soundFlags, instance.soundFlags);
        field(record.soundReferenceDistance, instance.soundReferenceDistanceOffset);
        field(record.alphaOverride, instance.alphaOverride);
        field(record.qualityModifier, instance.qualityModifier);
        field(record.bodyId, instance.bodyId);
        field(record.soundId, instance.soundId);
        field(record.soundChannel, instance.soundChannel);
        field(record.bodyPartIndex, instance.bodyPartIndex);
        field(record.lightColor[0], instance.lightColor.x);
        field(record.lightColor[1], instance.lightColor.y);
        field(record.lightColor[2], instance.lightColor.z);
        field(record.cutIndex, instance.cutIndex);
        field(record.cutFlags, instance.cutFlags);
        field(record.cockpit, instance.cockpit);
        field(record.speechMarker, instance.speechMarker);
        field(record.lightRange, instance.lightRange);
        field(record.lightAttenuation, instance.lightAttenuation);
        field(record.shadowRange, instance.shadowRange);
        field(record.lensflareAttenuation, instance.lensflareAttenuation);
        field(record.overrideEffect, instance.overrideEffect);
        field(record.lensflareType, instance.lensflareType);
        field(record.collisionMesh, instance.collisionMesh);
        field(record.renderPass, instance.renderPass);
        field(record.colorModifier, instance.colorModifier);
        field(record.skin, instance.skin);
        field(record.detailLevel, instance.detailLevel);
        field(record.detailThreshold, instance.detailThreshold);
        field(record.jobStart, instance.startClock);
        field(record.jobUpdate, instance.updateClock);
        field(record.pathStart, instance.pathStart);
        field(record.pathEnd, instance.pathEnd);
        field(record.frameEvent, instance.frameEvent);
        field(record.jobFlags, instance.jobFlags);
        for (std::size_t i = 0; i < 4; ++i) {
            field(record.jobOrientation[i], instance.jobOrientation[i]);
        }
        field(record.jobVector1f0, instance.jobVector1f0);
        field(record.jobVector200, instance.jobVector200);
        for (std::size_t i = 0; i < record.jobFields210.size(); ++i) {
            field(record.jobFields210[i], instance.jobFields210[i]);
        }
        field(record.replyEngine, instance.replyEngine);
        field(record.replyCall, instance.replyCookie);
        field(record.pathIndex, instance.pathIndex);
        if constexpr (loading) {
            if (record.name) {
                instance.name = system::GameString<0>(*record.name, true);
            }
            instance.cut = record.cutId ? data.scenes.loadCut(record.cutId) : nullptr;
            instance.setLinkedCamera(data.graph.find(record.linkedJobInstance));
            instance.textures.resize(record.textures.size());
            if (instance.soundId) {
                audio::setBodySound(data.bodies, instance, instance.soundId);
            }
            if (instance.flags & engine3d::InstanceFlag::CollisionBox) {
                data.graph.makeCollisionBox(instance, instance.collisionMesh);
            }
        } else {
            record.id = instance.id;
            record.parentId = id(instance.parent);
            record.sceneId = id(instance.scene);
            if (instance.name.hasValue()) {
                record.name = instance.name.view();
            }
            record.cutId = id(instance.cut);
            record.linkedJobInstance = id(instance.linkedCamera());
            record.textures.resize(instance.textures.size());
        }
        for (std::size_t i = 0; i < record.textures.size(); ++i) {
            texture(record.textures[i], instance.textures[i]);
        }
        if (!(instance.flags & engine3d::InstanceFlag::Camera)) {
            if constexpr (!loading) {
                record.camera.reset();
            }
            return;
        }
        if (!record.camera) {
            record.camera.emplace();
        }
        auto& camera = *record.camera;
        field(camera.causticId, instance.causticId);
        field(camera.fade, instance.fadeValue);
        if (instance.causticId) {
            if (!camera.caustic) {
                camera.caustic.emplace();
            }
            texture(*camera.caustic, instance.causticAnimation);
        } else if constexpr (!loading) {
            camera.caustic.reset();
        }
        if constexpr (loading) {
            instance.setEnvironmentSource(data.graph.find(camera.environmentSource));
        } else {
            camera.environmentSource = id(instance.environmentSource());
        }
        field(camera.backgroundColor, instance.backgroundColor);
        field(camera.fogRgb, instance.fogColor);
        field(camera.fogStart, instance.fogStart);
        field(camera.fogEnd, instance.fogEnd);
        field(camera.previousFrameTime, instance.previousFrameTime);
        field(camera.previousPosition, instance.previousPosition);
        field(camera.previousRotation, instance.previousRotation);
        field(camera.forwardVelocity, instance.forwardVelocity);
        field(camera.dustScale, instance.dustScale);
        field(camera.dustRotation, instance.dustRotation);
        field(camera.flags, instance.cameraFlags);
        field(camera.accumulatedRoll, instance.accumulatedRoll);
        field(camera.yMin, instance.viewport[0]);
        field(camera.yMax, instance.viewport[1]);
        field(camera.xMin, instance.viewport[2]);
        field(camera.xMax, instance.viewport[3]);
        field(camera.focus, instance.focus);
        field(camera.priority, instance.priority);
        field(camera.aspectX, instance.aspectX);
        field(camera.aspectY, instance.aspectY);
    }

    // B3D_SaveGame and B3D_LoadGame, TAKE. Linux 0x08071520, 0x08072740 | Windows 0x00492600, 0x00493a30
    void take(SceneTake& record, engine3d::AnimationTake& live) {
        field(record.position, live.position);
        field(record.rotation, live.rotation);
        field(record.velocity, live.velocity);
        field(record.field70, live.field70);
        field(record.state, live.state);
        field(record.callbackGroup, live.replyEngine);
        field(record.callbackCookie, live.replyCookie);
        if constexpr (loading) {
            live.cut = data.scenes.findLoadedCut(record.cutId);
            live.scene = data.graph.findScene(record.sceneId);
            live.camera = data.graph.find(record.cameraId);
            live.instances.clear();
            live.instances.reserve(record.instances.size());
            for (auto key : record.instances) {
                live.instances.push_back(data.graph.find(key));
            }
        } else {
            record.id = live.id;
            record.cutId = id(live.cut);
            record.sceneId = id(live.scene);
            record.cameraId = id(live.camera);
            record.instances.clear();
            for (const auto* instance : live.instances) {
                record.instances.push_back(id(instance));
            }
        }
    }
};
} // namespace

// B3D_SaveGame. Linux 0x08071520 | Windows 0x00492600
void captureSceneGraph(GameData& data, SceneState& image) {
    GraphFields<false> fields{data};
    fields.field(image.flags, data.graph.flags);
    fields.field(image.fade, data.graph.fadeValue);
    fields.field(image.gamma, data.graph.gammaValue);
    image.lensflareScene = data.graph.lensflareSceneId;
    image.firstLight = data.graph.firstLightId;
    image.lensflareProbe = data.graph.lensflareProbeId;
    image.instances.clear();
    image.registrationOrder.clear();
    image.detached.clear();
    image.scenes.clear();
    auto collect = [&](const auto& self, LiveInstance& node) -> void {
        if (image.instances.contains(node.id)) {
            return;
        }
        auto& record = image.instances[node.id];
        fields.node(record, node);
        record.children.clear();
        image.registrationOrder.push_back(node.id);
        for (auto* child : node.children) {
            if (child) {
                record.children.push_back(child->id);
                self(self, *child);
            }
        }
    };
    for (auto* node : data.graph.jobs.detached) {
        if (node) {
            image.detached.push_back(node->id);
            collect(collect, *node);
        }
    }
    for (auto* scene : data.graph.jobs.scenes) {
        if (scene) {
            auto& record = image.scenes.emplace_back();
            record.id = scene->id;
            fields.scene(record, *scene);
            for (auto* node : scene->instances) {
                record.roots.push_back(node->id);
                collect(collect, *node);
            }
            for (auto* node : scene->cameras) {
                record.cameras.push_back(node->id);
                collect(collect, *node);
            }
        }
    }
    image.takes.clear();
    for (auto* live : data.graph.jobs.takes) {
        if (live) {
            fields.take(image.takes.emplace_back(), *live);
        }
    }
    image.cuts.clear();
    for (const auto& [key, cut] : data.scenes.loadedCuts()) {
        if (cut.flags & 1) {
            auto& record = image.cuts.emplace_back();
            record.id = key;
            record.flags = cut.flags;
            record.position = {cut.position.x, cut.position.y, cut.position.z};
            for (unsigned row = 0; row < 3; ++row) {
                std::copy_n(cut.rotation.rows[row].begin(), 3, record.rotation[row].begin());
            }
        }
    }
}

// B3D_LoadGame. Linux 0x08072740 | Windows 0x00493a30
bool restoreSceneGraph(GameData& data, SceneState& image) {
    auto& graph = data.graph;
    if (!graph.jobs.detached.empty() || !graph.jobs.scenes.empty() || !graph.jobs.takes.empty()) {
        return false;
    }
    GraphFields<true> fields{data};
    fields.field(image.flags, graph.flags);
    fields.field(image.fade, graph.fadeValue);
    fields.field(image.gamma, graph.gammaValue);
    for (auto& record : image.scenes) {
        auto* scene = graph.createSceneWithId(record.id);
        if (!scene) {
            graph.reset();
            return false;
        }
        fields.scene(record, *scene);
        scene->flags &= ~engine3d::SceneFlag::Active;
    }
    for (auto key : image.registrationOrder) {
        auto it = image.instances.find(key);
        if (it == image.instances.end() ||
            !graph.createInstanceWithId(key, (it->second.flags & engine3d::InstanceFlag::Camera) != 0)) {
            graph.reset();
            return false;
        }
    }
    if (image.registrationOrder.size() != image.instances.size()) {
        graph.reset();
        return false;
    }
    graph.firstLightId = graph.find(image.firstLight) ? image.firstLight : 0;
    for (auto key : image.registrationOrder) {
        fields.node(image.instances.at(key), *graph.find(key));
    }
    for (auto key : image.registrationOrder) {
        auto& record = image.instances.at(key);
        auto* node = graph.find(key);
        auto* scene = graph.findScene(record.sceneId);
        if (scene && (node->flags & engine3d::InstanceFlag::Camera)) {
            graph.attach(*node, *scene);
        } else if (auto* parent = graph.find(record.parentId)) {
            graph.attach(*node, *parent);
        } else if (!record.parentId && scene) {
            graph.attach(*node, *scene);
        }
    }
    // ORIGINAL_BEHAVIOR: A child can retain its parent after leaving the scene.
    // Restore its independent scene ID after all recursive attachments have run.
    for (auto key : image.registrationOrder) {
        auto* node = graph.find(key);
        if (node->parent) {
            node->scene = graph.findScene(image.instances.at(key).sceneId);
        }
    }
    for (auto& record : image.cuts) {
        if (auto* cut = data.scenes.findLoadedCut(record.id)) {
            cut->flags |= 1;
            fields.field(record.position, cut->position);
            fields.field(record.rotation, cut->rotation);
        }
    }
    for (auto& record : image.takes) {
        auto* take = graph.createTakeWithId(record.id);
        if (!take) {
            graph.reset();
            return false;
        }
        fields.take(record, *take);
    }
    // B3D_LoadGame links every list before it enables the active scenes. In particular,
    // adding a camera to an already active scene would turn on a saved inactive viewport.
    for (auto& record : image.scenes) {
        graph.findScene(record.id)->flags = record.flags;
    }
    graph.setDeviceObjectsEnabled(true);
    return true;
}

} // namespace x3fl::save
