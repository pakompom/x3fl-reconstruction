#include "scene_graph.hpp"

#include <algorithm>

namespace x3fl::engine3d {

// X_TableNext, used in J3D_UpdateTakes. Linux 0x080e3b20, 0x0808d050 | Windows 0x0050d630, 0x004ab800
void SceneGraph::orderTakes() {
    jobs.takes.clear();
    for (Word id = takeIds_.nextKey(); id; id = takeIds_.nextKey(id)) {
        jobs.takes.push_back(*takeIds_.find(id));
    }
}

// J3D_RebaseInstanceJobTime. Linux 0x0808d1f0 | Windows 0x004ab9a0
void SceneGraph::rebaseJobTimes() {
    // ORIGINAL_BEHAVIOR: SA_FinishTake adjusts every registered instance, including unrelated jobs.
    for (auto& node : nodes_) {
        node.jobFlags |= JobFlag::Rebased;
        auto delta = add(sub(node.startClock, node.updateClock), node.pathEnd);
        node.startClock = sub(node.startClock, delta);
        node.updateClock = sub(node.updateClock, delta);
    }
}

// J3D_GetTakeRemainingTime. Linux 0x08091cf0 | Windows 0x004afbb0
Word SceneJobs::remaining(const AnimationTake& take) const {
    Word latest = 0;
    for (auto* node : take.instances) {
        if (node && JobFlag::running(node->jobFlags)) {
            latest = std::max(latest, remaining(*node));
        }
    }
    return latest;
}

// J3D_TakeFind. Linux 0x08091ac0 | Windows 0x004afa10
AnimationTake* SceneGraph::findTake(Word id) const {
    auto* slot = takeIds_.find(id);
    return slot ? *slot : nullptr;
}

// J3D_TakeAlloc. Linux 0x08091920 | Windows 0x004af810
AnimationTake* SceneGraph::createTake() {
    auto& take = takes_.emplace_back();
    take.id = takeIds_.allocateKey(&take);
    if (!take.id) {
        takes_.pop_back();
        return nullptr;
    }
    orderTakes();
    return &take;
}

// B3D_LoadGame / TAKE. Linux 0x08072740 | Windows 0x00493a30
AnimationTake* SceneGraph::createTakeWithId(Word id) {
    if (!id || findTake(id)) {
        return nullptr;
    }
    auto& take = takes_.emplace_back();
    take.id = id;
    takeIds_.add(id, &take);
    orderTakes();
    return &take;
}

// J3D_ReleaseTakeInstances. Linux 0x08092180 | Windows 0x004aff30
void SceneGraph::releaseTakeInstances(AnimationTake& take) {
    // ORIGINAL_BEHAVIOR: This loop frees the externally supplied camera along with the take's own instances.
    for (auto* node : take.instances) {
        if (node) {
            destroy(*node);
        }
    }
    take.releaseInstanceArray();
    take.camera = nullptr;
    take.cut = nullptr;
    take.state = 0;
}

// J3D_TakeFree. Linux 0x080919e0 | Windows 0x004af8d0
void SceneGraph::destroy(AnimationTake& take) {
    if (findTake(take.id) != &take) {
        return;
    }
    releaseTakeInstances(take);
    takeIds_.remove(take.id);
    orderTakes();
    auto found = std::ranges::find_if(takes_, [&](auto& object) { return &object == &take; });
    takes_.erase(found);
}

// J3D_TakeLoadCut. Linux 0x08091d60 | Windows 0x004afbf0
void SceneGraph::loadTakeCut(AnimationTake& take, const Cut& cut, JobScene& scene, SceneInstance* camera) {
    take.cut = &cut;
    take.scene = &scene;
    take.camera = nullptr;
    take.instances.assign(cut.paths.size(), nullptr);
    bool sawCamera = false;
    for (std::size_t i = 0; i < cut.paths.size(); ++i) {
        const auto& path = cut.paths[i];
        Word body = path.bodyOrCutId;
        if (body == -1) {
            if (!sawCamera) {
                take.instances[i] = take.camera = camera;
            } else if (jobs.report) {
                jobs.report("J3D_TakeLoadCut: ignoring additional camera");
            }
            sawCamera = true;
            continue;
        }
        SceneInstance* node = nullptr;
        if (body == -2 || (body >= 1000 && body < 4000)) {
            node = createLight();
            if (!node) {
                continue;
            }
            if (body == -2) {
                node->lightRange = 300000;
                if (node->deviceLight && jobs.updateDeviceLight) {
                    jobs.updateDeviceLight(*node);
                }
                node->flags |= InstanceFlag::PointLight;
                node->lightAttenuation = {kFixedOne, 0, 8 * kFixedOne};
            } else {
                Word color = body % 1000;
                if (body >= 3000) {
                    node->flags |= InstanceFlag::SpotLight;
                    node->lightAttenuation = {0, 10 * kFixedOne, 0};
                    node->lightRange = 1000000;
                    setIdentity(node->rotation);
                }
                node->lightColor = {255 * (color / 100) / 9, 255 * ((color / 10) % 10) / 9,
                                    255 * (color % 10) / 9};
                if (node->deviceLight && jobs.updateDeviceLight) {
                    jobs.updateDeviceLight(*node);
                }
            }
        } else if (path.flags & 0x40) {
            node = createInstance();
            if (node) {
                setBody(*node, body); // The instance is retained when the model fails to load.
            }
        } else {
            if (jobs.report) {
                jobs.report("J3D_TakeLoadCut: path refers to a cut instead of a body");
            }
            continue;
        }
        if (!node) {
            continue;
        }
        take.instances[i] = node;
        attach(*node, scene);
        if (body >= 2000 && body < 3000) {
            node->flags |= InstanceFlag::LensflareSource;
            node->lensflareType = 0;
        }
    }
    take.state = 1;
}

// J3D_TakeStart and J3D_StartTakePathJobs. Linux 0x08092300, 0x08092220 | Windows 0x004b0070, 0x004affc0
bool SceneGraph::startTake(AnimationTake& take, const Cut& cut, JobScene& scene, SceneInstance* camera) {
    if (take.state == 2) {
        jobs.stopTake(take);
    }
    if (take.cut && take.cut->id != cut.id) {
        const auto cameraId = camera ? camera->id : 0;
        releaseTakeInstances(take);
        camera = find(cameraId);
    }
    // ORIGINAL_BEHAVIOR: Restarting the same cut retains its old scene and camera.
    if (!take.cut || !take.cut->id) {
        loadTakeCut(take, cut, scene, camera);
    }
    if (!cut.id) {
        return false;
    }
    bool active = false;
    for (std::size_t i = 0; i < std::min(take.instances.size(), cut.paths.size()); ++i) {
        if (auto* node = take.instances[i]) {
            jobs.start(*node, cut, static_cast<Word>(i));
            active |= JobFlag::running(node->jobFlags);
        }
    }
    if (active) {
        take.state = 2;
    }
    return active;
}

} // namespace x3fl::engine3d
