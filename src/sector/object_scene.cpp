#include "object_scene.hpp"

#include "audio/scene_sound.hpp"
#include "engine3d/collision/collision.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector_world.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

// Linux 0x080e7e00 | Windows 0x0043ddd0
void applySpecialBodyFlags(GameData& game, SceneInstance& instance) {
    auto listed = [&](int group, int body) {
        return std::ranges::any_of(game.objects.specialBodies[group], [&](const types::Body& b) {
            return (b.id ? *b.id : b.name.empty() ? -1 : game.models.bodyId(b.name)) == body;
        });
    };
    if (listed(0, instance.bodyId)) {
        instance.flags |= engine3d::InstanceFlag::UseCameraRotation;
    } else if (listed(1, instance.bodyId)) {
        instance.flags = (instance.flags & ~InstanceFlag::HideLastLod) | InstanceFlag::UseCameraRoll;
    } else if (listed(2, instance.bodyId)) {
        instance.flags = (instance.flags & ~InstanceFlag::HideLastLod) | InstanceFlag::FaceCameraAroundUpAxis;
    } else if (listed(4, instance.bodyId)) {
        instance.flags = (instance.flags & ~InstanceFlag::HideLastLod) | InstanceFlag::FaceCamera;
    }
    if (listed(6, instance.bodyId)) {
        instance.flags2 |= 0x4000001;
    }
    if (listed(12, instance.bodyId)) {
        instance.flags2 |= engine3d::InstanceFlag2::IgnoreColorModifier;
        instance.detailLevel = 5;
    }
    if (listed(5, instance.bodyId)) {
        instance.detailLevel = 10;
    }
}

namespace {
constexpr std::array<int, 5> kDefaultState{0, 0, 3, 0, 0};
constexpr std::array<std::uint16_t, 5> kDummyFlags{64, 32, 4, 8, 32};

SceneInstance* directChild(SceneInstance& root, int index, int body) {
    for (auto* child : root.children) {
        if (child->pathIndex == index && child->bodyId == body) {
            return child;
        }
    }
    return nullptr;
}

// Linux 0x08082c10 | Windows 0x004a2a50
SceneInstance* findPathSerial(SceneInstance& parent, const Cut& cut, int serial) {
    for (auto* child : parent.children) {
        if (child->cut == &cut && child->path() && child->path()->serial == serial) {
            return child;
        }
        if (auto* instance = findPathSerial(*child, cut, serial)) {
            return instance;
        }
    }
    return nullptr;
}

struct CutBuilder {
    GameData& game;
    SectorObject* actor;
    std::span<DockPort> ports;
    DockPortDefinitions* definitions;
    std::vector<int> ancestry;
    std::size_t nextPort{};

    int id(const types::Cut& c) {
        return c.id ? *c.id : c.name.empty() ? 0 : game.models.cutId(c.name);
    }

    int id(const types::Body& b) {
        return b.id ? *b.id : b.name.empty() ? -1 : game.models.bodyId(b.name);
    }

    bool listed(int group, int body) {
        return std::ranges::any_of(game.objects.specialBodies[group],
                                   [&](const auto& b) { return id(b) == body; });
    }

    // Linux 0x080f4f60 | Windows 0x00446720
    void resolveParentPaths(SceneInstance& root, const Cut& cut) {
        auto children = root.children;
        for (auto* child : children) {
            auto* p = child->path();
            if (!p || child->cut != &cut || p->parent < 0) {
                continue;
            }
            auto* parent = findPathSerial(root, cut, p->parent);
            if (parent && parent != child) {
                bool loop = false;
                for (auto* instance = parent; instance; instance = instance->parent) {
                    if (instance == child) {
                        loop = true;
                        break;
                    }
                }
                if (!loop) {
                    game.graph.attach(*child, *parent);
                }
            }
        }
    }

