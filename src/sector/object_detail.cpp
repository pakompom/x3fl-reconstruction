#include "engine3d/scene/scene_flags.hpp"
#include "game/data.hpp"
#include "sector_world.hpp"
#include "types/type_queries.hpp"

#include <cmath>
#include <limits>

namespace x3::sector {
using namespace engine3d;

// Linux 0x081105d0, 0x08079db0 | Windows 0x0045b0b0, 0x00499770 (SC3D_DistanceToNearestActiveCamera)
int SectorWorld::distanceToSectorCamera(const SectorObject& object, bool inFront) const {
    if (!object.instance || !object.parent || object.parent->type != MainType::Space ||
        !object.parent->primaryScene) {
        return -1;
    }
    double nearest = -1;
    for (auto* cam : object.parent->primaryScene->cameras) {
        if (!(cam->cameraFlags & engine3d::CameraFlag::Active)) {
            continue;
        }
        if (inFront &&
            dot(cam->worldPosition - object.instance->worldPosition, forwardAxis(cam->worldRotation)) > 0) {
            continue;
        }
        // ORIGINAL_BEHAVIOR: Visibility uses the world-space camera pose, distance uses the local position.
        auto d = object.instance->worldPosition - cam->position;
        double x = float(d.x);
        double y = float(d.y);
        double z = float(d.z);
        double squared = x * x + y * y + z * z;
        if (nearest < 0 || squared < nearest) {
            nearest = squared;
        }
    }
    // ORIGINAL_BEHAVIOR: With no qualifying camera, converting sqrt(-1) on x86 returns INT_MIN.
    return nearest < 0 ? std::numeric_limits<int>::min() : truncateToWord(std::sqrt(nearest));
}

// Linux 0x08110640 | Windows inlined in Sector_UpdateObjectsAndVideo 0x00465030
bool SectorWorld::withinAnimationRange(const SectorObject& object, bool inFront) const {
    if (!object.parent || object.parent->type != MainType::Space || !object.parent->primaryScene) {
        return false;
    }
    int range = distanceToSectorCamera(object, inFront);
    return (object.flags2 & 0x200) || (range > 0 && range < wrap(64LL * object.radius));
}

// Linux 0x0810fdc0 | Windows 0x0045ab20
bool SectorWorld::shouldUseHighDetail(const SectorObject& object) const {
    int distance = distanceToSectorCamera(object, false);
    int minimum = data.objects.global(types::SG_DETAILVISIBLE_MINDIST, 0);
    if (distance > 0 && (distance < minimum || distance < wrap(8LL * object.radius))) {
        return true;
    }
    if (!(object.flags2 & SectorObject::HighDetail)) {
        return false;
    }
    // ORIGINAL_BEHAVIOR: Already detailed objects get twice the range if they are ahead of a camera.
    distance = distanceToSectorCamera(object, true);
    return distance > 0 && (distance < add(minimum, minimum) || distance < wrap(16LL * object.radius));
}

// Debris-density chain in O_UpdateDetailLevel and SA_SysCall. Linux 0x0810fe60, 0x08124060 | Windows 0x0045aba0, 0x0046a640
types::TypeId SectorWorld::debrisTypeAtDensity(types::TypeId model, int density) {
    if (model.main != MainType::Debris) {
        return model;
    }
    // ORIGINAL_BEHAVIOR: Each reduction uses the new subtype in TDebris, even if the body
    // belongs to a different main type. Bound the walk in case a mod introduces a cycle.
    auto count = data.objects.tables[unsigned(MainType::Debris)].size();
    for (std::size_t depth = 0; depth < count; ++depth) {
        auto* typeRecord = data.objects.find(MainType::Debris, model.sub);
        const auto* debris = typeRecord ? std::get_if<types::Debris>(&typeRecord->data) : nullptr;
        if (!debris || !debris->density || density >= debris->density) {
            break;
        }
        auto reduced = bodyId(debris->reducedBody);
        auto next = reduced > 0 ? types::typeFromBody(data.objects, reduced) : std::nullopt;
        if (!next) {
            break;
        }
        model = *next;
    }
    return model;
}

// Linux 0x0810fe60 | Windows 0x0045aba0
bool SectorWorld::updateDetailLevel(SectorObject& object, bool force, bool high) {
    if (!object.parent ||
        (object.flags2 & (SectorObject::HasDetailCut | SectorObject::SkipCollisionResponse)) !=
            SectorObject::HasDetailCut ||
        !object.instance) {
        return false;
    }
    if (!force) {
        high = shouldUseHighDetail(object);
        if (high == bool(object.flags2 & SectorObject::HighDetail)) {
            return false;
        }
    }
    auto model = debrisTypeAtDensity({object.type, object.subtype}, object.density);
    SceneInstance* replacement = nullptr;
    if (model.main != object.type || model.sub != object.subtype) {
        auto* row = data.objects.find(model.main, model.sub);
        if (row && (replacement = data.graph.createBody(bodyId(row->common.body)))) {
            data.graph.makeCollisionBox(*replacement, 0);
            replacement->position = object.instance->position;
            replacement->rotation = object.instance->rotation;
            replacement->worldPosition = object.instance->worldPosition;
            replacement->worldRotation = object.instance->worldRotation;
        }
    }
    if (high) {
        int cutId = types::sceneId(data.objects, model);
        const auto* cut = cutId ? data.scenes.loadCut(cutId) : nullptr;
        if (cut) {
            for (auto& p : cut->paths) {
                if (!p.bodyOrCutId || p.position.empty() || p.rotation.empty()) {
                    continue;
                }
                auto part = types::typeFromBody(data.objects, p.bodyOrCutId);
                if (!part) {
                    continue;
                }
                auto* rock = create(part->main, std::int16_t(part->sub));
                if (!rock || !rock->instance) {
                    continue;
                }
                if (model.main == MainType::Debris) {
                    rock->flags2 |= SectorObject::NewDebrisRock;
                }
                rock->creationParent = &object;
                rock->instancePosition =
                    object.instance->worldPosition +
                    transformByColumns(p.position.back().position, object.instance->worldRotation);
                const auto& key = p.rotation.back();
                Basis local;
                if (key.flags & 2) {
                    fromQuaternion(local, key.quaternion);
                } else {
                    fromEuler(local, key.euler);
                }
                multiply(local, object.instance->worldRotation, rock->flight.orientation);
                rock->flight.angles = toEuler(rock->flight.orientation);
                rock->instance->position = rock->instancePosition;
                rock->instance->rotation = rock->flight.orientation;
                startInSpace(*rock, *object.parent);
            }
        }
    } else {
        for (auto& group : object.parent->children) {
            for (auto* child : group) {
                if (child->creationParent == &object) {
                    child->creationParent = nullptr;
                    if (child->eventObjectId) {
                        queueStory(child->eventObjectId, "SelfDestruct", std::array{19, 0});
                    } else {
                        markForRemoval(*child);
                    }
                }
            }
        }
    }
    if (replacement) {
        object.type = model.main;
        object.subtype = std::int16_t(model.sub);
        auto* scene = object.instance->scene;
        data.graph.destroy(*object.instance);
        object.instance = object.originalInstance = replacement;
        object.bodyId = replacement->bodyId;
        // Only the pose carries over. Motion integration syncs these fields later in the same frame.
        object.instanceSize = replacement->size;
        object.instanceScale = replacement->scale;
        object.alphaOverride = replacement->alphaOverride;
        if (scene) {
            data.graph.attach(*replacement, *scene);
        }
        if (object.eventObjectId) {
            queueStory(object.eventObjectId, "DetailSwitch", std::array{0});
        }
    }
    if (high) {
        object.flags2 |= SectorObject::HighDetail;
        object.instance->flags |= 0x08100000;
    } else {
        object.flags2 &= ~SectorObject::HighDetail;
        object.instance->flags &= ~0x08100000u;
        if (!force) {
            // ORIGINAL_BEHAVIOR: The cleanup indexes TDebris using the current subtype, even after a body substitution.
            auto* row = data.objects.find(MainType::Debris, object.subtype);
            auto* d = row ? std::get_if<types::Debris>(&row->data) : nullptr;
            if (d && d->density && object.density < d->density) {
                int next = bodyId(d->reducedBody);
                if (next <= 0 || !types::typeFromBody(data.objects, next)) {
                    if (object.eventObjectId) {
                        queueStory(object.eventObjectId, "SelfDestruct", std::array{20, 0});
                    } else {
                        markForRemoval(object);
                    }
                }
            }
        }
    }
    return true;
}
} // namespace x3::sector
