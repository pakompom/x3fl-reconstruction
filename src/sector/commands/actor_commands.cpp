#include "command_args.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "system/settings_flags.hpp"
#include "types/type_queries.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::sector {
using types::Bullet;
using namespace engine3d;

namespace {

using detail::Arguments;
using story::NativeResult;
using story::Value;

void destroyChildren(SceneGraph& graph, SceneInstance& parent) {
    while (!parent.children.empty()) {
        graph.destroy(*parent.children.front());
    }
}

// B3D_CreateTextInstance character model table. Linux 0x082a45e0 | Windows 0x005a66e8
int glyphBody(unsigned ch) {
    if (ch >= 32 && ch <= 126) {
        return int(ch) + 568;
    }
    switch (ch) {
    case 196:
        return 696;

    case 214:
        return 697;

    case 220:
        return 698;

    case 228:
        return 699;

    case 246:
        return 700;

    case 252:
        return 701;

    case 223:
        return 702;

    default:
        return 695;
    }
}

// X_DecodeUTF8Codepoint. Linux 0x080e61e0 | Windows inlined in B3D_CreateTextInstance 0x004a6180
std::optional<unsigned> nextTextCharacter(std::string_view& text) {
    if (text.empty()) {
        return {};
    }
    unsigned lead = std::uint8_t(text[0]);
    unsigned count = lead < 0x80 ? 1 : lead <= 0xdf ? 2 : lead <= 0xef ? 3 : 0;
    // ORIGINAL_BEHAVIOR: Four-byte sequences end the text. Continuation bytes are masked without validation.
    if (!count || count > text.size()) {
        return {};
    }
    unsigned value = count == 1 ? lead : lead & (count == 2 ? 31 : 15);
    for (unsigned i = 1; i < count; ++i) {
        value = (value << 6) | (std::uint8_t(text[i]) & 63);
    }
    text.remove_prefix(count);
    if (!value) {
        return {};
    }
    return value > 255 ? unsigned('?') : value;
}

// B3D_CreateTextInstance / B3D_GetTextModelWidth. Linux 0x080864b0, 0x08086660 | Windows 0x004a6180, 0x004a6350
int makeTextModel(SceneGraph& graph, std::string_view text, int flags) {
    auto* parent = graph.createInstance();
    if (!parent) {
        return 0;
    }
    graph.setBody(*parent, glyphBody('!'));
    parent->flags |= engine3d::InstanceFlag::Invisible;
    std::vector<unsigned> characters;
    while (auto ch = nextTextCharacter(text)) {
        characters.push_back(*ch);
    }
    int width = wrap(std::int64_t(characters.size()) * kFixedOne);
    int x = kFixedOne / 2;
    // ORIGINAL_BUG: Both horizontal alignment bits subtract the complete model width.
    if (flags & 6) {
        x = sub(x, width);
    }
    for (unsigned ch : characters) {
        auto* instance = graph.createInstance();
        graph.setBody(*instance, glyphBody(ch));
        instance->lightRange = flags;
        instance->position = {x, (flags & 0x40) ? kFixedOne : (flags & 0x20) ? 0 : -kFixedOne, 0};
        instance->flags |= engine3d::InstanceFlag::RelativeToParentSize;
        graph.attach(*instance, *parent);
        x = add(x, kFixedOne);
    }
    return parent->id;
}

// O_Dump. Linux 0x080fdf70 | Windows 0x0044c6c0
void dumpObject(const WorldServices& services, const SectorObject& object, std::size_t depth) {
    if (!services.report) {
        return;
    }
    services.report(std::string(depth, ' ') + "| #" + std::to_string(sub(0, object.eventObjectId)) + " " +
                    object.name);
    if (canContainObjects(object)) {
        for (const auto& children : object.children) {
            for (const auto* child : children) {
                dumpObject(services, *child, depth + 1);
            }
        }
    }
}

// O_ClearChildInstanceBodies. Linux 0x080fdc60 | Windows 0x0044c560
void restoreChildBodies(SceneGraph& graph, SceneInstance& root) {
    for (auto* child : root.children) {
        if (child->flags & engine3d::InstanceFlag::CollisionBox) {
            graph.makeCollisionBox(*child, 0);
            restoreChildBodies(graph, *child);
        }
    }
}

// Linux 0x0810efc0 | Windows 0x00459dc0
void setSpecialParameter(SceneGraph& graph, SectorObject& object, int value) {
    if (object.type != MainType::Special) {
        return;
    }
    if (object.instance && std::uint16_t(object.subtype) <= 1 && value != object.specialMapColorMode) {
        int body = value == 1 ? 30 : value == 2 ? 265 : 214;
        if (!value) {
            destroyChildren(graph, *object.instance);
        } else if (object.specialMapColorMode) {
            // ORIGINAL_BEHAVIOR: A color change replaces every child body, including children added by the story.
            for (auto* instance : object.instance->children) {
                graph.setBody(*instance, body);
            }
        } else {
            for (int x : {73728, -73728}) {
                auto* instance = graph.createInstance();
                graph.setBody(*instance, body);
                graph.setSize(*instance, object.radius / 8);
                graph.attach(*instance, *object.instance);
                instance->position = {x, 0, 0};
                instance->flags |= 0x4040;
                instance->cutIndex = -1;
            }
        }
    }
    object.specialMapColorMode = value;
}

// Linux 0x0810ebd0 | Windows 0x00459900
bool isSafePosition(const SectorObject& object, Vec3 local, int radius) {
    if (!object.instance || !object.parent || object.parent->type != MainType::Space) {
        return false;
    }
    Vec3 world = object.instance->position + transformByColumns(local, object.instance->rotation);
    // ORIGINAL_BUG: Each neighbor, including the caller, uses twice the caller's radius.
    int clearance = add(radius, add(object.radius, object.radius));
    for (auto& list : object.parent->children) {
        for (auto* other : list) {
            if (other->instance && distance(world, other->instance->position) < clearance) {
                return false;
            }
        }
    }
    return true;
}

// Linux 0x0810e150 | Windows 0x00459030
int checkRing(const SectorObject& ship, const SectorObject& ring) {
    if (!ship.instance || !ring.instance) {
        return 0;
    }
    Vec3 d = ship.instance->position - ring.instance->position;
    if (length(d) > ring.radius) {
        return 0;
    }
    return dot(d, forwardAxis(ring.instance->rotation)) > 0 ? 1 : -1;
}

// O_StopCutJobsRecursive — Linux 0x08110860 | Windows 0x0045b230
// O_RestartCutJobsRecursive — Linux 0x08110770 | Windows 0x0045b0f0
void changeCutJobs(SceneJobs& jobs, SceneInstance& instance, int cut, bool restart) {
    if (!instance.cut || instance.cut->id != cut) {
        return;
    }
    if (restart) {
        if ((instance.jobFlags & JobFlag::Active) && (instance.jobFlags & JobFlag::Stopped) &&
            instance.pathIndex >= 0) {
            jobs.start(instance, *instance.cut, instance.pathIndex);
        }
    } else if ((instance.jobFlags & JobFlag::Active) &&
               !(instance.flags & engine3d::InstanceFlag::FaceCameraAroundUpAxis)) {
        jobs.stop(instance);
    }
    for (auto* child : instance.children) {
        changeCutJobs(jobs, *child, cut, restart);
    }
}

// SA_CalcReward, within SA_SysCall. Linux 0x08124060 | Windows 0x0046a640
int calculateReward(SectorWorld& world, const Arguments& a) {
    double difficulty = a[1];
    double factor = difficulty * difficulty * 11.0 - difficulty * 23.0 + 16.0;
#ifdef _WIN32
    // ORIGINAL_BEHAVIOR: Windows folds the percentage into the rank coefficients.
    // Rounding before the final product can change the integer reward by one.
    if (a[0] == 1) {
        double rank = a[5] + 5.0;
        double reward = rank * rank * (0.7 * 0.01) - (a[5] * 0.215 + 1.075) + (165.0 * 0.01);
        return truncateToWord(factor * reward);
    }
    if (a[0] == 2 || a[0] == 3) {
        double rank = a[a[0] == 2 ? 4 : 3];
        return truncateToWord(factor * (rank * rank * (0.07 * 0.01) - rank * 0.045 + 0.75));
    }
#else
    factor *= 0.01;
    if (a[0] == 1) {
        double rank = a[5] + 5.0;
        return truncateToWord(factor * (rank * rank * 0.7 - rank * 21.5 + 165.0));
    }
    if (a[0] == 2 || a[0] == 3) {
        double rank = a[a[0] == 2 ? 4 : 3];
        return truncateToWord(factor * (rank * rank * 0.07 - rank * 4.5 + 75.0));
    }
#endif
    if (a[0] != 0 || !a[2]) {
        return 0;
    }
    double scale = std::pow(2.154, difficulty) * 232.41;
    double total = 0;
    int count = 0;
    auto weight = [&](double value) {
        total += value * scale;
        ++count;
    };
    if (a[2] & 1) {
        weight(std::pow(1.23, a[4]) * 2.3 - 1.3);
    }
    if (a[2] & 2) {
        weight(std::pow(1.23, a[3]) * 2.3 - 1.3);
    }
    if (a[2] & 4) {
        double v = a[6];
        weight(v * v * 0.1 - v * 0.028 + 0.98);
    }
    if (a[2] & 8) {
        weight(std::pow(2.35, a[7]) * 0.7 * (std::pow(1.15, a[5]) * 0.5));
    }
    return truncateToWord((world.randomInteger(5001) + 7500.0) * total / (count * 10000.0));
}
}

