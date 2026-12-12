#include "scene_graph.hpp"

#include "audio/sound_flags.hpp"
#include "engine3d/assets/body_store.hpp"
#include "engine3d/render/render_mesh.hpp"
#include "texture_animations.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
template <class List, class Object, class... Args>
Object* registerObject(List& records, system::HashTable<typename List::iterator>& ids,
                       std::vector<Object*>& active, Word savedId, Args&&... args) {
    if (savedId && ids.contains(savedId)) {
        return nullptr;
    }
    auto it = records.end();
    try {
        it = records.emplace(records.end(), std::forward<Args>(args)...);
        if (savedId) {
            ids.add(savedId, it);
            it->id = savedId;
        } else {
            it->id = ids.allocateKey(it);
        }
        if (it->id) {
            active.push_back(&*it);
            return &*it;
        }
    } catch (const std::bad_alloc&) {
        if (it != records.end() && it->id) {
            ids.remove(it->id);
        }
    }
    if (it != records.end()) {
        records.erase(it);
    }
    return nullptr;
}

void bodyAnimations(SceneInstance& node, const ModelBody& body, const RenderDefinitions& definitions,
                    const TextureAnimations* animations, Word clock) {
    // I3D_LoadTextureAnimationsForBody. Linux 0x080836b0 | Windows 0x004a33b0
    if (!node.bodyId) {
        return;
    }
    auto addTexture = [&](Word id, const ModelMaterial* m = nullptr) {
        if (node.textures.size() == 20) {
            return;
        }
        auto& t = node.textures.emplace_back();
        t.definition = id;
        if (id < 0 && m) {
            t.start = {m->animationStart.u, m->animationStart.v, 0};
            t.end = {m->animationEnd.u, m->animationEnd.v, 0};
            t.pivot = {m->animationOrigin.u, m->animationOrigin.v, 0};
            t.duration = m->animationDuration;
            t.period = m->animationRotation;
            t.uv.rows[2] = {t.start.x, t.start.y, kFixedOne, 0};
            t.activeTexture = sub(0, id);
        }
        if (animations) {
            animations->initialize(t, id, clock);
        }
    };
    for (auto& mesh : body.meshes) {
        for (auto& part : mesh.parts) {
            for (auto& group : part.groups) {
                Word index = group.material;
                if (index < 0) {
                    addTexture(sub(0, index));
                    continue;
                }
                if (!(body.flags & ModelBody::LocalMaterials)) {
                    if (static_cast<std::size_t>(index) < definitions.materials.size()) {
                        auto lightMap = definitions.materials[index].lightMap;
                        if (lightMap < 0) {
                            addTexture(-lightMap);
                        }
                    }
                    continue;
                }
                if (static_cast<std::size_t>(index) >= body.materials.size()) {
                    continue;
                }
                const auto& material = body.materials[index];
                if ((material.flags & ModelMaterial::AnimatedTextureTransform) && material.shader) {
                    for (auto id : {ShaderParamId::DiffuseTexture, ShaderParamId::BumpTexture}) {
                        auto* p = material.shader->parameter(id);
                        if (p && p->type == ShaderParamType::Integer && p->integer) {
                            addTexture(sub(0, p->integer), &material);
                        }
                    }
                } else {
                    if (material.texture < 0) {
                        addTexture(-material.texture);
                    }
                    if (material.lightMap < 0) {
                        addTexture(-material.lightMap);
                    }
                }
            }
        }
    }
}
}

SceneGraph::SceneGraph(BodyStore& bodies) : bodies_(bodies) {}

// Linux 0x08084fd0 | Windows 0x004a4f30
JobScene* SceneGraph::createScene() {
    return allocateScene(0);
}

JobScene* SceneGraph::findScene(Word id) {
    auto* entry = sceneIds_.find(id);
    return entry ? &**entry : nullptr;
}

// B3D_LoadScene. Same lists and saved ID table as B3D_SceneAlloc.
JobScene* SceneGraph::createSceneWithId(Word id) {
    return id ? allocateScene(id) : nullptr;
}

JobScene* SceneGraph::allocateScene(Word savedId) {
    return registerObject(scenes_, sceneIds_, jobs.scenes, savedId);
}

// Linux 0x08082810 | Windows 0x004a2700
SceneInstance* SceneGraph::createInstance() {
    return allocateInstance(0, false);
}