    // Linux 0x080f5000 | Windows 0x00446780 (dock approach markers and animated dummy jobs)
    void addPortPath(DockPort& port, SceneInstance& child, const types::Dummy& dummy, const Cut& cut,
                     int index) {
        const auto& p = cut.paths[index];
        if (dummy.flags & 0x300000) {
            if (p.bodyOrCutId == 535 && port.pathCount < 4) {
                port.path[port.pathCount++] = &child;
            }
        } else {
            int slot = p.bodyOrCutId == 535     ? 0
                       : p.bodyOrCutId == 10495 ? 1
                       : p.bodyOrCutId == 10496 ? 2
                                                : -1;
            if (slot >= 0) {
                port.path[slot] = &child;
                port.pathCount = std::max(slot + 1, port.pathCount);
            }
        }
        if (p.position.size() > 1 || p.rotation.size() > 1) {
            if (port.animatedCount < 6) {
                port.animated[port.animatedCount++] = &child;
            }
            auto [first, last] = dummy.animationRanges[0];
            game.graph.jobs.start(child, cut, index, first, last);
        }
    }

    // Linux 0x080f5000 | Windows 0x00446780
    SceneInstance* instantiate(SceneInstance& root, Cut& cut, int index) {
        auto& path = cut.paths[index];
        int body = path.bodyOrCutId;
        if (body == -1) {
            return nullptr;
        }
        if (body == -2 || (body >= 1000 && body < 2000)) {
            if (definitions) {
                return nullptr;
            }
            auto* light = body == -2 ? nullptr : &game.rendering.lights[body - 1000];
            if (light && !light->type) {
                return nullptr;
            }
            auto* instance = game.graph.createLight();
            if (!instance) {
                return nullptr;
            }
            instance->lightRange = light && light->lightRange ? light->lightRange : 300000;
            instance->lightAttenuation = {kFixedOne, 0, 8 * kFixedOne};
            if (!light || light->type == 2) {
                instance->flags |= engine3d::InstanceFlag::PointLight;
            } else if (light->type == 1) {
                instance->flags |= engine3d::InstanceFlag::DirectionalLight;
            } else if (light->type == 3) {
                instance->flags |= engine3d::InstanceFlag::SpotLight;
            }
            if (light && light->shadowRange > 0) {
                instance->flags |= engine3d::InstanceFlag::CastShadows;
                instance->shadowRange = light->shadowRange;
            }
            if (light && light->bumpMaps > 0) {
                instance->flags |= engine3d::InstanceFlag::BumpMappedLight;
            }
            game.graph.attach(*instance, root);
            instance->cutFlags |= 1;
            game.graph.jobs.start(*instance, cut, index);
            return instance;
        }
        if (listed(8, body)) {
            return nullptr;
        }
        auto* instance = game.graph.createInstance();
        if (!instance) {
            return nullptr;
        }
        auto* parent = path.parent < 0 ? nullptr : findPathSerial(root, cut, path.parent);
        game.graph.attach(*instance, parent ? *parent : root);
        game.graph.jobs.start(*instance, cut, index);
        instance->cutFlags |= 1;
        const types::Dummy* dummy = nullptr;
        int kind = 0;
        for (const auto& group : game.objects.dummies) {
            auto it = std::ranges::find_if(group, [&](const auto& d) { return id(d.body) == body; });
            if (it != group.end()) {
                dummy = &*it;
                break;
            }
            ++kind;
        }
        bool skipMesh = false;
        int state = dummy && dummy->stateCount > 0 ? id(dummy->states[kDefaultState[kind]]) : 0;
        auto* nested = state ? game.scenes.loadCut(state) : nullptr;
        bool animated = dummy && kind == 0 && (dummy->flags & 0xffff);
        if (definitions && animated && (!state || nested)) {
            instance->cutFlags |= kDummyFlags[kind];
            instance->flags = (instance->flags & ~InstanceFlag::HideLastLod) | InstanceFlag::Invisible;
            definitions->animatedDummies.push_back(
                static_cast<std::size_t>(dummy - game.objects.dummies[kind].data()));
            definitions->combinedFlags |= dummy->flags;
            return instance;
        }
        if (nested && std::ranges::find(ancestry, state) == ancestry.end()) {
            instance->cutFlags |= kDummyFlags[kind];
            instance->flags &= ~engine3d::InstanceFlag::HideLastLod;
            if (animated || kind == 1) {
                instance->flags |= engine3d::InstanceFlag::Invisible;
                skipMesh = true;
                body = 0;
            }
            ancestry.push_back(state);
            for (std::size_t i = 0; i < nested->paths.size(); ++i) {
                const auto& childPath = nested->paths[i];
                if (childPath.bodyOrCutId == -1) {
                    continue;
                }
                if (childPath.bodyOrCutId == body) {
                    if (kind == 3 && !childPath.position.empty()) {
                        setCutPosition(*nested, Vec3{} - childPath.position.front().position);
                    }
                    continue;
                }
                if (auto* child = instantiate(*instance, *nested, int(i))) {
                    if (kind == 3) {
                        child->detailLevel = 10;
                    } else if (kind == 1) {
                        child->detailLevel = 8;
                    }
                    child->cutFlags |= kDummyFlags[kind] | 1;
                    if (animated && nextPort < ports.size()) {
                        addPortPath(ports[nextPort], *child, *dummy, *nested, int(i));
                    }
                }
            }
            ancestry.pop_back();
            if (animated && nextPort < ports.size()) {
                ++nextPort;
            }
            resolveParentPaths(*instance, *nested);
        } else if (!state && (animated || (dummy && kind == 4))) {
            instance->cutFlags |= kDummyFlags[kind];
            instance->flags = (instance->flags & ~InstanceFlag::HideLastLod) | InstanceFlag::Invisible;
            skipMesh = true;
            if (animated) {
                if (nextPort < ports.size()) {
                    auto& port = ports[nextPort++];
                    if (port.pathCount < 4) {
                        port.path[port.pathCount++] = instance;
                    }
                }
                body = 0;
            }
        }
        if (definitions) {
            return instance;
        }
        if (body > 0) {
            game.graph.setBody(*instance, body);
        }
        applySpecialBodyFlags(game, *instance);
        if (actor && (instance->flags2 & 1)) {
            actor->flags2 |= 0x20;
        }
        if (listed(10, instance->bodyId) || instance->bodyId == 19030) {
            skipMesh = true;
            instance->flags |= engine3d::InstanceFlag::Invisible;
        }
        if (dummy && kind == 3) {
            if (dummy->flags & 2) {
                instance->flags |= engine3d::InstanceFlag::Invisible;
            }
            instance->detailLevel = 10;
        } else if (dummy && kind == 1) {
            instance->detailLevel = 8;
        }
        if ((instance->flags & (InstanceFlag::UseCameraRoll | InstanceFlag::UseCameraRotation)) ||
            (instance->flags2 & 1) || skipMesh) {
            instance->flags |= engine3d::InstanceFlag::DisableMeshCollision;
        } else if (auto* model = game.bodies.load(instance->bodyId)) {
            game.graph.makeCollisionBox(
                *instance, actor && (actor->type == MainType::Dock || isBigShip(*actor, game.objects))
                               ? 1
                               : int(model->meshes.size()) - 1);
        }
        if (instance->flags2 & 1) {
            game.graph.setScale(*instance, {kFixedOne, kFixedOne, 327});
        }
        return instance;
    }

