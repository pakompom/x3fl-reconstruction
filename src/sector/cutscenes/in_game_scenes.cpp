#include "game/data.hpp"
#include "sector/commands/command_args.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "types/type_queries.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

namespace {

int objectId(const SectorObject* object) {
    return object ? object->id : 0;
}

int packed(types::TypeId t) {
    return (int(t.main) << 16) | static_cast<std::int16_t>(t.sub);
}

std::optional<types::TypeId> scenePathType(const GameData& game, const MotionPath& path) {
    int id = path.bodyOrCutId;
    if (unsigned(id) >= 80000) {
        return {};
    }
    if (auto type = types::typeFromScene(game.objects, id)) {
        return type;
    }
    if (auto type = types::typeFromBody(game.objects, id)) {
        return type;
    }
    if (id >= 1001 && id <= 1999) {
        return types::TypeId{MainType::Sun, 0};
    }
    return {};
}

// Shared path transforms in SA_CreateDecoupledShip and SA_StartInGameScene. Linux 0x080f2240,0x080f3080 | Windows 0x00444820,0x00445260
SceneInstance& animateActor(GameData& game, SectorObject& actor, SceneInstance& origin, const Cut& cut,
                            int index, bool attachToOrigin, bool copyVelocity) {
    auto* anchor = game.graph.createInstance();
    if (attachToOrigin) {
        game.graph.attach(*anchor, origin);
    }
    game.graph.jobs.start(*anchor, cut, index);
    actor.instance->position = actor.instancePosition =
        origin.position + transformByColumns(anchor->position, origin.rotation);
    multiply(anchor->rotation, origin.rotation, actor.flight.orientation);
    actor.instance->rotation = actor.flight.orientation;
    if (copyVelocity) {
        actor.instance->velocity = actor.flight.velocity =
            origin.velocity + transformByColumns(anchor->velocity, origin.rotation);
    }
    return *anchor;
}

SectorObject* createController(SectorWorld& world) {
    auto* owner = world.create(MainType::Ship, 280);
    if (owner) {
        world.setPosition(*owner, {});
        world.setRotation(*owner, {});
        owner->flags2 |= 4;
        owner->flags |= 0x410;
    }
    return owner;
}

Euler firstRawAngles(const RotationKey& key) {
    // ORIGINAL_BEHAVIOR: The cutscene writers read the first three raw rotation words, including axis-angle keys.
    return (key.flags & 2) ? Euler{key.axisAngle.angle, key.axisAngle.axis.x, key.axisAngle.axis.y}
                           : key.euler;
}

void announceActor(SectorWorld& world, types::TypeId type, int actor, int scriptOwner, int context,
                   bool detachedPaths, const Cut& cut, const MotionPath& path) {
    int receiver = 3003;
    int kind = packed(type);
    int race = 12;
    std::string_view method;
    switch (type.main) {
    case MainType::Ship: {
        method = detachedPaths ? "CreateSceneShip2" : "CreateSceneShip";
        auto* row = world.data.objects.find(type.main, type.sub);
        const auto* ship = row ? std::get_if<types::Ship>(&row->data) : nullptr;
        race = ship && world.services.hasClass && world.services.hasClass(ship->objectClass, 2067)
                   ? ship->defaultRace
                   : 11;
        break;
    }
    case MainType::Special:
        method = "CreateSpecial";
        if (detachedPaths && cut.id == 4822) {
            method = "CreateRacingSpecial";
            receiver = 4299;
        }
        break;
    case MainType::Sun:
        method = "CreateSun";
        kind = 0;
        race = 0;
        break;
    case MainType::Factory:
        method = "CreateFactory";
        break;
    default:
        return;
    }
    if (receiver == 4299) {
        std::array<story::Value, 6> args{scriptOwner, kind, actor, context, race, 0};
        if (path.hasName) {
            args.back() = path.name;
        }
        if (world.services.callStoryValues) {
            world.services.callStoryValues(receiver, method, args);
        }
    } else if (world.services.queueStory) {
        // ORIGINAL_DEVIATION: Retail declares six integer arguments and initializes five. Shipped methods
        // clamp the count during preparation. Supply zero for the uninitialized sixth word.
        world.services.queueStory(receiver, method, std::array{scriptOwner, kind, actor, context, race, 0});
    }
}
} // namespace