// B3D_LoadInst. Linux 0x08071c40 | Windows 0x00493000
SceneInstance* SceneGraph::createInstanceWithId(Word id, bool camera) {
    return id ? allocateInstance(id, camera) : nullptr;
}

SceneInstance* SceneGraph::allocateInstance(Word savedId, bool camera) {
    return registerObject(nodes_, byId_, jobs.detached, savedId, camera);
}

SceneInstance* SceneGraph::find(Word id) const {
    auto* entry = byId_.find(id);
    return entry ? &**entry : nullptr;
}

// Linux 0x08082810, 0x08083e40 | Windows 0x004a2700, 0x004a3ae0
SceneInstance* SceneGraph::createBody(Word id) {
    auto* node = createInstance();
    if (node && !setBody(*node, id)) {
        destroy(*node);
        return nullptr;
    }
    return node;
}

// Linux 0x08084840 | Windows 0x004a42a0
SceneInstance* SceneGraph::createLight() {
    auto* node = createInstance();
    if (!node) {
        return nullptr;
    }
    node->flags = InstanceFlag::Light;
    node->size = -1;
    node->shadowRange = 2 * kFixedOne;
    node->scale = {};
    node->colorModifier = {};
    node->worldRotation = {};
    node->soundChannel = 0;
    node->soundId = 0;
    node->totalSize = 0;
    return node;
}

// Linux 0x08084be0, 0x080860d0 | Windows 0x004a4a60, 0x004a5d60
SceneInstance* SceneGraph::createCamera() {
    auto* node = allocateInstance(0, true);
    if (!node) {
        return nullptr;
    }
    node->flags = InstanceFlag::Camera;
    node->focus = 16384;
    node->scale = {};
    node->colorModifier = {};
    node->worldRotation = {};
    node->soundChannel = 0;
    node->soundId = 0;
    node->totalSize = 0;
    return node;
}

SceneInstance* SceneGraph::createCamera(JobScene& scene) {
    auto* node = createCamera();
    if (node) {
        attach(*node, scene);
    }
    return node;
}

// Linux 0x08083e40 | Windows 0x004a3ae0
bool SceneGraph::setBody(SceneInstance& node, Word id) {
    if (node.bodyId && node.bodyId == id) {
        return true;
    }
    auto* body = bodies_.load(id);
    if (!body || body->meshes.empty()) {
        return false;
    }
    auto children = node.children;
    for (auto* child : children) {
        if (child->flags & InstanceFlag::RelativeToParentSize) {
            destroy(*child);
        }
    }
    bool active = node.scene && (node.scene->flags & SceneFlag::Active);
    if (active) {
        setEnabled(node, false);
    }
    node.textures.clear();
    node.bones_.clear();
    node.flags2 &= ~InstanceFlag2::HasBones;
    node.bodyId = id;
    node.size = node.scaledSize = body->meshes.front().baseSize;
    node.totalSize = -1;
    node.scale = {kFixedOne, kFixedOne, kFixedOne};
    node.soundId = body->sound;
    node.name = system::GameString<0>(body->name, body->hasName);
    // ORIGINAL_BEHAVIOR: Switching back to a normal body leaves both dummy flags set.
    if (body->flags & ModelBody::Dummy) {
        node.flags |= (InstanceFlag::Invisible | InstanceFlag::DisableMeshCollision);
    }
    if (body->flags & ModelBody::HasBones) {
        node.flags2 |= InstanceFlag2::HasBones;
    }
    bodyAnimations(node, *body, bodies_.rendering(), textureAnimations, jobs.clock);
    for (std::size_t i = 0; i < body->meshes.size(); ++i) {
        if (body->meshes[i].flags & ModelMesh::CollideWithTransparentFaces) {
            makeCollisionBox(node, static_cast<Word>(i));
        }
    }
    if (active) {
        setEnabled(node, true);
    }
    return true;
}

// Linux 0x08084170 | Windows 0x004a3e20
void SceneGraph::setSize(SceneInstance& node, Word size) {
    if (!node.children.empty() && !node.size) {
        return;
    }
    for (auto* child : node.children) {
        setSize(*child, mulDiv(child->size, size, node.size));
    }
    node.size = node.scaledSize = size;
    node.scale = {kFixedOne, kFixedOne, kFixedOne};
    node.totalSize = -1;
}

