#include "cutscene_takes.hpp"

#include "audio/scene_sound.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "save/sector_state.hpp"
#include "sector/commands/command_args.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "types/type_queries.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

namespace {

bool isCutNumber(int id) {
    return (id >= 4000 && id < 10000) || (id >= 50000 && id < 80000);
}

// I3D_SetDistanceCullingRecursive and I3D_SetScaleRecursive. Linux 0x080747c0, 0x08084300 | Windows 0x00495930, 0x004a4080
void disableDistanceCulling(SceneInstance& node) {
    visitInstanceTree(node,
                      [](SceneInstance& instance) { instance.flags |= engine3d::InstanceFlag::IgnoreFog; });
}

void scaleTree(SceneGraph& graph, SceneInstance& node, Vec3 scale) {
    graph.setScale(node, scale);
    for (auto* child : node.children) {
        if (!(child->flags & engine3d::InstanceFlag::RelativeToParentSize)) {
            scaleTree(graph, *child, scale);
        }
    }
}

// ST_LoadCut light paths. Linux 0x08122950 | Windows 0x00469190
SceneInstance* cutLight(GameData& game, int body, bool& assignedShadow, SceneInstance*& fallback) {
    auto* node = game.graph.createLight();
    if (!node) {
        return nullptr;
    }
    const unsigned index = body >= 1000 && body < 4000 ? unsigned(body % 1000) : 999;
    const auto& light = game.rendering.lights[index];
    node->lightRange = light.lightRange ? light.lightRange : 300000;
    node->lightAttenuation = {kFixedOne, 0, 8 * kFixedOne};
    if (light.type == 1) {
        node->flags |= engine3d::InstanceFlag::DirectionalLight;
    }
    if (light.type == 2) {
        node->flags |= engine3d::InstanceFlag::PointLight;
    }
    if (light.type == 3) {
        node->flags |= engine3d::InstanceFlag::SpotLight;
    }
    if (!assignedShadow && light.shadowRange > 0) {
        node->shadowRange = light.shadowRange;
        node->flags |= engine3d::InstanceFlag::CastShadows;
        assignedShadow = true;
    }
    if (light.bumpMaps > 0) {
        node->flags |= engine3d::InstanceFlag::BumpMappedLight;
    }
    if (body >= 3000 && body < 4000) {
        node->flags |= engine3d::InstanceFlag::SpotLight;
        node->lightAttenuation.y = 10 * kFixedOne;
        node->lightAttenuation.z = 0;
        node->lightRange = 1000000;
        setIdentity(node->rotation);
    }
    if (!assignedShadow && !fallback) {
        fallback = node;
    }
    node->lightColor = {light.red, light.green, light.blue};
    if (node->deviceLight && game.graph.jobs.updateDeviceLight) {
        game.graph.jobs.updateDeviceLight(*node);
    }
    if (light.lensflare >= 0 || (body >= 2000 && body < 3000)) {
        node->flags |= engine3d::InstanceFlag::LensflareSource;
        node->lensflareType = body >= 2000 && body < 3000 ? 0 : light.lensflare;
    }
    return node;
}

void scalePlayerStandIn(GameData& game, SectorObject& object) {
    auto& node = *object.instance;
    if (object.radius) {
        auto factor = fixedDiv(8000, object.radius);
        object.instanceScale = {factor, factor, factor};
        game.graph.setScale(node, object.instanceScale);
        for (auto* child : node.children) {
            if (!(child->flags2 & 1)) {
                scaleTree(game.graph, *child, object.instanceScale);
            }
        }
    }
    node.flags2 &= ~1u;
    object.instanceFlags2 = node.flags2;
    for (auto* child : node.children) {
        if (child->flags2 & 1) {
            child->flags |= engine3d::InstanceFlag::Invisible;
            for (auto* part : child->children) {
                part->flags |= engine3d::InstanceFlag::Invisible;
            }
            child->flags2 &= ~1u;
        }
    }
}

} // namespace

// SA_FindTakeByID. Linux 0x08122810 | Windows 0x00469050
CutsceneTakes::Take* CutsceneTakes::find(int id) {
    return takes_.find(id);
}

