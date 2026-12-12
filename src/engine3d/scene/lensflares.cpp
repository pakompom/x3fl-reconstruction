#include "engine3d/assets/body_store.hpp"
#include "engine3d/render/renderer.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::engine3d {
namespace {
std::pair<Word, Word> aspect(const SceneInstance& camera, Word x, Word y) {
    return camera.aspectX > 0 && camera.aspectY > 0 ? std::pair{camera.aspectX, camera.aspectY}
                                                    : std::pair{x, y};
}

// B3D_CollectLensflareOccluders. Linux 0x08084ab0 | Windows 0x004a47e0
void collectOccluders(SceneGraph& graph, SceneInstance& node, const SceneInstance& camera,
                      std::vector<SceneInstance*>& work) {
    if (work.size() >= 255) {
        return;
    }
    Word distance = maxAbs(node.worldPosition - camera.position);
    if (distance <= 268435454) {
        distance = mulDiv(distance, camera.focus, 16384);
    }
    if (distance >= wrap(std::int64_t(graph.totalSize(node)) * 64)) {
        return;
    }
    if ((node.flags & (InstanceFlag::Visible | InstanceFlag::CollisionBox)) ==
            (InstanceFlag::Visible | InstanceFlag::CollisionBox) &&
        !(node.flags2 & InstanceFlag2::Bullet)) {
        work.push_back(&node);
    }
    for (auto* child : node.children) {
        collectOccluders(graph, *child, camera, work);
    }
}

// Linux inlined in 0x08068580 | Windows 0x004a48d0
bool blocksLight(SceneGraph& graph, SceneInstance& probe, SceneInstance& node, const SceneInstance& source) {
    Vec3 delta = node.worldPosition - probe.worldPosition;
    Vec3 point = transformByRows(delta, probe.worldRotation);
    Word radius = add(graph.totalSize(node), graph.totalSize(node));
    if (sub(point.x, radius) > 0 || add(point.x, radius) < 0 || sub(point.y, radius) > 0 ||
        add(point.y, radius) < 0 || add(point.z, radius) < 0) {
        return false;
    }
    Word range = add(radius, maxAbs(delta));
    if (source.scene == node.scene) {
        range = std::min(range, length(source.worldPosition - probe.worldPosition));
    }
    graph.setSize(probe, range);
    return graph.testInstanceCollision(probe, node) > 0;
}
}

// B3D_CreateLensflareScene. Linux 0x08068410 | Windows 0x0048b2b0
JobScene* SceneGraph::createLensflareScene() {
    auto* scene = findScene(lensflareSceneId);
    if (!scene) {
        scene = createScene();
        if (scene) {
            scene->name = "Lensflare Scene";
            lensflareSceneId = scene->id;
            createCamera(*scene);
        }
        if (auto* probe = createInstance()) {
            lensflareProbeId = probe->id;
            setBody(*probe, 195);
            probe->name.overwrite({});
            makeCollisionBox(*probe, 0);
        }
    }
    if (auto* probe = find(lensflareProbeId); probe && bodies_.load(195)) {
        makeCollisionBox(*probe, 0);
    }
    return scene;
}

// B3D_ClearCameraLensflares / B3D_RemoveInstanceLensflares. Linux 0x08069180, 0x08082490 | Windows 0x0048ba90, 0x004a24d0
void SceneGraph::releaseLensflares(Word instance) {
    std::vector<Word> release;
    for (auto& [camera, nodes] : lensflares_) {
        for (auto it = nodes.begin(); it != nodes.end();) {
            if (instance && camera != instance && it->source != instance) {
                ++it;
                continue;
            }
            for (auto element : it->elements) {
                if (element) {
                    release.push_back(element);
                }
            }
            it = nodes.erase(it);
        }
    }
    std::erase_if(lensflares_, [](const auto& item) { return item.second.empty(); });
    for (auto id : release) {
        if (auto* n = find(id)) {
            destroy(*n);
        }
    }
}

void SceneGraph::clearCameraLensflares() {
    releaseLensflares(0);
}

void SceneGraph::beginLensflareFrame() {
    for (auto& [camera, nodes] : lensflares_) {
        for (auto& n : nodes) {
            n.visible = false;
        }
    }
}