// Linux 0x08084260 | Windows 0x004a3fe0
void SceneGraph::setScale(SceneInstance& node, Vec3 factor) {
    node.scale = factor;
    node.scaledSize = fixedMul(node.size, std::max({factor.x, factor.y, factor.z}));
    node.totalSize = -1;
    for (auto* child : node.children) {
        if (child->flags & InstanceFlag::RelativeToParentSize) {
            setScale(*child, factor);
        }
    }
}

// Linux 0x08084220, 0x080976b0 | Windows 0x004a3eb0
Word SceneGraph::totalSize(SceneInstance& node, bool skipUnflagged) {
    if (node.totalSize >= 0) {
        return node.totalSize;
    }
    Word size = skipUnflagged && !node.flags ? 0 : node.scaledSize;
    for (auto* child : node.children) {
        Word radius = totalSize(*child, false);
        if (skipUnflagged && !child->flags) {
            continue;
        }
        auto offset = child->position;
        if (child->flags & InstanceFlag::RelativeToParentSize) {
            offset = engine3d::scale(offset, node.size);
        }
        for (Word v : {offset.x, offset.y, offset.z}) {
            size = std::max({size, add(radius, v), sub(radius, v)});
        }
    }
    return node.totalSize = size;
}

// Linux 0x08082f20 | Windows 0x004a2cb0
void SceneGraph::setAlpha(SceneInstance& node, Word alpha) {
    node.alphaOverride = alpha;
}

std::vector<SceneInstance*>& SceneGraph::instanceList(SceneInstance& node) {
    if (node.parent) {
        return node.parent->children;
    }
    if (!node.scene) {
        return jobs.detached;
    }
    return node.flags & InstanceFlag::Camera ? node.scene->cameras : node.scene->instances;
}

std::span<SceneInstance* const> SceneGraph::following(SceneInstance& cursor) {
    auto& list = instanceList(cursor);
    auto it = std::ranges::find(list, &cursor);
    if (it == list.end()) {
        return {};
    }
    return {it + 1, list.end()};
}

void SceneGraph::unlink(SceneInstance& node) {
    std::erase(instanceList(node), &node);
    node.parent = nullptr;
}

// Linux 0x08082540, 0x08082600 | Windows inside 0x004a2620, 0x004a2560
void SceneGraph::setEnabled(SceneInstance& node, bool enable) {
    if (enable) {
        if (node.flags & InstanceFlag::DeviceEnabled) {
            return;
        }
        if (node.flags & InstanceFlag::Light) {
            if (!createDeviceLight(node)) {
                return;
            }
        } else {
            auto* body = bodies_.load(node.bodyId);
            if (!body) {
                return;
            }
            prepareBodyMaterialTextures(*body);
            if (!prepareBodyGeometry(*body, &bodies_.rendering())) {
                return;
            }
        }
        node.flags |= InstanceFlag::DeviceEnabled;
    } else {
        if (!(node.flags & InstanceFlag::DeviceEnabled)) {
            return;
        }
        if (node.flags & InstanceFlag::Light) {
            node.deviceLight.reset();
        } else {
            if ((node.soundFlags & audio::SceneSoundFlag::ChannelAllocated) && node.soundId &&
                node.soundChannel >= 0 && stopSound) {
                stopSound(node.soundId, node.soundChannel);
            }
            node.soundFlags &= ~audio::SceneSoundFlag::ChannelAllocated;
            node.soundChannel = -1;
            if (auto* body = bodies_.find(node.bodyId)) {
                releaseBodyGeometry(*body);
            }
        }
        node.flags &= ~InstanceFlag::DeviceEnabled;
    }
}

// Linux 0x080826e0, 0x08082720 | Windows 0x004a2620, 0x004a2690
void SceneGraph::setEnabledRecursive(SceneInstance& node, bool enable) {
    visitInstanceTree(node, [this, enable](SceneInstance& instance) { setEnabled(instance, enable); });
}