// ST_AllocTake. Linux 0x08122880 | Windows 0x00469090
int CutsceneTakes::allocate(SectorObject& space) {
    auto* render = world_.data.graph.createTake();
    if (!render) {
        return 0;
    }
    int id = takes_.allocateKey(Take{0, render->id, space.id, 0, {}});
    if (!id) {
        world_.data.graph.destroy(*render);
    } else {
        find(id)->id = id;
    }
    return id;
}

// ST_LoadCut. Linux 0x08122950 | Windows 0x00469190
bool CutsceneTakes::loadCut(Take& take, int cutId, SceneInstance& camera) {
    auto& game = world_.data;
    auto* cut = game.scenes.loadCut(cutId);
    auto* render = game.graph.findTake(take.renderId);
    auto* space = world_.findSpace(take.spaceId);
    if (!cut || !render || !space) {
        return false;
    }
    render->cut = cut;
    render->instances.assign(cut->paths.size(), nullptr);
    take.pathObjectIds.assign(cut->paths.size(), 0);
    bool shadow = false;
    SceneInstance* fallback = nullptr;
    for (std::size_t i = 0; i < cut->paths.size(); ++i) {
        auto& path = cut->paths[i];
        auto& node = render->instances[i];
        int body = path.bodyOrCutId;
        if (body == -1) {
            node = game.graph.createInstance();
            if (node) {
                node->jobFlags |= JobFlag::CameraLink;
                node->setLinkedCamera(&camera);
                node->name.overwrite({});
                if (space->primaryScene) {
                    game.graph.attach(*node, *space->primaryScene);
                }
            }
            continue;
        }
        if ((body >= 1000 && body < 4000) || (path.flags & 2)) {
            node = cutLight(game, body, shadow, fallback);
            if (node && space->primaryScene) {
                game.graph.attach(*node, *space->primaryScene);
            }
            continue;
        }
        const auto* player = world_.combat.player;
        const bool cutPath = isCutNumber(body);
        bool scaleStandIn = false;
        std::optional<types::TypeId> type;
        if (cutPath) {
            if (body == 9999) {
                // ORIGINAL_BEHAVIOR: The player cut placeholder rewrites the shared path itself.
                if (!player ||
                    !(player->type == MainType::Ship || (player->flags & SectorObject::DockingFacilities) ||
                      player->type == MainType::Space || player->type == MainType::WarpGate)) {
                    body = path.bodyOrCutId = 4161;
                } else if (player->cutId != 9999 && isCutNumber(player->cutId)) {
                    body = path.bodyOrCutId = player->cutId;
                }
            }
            type = types::typeFromScene(game.objects, body);
            if (!type) {
                continue;
            }
        } else {
            if (body == 124 && player && player->instance) {
                body = player->instance->bodyId;
                scaleStandIn = cutId == 2109;
                if (player->cutId) {
                    type = types::typeFromScene(game.objects, player->cutId);
                }
            } else if (body == 99999) {
                body = replacementBody_;
            }
            if (!type && body) {
                type = types::typeFromBody(game.objects, body);
            }
        }
        if (type) {
            auto* object = world_.create(type->main, static_cast<std::int16_t>(type->sub));
            if (!object) {
                continue;
            }
            take.pathObjectIds[i] = object->id;
            node = object->instance;
            if (!node) {
                continue;
            }
            if (scaleStandIn) {
                scalePlayerStandIn(game, *object);
            }
            if (object->type == MainType::Missile) {
                auto* record = game.objects.find(type->main, type->sub);
                game.graph.setBody(*node, world_.bodyId(record->common.body));
                if (!cutPath) {
                    audio::setBodySound(game.bodies, *node,
                                        std::get<types::Missile>(record->data).ambientSound);
                }
                game.graph.makeCollisionBox(*node, 0);
                object->instanceFlags = node->flags;
            }
            if (cutPath) {
                object->flags |= SectorObject::AttachedTransform;
            }
            world_.startInSpace(*object, *space);
            object->flags |= SectorObject::AttachedTransform;
            node = object->instance;
            if (node && (path.flags & 0x20)) {
                disableDistanceCulling(*node);
                object->instanceFlags = node->flags;
            }
        } else {
            node = game.graph.createInstance();
            if (!node) {
                continue;
            }
            game.graph.setBody(*node, body);
            game.graph.makeCollisionBox(*node, 0);
            if (path.parent < 0) {
                if (space->primaryScene) {
                    game.graph.attach(*node, *space->primaryScene);
                }
            } else {
                // ORIGINAL_BEHAVIOR: Only previously allocated paths can supply a parent; there is no second linking pass.
                auto parent =
                    std::find_if(cut->paths.begin(), cut->paths.end(), [&](const MotionPath& entry) {
                        auto slot = std::size_t(&entry - cut->paths.data());
                        return entry.serial == path.parent && render->instances[slot];
                    });
                if (parent != cut->paths.end() && &*parent != &path) {
                    game.graph.attach(*node, *render->instances[std::size_t(parent - cut->paths.begin())]);
                } else if (world_.services.report) {
                    world_.services.report("ST_LoadCut: missing parent path " + std::to_string(path.parent));
                }
            }
            if (path.flags & 0x20) {
                disableDistanceCulling(*node);
            }
        }
    }
    if (!shadow && fallback) {
        fallback->flags |= engine3d::InstanceFlag::CastShadows;
    }
    render->state = 1;
    return true;
}