// O_FreeAllBodies. Linux 0x080fdcc0 | Windows 0x0044c5a0
void SectorWorld::restoreObjectBodies(SectorObject& object) {
    if (auto* instance = object.instance) {
        if (object.type == MainType::Bullet) {
            auto* row = data.objects.find(object.type, object.subtype);
            if (row) {
                auto& bullet = std::get<types::Bullet>(row->data);
                bool beam = bullet.flags & Bullet::Beam;
                bool eight = !beam && (bullet.flags & Bullet::Zigzag);
                if (!beam && !eight && (bullet.flags & Bullet::Area)) {
                    data.graph.makeCollisionBox(*instance, 0);
                } else {
                    buildBulletCollision(
                        *instance, {bullet.hitBox[0], bullet.hitBox[1], object.bullet.longitudinalScale}, 0,
                        eight);
                }
            }
        } else if (object.type == MainType::Missile && (object.flags & SectorObject::LaunchedMissile)) {
            buildBulletCollision(*instance, {1310720, 655360, 655360}, 0, true);
        } else if (object.type == MainType::Special) {
            data.graph.makeCollisionBox(*instance, 0);
        } else if (object.type != MainType::Space && object.type != MainType::Sun) {
            data.graph.makeCollisionBox(*instance, 1);
        }
        if (instance->flags & engine3d::InstanceFlag::CollisionBox) {
            restoreChildBodies(data.graph, *instance);
        }
        object.instanceFlags = instance->flags;
    }
    if (canContainObjects(object)) {
        for (const auto& children : object.children) {
            for (auto* child : children) {
                restoreObjectBodies(*child);
            }
        }
    }
}