    // SA_BuildObjectCutScene. Linux 0x080f4ad0 | Windows 0x004463f0
    SceneInstance* build(Cut& cut, SceneInstance* root) {
        if (!root) {
            root = game.graph.createInstance();
            if (!root) {
                return nullptr;
            }
            root->name.overwrite({});
        }
        root->cutFlags |= 0x80;
        int rootPath = -1;
        for (std::size_t i = 0; i < cut.paths.size(); ++i) {
            const auto& p = cut.paths[i];
            if (p.bodyOrCutId == -1) {
                continue;
            }
            if (root->bodyId && p.bodyOrCutId == root->bodyId) {
                rootPath = int(i);
                continue;
            }
            auto* instance = instantiate(*root, cut, int(i));
            if (instance && (p.constraints.size() > 1 || p.position.size() > 1 || p.roll.size() > 1 ||
                             p.rotation.size() > 1 || p.target.size() > 1)) {
                int duration = sub(instance->pathEnd, instance->pathStart);
                if (duration > 2) {
                    if (!actor || !(actor->flags2 & 0x08000000)) {
                        instance->startClock =
                            sub(instance->startClock, game.random.X_LongRandom(duration - 1));
                    }
                    instance->jobFlags |= JobFlag::Loop;
                }
            }
        }
        if (definitions) {
            game.graph.destroy(*root);
            return nullptr;
        }
        if (rootPath >= 0 && !cut.paths[rootPath].position.empty()) {
            setCutPosition(cut, Vec3{} - cut.paths[rootPath].position.front().position);
        }
        applySpecialBodyFlags(game, *root);
        if (actor && (root->flags2 & 1)) {
            actor->flags2 |= 0x20;
        }
        root->pathIndex = rootPath;
        if (root->bodyId == -1 || root->bodyId == 940) {
            root->flags |= engine3d::InstanceFlag::DisableMeshCollision;
        }
        return root;
    }
};
}