// SA_StartInGameScene, SA_StartInGameScene2. Linux 0x080f3080,0x080f3b20 | Windows 0x00445260,0x004459a0
int SectorWorld::startInGameScene(SectorObject* owner, int scriptOwner, int cutId, int context,
                                  bool detachedPaths) {
    auto* cut = data.scenes.loadCut(cutId);
    if (!cut) {
        return 0;
    }
    auto* origin = data.graph.createInstance();
    const int originId = origin->id;
    if (detachedPaths) {
        owner = createController(*this);
    }
    int duration = 0;
    for (std::size_t index = 0; index < cut->paths.size(); ++index) {
        auto& path = cut->paths[index];
        auto type = scenePathType(data, path);
        if (!type) {
            continue;
        }
        auto* actor = create(type->main, static_cast<std::int16_t>(type->sub));
        if (actor && actor->instance) {
            if (detachedPaths && cutId != 6235 && cutId != 6244) {
                for (auto* child : actor->instance->children) {
                    if (child->flags2 & 1) {
                        setInvisible(*child, true);
                        child->flags2 &= ~1u;
                    }
                }
            }
            auto& anchor = animateActor(data, *actor, *origin, *cut, int(index), !detachedPaths,
                                        detachedPaths || cutId != 4810);
            duration = std::max(duration, data.graph.jobs.remaining(anchor));
            if (detachedPaths) {
                if (!path.rotation.empty()) {
                    actor->flight.angles = firstRawAngles(path.rotation.front());
                }
                if (!path.position.empty()) {
                    actor->instance->position = actor->instancePosition = path.position.front().position;
                }
                actor->flags |= SectorObject::AttachedTransform;
                actor->attachmentOwner = owner;
                actor->attachedInstance = &anchor;
            } else if (cutId == 4810) {
                actor->flags |= 0x800400;
                actor->attachedInstance = &anchor;
            } else if (cutId != 6240) {
                actor->flags |= SectorObject::AttachedTransform;
                actor->attachmentOwner = owner;
                actor->attachedInstance = &anchor;
            }
            if (!detachedPaths && cutId == 4447) {
                // ORIGINAL_BEHAVIOR: The second anchor is created after changing the source key of body 4445.
                // It supplies the starting pose. Subsequent motion still follows the first anchor.
                if (path.bodyOrCutId == 4445 && !path.position.empty()) {
                    path.position.front().position = {};
                }
                if (!index) {
                    owner = createController(*this);
                }
                animateActor(data, *actor, *origin, *cut, int(index), true, false);
                if (path.bodyOrCutId != 4445 && !path.rotation.empty()) {
                    actor->flight.angles = firstRawAngles(path.rotation.front());
                }
                if (type->sub == 290 || type->sub == 117) {
                    continue;
                }
            }
        }
        const int ownerId = objectId(owner);
        announceActor(*this, *type, objectId(actor), scriptOwner, context, detachedPaths, *cut, path);
        if (data.graph.find(originId) != origin || data.scenes.findLoadedCut(cutId) != cut) {
            break;
        }
        owner = find(ownerId);
    }
    return duration;
}

