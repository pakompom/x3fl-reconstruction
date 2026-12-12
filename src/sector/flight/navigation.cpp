#include "engine3d/fixed_math.hpp"
#include "game/data.hpp"
#include "game/profile.hpp"
#include "sector/object_subtypes.hpp"
#include "sector/sector_world.hpp"
#include "types/dock_flags.hpp"

#include <algorithm>
#include <cmath>

namespace x3::sector {
namespace DockPortFlag = types::DockPortFlag;
using namespace engine3d;

namespace {

// TC 0x0044e80f and AP 0x0044dc1f compare the squared distances on the x87
// stack. FL 0x004574d0 rounds the products and sums to single precision.
template <typename Scalar> bool beyondTravel(Vec3 point, Vec3 bounds, int travel) {
    auto outsideSquared = [](int coordinate, int extent) {
        Scalar excess = coordinate > extent ? Scalar(sub(coordinate, extent)) : Scalar(0);
        return excess * excess;
    };
    return outsideSquared(point.x, bounds.x) + outsideSquared(point.y, bounds.y) +
               outsideSquared(point.z, bounds.z) >
           Scalar(travel) * Scalar(travel);
}

template <typename Scalar> Scalar avoidanceCone(int radii, int separation) {
    Scalar ratio = separation ? Scalar(add(radii, 20000)) / Scalar(separation) : Scalar(1);
    return 1 - ratio * ratio;
}

template <typename Scalar> bool insideCone(int along, Scalar cone) {
    Scalar projection = Scalar(along) / kFixedOne;
    return projection >= 0 && projection * projection > cone;
}

// O_TestAvoidancePathAgainstInstance. Linux 0x0810bc30 | Windows 0x004572c0
SceneInstance* testAvoidancePathAgainstInstance(GameData& game, const SectorObject& ship,
                                                SceneInstance& instance, int travel, int scaleFactor,
                                                bool insideOnly) {
    for (auto* child : instance.children) {
        if (auto* hit =
                testAvoidancePathAgainstInstance(game, ship, *child, travel, scaleFactor, insideOnly)) {
            return hit;
        }
    }
    auto* body = instance.bodyId >= 0 ? game.bodies.load(instance.bodyId) : nullptr;
    if (!body || body->meshes.empty()) {
        return nullptr;
    }
    Vec3 bounds = scale(body->meshes.front().maxExtent, instance.size);
    bounds = scale(bounds + Vec3{ship.radius, ship.radius, ship.radius}, scaleFactor);
    Vec3 p = transformByRows((ship.instance ? ship.instance->worldPosition : ship.worldPosition) -
                                 instance.worldPosition,
                             instance.worldRotation);
    int ax = engine3d::wrappingAbs(p.x);
    int ay = engine3d::wrappingAbs(p.y);
    int az = engine3d::wrappingAbs(p.z);
    if (ax < bounds.x && ay < bounds.y && az < bounds.z) {
        return &instance;
    }
    if (insideOnly) {
        return nullptr;
    }
    if (gameEdition() == GameEdition::FL ? beyondTravel<float>({ax, ay, az}, bounds, travel)
                                         : beyondTravel<double>({ax, ay, az}, bounds, travel)) {
        return nullptr;
    }
    Vec3 local = transformByRows(scale(engine3d::forwardAxis(flightOrientation(ship)), travel),
                                 instance.worldRotation);
    std::array<int, 3> point{ax, ay, az};
    std::array<int, 3> extent{bounds.x, bounds.y, bounds.z};
    std::array<int, 3> line{local.x, local.y, local.z};
    float near = 0;
    float far = 0;
    for (unsigned i = 0; i < 3; ++i) {
        float bound = 0;
        const bool moving = engine3d::wrappingAbs(line[i]) >= 1;
        if (moving) {
            // ORIGINAL_BEHAVIOR: The native slab calculation divides integers and mirrors the one endpoint.
            bound = float(wrap(std::int64_t(sub(point[i], extent[i])) / line[i]));
        } else if (point[i] > extent[i]) {
            return nullptr;
        }
        float lo = -std::abs(bound);
        float hi = std::abs(bound);
        near = i ? std::max(near, lo) : lo;
        far = i ? std::min(far, hi) : hi;
        if (near > far || far < 0) {
            return nullptr;
        }
    }
    return &instance;
}
}

// Linux 0x08111390, 0x081113f0 | Windows 0x0045b9b0, 0x0045ba20
SceneInstance* SectorWorld::dockNode(const SectorObject& object, int index, int cls, int path) const {
    if (index < 0 || unsigned(index) >= object.dockPorts.size()) {
        return nullptr;
    }
    auto& port = object.dockPorts[index];
    const int count = std::clamp(port.pathCount, 0, int(port.path.size()));
    if (!count) {
        return nullptr;
    }
    auto* def = dockDefinition(object, port.definition);
    if (path >= 0 && def && (def->flags & DockPortFlag::Hangar)) {
        return port.path[path % count];
    }
    auto classMask = types::shipClassBit(static_cast<types::ShipClass>(cls));
    bool first = cls < 0 || (classMask & DockPortFlag::Fighter);
    bool second = classMask & DockPortFlag::Transport;
    if (first && port.path[0]) {
        return port.path[0];
    }
    if ((first || second) && port.path[1]) {
        return port.path[1];
    }
    if (port.path[2]) {
        return port.path[2];
    }
    for (auto* instance : std::span(port.path).first(count)) {
        if (instance) {
            return instance;
        }
    }
    return nullptr;
}

// Linux 0x081114c0, 0x08111540 | Windows 0x0045bae0, 0x0045bb30
bool SectorWorld::dockTransform(const SectorObject& owner, int index, const SectorObject* ship, int path,
                                Vec3& pos, bool departing, Vec3* direction, int* d, int clearance) const {
    const auto* typeRecord = ship ? data.objects.find(MainType::Ship, ship->subtype) : nullptr;
    auto* instance = dockNode(owner, index, typeRecord ? typeRecord->common.groupSubType : -1, path);
    if (!instance) {
        return false;
    }
    auto* def = dockDefinition(owner, owner.dockPorts[index].definition);
    if (!def) {
        return false;
    }
    auto origin = absolutePosition(*instance);
    auto rotation = absoluteRotation(*instance);
    int step = ship ? add(engine3d::wrappingProduct(2, ship->radius), 250000) : 275000;
    int outside = add(add(clearance, step), owner.radius);
    bool reverse = departing && (def->flags & DockPortFlag::UndockForward);
    Vec3 local{0, 0, reverse ? kFixedOne : -kFixedOne};
    if (def->flags & DockPortFlag::Below30) {
        local = {0, -32768, reverse ? 56755 : -56755};
    } else if (def->flags & DockPortFlag::Below60) {
        local = {0, -56755, reverse ? 32768 : -32768};
    }
    Vec3 outward = transformByColumns(local, rotation);
    pos = origin + scale(outward, outside / 2);
    auto inc = scale(outward, step);
    while (distance(pos, owner.instance ? owner.instance->position : owner.instancePosition) < outside) {
        if (!(inc.x || inc.y || inc.z)) {
            return false;
        }
        pos = pos + inc;
    }
    if (direction) {
        *direction = local;
    }
    if (d) {
        *d = distance(pos, origin);
    }
    return true;
}

// O_IsInApproach. Linux 0x0810b6a0 | Windows 0x00456de0
int SectorWorld::approach(SectorObject& ship, SectorObject& owner, int dist) const {
    const auto* typeRecord =
        ship.type == MainType::Ship ? data.objects.find(MainType::Ship, ship.subtype) : nullptr;
    if (!owner.instance || !ship.instance || !(owner.flags & SectorObject::DockingFacilities) ||
        skipsDockingApproach(ship, data.objects)) {
        return 0;
    }
    bool manual = (ship.flags & SectorObject::PlayerObject) || ship.isPlayerControlled();
    if (owner.type != MainType::WarpGate) {
        if (dist > std::max(1332000, engine3d::wrappingProduct(owner.radius, manual ? 5 : 2))) {
            return 0;
        }
        int i = ship.dockPortIndex;
        if (i < 0 || unsigned(i) >= owner.dockPorts.size()) {
            return 1;
        }
        const auto& port = owner.dockPorts[i];
        auto* def = dockDefinition(owner, i);
        if (manual && ship.flight.course == PlayerLand && ship.courseTarget == &owner && def) {
            if (def->flags & DockPortFlag::Hangar) {
                const int count = std::clamp(port.pathCount, 0, int(port.path.size()));
                for (auto* instance : std::span(port.path).first(count)) {
                    if (instance && distance(instance->worldPosition, ship.instance->position) <=
                                        add(ship.radius, 25000)) {
                        return 2;
                    }
                }
            } else if (auto* instance =
                           dockNode(owner, i, typeRecord ? typeRecord->common.groupSubType : -1)) {
                if (distance(instance->worldPosition, ship.instance->position) <= add(ship.radius, 25000)) {
                    return 2;
                }
            }
        }
        if (ship.courseTarget == &owner && (ship.flags & SectorObject::PlayerObject)) {
            owner.dockPorts[i].flags |= DockPort::PlayerApproaching;
        }
        return 1;
    }
    if (manual && ship.flight.course != WarpIn && dist < owner.radius) {
        auto rel = owner.instance->position - ship.instance->position;
        if (dist < fixedMul(owner.radius,
                            owner.subtype >= SS_WG_T_NORTH && owner.subtype <= SS_WG_T_EAST ? 9175 : 45875)) {
            Vec3 f = engine3d::forwardAxis(owner.instance->rotation);
            int depth = dot(rel, f);
            auto limit =
                add(engine3d::wrappingAbs(ship.flight.speed) / 10,
                    fixedMul(engine3d::wrappingAbs(fixedMul(owner.dockPosition.z, owner.radius)), 58982));
            limit = add(limit, fixedMul(limit, sub(timeScale, kFixedOne) / 4));
            int speed = dot(f, ship.instance->velocity + ship.flight.glide);
            if (((speed > 0 && depth > 0) || (speed < 0 && depth < 0)) &&
                engine3d::wrappingAbs(depth) <=
                    add(engine3d::wrappingAbs(limit), engine3d::wrappingProduct(3, ship.radius) / 4)) {
                return 3;
            }
        }
        if (dot(rel, engine3d::forwardAxis(flightOrientation(ship))) > 0) {
            return 2;
        }
    }
    return dist < engine3d::wrappingProduct(2, owner.radius);
}

// Linux 0x0810b480 | Windows 0x00456c10
bool SectorWorld::shouldAvoid(SectorObject& ship, SectorObject& obstacle) {
    if (ship.type != MainType::Ship) {
        return false;
    }
    unsigned type = unsigned(obstacle.type);
    // ORIGINAL_BEHAVIOR: Debris clusters are excluded here. Released asteroids can trigger avoidance.
    if (type < 3 || type > 31 || !(0x1c06c01fu & (1u << (type - 3)))) {
        return false;
    }
    if (isCapitalShip(ship, data.objects)) {
        if ((obstacle.type == MainType::Ship && !isBigShip(obstacle, data.objects)) ||
            obstacle.type == MainType::Missile || isCollectible(obstacle)) {
            return false;
        }
    }
    if (obstacle.type == MainType::Ship &&
        (obstacle.flight.course == Escort || obstacle.flight.course == Follow) &&
        obstacle.courseTarget == &ship) {
        return false;
    }
    int course = ship.flight.course;
    if ((course == Capture || course == CollectDebris) && isCollectible(obstacle)) {
        return false;
    }
    if (course == CollectDebris && obstacle.type == MainType::Asteroid &&
        obstacle.radius < engine3d::wrappingProduct(5, ship.radius) &&
        ship.flight.speed < maxSpeed(combat, ship, now_) / 2) {
        int shield = combat.shield(ship);
        if (mulDiv(add(shield, engine3d::wrappingProduct(2, combat.maxHull(ship))), ship.flight.speed,
                   100000) < shield) {
            return false;
        }
    }
    // ORIGINAL_BEHAVIOR: [dead] Both retail type filters exclude missiles before either missile check.
    if (obstacle.type == MainType::Missile && (obstacle.flags & SectorObject::LaunchedMissile)) {
        return false;
    }
    return ship.subtype == SS_SH_SPACEFLY || obstacle.type != MainType::Ship ||
           obstacle.subtype != SS_SH_SPACEFLY;
}

// O_TestCollisionAvoidancePath. Linux 0x0810bfd0 | Windows 0x00457600, AP 0x0044dd90, TC 0x0044e980
bool SectorWorld::avoidancePath(SectorObject& ship, SectorObject& object, int dist, SceneInstance** hit) {
    if (!(ship.flight.speed || ship.flight.desiredSpeed) || !ship.instance || !object.instance) {
        return false;
    }
    int accel = acceleration(data.objects, ship);
    if (!accel) {
        return false;
    }
    int course = ship.flight.course;
    bool targetCourse =
        course == Attack || course == AttackBig || (course == AvoidCollision && ship.courseParameters.z > 0);
    bool detailed =
        object.type == MainType::Dock || object.type == MainType::Factory ||
        isCapitalShip(object, data.objects) ||
        (object.type == MainType::Special &&
         ((object.subtype >= SS_SPECIAL_CONNECT1 && object.subtype <= SS_SPECIAL_CONNECT3) ||
          (object.subtype >= SS_SPECIAL_DESTST01 && object.subtype <= SS_SPECIAL_DESTST05) ||
          (gameEdition() != GameEdition::TC && (object.subtype == SS_SPECIAL_HW_CONSTRUCTION_V1 ||
                                                object.subtype == SS_SPECIAL_HW_CONSTRUCTION_V2))));
    int sum = add(ship.radius, object.radius);
    int margin = ship.radius;
    if (!(object.radius < engine3d::wrappingProduct(3, ship.radius) / 4 && object.type != MainType::Dock &&
          object.type != MainType::Factory && object.type != MainType::Asteroid &&
          maxSpeed(combat, object, now_))) {
        if (targetCourse && ship.courseTarget == &object) {
            if (dist <= sum) {
                return true;
            }
        } else if (!detailed && dist <= fixedMul(sum, 78643)) {
            return true;
        }
    }
    if (!targetCourse) {
        margin = add(margin, object.radius / 10);
    }
    if (course == AvoidCollision) {
        margin = add(margin, ship.radius);
    }
    margin = add(sum, std::clamp(margin, 15000, 500000));
    auto heading = engine3d::forwardAxis(flightOrientation(ship));
    auto relative = object.instance->position - ship.instance->position;
    Vec3 direction = maxAbs(relative) <= 100 ? heading : normalize(relative);
    int toward = dot(direction, heading);
    int closing = 0;
    if (toward <= 0 && dist > sum && !object.flight.speed && maxAbs(object.flight.glide) == 0) {
        return false;
    }
    if (object.flight.speed && (toward > 52428 || (!targetCourse && object.type == MainType::Ship &&
                                                   !(object.flags2 & 0x10) && toward < -52428))) {
        closing = sub(0, fixedMul(engine3d::wrappingAbs(object.flight.speed),
                                  dot(direction, engine3d::forwardAxis(flightOrientation(object)))));
        if (closing > 0 && isBigShip(object, data.objects)) {
            closing = engine3d::wrappingProduct(2, closing);
        }
    }
    if (toward > 0) {
        margin = add(margin, fixedMul(ship.radius, toward));
        if (ship.flight.speed) {
            int velocity = add(fixedMul(toward, engine3d::wrappingAbs(ship.flight.speed)), closing);
            closing = mulDiv(velocity, velocity, accel) / 2;
        }
    }
    closing = std::min(300000, closing);
    if (object.type == MainType::Ship &&
        ((course == Escort && (ship.courseTarget == &object || (object.flight.course == Escort &&
                                                                object.courseTarget == ship.courseTarget))) ||
         (course == Follow && (ship.courseTarget == &object ||
                               (object.flight.course == Follow && object.courseTarget == &ship))))) {
        closing = fixedMul(closing, kFixedOne / 2);
    }
    if (!detailed || dist > sum) {
        if (dist > add(add(sum, closing), margin)) {
            return false;
        }
        auto* target = ship.courseTarget;
        if (course == CollectDebris && object.type == MainType::Asteroid && object.creationParent && target &&
            target->creationParent && target->instance) {
            if (dist > add(sum, closing)) {
                return false;
            }
            const auto position = ship.instance->position;
            if (sub(distance(target->instance->position, position), target->radius) >
                sub(distance(object.instance->position, position), object.radius)) {
                return false;
            }
        }
        if (closing < dist) {
            // TC 0x0044efe7 and AP 0x0044e403 also retain x87 precision here.
            int separation = sub(dist, closing);
            bool inside = gameEdition() == GameEdition::FL
                              ? insideCone(toward, avoidanceCone<float>(sum, separation))
                              : insideCone(toward, avoidanceCone<double>(sum, separation));
            if (!inside) {
                return false;
            }
        }
        if (!detailed) {
            return true;
        }
    }
    auto* found = testAvoidancePathAgainstInstance(
        data, ship, *object.instance, add(engine3d::wrappingAbs(ship.flight.speed), closing), 78643, false);
    if (hit && found) {
        *hit = found;
    }
    return found != nullptr;
}

// Linux 0x0810c890 | Windows 0x00457cd0, AP 0x0044e450, TC 0x0044f030
void SectorWorld::updateAvoidance(SectorObject& ship, SectorObject& object, int d) {
    if (!ship.instance || (ship.flags2 & 0x10) || !shouldAvoid(ship, object)) {
        return;
    }
    int course = ship.flight.course;
    if (course != AvoidCollision) {
        if (object.type == MainType::WarpGate && gameEdition() == GameEdition::FL &&
            d > add(ship.radius, 2499999)) {
            return;
        }
        if (course == ClearHangar && ship.courseTarget) {
            auto& target = *ship.courseTarget;
            if (target.type == MainType::WarpGate &&
                maxAbs(ship.instance->position - ship.avoidancePosition) <= 88800) {
                return;
            }
            if (target.type >= MainType::Dock && target.type <= MainType::Ship &&
                (&target == &object ||
                 (target.instance && distance(ship.instance->position, target.instance->position) <=
                                         fixedMul(target.radius, 52428)))) {
                return;
            }
        }
    }
    if (!avoidancePath(ship, object, d)) {
        return;
    }
    if (course != AvoidCollision) {
        ship.flags |= 0x1000;
    }
    int count = ship.closeObjectCount;
    if (count >= 0 && count < 5) {
        ship.closeObjects[count] = &object;
        ship.closeDistances[count] = d;
        ++ship.closeObjectCount;
        ship.flags |= 0x2000;
    }
}

namespace {
struct AvoidanceContact {
    SectorObject* object{};
    Vec3 direction{};
    float cone{};
};

int clearanceScore(const AvoidanceContact& contact, Vec3 candidate, const types::ObjectDatabase& types) {
    int along = dot(contact.direction, candidate);
    auto& obstacle = *contact.object;
    auto type = obstacle.type;
    bool gate = type == MainType::WarpGate;
    bool rock = type == MainType::Debris || type == MainType::Asteroid;
    bool station = type == MainType::Dock || type == MainType::Factory || type == MainType::DockWreck ||
                   type == MainType::FactoryWreck;
    if (contact.cone == -1.f) {
        if (along >= (gate ? -58981 : -52427)) {
            return 0;
        }
        if (gate) {
            return 150;
        }
        if (rock) {
            return 100;
        }
        if (station) {
            return 50;
        }
    } else {
        if (gameEdition() == GameEdition::FL ? insideCone(along, contact.cone - 0.05f)
                                             : insideCone(along, double(contact.cone) - 0.05f)) {
            return 0;
        }
        if (gate) {
            return 100;
        }
        if (rock) {
            return 50;
        }
        if (station) {
            return 25;
        }
    }
    return isBigShip(obstacle, types) ? 10 : 1;
}
}

// Linux 0x08112400 | Windows 0x0045c810 (active avoidance course)
void SectorWorld::updateAvoidCourse(SectorObject& ship) {
    if (!ship.instance || (ship.flags & 0x08000404) || sub(now_, ship.courseUpdateTime) < 0) {
        return;
    }
    ship.courseUpdateTime = add(now_, 200);
    int top = maxSpeed(combat, ship, now_);
    bool big = isBigShip(ship, data.objects);
    bool evasive = ship.courseParameters.z != 0;
    const Vec3 position = ship.instance->position;
    Vec3 rel = ship.coursePosition - position;
    int dist = length(rel);
    auto course = dist > 9 ? Vec3{fixedDiv(rel.x, dist), fixedDiv(rel.y, dist), fixedDiv(rel.z, dist)}
                           : Vec3{kFixedOne, 0, 0};
    std::array<AvoidanceContact, 5> contacts{};
    auto& flightState = ship.flight;
    bool blocked = false;
    bool inside = false;
    int speedLimit = -1;
    int live = 0;
    SceneInstance* hit = nullptr;
    for (int i = 0; i < std::min(5, ship.closeObjectCount); ++i) {
        auto* obstacle = ship.closeObjects[i];
        if (!obstacle || !obstacle->instance) {
            continue;
        }
        auto& object = *obstacle;
        int range = ship.closeDistances[i];
        int radii = add(ship.radius, object.radius);
        auto direction = object.instance->position - position;
        // ORIGINAL_BUG: The 38–42 subtype check here applies to every main type.
        bool detailed = object.type == MainType::Dock || object.type == MainType::Factory ||
                        isCapitalShip(object, data.objects) ||
                        (object.type == MainType::Special && object.subtype >= SS_SPECIAL_CONNECT1 &&
                         object.subtype <= SS_SPECIAL_CONNECT3) ||
                        (object.subtype >= SS_SPECIAL_DESTST01 && object.subtype <= SS_SPECIAL_DESTST05);
        if (detailed) {
            if (!avoidancePath(ship, object, range, &hit) || !hit) {
                ship.closeObjects[i] = nullptr;
                continue;
            }
            direction = hit->worldPosition - position;
            radii = add(ship.radius, data.graph.totalSize(*hit));
        }
        ++live;
        auto& contact = contacts[i];
        contact.object = obstacle;
        contact.direction = normalize(direction);
        bool overlap = detailed ? object.instance && testAvoidancePathAgainstInstance(
                                                         data, ship, *object.instance, range, 78643, true)
                                : fixedMul(radii, 78643) >= range;
        if (overlap) {
            bool solid = object.radius >= wrap(3LL * ship.radius) / 4 || object.type == MainType::Dock ||
                         object.type == MainType::Factory || object.type == MainType::Asteroid ||
                         !maxSpeed(combat, object, now_);
            contact.cone = solid ? -1.f : 1.f;
            if (solid) {
                inside = true;
                blocked = true;
                speedLimit = -1;
            }
            continue;
        }
        int along = dot(contact.direction, course);
        int theirHeading = 0;
        int closing = fixedMul(engine3d::wrappingAbs(flightState.speed), along);
        if (object.flight.speed && (along > 45875 || (!evasive && object.type == MainType::Ship &&
                                                      !(object.flags2 & 0x10) && along < -45875))) {
            theirHeading = dot(contact.direction, engine3d::forwardAxis(flightOrientation(object)));
            int inbound = sub(0, fixedMul(engine3d::wrappingAbs(object.flight.speed), theirHeading));
            if (inbound > 0 && isBigShip(object, data.objects)) {
                inbound = add(inbound, inbound);
            }
            closing = add(closing, inbound);
        }
        closing = add(closing, closing);
        // TC 0x0045782c and AP 0x00456d4c keep the x87 value for the first test
        // but save a float for candidate scoring. FL 0x00460887 uses float throughout.
        int separation = range ? sub(range, closing) : 0;
        double cone = gameEdition() == GameEdition::FL ? avoidanceCone<float>(radii, separation)
                                                       : avoidanceCone<double>(radii, separation);
        contact.cone = float(cone);
        if (blocked) {
            continue;
        }
        int heading = dot(contact.direction, engine3d::forwardAxis(flightOrientation(ship)));
        if (object.flight.speed > 5000 && theirHeading < -52428 && heading > 52428 && !evasive) {
            int cap = fixedDiv(fixedMul(object.flight.speed, sub(0, theirHeading)), add(heading, 6553));
            if (speedLimit == -1 || speedLimit > cap) {
                speedLimit = cap;
            }
        } else if (along >= 0 && fixedMul(along, along) > cone) {
            // ORIGINAL_BUG: The first obstruction test compares a Q16 square directly with a -1..1 float.
            blocked = true;
            speedLimit = -1;
        }
    }
    if (!live) {
        int travel = ship.courseParameters.y;
        if (evasive && !big) {
            travel = add(travel, std::min(wrap(22200LL * ship.courseParameters.z), wrap(3LL * top)));
        }
        if (distance(position, ship.avoidancePosition) > travel) {
            finishCourse(ship, CourseResult::Completed);
            return;
        }
    } else if (blocked) {
        Vec3 ahead;
        Vec3 right;
        Vec3 up;
        int polar = 0;
        if (evasive && randomInteger(100) > 9) {
            auto& b = flightOrientation(ship);
            ahead = engine3d::forwardAxis(b);
            right = {b.rows[0][0], b.rows[0][1], b.rows[0][2]};
            up = {b.rows[1][0], b.rows[1][1], b.rows[1][2]};
            polar = add(scaledRandom(4096), 2048);
        } else {
            ahead = course;
            Vec3 perpendicular =
                engine3d::wrappingAbs(course.y) > 3276 || engine3d::wrappingAbs(course.z) > 3276
                    ? Vec3{0, course.z, sub(0, course.y)}
                    : Vec3{sub(0, course.z ? course.z : course.y), 0, course.x};
            up = normalize(cross(course, perpendicular));
            right = cross(course, up);
        }
        Vec3 selected{};
        Vec3 best{};
        int bestScore = -1;
        for (;;) {
            Angle azimuth = Angle(add(scaledRandom(81920), 24576));
            int sinPolar = sine(Angle(polar));
            selected = scale(ahead, cosine(Angle(polar))) + scale(scale(right, cosine(azimuth)), sinPolar) +
                       scale(scale(up, sine(azimuth)), sinPolar);
            int score = 0;
            bool rejected = false;
            for (const auto& c : contacts) {
                if (c.object) {
                    int weight = clearanceScore(c, selected, data.objects);
                    score += weight;
                    rejected |= !weight;
                }
            }
            if (!rejected) {
                break;
            }
            if (score > bestScore) {
                bestScore = score;
                best = selected;
            }
            polar = add(polar, 2048);
            if (polar > 30720) {
                selected = best;
                break;
            }
        }
        ship.avoidancePosition = position;
        ship.coursePosition = position + normalizeTo(selected, 4440000);
        flightState.rotationAcceleration = std::max(flightState.rotationAcceleration, 45875);
    }
    if (evasive && !big) {
        // ORIGINAL_BEHAVIOR: The upward deviation scales with distance of the goal from the sector origin.
        const int deviation = length(ship.coursePosition) / 100;
        auto offset = transformByColumns({fixedMul(sine(0), deviation), fixedMul(cosine(0), deviation), 0},
                                         ship.instance->rotation);
        ship.coursePosition = ship.coursePosition + offset;
    }
    int facing =
        dot(normalize(ship.coursePosition - position), engine3d::forwardAxis(ship.instance->rotation));
    if (inside || big || facing < -6553) {
        steerTowardPositionXY(ship, ship.coursePosition, flight.report);
    } else {
        steerTowardPosition(data.objects, ship, ship.coursePosition, flight.report);
    }
    if (!evasive && speedLimit != -1) {
        flightState.desiredSpeed = std::max(5000, std::min(speedLimit, top));
    } else if (evasive && !big) {
        flightState.desiredSpeed =
            mapClampedRange(inside ? 0 : 32768, 58982, std::max(5000, flightState.speed), top, facing);
        if (inside) {
            flightState.rotationAcceleration = kFixedOne;
        } else if (facing > 58982) {
            flightState.rotationAcceleration = 32768;
        }
    } else if (inside) {
        flightState.desiredSpeed = mapClampedRange(26214, 58982, 0, top, facing);
        flightState.rotationAcceleration = kFixedOne;
    } else {
        flightState.desiredSpeed = mapClampedRange(0, 45875, std::max(5000, flightState.speed), top, facing);
    }
}
} // namespace x3::sector