// SA_BuildObjectCutScene, object table mode. Linux 0x080f4ad0 | Windows 0x004463f0
void buildDockPortDefinitions(GameData& data, Cut& cut, DockPortDefinitions& ports) {
    // ORIGINAL_BEHAVIOR: Definition scans register the temporary path instances and free the entire tree.
    // These consumed IDs remain visible in subsequent saved games and Story instance queries.
    CutBuilder builder{data, nullptr, {}, &ports, {cut.id}};
    builder.build(cut, nullptr);
}

// SA_BuildObjectCutScene. Linux 0x080f4ad0 | Windows 0x004463f0
SceneInstance* SectorWorld::buildObjectCutScene(int cutId, SceneInstance* root, SectorObject* object) {
    auto* cut = (cutId != 0 && cutId != -1) ? data.scenes.loadCut(cutId) : nullptr;
    if (!cut) {
        return nullptr;
    }
    std::span<DockPort> ports;
    if (object && object->dockPorts.empty() && object->type >= MainType::Dock &&
        object->type <= MainType::Ship) {
        if (auto* defs = data.scenes.dockPorts(object->type, object->subtype)) {
            object->dockPorts.resize(defs->animatedDummies.size());
            ports = object->dockPorts;
            for (std::size_t i = 0; i < ports.size(); ++i) {
                ports[i].definition = int(i);
                ports[i].updateTime = now_;
            }
        }
    }
    CutBuilder builder{data, object, ports, nullptr, {cutId}};
    return builder.build(*cut, root);
}

// Linux 0x0810f270 | Windows 0x0045a140
void SectorWorld::createCutInstances(SectorObject& object) {
    if (!object.instance || !buildObjectCutScene(object.cutId, object.instance, &object)) {
        object.cutId = 0;
        return;
    }
    if (object.flags & SectorObject::DockingFacilities) {
        object.factoryConnectionState = 3;
    }
}