// SA_CreateDecoupledShip. Linux 0x080f2240 | Windows 0x00444820
bool SectorWorld::decoupleShip(SectorObject* source, int scriptOwner, int cutId, int context) {
    if (source && (source->type != MainType::Ship || !source->instance || !source->eventObjectId)) {
        return false;
    }
    auto* cut = data.scenes.loadCut(cutId);
    if (!cut) {
        return false;
    }
    SceneInstance* shell = nullptr;
    if (source) {
        auto* old = source->instance;
        shell = data.graph.createInstance();
        shell->worldPosition = old->worldPosition;
        shell->worldRotation = old->worldRotation;
        shell->position = old->position;
        shell->rotation = old->rotation;
        shell->velocity = old->velocity;
        if (old->scene) {
            data.graph.attach(*shell, *old->scene);
        }
        data.graph.destroy(*old);
        source->instance = source->originalInstance = shell;
        source->instanceFlags = shell->flags;
        source->instanceFlags2 = shell->flags2;
        source->bodyId = shell->bodyId;
        source->instanceSize = shell->size;
        source->instanceScale = shell->scale;
        dropReferences(*source, false);
        source->flags |= 0x401;
        source->flags2 |= 4;
    }
    const int sourceId = objectId(source);
    const int shellId = shell ? shell->id : 0;
    bool animated = true;
    int primaryIndex = -1;
    int primaryActor = 0;
    int primaryScript = 0;
    Vec3 primaryOffset{};
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; std::size_t(i) < cut->paths.size(); ++i) {
            auto& path = cut->paths[i];
            if (i == primaryIndex) {
                continue;
            }
            if (!pass) {
                if (path.cockpit != 1) {
                    continue;
                }
                animated = path.roll.size() > 1 || path.rotation.size() > 1;
            }
            // ORIGINAL_BEHAVIOR: The first accepted primary path selects cut IDs versus body IDs for every secondary.
            std::optional<types::TypeId> type;
            if (animated) {
                int id = path.bodyOrCutId;
                if (!((id >= 50000 && id < 80000) || (id >= 4000 && id < 10000))) {
                    continue;
                }
                type = types::typeFromScene(data.objects, id);
            } else {
                type = types::typeFromBody(data.objects, path.bodyOrCutId);
                if (type && type->main != MainType::Ship) {
                    continue;
                }
            }
            if (!type) {
                continue;
            }
            SectorObject* actor = source ? create(type->main, static_cast<std::int16_t>(type->sub)) : nullptr;
            if (actor && actor->instance && animated && (path.roll.size() > 1 || path.rotation.size() > 1)) {
                auto& anchor = animateActor(data, *actor, *shell, *cut, i, true, true);
                actor->flags |= SectorObject::AttachedTransform;
                actor->attachmentOwner = source;
                actor->attachedInstance = &anchor;
            } else if (actor && actor->instance && !animated && !path.position.empty() &&
                       !path.rotation.empty()) {
                const auto& key = path.rotation.front();
                auto offset = path.position.front().position;
                Basis basis;
                if (key.flags & 2) {
                    fromQuaternion(basis, key.quaternion);
                } else {
                    fromEuler(basis, key.euler);
                }
                if (auto* primary = find(primaryActor)) {
                    actor->creationParent = primary;
                    actor->flags |= 1;
                    actor->flags2 |= SectorObject::AttachedUntilLaunch;
                    actor->launchRelativePosition = offset - primaryOffset;
                    actor->launchReleaseTime = add(now_, std::max(100, wrap(10000ll + 100ll * path.cockpit)));
                }
                if (!pass) {
                    primaryOffset = offset;
                }
                // ORIGINAL_BEHAVIOR: A primary-relative basis is computed then overwritten with this raw key.
                actor->launchRelativeRotation = basis;
                actor->instance->position = actor->instancePosition =
                    shell->worldPosition + transformByColumns(offset, shell->worldRotation);
                multiply(basis, shell->worldRotation, actor->flight.orientation);
                actor->instance->rotation = actor->flight.orientation;
                actor->flight.angles = toEuler(actor->flight.orientation);
            }
            int actorId = objectId(actor);
            if (services.callGlobal) {
                services.callGlobal("CreateDecoupleShip",
                                    std::array{scriptOwner, packed(*type), actorId, context, int(!pass),
                                               pass ? primaryScript : 0});
            }
            if (data.scenes.findLoadedCut(cutId) != cut ||
                (sourceId && (find(sourceId) != source || data.graph.find(shellId) != shell))) {
                return animated;
            }
            if (!pass) {
                primaryActor = actorId;
                primaryIndex = i;
                primaryScript = storyResult.value_or(0);
                break;
            }
        }
    }
    if (shell) {
        setInvisible(*shell, true);
        source->instanceFlags = shell->flags;
    }
    return animated;
}

// SA_SysCall, scene creation arms. Linux 0x08124060 | Windows 0x0046a640
story::NativeResult SectorWorld::dispatchSceneCreation(std::uint16_t command,
                                                       std::span<const story::Value> values, int task) {
    detail::Arguments a{values};
    auto* source = find(a[0]);
    if (command == 0x158) {
        bool waits = decoupleShip(source, a[1], a[2], a[3]);
        if (waits && source && (source = find(a[0]))) {
            source->replyGroup = story::NativeGroup::SE;
            source->replyCookie = task;
            return {story::NativeAction::Wait, {}};
        }
        return {story::NativeAction::Return, 0};
    }
    int duration = command == 0x15a ? startInGameScene(nullptr, 0, a[0], a[1], true)
                   : source         ? startInGameScene(source, a[1], a[2], a[3], false)
                                    : 0;
    return {story::NativeAction::Return, duration};
}

} // namespace x3fl::sector