// I3D_DrawInstanceTree / B3D_FindCameraLensflareNode. Linux 0x08076aa0, 0x080683e0 | Windows 0x00496de0
void SceneGraph::projectLensflare(SceneInstance& source, const SceneView& view) {
    if ((source.flags & (InstanceFlag::Visible | InstanceFlag::LensflareSource)) !=
            (InstanceFlag::Visible | InstanceFlag::LensflareSource) ||
        !(view.camera.cameraFlags & CameraFlag::Lensflares)) {
        return;
    }
    if (static_cast<unsigned>(source.lensflareType) >= view.definitions.lensflares.size()) {
        return;
    }
    auto& nodes = lensflares_[view.camera.id];
    auto it = std::ranges::find(nodes, source.id, &Lensflare::source);
    if (it == nodes.end()) {
        auto& n = nodes.emplace_back();
        n.source = source.id;
        n.definition = source.lensflareType;
        it = std::prev(nodes.end());
    }
    auto p = source.cameraPosition;
    if (p.z <= 100 || p.z <= add(source.scaledSize, source.scaledSize)) {
        return;
    }
    auto [ax, ay] = aspect(view.camera, view.options.scaleX, view.options.scaleY);
    auto half = Angle(view.camera.focus / 2);
    Word sin = sine(half);
    Word cos = cosine(half);
    if (!cos || !sin || !ax || !ay) {
        return;
    }
    Word tan = fixedDiv(sin, cos);
    Word cot = fixedDiv(cos, sin);
    Word depth = fixedMul(tan, p.z / 2);
    if (wrappingAbs(p.x / 2) >= fixedMul(ax, depth) || wrappingAbs(p.y / 2) >= fixedMul(ay, depth)) {
        return;
    }
    Word factor = kFixedOne;
    if (source.size >= 0) {
        Word attenuation = wrap(std::int64_t(source.lensflareAttenuation) * kFixedOne);
        Word denominator = add(fixedMul(attenuation, source.size), p.z);
        if (!denominator) {
            return;
        }
        factor = mulDiv(source.size, add(attenuation, kFixedOne), denominator);
    }
    auto [yMin, yMax, xMin, xMax] = view.camera.viewport;
    Word width = sub(xMax, xMin);
    Word height = sub(yMax, yMin);
    // ORIGINAL_BEHAVIOR: Size is computed from last frame's intensity before visibility increases or decreases.
    it->sizeFactor = mulDiv(fixedMul(factor, add(width, height) / 2), it->visibility, 200);
    Word x = mulDiv(fixedDiv(p.x, p.z), cot, ax);
    Word y = mulDiv(fixedDiv(p.y, p.z), cot, ay);
    it->projected = {sub(add(fixedMul(x / 2, width), add(xMin, xMax) / 2), kFixedOne / 2),
                     add(sub(fixedMul(y / 2, height), add(yMin, yMax) / 2), kFixedOne / 2), kFixedOne / 2};
    it->visible = true;
}

// B3D_UpdateLensflareVisibility / B3D_IsLensflareOccluded. Linux 0x08068580 | Windows 0x0048b3d0, 0x004a44d0
void SceneGraph::checkLensflareVisibility(const SceneView& view) {
    auto* probe = find(lensflareProbeId);
    auto [yMin, yMax, xMin, xMax] = view.camera.viewport;
    auto [ax, ay] = aspect(view.camera, view.options.scaleX, view.options.scaleY);
    std::vector<SceneInstance*> occluders;
    for (auto* scene : jobs.scenes) {
        if (scene->id == lensflareSceneId || !(scene->flags & SceneFlag::Active)) {
            continue;
        }
        for (auto* origin : scene->cameras) {
            if (!(origin->cameraFlags & CameraFlag::Active) || origin->priority > view.camera.priority) {
                continue;
            }
            auto list = lensflares_.find(origin->id);
            if (list == lensflares_.end()) {
                continue;
            }
            for (auto& n : list->second) {
                if (!n.visible) {
                    continue;
                }
                if (!(view.options.renderFlags & 0x8000)) {
                    n.visible = false;
                    continue;
                }
                auto p = n.projected;
                Word screenX = add(p.x, kFixedOne / 2);
                Word screenY = sub(kFixedOne / 2, p.y);
                if (screenX < xMin || screenX > xMax || screenY < yMin || screenY > yMax) {
                    continue;
                }
                if (view.camera.cameraFlags & 0x08000000) {
                    n.visible = false;
                    continue;
                }
                if (!probe || xMin == xMax || yMin == yMax) {
                    continue;
                }
                auto half = Angle(view.camera.focus / 2);
                if (!cosine(half)) {
                    continue;
                }
                Word tan = fixedDiv(sine(half), cosine(half));
                Word u = fixedDiv(sub(screenX, add(xMin, xMax) / 2), sub(xMax, xMin));
                Word v = fixedDiv(sub(add(p.y, add(yMin, yMax) / 2), kFixedOne / 2), sub(yMax, yMin));
                Word x = fixedMul(u, fixedMul(ax, tan));
                Word y = fixedMul(v, fixedMul(ay, tan));
                Vec3 direction = transformByColumns({add(x, x), add(y, y), kFixedOne}, view.camera.rotation);
                probe->size = probe->scaledSize = kFixedOne;
                if (!(probe->flags & InstanceFlag::CollisionBox)) {
                    makeCollisionBox(*probe, 0);
                }
                probe->worldPosition = view.camera.position;
                fromEuler(probe->worldRotation, directionAngles(direction));
                if (occluders.empty()) {
                    for (auto* root : view.scene.instances) {
                        collectOccluders(*this, *root, view.camera, occluders);
                    }
                }
                auto* source = find(n.source);
                if (source) {
                    for (auto* occluder : occluders) {
                        if (blocksLight(*this, *probe, *occluder, *source)) {
                            n.visible = false;
                            break;
                        }
                    }
                }
            }
        }
    }
}