// Linux 0x08085d50, 0x080977a0 | Windows 0x004a5a90, 0x004a5af0
void SceneGraph::setActive(JobScene& scene, bool active) {
    if (active) {
        if (scene.flags & SceneFlag::Active) {
            return;
        }
        scene.flags |= SceneFlag::Active;
        for (auto* camera : scene.cameras) {
            // ORIGINAL_BEHAVIOR: Setting Active while the scene is disabled skips viewport allocation.
            if (!(camera->cameraFlags & CameraFlag::Active)) {
                camera->deviceViewport = CameraViewport::Allocated;
                camera->cameraFlags |= CameraFlag::Active;
            }
        }
        for (auto* node : scene.instances) {
            setEnabledRecursive(*node, true);
        }
    } else {
        for (auto* node : scene.instances) {
            setEnabledRecursive(*node, false);
        }
        for (auto* camera : scene.cameras) {
            if (camera->cameraFlags & CameraFlag::Active) {
                camera->deviceViewport = CameraViewport::Released;
                camera->cameraFlags &= ~CameraFlag::Active;
            }
        }
        scene.flags &= ~SceneFlag::Active;
    }
}

// Linux 0x08085e90 | Windows 0x004a5b70
void SceneGraph::setSceneRecursive(SceneInstance& node, JobScene* scene) {
    visitInstanceTree(node, [scene](SceneInstance& instance) { instance.scene = scene; });
}

// Linux 0x08085f60 | Windows 0x004a5c40
void SceneGraph::detach(SceneInstance& node) {
    if (!node.scene) {
        return;
    }
    auto& scene = *node.scene;
    if ((node.flags & (InstanceFlag::Camera | InstanceFlag::LensflareSource)) && !lensflares_.empty()) {
        releaseLensflares(node.id);
    }
    if (node.flags & InstanceFlag::Camera) {
        node.deviceViewport = CameraViewport::Released;
        node.cameraFlags &= ~CameraFlag::Active;
    } else if (scene.flags & SceneFlag::Active) {
        setEnabledRecursive(node, false);
    }
    // ORIGINAL_BEHAVIOR: Removing a child from a scene leaves it linked to its parent;
    // only a parentless instance moves onto the detached-instance list.
    if (!node.parent) {
        unlink(node);
        jobs.detached.push_back(&node);
    }
    setSceneRecursive(node, nullptr);
}

// Parent clear before I3D_DeleteFromScene in O_SetShipAtDockPort. Linux 0x08110960 | Windows 0x0045b300
void SceneGraph::detachFromParent(SceneInstance& node) {
    if (node.parent) {
        unlink(node);
        if (!node.scene) {
            jobs.detached.push_back(&node);
            return;
        }
    }
    detach(node);
}

// Linux 0x08086030 | Windows 0x004a5cd0
void SceneGraph::attach(SceneInstance& child, SceneInstance& parent) {
    for (auto* p = &parent; p; p = p->parent) {
        if (p == &child) {
            return;
        }
    }
    detach(child);
    unlink(child);
    parent.children.push_back(&child);
    child.parent = &parent;
    parent.totalSize = -1;
    if (parent.scene) {
        setSceneRecursive(child, parent.scene);
        if (parent.scene->flags & SceneFlag::Active) {
            setEnabledRecursive(child, true);
        }
    }
}

// Linux 0x08085ed0, 0x080860d0 | Windows 0x004a5bb0, 0x004a5d60
void SceneGraph::attach(SceneInstance& child, JobScene& scene) {
    detach(child);
    unlink(child);
    if (child.flags & InstanceFlag::Camera) {
        scene.cameras.push_back(&child);
        child.scene = &scene;
        if (scene.flags & SceneFlag::Active) {
            child.deviceViewport = CameraViewport::Allocated;
            child.cameraFlags |= CameraFlag::Active;
        }
    } else {
        scene.instances.push_back(&child);
        setSceneRecursive(child, &scene);
        if (scene.flags & SceneFlag::Active) {
            setEnabledRecursive(child, true);
        }
    }
}

