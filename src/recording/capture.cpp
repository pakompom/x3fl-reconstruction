#include "delta.hpp"
#include "engine3d/render/renderer.hpp"
#include "engine3d/scene/scene_flags.hpp"

namespace x3fl::recording {

// B3D_RecordInst. Linux 0x08069de0 | Windows 0x0048c850
void Recorder::State::B3D_RecordInst(SceneInstance& node) {
    if (!node.scene || !node.id) {
        return;
    }
    auto initial = instances.contains(node.id)
                       ? 0u
                       : RecordFlag::Created |
                             ((node.flags & engine3d::InstanceFlag::Light) ? RecordFlag::CreateLight : 0u);
    auto& previous = entry(instances, node.id);
    for (auto* camera : node.scene->cameras) {
        engine3d::transformPositionToCamera(node, *camera);
    }

    InstanceState next;
    next.parent = node.parent ? node.parent->id : 0;
    next.scene = node.scene->id;
    next.position = node.position;
    next.rotation = node.rotation;
    next.velocity = node.velocity;
    next.soundPriority = node.soundPriority;
    next.soundVolume = node.soundVolume;
    next.flags = node.flags;
    next.flags2 = node.flags2;
    next.body = node.bodyId;
    next.size = node.size;
    next.scale = node.scale;
    next.sound = node.soundId;
    next.bodyPart = node.bodyPartIndex;
    next.lightColor = node.lightColor;
    next.lightAttenuation = node.lightAttenuation;
    next.overrideEffect = node.overrideEffect;
    next.lightRange = node.lightRange;
    next.flare = {node.lensflareType, node.lensflareAttenuation};
    if (node.name.hasValue()) {
        next.name = node.name.view();
    }

    auto mask = initial | differences(previous, next);
    // ORIGINAL_BUG: The recorder compares the +0x08 word against a zeroed cache slot every frame.
    // Its mask bit carries no payload and the cache slot is never updated.
    if (node.field08) {
        mask |= InstanceField::Field08;
    }
    if (mask & InstanceField::Body) {
        mask |= InstanceField::Size;
    }
    if (mask) {
        writeDelta(*out, "RINS", node.id, mask, next);
    }
    previous = std::move(next);
    for (auto* child : node.children) {
        B3D_RecordInst(*child);
    }
}

// B3D_RecordCamera. Linux 0x0806abd0 | Windows 0x0048d2a0
void Recorder::State::B3D_RecordCamera(SceneInstance& camera) {
    if (!camera.scene || !camera.id) {
        return;
    }
    // ORIGINAL_BEHAVIOR: A new camera records its priority even when it is zero.
    auto initial = cameras.contains(camera.id) ? 0u : RecordFlag::Created | CameraField::Priority;
    auto& previous = entry(cameras, camera.id);
    CameraState next;
    next.scene = camera.scene->id;
    next.position = camera.position;
    next.rotation = camera.rotation;
    next.priority = camera.priority;
    next.flags = camera.cameraFlags;
    next.roll = camera.accumulatedRoll;
    next.viewport = camera.viewport;
    next.focus = camera.focus;
    next.background = camera.backgroundColor;
    next.dustScale = camera.dustScale;
    next.dustRotation = camera.dustRotation;
    next.aspect = {camera.aspectX, camera.aspectY};
    if (camera.name.hasValue()) {
        next.name = camera.name.view();
    }
    auto mask = initial | differences(previous, next);
    if (mask) {
        writeDelta(*out, "RCAM", camera.id, mask, next);
    }
    previous = std::move(next);
}

void Recorder::State::captureGenerator(const effects::Particles::System& generator) {
    if (!generator.id) {
        return;
    }
    auto initial = generators.contains(generator.id) ? 0u : RecordFlag::Created;
    auto& previous = entry(generators, generator.id);
    GeneratorState next;
    next.type = generator.type;
    next.local = generator.local;
    next.localRotation = generator.localRotation;
    next.relativeSpeed = generator.relativeSpeed;
    next.lastUpdate = generator.lastUpdate;
    next.position = generator.previousPosition;
    next.velocity = generator.previousVelocity;
    next.orientation = generator.previousOrientation;
    next.scene = generator.scene ? generator.scene->id : 0;
    for (const auto& emitter : generator.emitters) {
        next.emitterTimes.push_back(emitter.lastUpdate);
    }
    writeDelta(*out, "RPGE", generator.id, initial | differences(previous, next), next);
    previous = std::move(next);
}

// B3D_RecordFrame. Linux 0x0806b710 | Windows 0x0048daa0
void Recorder::B3D_RecordFrame() {
    auto& state = *state_;
    if (!isRecording()) {
        return;
    }
    auto& out = *state.out;
    auto& graph = state.data.graph;
    auto& models = state.data.models;
    out.cookie("RFRA");
    out.u32(state.realTime);
    if (state.bodyCount != models.dynamicBodyCount() || state.cutCount != models.dynamicCutCount()) {
        out.cookie("RNAM");
        models.writeDynamic(out);
        state.bodyCount = models.dynamicBodyCount();
        state.cutCount = models.dynamicCutCount();
    }
    for (auto* scene : graph.jobs.scenes) {
        if (!(scene->flags & engine3d::SceneFlag::Active) || scene->id == graph.lensflareSceneId) {
            continue;
        }
        auto initial = state.scenes.contains(scene->id) ? 0u : RecordFlag::Created;
        auto& previous = entry(state.scenes, scene->id);
        SceneState next;
        next.flags = scene->flags;
        next.systemScale = engine3d::truncateToWord(static_cast<float>(scene->systemScale * 65536.f));
        next.name = scene->name;
        writeDelta(out, "RSCE", scene->id, initial | differences(previous, next), next);
        previous = std::move(next);
        for (auto* node : scene->instances) {
            state.B3D_RecordInst(*node);
        }
        for (auto* camera : scene->cameras) {
            if (camera->cameraFlags & engine3d::CameraFlag::Active) {
                state.B3D_RecordCamera(*camera);
            }
        }
    }
    auto removeMissing = [&](auto& table, std::string_view tag, auto exists) {
        for (auto id = table.nextKey(); id;) {
            auto next = table.nextKey(id);
            if (!exists(id)) {
                out.cookie(tag);
                out.u32(id);
                out.u32(RecordFlag::Erased);
                table.remove(id);
            }
            id = next;
        }
    };
    removeMissing(state.scenes, "RSCE", [&](int id) { return graph.findScene(id); });
    removeMissing(state.instances, "RINS", [&](int id) {
        auto* node = graph.find(id);
        return node && node->scene;
    });
    removeMissing(state.cameras, "RCAM", [&](int id) { return graph.find(id); });
    for (const auto& generator : state.particles.systems()) {
        state.captureGenerator(generator);
    }
    removeMissing(state.generators, "RPGE", [&](int id) { return state.particles.find(id); });
}

} // namespace x3fl::recording
