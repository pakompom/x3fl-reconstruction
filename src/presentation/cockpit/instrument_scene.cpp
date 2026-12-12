#include "engine3d/assets/table_scenes.hpp"
#include "engine3d/scene/scene_graph.hpp"
#include "instrument_bodies.hpp"

namespace x3fl::presentation {

engine3d::JobScene* InstrumentScene::findScene(SceneRef ref) const {
    if (ref.id) {
        for (auto* scene : graph_.jobs.scenes) {
            if (scene->id == ref.id) {
                return scene;
            }
        }
    }
    return nullptr;
}

// IC_InitInstrumentBody. Linux 0x08141270 | Windows within 0x004279f0
InstanceRef InstrumentScene::allocateInstance(bool light) {
    const auto* node = light ? graph_.createLight() : graph_.createInstance();
    return node ? InstanceRef{node->id, node->flags2} : InstanceRef{};
}

void InstrumentScene::freeInstance(InstanceRef ref) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.destroy(*node);
    }
}

void InstrumentScene::clearName(InstanceRef ref) {
    if (auto* node = graph_.find(ref.id)) {
        node->name.overwrite({});
    }
}

void InstrumentScene::setBody(InstanceRef ref, Word body) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.setBody(*node, body);
    }
}

void InstrumentScene::setSize(InstanceRef ref, Word size) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.setSize(*node, size);
    }
}

void InstrumentScene::addToScene(InstanceRef ref, SceneRef scene) {
    if (auto* node = graph_.find(ref.id)) {
        if (auto* target = findScene(scene)) {
            graph_.attach(*node, *target);
        }
    }
}

void InstrumentScene::removeFromScene(InstanceRef ref, SceneRef scene) {
    if (auto* node = graph_.find(ref.id); node && node->scene && node->scene->id == scene.id) {
        graph_.detach(*node);
    }
}

SceneRef InstrumentScene::sceneOf(InstanceRef ref) const {
    auto* node = graph_.find(ref.id);
    return node && node->scene ? SceneRef{node->scene->id} : SceneRef{};
}

engine3d::Vec3 InstrumentScene::position(InstanceRef ref) const {
    const auto* node = graph_.find(ref.id);
    return node ? node->position : engine3d::Vec3{};
}

Word InstrumentScene::size(InstanceRef ref) const {
    const auto* node = graph_.find(ref.id);
    return node ? node->size : 0;
}

void InstrumentScene::setPosition(InstanceRef ref, Vec3 p) {
    if (auto* node = graph_.find(ref.id)) {
        node->position = {p[0], p[1], p[2]};
    }
}

void InstrumentScene::setRotation(InstanceRef ref, Vec3 euler) {
    if (auto* node = graph_.find(ref.id)) {
        engine3d::fromEuler(node->rotation, {euler[0], euler[1], euler[2]});
    }
}

void InstrumentScene::setAlpha(InstanceRef ref, Word value) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.setAlpha(*node, value);
    }
}

void InstrumentScene::addFlags2(InstanceRef ref, std::uint32_t bits) {
    if (auto* node = graph_.find(ref.id)) {
        node->flags2 |= bits;
    }
}

void InstrumentScene::setIcon(InstanceRef ref, Word atlas, Word icon) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.setIcon(*node, atlas, icon);
    }
}

void InstrumentScene::setIconSubrect(InstanceRef ref, Word atlas, Word icon, Word x, Word y, Word uScale,
                                     Word vScale) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.setIconSubrect(*node, atlas, icon, x, y, uScale, vScale);
    }
}

void InstrumentScene::makeCollisionBox(InstanceRef ref, Word mesh) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.makeCollisionBox(*node, mesh);
    }
}

bool InstrumentScene::loadCut(Word cut) {
    return cuts_.loadCut(cut) != nullptr;
}

void InstrumentScene::startPath(InstanceRef ref, Word id, Word path) {
    if (auto* node = graph_.find(ref.id)) {
        if (auto* cut = cuts_.loadCut(id)) {
            graph_.jobs.start(*node, *cut, path);
        }
    }
}

void InstrumentScene::stopPath(InstanceRef ref) {
    if (auto* node = graph_.find(ref.id)) {
        graph_.jobs.stop(*node);
    }
}

std::uint32_t InstrumentScene::jobFlags(InstanceRef ref) const {
    const auto* node = graph_.find(ref.id);
    return node ? node->jobFlags : 0;
}

} // namespace x3fl::presentation