// Linux 0x080fd420 | Windows 0x0044bf70
SceneInstance* SectorWorld::findCockpitInstance(const SectorObject& object, int index) {
    if (object.type != MainType::Ship || !object.instance || index < 0) {
        return nullptr;
    }
    if (!object.cutId) {
        return object.instance;
    }
    auto* record = data.objects.find(MainType::Ship, object.subtype);
    if (!record) {
        return nullptr;
    }
    auto& cockpits = std::get<types::Ship>(record->data).cockpits;
    if (unsigned(index) >= cockpits.size()) {
        return nullptr;
    }
    auto& p = cockpits[index];
    int body = bodyId(p.body);
    auto matches = [&](auto* n) { return n->pathIndex == p.path && body == n->bodyId; };
    if (matches(object.instance)) {
        return object.instance;
    }
    for (auto* instance : object.instance->children) {
        if (matches(instance)) {
            return instance;
        }
    }
    return nullptr;
}

// Linux 0x08124060 | Windows 0x0046a640 (SA_SysCall)
std::optional<NativeResult> SectorWorld::dispatchActors(std::uint16_t code, std::span<const Value> v) {
    Arguments arguments{v};
    const auto cmd = static_cast<story::SectorCommand>(code);
    auto* object = find(arguments[0]);
    switch (cmd) {
    case story::SA_SetSubType: { // O_SetSubType: Linux 0x0810e770 | Windows 0x00459520
        if (!object) {
            break;
        }
        object->subtype = std::int16_t(arguments[1]);
        if (object->type == MainType::Missile || object->type == MainType::Nebula ||
            object->type == MainType::Camera || object->type == MainType::Space) {
            break;
        }
        if (object->instance) {
            // Cut-specific pointers refer to children released by the original.
            object->dockPorts.clear();
            auto within = [&](SceneInstance* instance) {
                for (; instance; instance = instance->parent) {
                    if (instance->parent == object->instance) {
                        return true;
                    }
                }
                return false;
            };
            if (within(object->light)) {
                object->light = nullptr;
            }
            if (within(object->attachedInstance)) {
                object->attachedInstance = nullptr;
            }
            destroyChildren(data.graph, *object->instance);
        } else {
            object->instance = data.graph.createInstance();
            object->hasInstance = true;
        }
        object->originalInstance = object->instance;
        auto* row = data.objects.find(object->type, object->subtype);
        object->bodyId = object->type == MainType::ExplosionBody ? object->subtype
                         : row                                   ? bodyId(row->common.body)
                                                                 : -1;
        data.graph.setBody(*object->instance, object->bodyId);
        object->instanceSize = object->instance->size;
        int cut = types::sceneId(data.objects, {object->type, object->subtype});
        // ORIGINAL_BEHAVIOR: A replacement with no scene keeps the previous cut ID after freeing its children.
        if (cut > 0) {
            object->cutId = cut;
            createCutInstances(*object);
        }
        break;
    }

    case story::SA_DumpObject:
        if (v.size() == 1) {
            if (object) {
                dumpObject(services, *object, 0);
            }
        } else {
            if (services.report) {
                services.report("Unlinked Object Dump:");
            }
            for (auto* root : roots_) {
                dumpObject(services, *root, 0);
            }
        }
        break;

    case story::SA_DumpSectorScene:
#ifndef _WIN32
        // ORIGINAL_BEHAVIOR: [port] Linux logs only the end marker. Windows shares its return with GetCameraObject.
        if (services.report) {
            services.report("Finished Inst3D Dump");
        }
#endif
        break;

    case story::SA_CheckDistances:
        // Both switch tables route this named command through the undefined-system-call handler.
        if (services.report) {
            services.report("SA_SysCall: Undefined System Call SA_CheckDistances (276)");
        }
        break;

    case story::SA_StopObject:
        if (object) {
            if (object->type == MainType::Ship) {
                if (object->flight.course == PlayerLand) {
                    object->dockPortIndex = -1;
                    std::array args{object->id};
                    queueStory(150, "NotifyDockingAbort", args);
                } else if (object->flight.course == WarpIn) {
                    resetWarp(*object);
                }
                object->flight.course = Stopped;
                object->courseUpdateTime = now_;
                object->flags &= ~SectorObject::WaitingForLaunch;
            }
            stopTask(*object, arguments[1]);
        }
        break;

    case story::SA_ForceMove:
        if (object) {
            if (v.size() < 2 || arguments.truth(1)) {
                object->flags |= SectorObject::AttachedTransform;
            } else {
                object->flags &= ~SectorObject::AttachedTransform;
            }
        }
        break;

    case story::SA_CollisionObject:
        return story::nativeReturn(int(object && (object->flags & 0x1000)));

    case story::SA_GetCollisionObjects:
        if (object && object->type == MainType::Ship && object->closeObjectCount > 0) {
            auto list = story::makeArray();
            for (int i = 0; i < std::min<int>(object->closeObjectCount, object->closeObjects.size()); ++i) {
                list->elements.emplace_back(object->closeObjects[i] ? object->closeObjects[i]->id : 0);
            }
            return story::nativeReturn(list);
        }
        break;

    case story::SA_DistanceFromCockpit:
    case story::SA_MaxDistanceFromCockpit: {
        // O_DistanceFromCockpit / O_MaxDistanceFromCockpit. Linux 0x08106130, 0x081061d0 | Windows 0x004529e0, 0x00452a60
        auto* other = find(arguments[2]);
        if (!object || !other || !other->instance || unsigned(arguments[1]) > 6) {
            break;
        }
        auto* instance = findCockpitInstance(*object, arguments[1]);
        if (!instance) {
            break;
        }
        auto delta = instance->worldPosition - other->instance->worldPosition;
        return story::nativeReturn(cmd == story::SA_DistanceFromCockpit ? length(delta)
                                                                        : engine3d::maxAbs(delta));
    }

    case story::SA_DoObjectSound:
        if (object) {
            playSound(*object, arguments[1]);
        }
        break;

    case story::SA_CheckRing:
        if (auto* ring = find(arguments[1]); object && ring) {
            return story::nativeReturn(checkRing(*object, *ring));
        }
        break;

    case story::SA_RecalculateRot:
        if (object && object->instance) {
            object->flight.angles = toEuler(object->instance->rotation);
            fromEuler(object->instance->rotation, object->flight.angles);
            object->flight.orientation = object->instance->rotation;
        }
        break;

    case story::SA_SetSpecialParameter1:
        if (object) {
            setSpecialParameter(data.graph, *object, arguments[1]);
            return story::nativeReturn(arguments[1]);
        }
        break;

    case story::SA_SetAutopilot:
        if (object) {
            if (arguments[1]) {
                object->flags |= SectorObject::Autopilot;
                throttle.inputFlags &= ~system::InputFlag::ThrottleActive;
            } else {
                object->flags &= ~SectorObject::Autopilot;
            }
        }
        break;

    case story::SA_LandAllObjectsInHangar: // O_LandAllInHangar. Linux 0x08106aa0 | Windows 0x00452f50
        if (object && object->parent) {
            auto ships = object->parent->children[unsigned(MainType::Ship)];
            for (auto* s : ships) {
                if (s->flight.course == EnterContainer && s->courseTarget == object && s->instance &&
                    distance(s->coursePosition, s->instance->position) < object->radius / 2) {
                    // ORIGINAL_BEHAVIOR: Landing all ships completes the waiting task; the story moves each ship into the hangar.
                    s->flight.course = Stopped;
                    stopTask(*s, 1);
                }
            }
        }
        break;

    case story::SA_GetCameraObject:
        break; // Both executables return zero.

    case story::SA_IsSafePos:
        return story::nativeReturn(
            int(object && isSafePosition(*object, {arguments[1], arguments[2], arguments[3]}, arguments[4])));

    case story::SA_FastTrace: { // Sector_FastTrace. Linux 0x0811f4f0 | Windows 0x00466c00
        auto* space = find(arguments[2]);
        auto* first = arguments.array(0);
        auto* last = arguments.array(1);
        if (!space || space->type != MainType::Space || !first || !last || first->elements.size() < 3 ||
            last->elements.size() < 3) {
            break;
        }
        Vec3 start = arguments.triple(0, 0);
        Vec3 end = arguments.triple(1, 0);
        auto* probe = data.graph.createInstance();
        auto* endpoint = data.graph.createInstance();
        probe->bodyId = endpoint->bodyId = 195;
        probe->worldPosition = end;
        endpoint->worldPosition = start;
        fromEuler(probe->worldRotation, directionAngles(start - end));
        int hit = 0;
        // ORIGINAL_BEHAVIOR: Returns the first intersecting object in type/list order, regardless of depth.
        for (MainType type : {MainType::Dock, MainType::Factory, MainType::Ship, MainType::Asteroid,
                              MainType::WarpGate, MainType::Special, MainType::Debris, MainType::DockWreck,
                              MainType::FactoryWreck, MainType::ShipWreck}) {
            for (auto* target : space->children[unsigned(type)]) {
                if (target->instance && data.graph.testCollisionRelativeToCamera(
                                            *probe, *endpoint, *target->instance, arguments[3] != 0)) {
                    hit = target->id;
                    break;
                }
            }
            if (hit) {
                break;
            }
        }
        data.graph.destroy(*probe);
        data.graph.destroy(*endpoint);
        return story::nativeReturn(hit);
    }

    case story::SA_ResetSectorBackground: { // Sector_ResetBackground. Linux 0x08111e60 | Windows 0x0045c2a0
        if (!object || object->type != MainType::Space) {
            break;
        }
        int next = arguments[1];
        if (next == object->backgroundType) {
            return story::nativeReturn(next);
        }
        auto* old = data.objects.find(MainType::Background, object->backgroundType);
        auto* row = data.objects.find(MainType::Background, next);
        if (!old || !row) {
            return story::nativeReturn(object->backgroundType);
        }
        auto& before = std::get<types::Background>(old->data);
        auto& after = std::get<types::Background>(row->data);
        if (object->primaryScene) {
            object->primaryScene->ambientColor = {after.ambient[0], after.ambient[1], after.ambient[2]};
        }
        auto replace = [&](SceneInstance& instance, const auto& previous, const auto& current, int& index) {
            auto body = [&](const auto& list) {
                return unsigned(index) < list.size() ? bodyId(list[index]) : 0;
            };
            if (instance.bodyId != body(previous)) {
                return false;
            }
            // ORIGINAL_BUG: An index equal to the new count selects the zero-filled entry after the last body.
            if (index < 0 || unsigned(index) > current.size()) {
                index = 0;
            }
            data.graph.setBody(instance, body(current));
            return true;
        };
        if (object->galaxyScene) {
            for (auto* instance : object->galaxyScene->instances) {
                if (!replace(*instance, before.stars, after.stars, object->starsIndex)) {
                    replace(*instance, before.nebulae, after.nebulae, object->nebulaIndex);
                }
            }
        }
        return story::nativeReturn(object->backgroundType = next);
    }

    case story::SA_AllocTextInst: {
        std::optional<std::string_view> text;
        if (!v.empty() && services.resolveString) {
            text = services.resolveString(v.front());
        } else if (!v.empty()) {
            if (auto str = v.front().getIf<std::string>()) {
                text = *str;
            }
            if (auto heap = v.front().getIf<story::HeapStringRef>(); heap && *heap) {
                text = (*heap)->text;
            }
        }
        return story::nativeReturn(makeTextModel(data.graph, text.value_or("B3DTextNullPtr"), arguments[1]));
    }

    case story::SA_FreeAllBodies:
        data.graph.setDeviceObjectsEnabled(false);
        if (services.freeBodyResources) {
            services.freeBodyResources(false);
        }
        data.graph.setDeviceObjectsEnabled(true);
        for (auto* root : roots_) {
            restoreObjectBodies(*root);
        }
        if (services.resetFrameTimers) {
            services.resetFrameTimers();
        }
        break;

    case story::SA_GetTimer:
        return story::nativeReturn(!arguments[0] && services.systemTimer ? services.systemTimer() : 0);

    case story::SA_CleanUpObjects: // SA_CleanUpObjects. Linux 0x080f1560 | Windows 0x00443cd0
        for (auto* orphan : roots_) {
            if (!orphan->parent && orphan->type != MainType::Space) {
                markForRemoval(*orphan);
            }
        }
        break;

    case story::
        SA_GetNumFactoryConnectionPoints: { // O_GetNumFactoryConnectionPoints. Linux 0x080f6090 | Windows 0x00447440
        int count = 0;
        if (object && object->type == MainType::Factory && object->instance) {
            for (auto* child : object->instance->children) {
                if (child->bodyId == 10444) {
                    return story::nativeReturn(4);
                }
                if (child->bodyId == 10524) {
                    return story::nativeReturn(3);
                }
                if (count < 32 &&
                    std::ranges::any_of(
                        data.objects.dummies[4], [&](auto& d) { return bodyId(d.body) == child->bodyId; })) {
                    ++count;
                }
            }
        }
        return story::nativeReturn(count);
    }

    case story::SA_CreateFactoryConnections:
        return story::nativeReturn(object ? createFactoryConnections(*object, arguments.array(1)) : Value{0});

    case story::SA_ReloadShipLasers:
        if (object && object->type == MainType::Ship) {
            if (auto* row = data.objects.find(object->type, object->subtype)) {
                object->laserEnergyTimes1000 = wrap(1000LL * std::get<types::Ship>(row->data).laserPowerMax);
            }
        }
        break;

    case story::SA_RestartObjectCut:
        // O_StopCutJobs — Linux 0x081108e0 | Windows 0x0045b290
        // O_RestartCutJobs — Linux 0x08110800 | Windows 0x0045b160
        if (object && object->instance && object->cutId) {
            for (auto* instance : object->instance->children) {
                changeCutJobs(data.graph.jobs, *instance, object->cutId, false);
            }
            if (withinAnimationRange(*object, false)) {
                for (auto* instance : object->instance->children) {
                    changeCutJobs(data.graph.jobs, *instance, object->cutId, true);
                }
            }
        }
        break;

    case story::SA_ShowDummyExplosion:
        if (object && object->instance && object->instance->scene) {
            int effect = 0;
            auto* row = data.objects.find(object->type, object->subtype);
            if (row) {
                if (object->type == MainType::Factory) {
                    effect = std::get<types::Factory>(row->data).explosionEffect;
                }
                if (object->type == MainType::Dock) {
                    effect = std::get<types::Dock>(row->data).explosionEffect;
                }
                if (object->type == MainType::Ship) {
                    effect = std::get<types::Ship>(row->data).explosionEffect;
                }
                if (object->type == MainType::Missile && (object->flags & SectorObject::LaunchedMissile)) {
                    effect = std::get<types::Missile>(row->data).explosionEffect;
                }
            }
            if (services.objectEffect) {
                services.objectEffect(1, object->id, effect ? effect : 48, *object);
            }
            if (shouldPlaySectorEffects(*object, combat.player) && services.explosionSound) {
                services.explosionSound(*object);
            }
        }
        break;

    case story::SA_GetSpawnInst:
        if (object && object->instance) {
            for (auto* instance : object->instance->children) {
                if (instance->bodyId == 19030) {
                    return story::nativeReturn(instance->id);
                }
            }
        }
        break;

    case story::SA_GetAsteroidDensity: {
        constexpr int kDensity[]{1300, 780, 260, 60, 30, 10, 3, 1};
        auto index = std::uint16_t(sub(arguments[0], 2));
        return story::nativeReturn(index < 8 ? kDensity[index] : 0);
    }

    case story::SA_CalcReward:
        return story::nativeReturn(calculateReward(*this, arguments));

    default:
        return {};
    }
    return story::nativeReturn();
}
} // namespace x3fl::sector