// ST_UnloadCut. Linux 0x08123360 | Windows 0x00469a90
void CutsceneTakes::unloadCut(Take& take) {
    auto& game = world_.data;
    auto* render = game.graph.findTake(take.renderId);
    if (!render) {
        return;
    }
    if (render->cut && render->cut->id && game.scenes.findLoadedCut(render->cut->id)) {
        const auto cutId = render->cut->id;
        for (auto* node : render->instances) {
            if (node && node->parent) {
                if (node->scene) {
                    game.graph.attach(*node, *node->scene);
                } else {
                    game.graph.detach(*node);
                }
            }
        }
        for (std::size_t i = 0; i < render->instances.size() && i < take.pathObjectIds.size(); ++i) {
            if (auto* object = world_.find(take.pathObjectIds[i])) {
                world_.dropReferences(*object, false);
                world_.destroyRegistered(*object);
            } else if (auto* node = render->instances[i]) {
                game.graph.destroy(*node);
            }
            render->instances[i] = nullptr;
        }
        take.pathObjectIds.clear();
        render->releaseInstanceArray();
        game.scenes.freeCut(cutId);
        render->cut = nullptr;
    }
    // ORIGINAL_BUG: Unloading one sector take clears effects in every sector.
    if (clearEffects) {
        clearEffects();
    }
    render->state = 0;
}

// ST_FreeTake. Linux 0x081228e0 | Windows 0x00469140
void CutsceneTakes::release(int id) {
    auto* take = find(id);
    if (!take) {
        return;
    }
    auto* render = world_.data.graph.findTake(take->renderId);
    if (render && render->cut && render->cut->id) {
        unloadCut(*take);
    }
    takes_.remove(id);
    if (render) {
        world_.data.graph.destroy(*render);
    }
}