// Linux 0x080fd4b0 | Windows 0x0044c010
TurretGun SectorWorld::findGun(const SectorObject& ship, int turret, int gun) {
    if (ship.type != MainType::Ship || !ship.instance) {
        return {};
    }
    auto* root = ship.instance;
    auto found = [&](SceneInstance* instance) {
        return TurretGun{instance, root, instance ? instance->size : 0};
    };
    if (!ship.cutId) {
        return found(root);
    }
    const auto* t = turretDefinition(data.objects, ship, turret);
    if (!t || gun < 0 || unsigned(gun) >= t->guns.size()) {
        return {};
    }
    const auto& g = t->guns[gun];
    int primary = bodyId(g.primaryBody);
    if (root->pathIndex == g.primaryPath && root->bodyId == primary) {
        return found(root);
    }
    auto* instance = directChild(*root, g.primaryPath, primary);
    if (instance && g.secondaryPath >= 0 && bodyId(g.secondaryBody) > 0 &&
        std::ranges::any_of(data.objects.dummies[3],
                            [&](const auto& d) { return bodyId(d.body) == primary; })) {
        if (auto* secondary = directChild(*instance, g.secondaryPath, bodyId(g.secondaryBody))) {
            instance = secondary;
        }
    }
    return found(instance);
}

// Linux 0x08133dc0 | Windows 0x0044c150
void SectorWorld::setMountedLaserVisibility(SectorObject& ship, int slot, bool visible) {
    for (int i = 0; auto* t = turretDefinition(data.objects, ship, i); ++i) {
        auto offset = sub(slot, t->firstLaserPosition);
        if (offset < 0 || offset >= t->laserCount) {
            continue;
        }
        // ORIGINAL_BEHAVIOR: Visibility indexes the gun array by physical laser slot, even on multi-barrel guns.
        auto* instance = const_cast<SceneInstance*>(findGun(ship, i, offset).gun);
        if (instance) {
            if (visible) {
                instance->flags &= ~engine3d::InstanceFlag::Invisible;
            } else {
                instance->flags |= engine3d::InstanceFlag::Invisible;
            }
            if (instance == ship.instance) {
                ship.instanceFlags = instance->flags;
            }
        }
        return;
    }
}

// Linux 0x080fd420, 0x080fd5f0, 0x080fda50 | Windows 0x0044bf70, 0x0044c210, 0x0044c3d0
void SectorWorld::configureCockpits(SectorObject& ship, const types::Ship& def) {
    auto* root = ship.instance;
    for (const auto& mount : def.cockpits) {
        if (mount.turretIndex < 0 || unsigned(mount.turretIndex) >= ship.turrets.size()) {
            continue;
        }
        auto& t = ship.turrets[mount.turretIndex];
        t.recenterTime = now_;
        int body = bodyId(mount.body);
        auto* instance = (!ship.cutId || (root->pathIndex == mount.path && root->bodyId == body))
                             ? root
                             : directChild(*root, mount.path, body);
        if (!instance || instance->bodyId < 0) {
            t.localPosition = {};
            setIdentity(t.localOrientation);
            continue;
        }
        auto& sets = data.objects.components[1];
        auto set =
            std::ranges::find_if(sets, [&](const auto& s) { return bodyId(s.body) == instance->bodyId; });
        if (set != sets.end() && !set->components.empty()) {
            auto& p = set->components.front().position;
            t.localPosition = scale({p[0], p[1], p[2]}, instance->size);
            if (instance->parent) {
                t.localPosition =
                    instance->position + transformByColumns(t.localPosition, instance->rotation);
            }
        }
        if (instance->parent) {
            t.localOrientation = instance->rotation;
        } else {
            setIdentity(t.localOrientation);
        }
    }
}

int SectorWorld::bodyId(const types::Body& b) {
    return b.id ? *b.id : b.name.empty() ? -1 : data.models.bodyId(b.name);
}

std::optional<int> SectorWorld::loadGunBody(int id) {
    if (auto* b = data.bodies.load(id)) {
        return b->id;
    }
    return {};
}

Vec3 SectorWorld::turretDirection(const SectorObject& object, int turret) {
    if (turret < 0 || unsigned(turret) >= object.turrets.size()) {
        return {};
    }
    return forwardAxis(object.turrets[turret].localOrientation);
}

// Linux 0x080840e0 | Windows 0x004a3db0
void SectorWorld::setBodySound(SectorObject& object, int sound) {
    if (object.instance && audio::setBodySound(data.bodies, *object.instance, sound)) {
        object.bodySound = sound;
    }
}