// Linux 0x08083b70 | Windows 0x004a3800
void SceneGraph::destroy(SceneInstance& node) {
    if (!byId_.contains(node.id)) {
        return;
    }
    if ((node.jobFlags & JobFlag::ReplyPending) && jobs.engineReply) {
        jobs.engineReply(node.replyEngine, node.replyCookie, 2);
    }
    while (!node.children.empty()) {
        destroy(*node.children.front());
    }
    detach(node);
    unlink(node);
    std::erase(jobs.linkedForUpdate, &node);
    for (auto* take : jobs.takes) {
        if (take) {
            if (take->camera == &node) {
                take->camera = nullptr;
            }
            for (auto*& instance : take->instances) {
                if (instance == &node) {
                    instance = nullptr;
                }
            }
        }
    }
    if (node.mayBeReferenced_) {
        for (auto& other : nodes_) {
            if (other.linkedCamera_ == &node) {
                other.linkedCamera_ = nullptr;
            }
            if (other.environmentSource_ == &node) {
                other.environmentSource_ = nullptr;
            }
            other.billboardOrientations_.erase(node.id);
            if (std::ranges::find(other.bones_, &node) != other.bones_.end()) {
                other.bones_.clear();
            }
        }
    }
    if (lensflareProbeId == node.id) {
        lensflareProbeId = 0;
    }
    if (firstLightId == node.id) {
        firstLightId = 0;
    }
    nodes_.erase(*byId_.remove(node.id));
}

// Linux 0x08085c10 | Windows 0x004a5960
void SceneGraph::destroy(JobScene& scene) {
    for (auto& take : takes_) {
        if (take.scene == &scene) {
            take.scene = nullptr;
        }
    }
    while (!scene.instances.empty()) {
        destroy(*scene.instances.front());
    }
    while (!scene.cameras.empty()) {
        destroy(*scene.cameras.front());
    }
    if (releaseSceneParticles) {
        releaseSceneParticles(scene);
    }
    if (lensflareSceneId == scene.id) {
        lensflareSceneId = 0;
    }
    std::erase(jobs.scenes, &scene);
    if (auto entry = sceneIds_.remove(scene.id)) {
        scenes_.erase(*entry);
    }
}

// B3DB_ClearLocationResources. Linux 0x08067dd0 | Windows 0x0048ac90
void SceneGraph::reset(bool newCatalog) {
    queuedParts.reset();
    jobs.takes.clear();
    for (const auto& take : takes_) {
        takeIds_.remove(take.id);
    }
    takes_.clear();
    for (auto it = scenes_.begin(); it != scenes_.end();) {
        auto& scene = *it++;
        if (scene.id != lensflareSceneId) {
            destroy(scene);
        }
    }
    if (auto* flares = findScene(lensflareSceneId)) {
        destroy(*flares);
    }
    while (!nodes_.empty()) {
        destroy(nodes_.front());
    }
    if (newCatalog) {
        byId_.setKeyCursor(1);
        sceneIds_.setKeyCursor(1);
        takeIds_.setKeyCursor(1);
    }
}

// B3D_DisableAllObjects3D / B3D_EnableAllObjects3D. Linux 0x08086190, 0x08086370 | Windows 0x004a5e40, 0x004a6020
void SceneGraph::setDeviceObjectsEnabled(bool enabled) {
    for (auto* scene : jobs.scenes) {
        if (scene->flags & SceneFlag::Active) {
            if (enabled) {
                for (auto* c : scene->cameras) {
                    if (c->cameraFlags & CameraFlag::Active) {
                        c->deviceViewport = CameraViewport::Allocated;
                    }
                }
                for (auto* n : scene->instances) {
                    setEnabledRecursive(*n, true);
                }
            } else {
                for (auto* n : scene->instances) {
                    setEnabledRecursive(*n, false);
                }
                for (auto* c : scene->cameras) {
                    if (c->cameraFlags & CameraFlag::Active) {
                        c->deviceViewport = CameraViewport::Released;
                    }
                }
                if ((scene->flags & SceneFlag::HasParticles) && releaseSceneParticles) {
                    releaseSceneParticles(*scene);
                }
            }
        }
    }
}

// B3D_SetViewportRect, S3D_UpdateCameraViewport. Linux 0x080850b0, 0x0816f160 | Windows 0x004a5060, 0x004dbdf0
void SceneGraph::setViewportRect(SceneInstance& camera, Word xMin, Word xMax, Word yMin, Word yMax) {
    camera.viewport = {std::max(0, yMin), std::min(65535, yMax), std::max(0, xMin), std::min(65535, xMax)};
    if (camera.deviceViewport != CameraViewport::Released) {
        camera.deviceViewport = CameraViewport::Updated;
    }
}

} // namespace x3fl::engine3d
