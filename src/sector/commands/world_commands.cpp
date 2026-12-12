#include "audio/sound_flags.hpp"
#include "command_args.hpp"
#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector/object_subtypes.hpp"
#include "sector/sector_world.hpp"
#include "story/native/native_commands.hpp"
#include "types/object_classes.hpp"
#include "types/type_queries.hpp"

#include <algorithm>

namespace x3fl::sector {
using namespace engine3d;

namespace {

using story::Array;
using story::ArrayRef;
using story::NativeAction;
using story::NativeResult;
using story::Value;

int id(const SectorObject* object) {
    return object ? object->id : 0;
}

using detail::Arguments;
using detail::word;

struct Pose {
    Vec3 position;
    Euler angles;

    ArrayRef asArray() const {
        auto a = story::makeArray();
        a->elements = {position.x, position.y, position.z, angles.alpha, angles.beta, angles.gamma};
        return a;
    }
};

Euler euler(Vec3 v) {
    return {v.x, v.y, v.z};
}

using Children = std::vector<SectorObject*>;

struct ChildSequence {
    const Children* list;
    Children::const_iterator next;
};

ChildSequence afterChild(const SectorObject& owner, MainType type, const SectorObject* previous) {
    const auto& initial = owner.children[unsigned(type)];
    if (!previous) {
        return {&initial, initial.begin()};
    }
    auto it = std::ranges::find(initial, previous);
    if (it != initial.end()) {
        return {&initial, std::next(it)};
    }
    // ORIGINAL_BEHAVIOR: A visible debris object can change main type without moving its intrusive list link.
    for (const auto& list : owner.children) {
        auto physical = std::ranges::find(list, previous);
        if (physical != list.end()) {
            return {&list, std::next(physical)};
        }
    }
    return {&initial, initial.end()};
}

// O_NextChildWithType — Linux 0x0810cad0 | Windows 0x00457e10
// O_NextChildWithSubType — Linux 0x0810cb10 | Windows 0x00457e40
SectorObject* nextChildOfType(const SectorObject& owner, MainType main, std::optional<std::int16_t> subtype,
                              SectorObject* previous) {
    // ORIGINAL_BEHAVIOR: A valid continuation follows the previous object's chain even if the requested main type changed.
    if (previous && previous->parent != &owner) {
        previous = nullptr;
    }
    const auto type = previous ? previous->type : main;
    if (unsigned(type) >= owner.children.size()) {
        return nullptr;
    }
    auto [list, it] = afterChild(owner, type, previous);
    for (; it != list->end(); ++it) {
        if (!subtype || (*it)->subtype == *subtype) {
            return *it;
        }
    }
    return nullptr;
}

// O_FindByPathSerial — Linux 0x0810cc20 | Windows 0x00457f20
// O_FindByPathBody — Linux 0x0810ccf0 | Windows 0x00457fc0
// O_FindByPathClass — Linux 0x0810ce00 | Windows 0x004580c0
SectorObject* findChildByPath(const SectorObject& owner, story::SectorCommand query, int value,
                              SectorObject* previous) {
    if (previous && previous->parent != &owner) {
        previous = nullptr;
    }
    for (unsigned type = previous ? unsigned(previous->type) : 0; type < owner.children.size(); ++type) {
        auto [list, it] = afterChild(owner, MainType(type), previous);
        previous = nullptr;
        for (; it != list->end(); ++it) {
            const auto* node = (*it)->instance;
            if (!node) {
                continue;
            }
            if (query == story::SA_FindObjectByPathSerial) {
                if (node->pathIndex == value) {
                    return *it;
                }
            } else if (node->cut && node->cut->id) {
                if (const auto* path = node->path();
                    path &&
                    (query == story::SA_FindObjectByPathBody ? path->bodyOrCutId : path->cockpit) == value) {
                    return *it;
                }
            }
        }
    }
    return nullptr;
}
}

// ORIGINAL_BEHAVIOR: Placement and gate arrival update the absolute position on the next transform pass.
void SectorWorld::setLocalPosition(SectorObject& object, Vec3 position) {
    object.instancePosition = position;
    if (object.instance) {
        object.instance->position = position;
    }
}

// Linux 0x0810d830 | Windows 0x004589c0
void SectorWorld::setPosition(SectorObject& object, Vec3 position) {
    if (!object.instance) {
        return;
    }
    if (object.parent && (object.flags2 & SectorObject::HasDetailCut)) {
        updateDetailLevel(object, true, false);
    }
    object.instancePosition = object.worldPosition = object.instance->position =
        object.instance->worldPosition = position;
    if (object.parent && (object.flags2 & SectorObject::HasDetailCut)) {
        updateDetailLevel(object, true, shouldUseHighDetail(object));
    }
    if ((object.type == MainType::Sun || object.type == MainType::Planet) && object.parent &&
        object.parent->type == MainType::Space) {
        object.parent->backgroundGamma = 0;
        object.parent->backgroundRotationTime = 0;
    }
    if (object.type == MainType::Sun) {
        if (object.light) {
            object.light->position = position;
        }
        if (object.ambientLight) {
            object.ambientLight->position = position;
        }
    } else if (object.type == MainType::Planet && object.light) {
        object.light->position = maxAbs(position) <= 100000000 ? scale(position, 10 * kFixedOne)
                                                               : normalizeTo(position, 1000000000);
    }
}

// Linux 0x0810e590 | Windows 0x00459430
void SectorWorld::setRotation(SectorObject& object, Euler rotation) {
    object.flight.angles = rotation;
    if (!object.instance) {
        return;
    }
    if (object.parent && (object.flags2 & SectorObject::HasDetailCut)) {
        updateDetailLevel(object, true, false);
    }
    fromEuler(object.flight.orientation, rotation);
    object.instance->rotation = object.instance->worldRotation = object.worldRotation =
        object.flight.orientation;
    if (object.parent && (object.flags2 & SectorObject::HasDetailCut)) {
        updateDetailLevel(object, true, shouldUseHighDetail(object));
    }
    if (object.type == MainType::Sun) {
        if (object.light) {
            object.light->rotation = object.flight.orientation;
        }
        if (object.ambientLight) {
            object.ambientLight->rotation = object.flight.orientation;
        }
    }
}

// Linux 0x0810db70 | Windows 0x00458b60
void SectorWorld::setDirection(SectorObject& object, Vec3 direction) {
    if (!(direction.x || direction.y || direction.z)) {
        return;
    }
    direction = normalize(direction);
    Vec3 up = engine3d::wrappingAbs(direction.y) > engine3d::kAlternateUpAxisThreshold
                  ? Vec3{0, 0, -kFixedOne}
                  : Vec3{0, kFixedOne, 0};
    auto right = cross(up, direction);
    up = normalize(cross(direction, right));
    right = normalize(right);
    Basis basis{};
    basis.rows = {
        {{right.x, right.y, right.z, 0}, {up.x, up.y, up.z, 0}, {direction.x, direction.y, direction.z, 0}}};
    setRotation(object, toEuler(basis));
}

// Linux 0x08108390, 0x081340b0 | Windows 0x00454460
void SectorWorld::setPlayer(SectorObject& object, bool enable) {
    if (object.type != MainType::Ship || !object.instance) {
        return;
    }
    if (enable) {
        object.flags |= SectorObject::PlayerControl | SectorObject::PlayerObject;
        if (!object.light) {
            object.light = data.graph.createLight();
            auto& instance = *object.light;
            instance.lightColor = {255, 255, 255};
            instance.flags |= 0x50;
            instance.flags2 |= 4;
            instance.position.z = kFixedOne;
            instance.lightAttenuation = {kFixedOne, 10 * kFixedOne, 0};
            instance.lightRange = 100000;
        }
        if (mode) {
            object.instance->soundFlags |= audio::SceneSoundFlag::Muted;
            combat.player = &object;
        }
    } else {
        // ORIGINAL_BEHAVIOR: Releasing the player ship clears the player bit while leaving its control bit set.
        object.flags &= ~SectorObject::PlayerObject;
        if (object.light) {
            data.graph.destroy(*object.light);
            object.light = nullptr;
        }
        object.instance->flags &= ~engine3d::InstanceFlag::Invisible;
        object.instance->soundFlags &= ~audio::SceneSoundFlag::Muted;
        if (combat.player == &object) {
            combat.player = nullptr;
        }
    }
    object.instanceFlags = object.instance->flags;
    object.soundFlags = object.instance->soundFlags;
}

// Linux 0x080f83a0 | Windows 0x00449810
bool SectorWorld::isCollectible(const SectorObject& object) const {
    if ((object.type >= MainType::Laser && object.type <= MainType::Shield) ||
        (object.type >= MainType::Energy && object.type <= MainType::Tech)) {
        return true;
    }
    if (object.type == MainType::Missile) {
        return !object.isFlyingMissile();
    }
    if (object.type == MainType::Asteroid) {
        return object.creationParent && object.subtype == SS_ASTEROID_10;
    }
    if (object.type != MainType::Ship || &object == combat.player) {
        return false;
    }
    auto* record = data.objects.find(MainType::Ship, object.subtype);
    if (!record || !services.hasClass) {
        return false;
    }
    const int shipClass = std::get<types::Ship>(record->data).objectClass;
    using types::ScriptObjectClass;
    for (auto parent :
         {ScriptObjectClass::AllSatellites, ScriptObjectClass::SquashMine, ScriptObjectClass::Drone,
          ScriptObjectClass::OrbitalLaser, ScriptObjectClass::Spacefly, ScriptObjectClass::Astronaut}) {
        if (services.hasClass(shipClass, int(parent))) {
            return true;
        }
    }
    return false;
}

// Linux 0x08124060 | Windows 0x0046a640 (SA_SysCall)
std::optional<NativeResult> SectorWorld::dispatch(std::uint16_t code, std::span<const Value> values,
                                                  int callerTask) {
    if (auto result = takes.dispatch(code, values, callerTask)) {
        return result;
    }
    if (auto result = dispatchVideo(code, values)) {
        return result;
    }
    if (code >= story::SA_DecoupleShips && code <= story::SA_StartInGameScene2) {
        return dispatchSceneCreation(code, values, callerTask);
    }
    if (auto result = dispatchCourse(code, values, callerTask)) {
        return result;
    }
    if (auto result = dispatchActors(code, values)) {
        return result;
    }
    Arguments arguments{values};
    auto* object = find(arguments[0]);
    const bool isShip = object && object->type == MainType::Ship;
    const bool isSpace = object && object->type == MainType::Space;
    auto otherObject = [&] { return find(arguments[1]); };
    auto vectorArg = [&](unsigned i) { return Vec3{arguments[i], arguments[i + 1], arguments[i + 2]}; };
    auto destination = [&]() -> SectorObject** {
        if (isShip) {
            return &object->courseTarget;
        }
        if (object && object->type == MainType::Missile) {
            return &object->missileTarget;
        }
        if (object && object->type == MainType::Camera) {
            return &object->cameraTarget;
        }
        return nullptr;
    };
    const auto command = static_cast<story::SectorCommand>(code);
    auto spaceProperty = [&](story::SectorCommand setter, auto member) {
        if (!isSpace) {
            return story::nativeReturn();
        }
        auto& value = object->*member;
        if (command == setter) {
            value = arguments[1];
        }
        return story::nativeReturn(int(value));
    };
    switch (command) {
    case story::SA_AllocObject: {
        const unsigned packed = unsigned(arguments[0]) << 16 | unsigned(arguments[1]);
        const auto main = (packed >> 16) & 255u;
        const auto sub = std::uint16_t(packed);
        // ORIGINAL_BEHAVIOR: The space constructor is selected by the original unmasked argument.
        // Every other allocation validates the two fields of the packed word.
        if (arguments[0] != int(MainType::Space) &&
            (main >= data.objects.tables.size() || sub >= data.objects.tables[main].size())) {
            reportLookupFailure("AllocObject(" + std::to_string(main) + "," + std::to_string(sub) +
                                ") Invalid " + (main >= data.objects.tables.size() ? "maintype" : "subtype"));
            return story::nativeReturn();
        }
        return story::nativeReturn(id(create(static_cast<MainType>(main), static_cast<std::int16_t>(sub))));
    }

    case story::SA_FreeObject:
        if (auto* object = SA_FindObjectByID(arguments[0])) {
            destroyRegistered(*object);
        }
        return story::nativeReturn();

    case story::SA_GetParentObject:
        return story::nativeReturn(object ? id(object->creationParent) : 0);

    case story::SA_StartObjectInSpace:
        if (auto* s = findSpace(arguments[1]); object && s) {
            startInSpace(*object, *s);
        }
        return story::nativeReturn();

    case story::SA_KillObject:
        if (object) {
            killObject(*object, arguments[1], arguments.truth(2) ? arguments[2] : 0, arguments[3]);
        }
        return story::nativeReturn();

    case story::SA_SetSafePos:
        if (object && object->instance) {
            if (values.size() == 4) {
                findSafePosition(*object, vectorArg(1));
            } else {
                findClearPosition(*object,
                                  values.size() == 2 && arguments.truth(1) ? otherObject() : nullptr);
            }
        }
        return story::nativeReturn();

    case story::SA_GetSafePos:
        if (object && object->instance) {
            auto original = object->instance->position;
            findSafePosition(*object, vectorArg(1));
            auto p = object->instancePosition;
            object->instancePosition = object->instance->position = original;
            auto result = story::makeArray();
            result->elements = {p.x, p.y, p.z};
            return story::nativeReturn(result);
        }
        return story::nativeReturn();

    case story::SA_IsInApproach: {
        auto* p = otherObject();
        if (!object || !p || !object->instance || !p->instance) {
            return story::nativeReturn();
        }
        int range = (object->flags & SectorObject::PlayerControl)
                        ? distance(object->instance->position, p->instance->position)
                        : maxAbs(object->instance->position - p->instance->position);
        return story::nativeReturn(approach(*object, *p, range));
    }

    case story::SA_IsDockingBlocked:
        // ORIGINAL_BEHAVIOR: Both retail dispatchers always return zero, even for an occupied port.
        return story::nativeReturn();

    case story::SA_TractorConnect: {
        auto* p = otherObject();
        if (object) {
            weapons.disconnectTractor(*object);
        }
        if (p) {
            weapons.disconnectTractor(*p);
        }
        if (object && p) {
            connectTractor(*object, *p, vectorArg(2));
        }
        return story::nativeReturn();
    }

    case story::SA_TractorDisconnect:
        if (object) {
            weapons.disconnectTractor(*object);
        }
        return story::nativeReturn();

    case story::SA_SetPos:
        if (object) {
            setPosition(*object, vectorArg(1));
        }
        return story::nativeReturn();

    case story::
        SA_SetRelativePos: // SA_SetRelativePos writes only the local position until the next transform update.
        if (auto* parent = otherObject(); object && object->instance && parent && parent->instance) {
            object->instance->position = object->instancePosition =
                parent->instance->position + transformByColumns(vectorArg(2), parent->instance->rotation);
        }
        return story::nativeReturn();

    case story::SA_DeleteAllEffects:
        if (isSpace && services.releaseSceneEffects) {
            if (object->primaryScene) {
                services.releaseSceneEffects(*object->primaryScene);
            }
            if (object->galaxyScene) {
                services.releaseSceneEffects(*object->galaxyScene);
            }
        }
        return story::nativeReturn();

    case story::SA_ShowRelativeExplosion:
        if (object && object->instance && object->instance->scene && services.relativeExplosion) {
            Vec3 local = transformByColumns(vectorArg(2), object->instance->rotation);
            services.relativeExplosion(*object->instance->scene, arguments[1],
                                       object->instance->position + scale(local, object->radius),
                                       arguments[5]);
        }
        return story::nativeReturn();

    case story::SA_ShowObjectEffect:
        if (object && object->instance && object->instance->scene && services.objectEffect) {
            services.objectEffect(6, object->id, arguments[1], *object);
        }
        return story::nativeReturn();

    case story::SA_SetLight: { // O_SetLight — Linux 0x0810e860 | Windows 0x004595d0
        if (!object) {
            return story::nativeReturn();
        }
        Vec3 rgb = vectorArg(1);
        Vec3 color{std::int16_t(rgb.x), std::int16_t(rgb.y), std::int16_t(rgb.z)};
        auto apply = [&](SceneInstance* light, bool reattach) {
            if (!light) {
                return;
            }
            light->lightColor = color;
            if (reattach && light->scene) {
                data.graph.attach(*light, *light->scene);
            }
        };
        if (object->type == MainType::Sun) {
            apply(object->light, true);
            apply(object->ambientLight, true);
        } else if (object->type == MainType::Planet) {
            object->planetLightColor = rgb;
            if (object->light) {
                object->light->flags |= engine3d::InstanceFlag::PointLight;
                object->light->lightAttenuation = {kFixedOne, 0, 0};
                object->light->lightRange = 2000000000;
                apply(object->light, true);
            }
        } else if (isShip) {
            apply(object->light, false);
        }
        return story::nativeReturn();
    }

    case story::SA_SetRot:
        if (object) {
            setRotation(*object, euler(vectorArg(1)));
        }
        return story::nativeReturn();

    case story::SA_SetDirection:
        if (object) {
            setDirection(*object, vectorArg(1));
        }
        return story::nativeReturn();

    case story::SA_GetBody:
        return story::nativeReturn(object && object->instance ? object->instance->bodyId : -1);

    case story::SA_GetCompBody: {
        if (!object) {
            return story::nativeReturn(-1);
        }
        auto* type = data.objects.find(object->type, object->subtype);
        if (!type) {
            return story::nativeReturn(-1);
        }
        int body = bodyId(type->common.componentBody);
        if (!body) {
            body = object->instance ? object->instance->bodyId : -1;
        }
        return story::nativeReturn(body);
    }

    case story::SA_GetCutID:
        return story::nativeReturn(object && (isShip || isSpace || object->hasDockingFacilities() ||
                                              object->type == MainType::WarpGate)
                                       ? object->cutId
                                       : 0);

    case story::SA_GetObjectTextID: {
        auto* typeRecord = object ? data.objects.find(object->type, object->subtype) : nullptr;
        return story::nativeReturn(typeRecord ? typeRecord->common.textId : isSpace ? 882 : 0);
    }

    case story::SA_GetSize:
        return story::nativeReturn(object && object->instance ? object->instance->size : 0);

    case story::SA_GetTotalSize:
        return story::nativeReturn(object ? cachedTotalSize(*object) : 0);

    case story::SA_SetMaxAvoidShield:
        return story::nativeReturn(isShip ? object->maxAvoidShield = arguments[1] : 0);

    case story::SA_GetNumCockpits: {
        auto* typeRecord = isShip ? data.objects.find(MainType::Ship, object->subtype) : nullptr;
        return story::nativeReturn(typeRecord ? int(std::get<types::Ship>(typeRecord->data).cockpits.size())
                                              : 0);
    }

    case story::SA_MoveObjectIntoContainer:
    case story::SA_MoveLaserIntoContainer: {
        auto* owner = otherObject();
        if (!object || !owner ||
            (command == story::SA_MoveLaserIntoContainer && object->type != MainType::Laser)) {
            return story::nativeReturn();
        }
        bool moved = moveIntoContainer(*object, *owner);
        if (command == story::SA_MoveLaserIntoContainer) {
            // ORIGINAL_BUG: Installation assigns the slot and unhides the gun even when the container refused it.
            object->laser.slot = static_cast<std::int16_t>(arguments[2]);
            if (owner->type == MainType::Ship) {
                setMountedLaserVisibility(*owner, arguments[2], true);
            }
        }
        return story::nativeReturn(int(moved));
    }

    case story::SA_FindObjectTypeInContainer:
    case story::SA_FindObjectSubTypeInContainer: {
        const bool bySubtype = command == story::SA_FindObjectSubTypeInContainer;
        std::optional<std::int16_t> subtype;
        if (bySubtype) {
            subtype = std::int16_t(arguments[2]);
        }
        const auto index = bySubtype ? 3 : 2;
        auto* owner = SA_FindObjectByID(arguments[0]);
        auto* previous = arguments.truth(index) ? SA_FindObjectByID(arguments[index]) : nullptr;
        return story::nativeReturn(
            id(owner ? nextChildOfType(*owner, MainType(std::uint16_t(arguments[1])), subtype, previous)
                     : nullptr));
    }

    case story::SA_FindObjectByPathSerial:
    case story::SA_FindObjectByPathBody:
    case story::SA_FindObjectByPathClass:
        return story::nativeReturn(
            id(object ? findChildByPath(*object, story::SectorCommand(code), arguments[1], find(arguments[2]))
                      : nullptr));

    case story::SA_SetRenderLast:
        if (object && object->instance) {
            object->instanceFlags2 = object->instance->flags2 |= engine3d::InstanceFlag2::QueueMeshParts;
        }
        return story::nativeReturn();

    case story::SA_GetDestination:
        if (auto* d = destination()) {
            return story::nativeReturn(id(*d));
        }
        return story::nativeReturn();

    case story::SA_SetGroup:
        if (object) {
            setGroup(*object, arguments[1]);
        }
        return story::nativeReturn();

    case story::SA_SetDebrisDensity:
    case story::SA_GetDebrisDensity:
        if (!object || object->type != MainType::Debris) {
            return story::nativeReturn();
        }
        if (command == story::SA_SetDebrisDensity) {
            object->density = std::max(0, arguments[1]);
        }
        return story::nativeReturn(object->density);

    case story::SA_SetWreckDensity:
    case story::SA_GetWreckDensity:
        if (!object || object->type < MainType::DockWreck || object->type > MainType::ShipWreck) {
            return story::nativeReturn();
        }
        if (command == story::SA_SetWreckDensity) {
            object->density = std::max(0, arguments[1]);
        }
        return story::nativeReturn(object->density);

    case story::SA_IsCollectible:
        return story::nativeReturn(int(object && isCollectible(*object)));

    case story::SA_SetHueModifier:
    case story::SA_SetSaturationModifier:
        if (object && object->instance) {
            const bool setHue = command == story::SA_SetHueModifier;
            const int value = setHue ? sub(360, arguments[1]) : arguments[1];
            if (isShip) {
                (setHue ? object->hue : object->saturation) = value;
            }
            visitInstanceTree(*object->instance, [&](SceneInstance& instance) {
                (setHue ? instance.colorModifier.x : instance.colorModifier.y) = value;
            });
        }
        return story::nativeReturn();

    case story::SA_GetHueModifier:
        return story::nativeReturn(isShip ? sub(360, object->hue) : 0);

    case story::SA_GetSaturationModifier:
        return story::nativeReturn(isShip ? object->saturation : 0);

    case story::SA_SetFactoryConnectionParent:
        if (object && object->type == MainType::Factory) {
            object->factoryHub = otherObject();
        }
        return story::nativeReturn();

    case story::SA_SetNebulaProperties:
        if (object && object->type == MainType::Nebula) {
            auto& p = object->nebulaParameters;
            for (unsigned i = 0; i < 6; ++i) {
                p[i] = arguments[i + 1];
            }
            for (unsigned i = 0; i < 8; ++i) {
                p[6 + i] = arguments.cell(7, i);
            }
            p[14] = arguments[8];
            p[15] = arguments[9];
        }
        return story::nativeReturn();

    case story::SA_SetPlanetFogParameter:
        if (object && object->type == MainType::Planet) {
            object->planetFog = arguments[1];
        }
        return story::nativeReturn();

    case story::SA_SetShipRotAccel:
        if (isShip) {
            object->flight.rotationAcceleration = fixedDiv(arguments[1], 100);
        }
        return story::nativeReturn();

    case story::SA_GetShipRotAccel:
        return story::nativeReturn(isShip ? fixedMul(object->flight.rotationAcceleration, 100) : 0);

    case story::SA_GetLaserHits:
        return story::nativeReturn(laserHits);

    case story::SA_GetMissileHits:
        return story::nativeReturn(missileHits);

    case story::SA_Distance:
    case story::SA_MaxDistance: {
        auto* target = otherObject();
        if (!object || !object->instance || !target || !target->instance) {
            return story::nativeReturn();
        }
        auto difference = object->instance->position - target->instance->position;
        return story::nativeReturn(command == story::SA_Distance ? length(difference) : maxAbs(difference));
    }

    case story::SA_GetInst3D:
        return story::nativeReturn(object && object->instance ? object->instance->id : 0);

    case story::SA_IsPlayerLand:
        return story::nativeReturn(int(isShip && object->flight.course == PlayerLand));

    case story::SA_SetAsPlayerObject:
        if (object) {
            setPlayer(*object, values.size() <= 1 || arguments.truth(1));
        }
        return story::nativeReturn();

    case story::SA_SetPlayerControl:
        if (object) {
            if (arguments[1]) {
                object->flags |= SectorObject::PlayerControl;
            } else {
                object->flags &= ~SectorObject::PlayerControl;
            }
        }
        return story::nativeReturn();

    case story::SA_SetSpaceScene:
    case story::SA_SetSpaceGalaxyScene:
    case story::SA_SetSpaceDustScene:
    case story::SA_GetSpaceScene:
    case story::SA_GetSpaceGalaxyScene:
    case story::SA_GetSpaceDustScene: {
        if (!isSpace) {
            return story::nativeReturn();
        }
        const int slot = (code - static_cast<int>(story::SA_SetSpaceScene)) % 3;
        auto& scene = slot == 0 ? object->primaryScene : slot == 1 ? object->galaxyScene : object->dustScene;
        if (command >= story::SA_GetSpaceScene) {
            return story::nativeReturn(scene ? scene->id : 0);
        }
        if (auto* replacement = data.graph.findScene(arguments[1])) {
            scene = replacement;
            if (!slot) {
                if (auto* typeRecord = data.objects.find(MainType::Background, object->backgroundType)) {
                    auto ambient = std::get<types::Background>(typeRecord->data).ambient;
                    scene->ambientColor = {ambient[0], ambient[1], ambient[2]};
                }
            }
        }
        return story::nativeReturn();
    }

    case story::SA_SetSpaceFlags:
    case story::SA_GetSpaceFlags:
        return spaceProperty(story::SA_SetSpaceFlags, &SectorObject::spaceFlags);

    case story::SA_SetSectorSize:
    case story::SA_GetSectorSize:
        return spaceProperty(story::SA_SetSectorSize, &SectorObject::sectorSize);

    case story::SA_SetSectorBackgroundType:
    case story::SA_GetSectorBackgroundType:
        return spaceProperty(story::SA_SetSectorBackgroundType, &SectorObject::backgroundType);

    case story::SA_SetSectorBackgroundStarsIndex:
    case story::SA_GetSectorBackgroundStarsIndex:
        return spaceProperty(story::SA_SetSectorBackgroundStarsIndex, &SectorObject::starsIndex);

    case story::SA_SetSectorBackgroundNebulasIndex:
    case story::SA_GetSectorBackgroundNebulasIndex:
        return spaceProperty(story::SA_SetSectorBackgroundNebulasIndex, &SectorObject::nebulaIndex);

    case story::SA_SetDesiredDistance:
        if (object && object->type == MainType::Camera) {
            object->cameraDistance = arguments[1];
        }
        return story::nativeReturn();

    case story::SA_GetDesiredDistance:
        return story::nativeReturn(object && object->type == MainType::Camera ? object->cameraDistance : 0);

    case story::SA_SetDestination:
        if (auto* d = destination()) {
            *d = otherObject();
        }
        return story::nativeReturn();

    // ORIGINAL_BEHAVIOR: The story gate-slot test examines six of the seven timestamped slots.
    case story::SA_IsWarpOutSlotAvailable:
        if (object && object->type == MainType::WarpGate) {
            for (unsigned i = 0; i < 6; ++i) {
                if (!object->gatePassages[i] || sub(object->gateExpiry[i], now_) <= 0) {
                    return story::nativeReturn(1);
                }
            }
        }
        return story::nativeReturn();

    case story::SA_SetCameraConnectMode:
        if (object && object->type == MainType::Camera) {
            object->cameraConnectMode = arguments[1];
        }
        return story::nativeReturn();

    case story::SA_SetCameraB3DCamera:
        if (object && object->type == MainType::Camera) {
            object->externalCamera = data.graph.find(arguments[1]);
        }
        return story::nativeReturn();

    case story::SA_SetSafePosAndDirection:
    case story::SA_SetSafePosAndRot:
        if (object && object->instance) {
            findSafePosition(*object, arguments.triple(1, 0));
            if (command == story::SA_SetSafePosAndDirection) {
                setDirection(*object, arguments.triple(1, 6));
            } else {
                setRotation(*object, euler(arguments.triple(1, 3)));
            }
        }
        return story::nativeReturn();

    case story::SA_SetPosAndDirection:
    case story::SA_SetPosAndRot:
        if (object) {
            setPosition(*object, arguments.triple(1, 0));
            if (command == story::SA_SetPosAndDirection) {
                setDirection(*object, arguments.triple(1, 6));
            } else {
                setRotation(*object, euler(arguments.triple(1, 3)));
            }
        }
        return story::nativeReturn();

    case story::SA_GetPosRotAndDirection:
    case story::SA_GetPosAndRot:
        if (auto* out = arguments.array(1); object && object->instance && out) {
            auto p = object->instance->position;
            auto e = object->flight.angles;
            auto d = forwardAxis(object->instance->rotation);
            std::array<int, 9> words{p.x, p.y, p.z, e.alpha, e.beta, e.gamma, d.x, d.y, d.z};
            for (std::size_t i = 0;
                 i < std::min(out->elements.size(),
                              command == story::SA_GetPosRotAndDirection ? std::size_t(9) : std::size_t(6));
                 ++i) {
                out->elements[i] = words[i];
            }
        }
        return story::nativeReturn();

    case story::SA_TransformPosAndRot:
    case story::SA_GetRelativePos: {
        auto local = arguments.triple(0, 0);
        auto parent = arguments.triple(1, 0);
        Basis first{};
        Basis second{};
        Basis rotation{};
        fromEuler(first, euler(arguments.triple(0, 3)));
        if (command == story::SA_GetRelativePos) {
            Vec3 p = local + transformByColumns(parent, first);
            auto result = story::makeArray();
            result->elements = {p.x, p.y, p.z};
            return story::nativeReturn(result);
        }
        fromEuler(second, euler(arguments.triple(1, 3)));
        multiply(first, second, rotation);
        return story::nativeReturn(
            Pose{parent + transformByColumns(local, second), toEuler(rotation)}.asArray());
    }

    case story::SA_SetEnemyOfEnabled:
        if (object && object->type >= MainType::Dock && object->type <= MainType::Ship) {
            object->adoptOtherHostility = arguments[1] != 0;
        }
        return story::nativeReturn();

    case story::SA_GetMissileAim:
        return story::nativeReturn(object && object->type == MainType::Missile ? id(object->missileTarget)
                                                                               : 0);

    case story::SA_StartInHangar: {
        auto* owner = otherObject();
        if (!object || !owner) {
            return story::nativeReturn();
        }
        int state = startInHangar(*object, *owner, values.size() > 2 ? arguments[2] : -1);
        if (state == 1) {
            object->replyGroup = story::NativeGroup::SE;
            object->replyCookie = callerTask;
            return NativeResult{NativeAction::Wait, 0};
        }
        return story::nativeReturn(state == 2 ? 1 : state == -1 ? 0 : 10);
    }

    case story::SA_SetShipAtDockPort:
        return story::nativeReturn(
            int(object && setShipAtDockPort(*object, arguments[1], find(arguments[2]), arguments[3])));

    case story::SA_StartDockPortAnim:
        if (object) {
            startDockAnimation(*object, arguments[1], arguments[2], arguments[3]);
        }
        return story::nativeReturn();

    case story::SA_GetDockPortPosInst: {
        auto* instance = object ? dockNode(*object, arguments[1], arguments[2]) : nullptr;
        return story::nativeReturn(instance ? instance->id : 0);
    }

    case story::SA_GetDockPortRendezvousPos: {
        auto* s = find(arguments[2]);
        Vec3 p{};
        if (!object || !s || !dockTransform(*object, arguments[1], s, -1, p)) {
            return story::nativeReturn();
        }
        auto result = story::makeArray();
        result->elements = {p.x, p.y, p.z};
        return story::nativeReturn(result);
    }

    case story::SA_FindNearestDockPort:
    case story::SA_FindNearestDockPortRendezvous: {
        auto* s = find(arguments[2]);
        auto* ports = arguments.array(1);
        if (!object || !s || !s->instance || !ports) {
            return story::nativeReturn(-1);
        }
        const auto* camera =
            (s == combat.player && services.sectorCamera) ? services.sectorCamera() : nullptr;
        int best = 0x7fffffff;
        int selected = -1;
        for (const auto& item : ports->elements) {
            int port = word(item);
            int range;
            Vec3 p{};
            if (command == story::SA_FindNearestDockPort) {
                // ORIGINAL_BEHAVIOR: This lookup uses the ship table for the supplied actor's subtype.
                auto* instance = dockNodeForShipType(*object, port, s->subtype);
                if (!instance) {
                    continue;
                }
                p = instance->worldPosition;
                range = distance(s->instance->position, p);
                if (camera && dot(normalize(p - camera->position), forwardAxis(camera->rotation)) > 52427) {
                    range /= 10;
                }
            } else {
                if (!dockTransform(*object, port, s, -1, p)) {
                    continue;
                }
                range = distance(s->instance->position, p);
            }
            if (range < best) {
                best = range;
                selected = port;
            }
        }
        return story::nativeReturn(selected);
    }

    case story::SA_SetShipDockPortNr:
        if (isShip) {
            object->dockPortIndex = arguments[1];
        }
        return story::nativeReturn();

    case story::SA_SetClientDataFlags:
        clientDataFlags = arguments[0];
        return story::nativeReturn();

    case story::SA_GetClientDataFlags:
        return story::nativeReturn(clientDataFlags);

    case story::SA_GetAbsPosRot:
        if (object && object->instance) {
            return story::nativeReturn(
                Pose{object->instance->worldPosition, toEuler(object->instance->worldRotation)}.asArray());
        }
        return story::nativeReturn();

    default:
        return {};
    }
}
} // namespace x3fl::sector