// ST_StartFromIndex. Linux 0x08123550 | Windows 0x00469c70
bool CutsceneTakes::startFromIndex(Take& take, int marker, int flags, const Vec3* position,
                                   const Basis* rotation) {
    auto& graph = world_.data.graph;
    auto* render = graph.findTake(take.renderId);
    auto* space = world_.findSpace(take.spaceId);
    auto* cut = render && render->cut ? world_.data.scenes.findLoadedCut(render->cut->id) : nullptr;
    if (!cut || !space) {
        return false;
    }
    if (position) {
        setCutPosition(*cut, *position);
        if (rotation) {
            setCutRotation(*cut, *rotation);
        }
    }
    int startTime = 0;
    int endTime = 0;
    if (marker) {
        if (auto interval = speechInterval(*cut, marker)) {
            startTime = interval->start;
            endTime = interval->end;
            if (interval->loop) {
                flags = 1;
            }
        } else {
            if (world_.services.report) {
                world_.services.report("ST_StartFromIndex: missing marker " + std::to_string(marker));
            }
            marker = 0;
            endTime = -1;
        }
    }
    bool active = false;
    const auto count = std::min(cut->paths.size(), render->instances.size());
    auto configure = [&](SceneInstance& node) {
        node.jobFlags |= JobFlag::IgnoreLastKey;
        if (flags) {
            node.jobFlags |= JobFlag::Loop;
        } else {
            node.jobFlags &= ~JobFlag::Loop;
        }
    };
    for (std::size_t i = 0; i < count; ++i) {
        auto* object = i < take.pathObjectIds.size() ? world_.find(take.pathObjectIds[i]) : nullptr;
        auto* node = object ? object->instance : render->instances[i];
        if (!node) {
            continue;
        }
        node->speechMarker = marker;
        // On ordinary path instances flags apply to the initial sample. Object instances receive them afterwards.
        if (!object) {
            configure(*node);
        }
        graph.jobs.start(*node, *cut, static_cast<int>(i), startTime, endTime);
        if (object) {
            object->flags |= SectorObject::AttachedTransform;
            configure(*node);
        } else {
            node->frameEvent = space->eventObjectId;
        }
        if (!(node->jobFlags & JobFlag::Stopped)) {
            active = true;
        }
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (auto* node = render->instances[i]) {
            graph.jobs.runEventsAtFrame(*node, startTime);
        }
    }
    if (active) {
        render->state = 2;
    }
    return active;
}

// ST_StartTake. Linux 0x08123850 | Windows 0x00469ee0
bool CutsceneTakes::start(Take& take, int cutId, int marker, int flags, SceneInstance& camera,
                          const Vec3* position, const Basis* rotation) {
    auto* render = world_.data.graph.findTake(take.renderId);
    if (!render) {
        return false;
    }
    if (render->cut && render->cut->id && render->cut->id != cutId) {
        unloadCut(take);
    }
    if ((!render->cut || !render->cut->id) && !loadCut(take, cutId, camera)) {
        return false;
    }
    return render->cut && render->cut->id && startFromIndex(take, marker, flags, position, rotation);
}

// ST_RemoveObjectReferences. Linux 0x08123a20 | Windows 0x00469f40
void CutsceneTakes::removeObject(SectorObject& removed) {
    for (int id = takes_.nextKey(); id; id = takes_.nextKey(id)) {
        auto& take = *takes_.find(id);
        auto* render = world_.data.graph.findTake(take.renderId);
        if (!render) {
            continue;
        }
        for (std::size_t i = 0; i < std::min(render->instances.size(), take.pathObjectIds.size()); ++i) {
            if (take.pathObjectIds[i] == removed.id) {
                take.pathObjectIds[i] = 0;
                render->instances[i] = nullptr;
            }
        }
    }
}

// SA_ClearObjectLists. Linux 0x080f14e0 | Windows 0x00443b90
void CutsceneTakes::clear() {
    // ORIGINAL_BEHAVIOR: Sector reset drops only the sector registry. It keeps the key cursor
    // and substitution body; the renderer owns its remaining take objects until B3D teardown.
    while (auto id = takes_.nextKey()) {
        takes_.remove(id);
    }
}

// ST_SaveTake. Linux 0x08123aa0 | Windows 0x00469fa0
std::vector<save::CutsceneTake> CutsceneTakes::saveState() const {
    std::vector<save::CutsceneTake> result;
    for (int id = takes_.nextKey(); id; id = takes_.nextKey(id)) {
        const auto& take = *takes_.find(id);
        auto& save = result.emplace_back();
        save.id = id;
        save.renderTake.id = world_.data.graph.findTake(take.renderId) ? take.renderId : 0;
        save.space.id = world_.find(take.spaceId) ? take.spaceId : 0;
        save.takeField10 = take.savedField10;
        for (auto object : take.pathObjectIds) {
            save.pathObjects.push_back({object});
        }
    }
    return result;
}