// B3D_UpdateLensflareInstances. Linux 0x08068be0 | Windows 0x0048b460
void SceneGraph::updateLensflareInstances(Word scaleX, Word scaleY) {
    auto* overlay = findScene(lensflareSceneId);
    if (!overlay || overlay->cameras.empty()) {
        return;
    }
    auto [ax, ay] = aspect(*overlay->cameras.front(), scaleX, scaleY);
    const auto& definitions = bodies_.rendering().lensflares;
    for (auto* scene : jobs.scenes) {
        if (scene != overlay && (scene->flags & SceneFlag::Active)) {
            for (auto* camera : scene->cameras) {
                if (!(camera->cameraFlags & CameraFlag::Active)) {
                    continue;
                }
                auto list = lensflares_.find(camera->id);
                if (list == lensflares_.end()) {
                    continue;
                }
                for (auto& n : list->second) {
                    auto* source = find(n.source);
                    if (!source || static_cast<unsigned>(n.definition) >= definitions.size()) {
                        continue;
                    }
                    n.visibility = std::clamp(n.visibility + (n.visible ? 100 : -100), 0, 200);
                    const auto& def = definitions[n.definition];
                    Word brightness =
                        std::max({source->lightColor.x, source->lightColor.y, source->lightColor.z});
                    brightness = Word(std::uint32_t(brightness) | (std::uint32_t(brightness) << 8));
                    for (std::size_t i = 0; i < std::min(def.size(), n.elements.size()); ++i) {
                        auto* element = find(n.elements[i]);
                        if (!n.visibility) {
                            if (element) {
                                destroy(*element);
                            }
                            n.elements[i] = 0;
                            continue;
                        }
                        const auto& d = def[i];
                        if (!element) {
                            element = createInstance();
                            if (!element) {
                                continue;
                            }
                            setBody(*element, d.body);
                            if (auto* body = bodies_.load(element->bodyId)) {
                                body->flags |= ModelBody::RetainRenderGeometry;
                            }
                            attach(*element, *overlay);
                            element->name.overwrite({});
                            n.elements[i] = element->id;
                        }
                        auto p = n.projected;
                        element->worldPosition = {fixedMul(ax, fixedMul(p.x, d.position)),
                                                  fixedMul(ay, fixedMul(p.y, d.position)), p.z};
                        element->cameraPosition = element->worldPosition;
                        element->flags = (element->flags | InstanceFlag::Visible) & ~InstanceFlag::Invisible;
                        Word small = wrap(100LL * d.minSize);
                        Word large = wrap(100LL * d.maxSize);
                        Word size = brightness <= 0 ? small : large;
                        if (brightness > 0 && brightness <= 65535) {
                            size = add(mulDiv(sub(large, small), sub(brightness, kFixedOne / 2), kFixedOne),
                                       add(small, large) >> 1);
                        }
                        element->size = fixedMul(size, n.sizeFactor);
                        fromEuler(element->worldRotation,
                                  {0, 0, Word(atan2FromTable(p.x, p.y)) * d.rotation});
                    }
                }
            }
        }
    }
}
} // namespace x3fl::engine3d