// Linux 0x08105770 | Windows 0x004521d0 (cargo missile becomes the flying scene)
void SectorWorld::setMissileAppearance(SectorObject& object, const types::Body& b, const types::Cut& cut,
                                       int sound) {
    if (!object.instance) {
        return;
    }
    data.graph.setBody(*object.instance, bodyId(b));
    object.bodyId = object.instance->bodyId;
    object.cutId = cut.id ? *cut.id : cut.name.empty() ? 0 : data.models.cutId(cut.name);
    if (object.cutId) {
        createCutInstances(object);
    }
    setBodySound(object, sound);
    object.instanceSize = object.instance->size;
    object.instanceFlags = object.instance->flags;
    object.instanceFlags2 = object.instance->flags2;
}

void SectorWorld::buildBulletCollision(SceneInstance& instance, Vec3 dimensions, int offset, bool eight) {
    buildProjectileCollisionModel(data.bodies, instance, dimensions, offset, eight);
}

void SectorWorld::buildEightTriangleCollision(SectorObject& object, Vec3 dimensions, int offset) {
    if (!object.instance) {
        return;
    }
    buildBulletCollision(*object.instance, dimensions, offset, true);
    object.instanceFlags = object.instance->flags;
}

// Linux 0x08084220, 0x080976b0 | Windows 0x004a3eb0
int SectorWorld::cachedTotalSize(const SectorObject& object) {
    return object.instance ? data.graph.totalSize(*object.instance) : 0;
}

// Linux 0x08106350 | Windows 0x00452b70 (world-transform copy at placement)
void SectorWorld::syncWorldTransform(SectorObject& object) {
    syncLocalTransform(object);
    object.worldPosition = object.instancePosition;
    object.worldRotation = object.flight.orientation;
    if (auto* instance = object.instance) {
        instance->worldPosition = object.worldPosition;
        instance->worldRotation = object.worldRotation;
    }
}

// Linux 0x0811b250 | Windows 0x00463000 (object motion and visual properties)
void SectorWorld::syncLocalTransform(SectorObject& object) {
    auto* instance = object.instance;
    if (!instance) {
        return;
    }
    instance->position = object.instancePosition;
    instance->rotation = object.flight.orientation;
    instance->velocity = object.flight.velocity;
    if (instance->size != object.instanceSize) {
        data.graph.setSize(*instance, object.instanceSize);
    }
    instance->flags = object.instanceFlags;
    instance->flags2 = object.instanceFlags2;
    if (object.instanceScale.x != instance->scale.x || object.instanceScale.y != instance->scale.y ||
        object.instanceScale.z != instance->scale.z) {
        data.graph.setScale(*instance, object.instanceScale);
    }
    if (object.alphaOverride != instance->alphaOverride) {
        data.graph.setAlpha(*instance, object.alphaOverride);
    }
    instance->soundFlags = object.soundFlags;
}

// Linux 0x08133e70 | Windows inlined in O_FireLasers 0x0044e310
void SectorWorld::createBulletLight(SectorObject& object) {
    auto* record = data.objects.find(MainType::Bullet, object.subtype);
    if (!record || !object.instance) {
        return;
    }
    const auto& color = std::get<types::Bullet>(record->data).color;
    if (!color[0] && !color[1] && !color[2]) {
        return;
    }
    auto* instance = object.light = data.graph.createLight();
    instance->lightColor = {static_cast<std::int16_t>(color[0]), static_cast<std::int16_t>(color[1]),
                            static_cast<std::int16_t>(color[2])};
    instance->flags |= InstanceFlag::LensflareSource | InstanceFlag::PointLight;
    instance->lightAttenuation = {kFixedOne, 10 * kFixedOne, 0};
    instance->lightRange = 1000000;
    instance->lensflareType = 8;
}
} // namespace x3fl::sector