// ST_LoadTake. Linux 0x08123bb0 | Windows 0x0046a0f0
bool CutsceneTakes::restoreState(std::span<const save::CutsceneTake> saved) {
    if (takes_.count()) {
        return false;
    }
    auto restored = takes_;
    for (const auto& s : saved) {
        auto* render = world_.data.graph.findTake(s.renderTake.id);
        auto* space = s.space.id ? world_.findSpace(s.space.id) : nullptr;
        Take take{s.id, render ? render->id : 0, space ? space->id : 0, s.takeField10, {}};
        for (auto ref : s.pathObjects) {
            take.pathObjectIds.push_back(world_.find(ref.id) ? ref.id : 0);
        }
        if (!restored.add(s.id, std::move(take))) {
            return false;
        }
    }
    takes_ = std::move(restored);
    return true;
}

// SA_SysCall, cutscene commands. Linux 0x08124060 | Windows 0x0046a640
std::optional<story::NativeResult>
CutsceneTakes::dispatch(std::uint16_t command, std::span<const story::Value> args, int callerTask) {
    const auto op = static_cast<story::SectorCommand>(command);
    if (op < story::SA_LoadCutScene || op > story::SA_SetTakeReplaceBody) {
        return dispatchCutQuery(command, args);
    }
    auto& game = world_.data;
    detail::Arguments a{args};
    int result = 0;
    switch (op) {
    case story::SA_LoadCutScene: {
        // ORIGINAL_BEHAVIOR: A single argument loads the cut but returns zero even on success.
        if (args.size() == 1) {
            game.scenes.loadCut(a[0]);
            break;
        }
        Vec3 pos;
        Basis rot;
        if (args.size() == 2) {
            auto* object = world_.find(a[1]);
            if (!object || !object->instance) {
                break;
            }
            pos = object->instance->position;
            rot = object->instance->rotation;
        } else if (args.size() == 7) {
            pos = {a[1], a[2], a[3]};
            fromEuler(rot, {a[4], a[5], a[6]});
        } else if (args.size() == 8) {
            auto* object = world_.find(a[1]);
            if (!object || !object->instance) {
                break;
            }
            auto& node = *object->instance;
            pos = node.position + transformByColumns({a[2], a[3], a[4]}, node.rotation);
            fromEuler(rot, {a[5], a[6], a[7]});
            multiply(rot, node.rotation, rot);
        } else {
            break;
        }
        if (auto* cut = game.scenes.loadCut(a[0])) {
            setCutPosition(*cut, pos);
            setCutRotation(*cut, rot);
            result = 1;
        }
        break;
    }
    case story::SA_FreeCutScene:
        game.scenes.freeCut(a[0]);
        break;
    case story::SA_AllocTake:
        if (auto* space = world_.findSpace(a[0])) {
            result = allocate(*space);
        }
        break;
    case story::SA_SetTakeReplaceBody:
        replacementBody_ = a[0];
        break;
    default: {
        auto* take = find(a[0]);
        auto* space = take ? world_.find(take->spaceId) : nullptr;
        auto* render = take ? game.graph.findTake(take->renderId) : nullptr;
        if (!space || !render) {
            break;
        }
        switch (op) {
        case story::SA_StartTake: {
            auto* camera = game.graph.find(a[3]);
            if (!camera || !(camera->flags & engine3d::InstanceFlag::Camera)) {
                break;
            }
            space->eventObjectId = a[5];
            Vec3 pos;
            Basis rot;
            bool transform = args.size() > 6;
            if (transform) {
                pos = a.triple(6, 0);
                auto angles = a.triple(6, 3);
                fromEuler(rot, {angles.x, angles.y, angles.z});
            }
            if (start(*take, a[1], a[2], a[4], *camera, transform ? &pos : nullptr,
                      transform ? &rot : nullptr)) {
                render->replyEngine = 1;
                render->replyCookie = callerTask;
                return story::NativeResult{story::NativeAction::Wait};
            }
            break;
        }
        case story::SA_StopTake:
            if (render->state == 2) {
                game.graph.jobs.stopTake(*render);
            }
            break;
        case story::SA_FinishTake:
            game.graph.rebaseJobTimes();
            break;
        case story::SA_GetTakeRemainingTime:
            result = game.graph.jobs.remaining(*render);
            break;
        case story::SA_FreeTake:
            release(take->id);
            break;
        default:
            break;
        }
        break;
    }
    }
    return story::NativeResult{story::NativeAction::Return, result};
}

} // namespace x3fl::sector
