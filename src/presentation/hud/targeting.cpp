#include "targeting.hpp"

#include "game/data.hpp"
#include "sector/object_subtypes.hpp"
#include "system/native_sort.hpp"

#include <algorithm>
#include <cmath>

namespace x3::presentation {
namespace {
using Object = sector::SectorObject;

using types::MainType;

bool station(const Object& o) {
    return o.type == MainType::Dock || o.type == MainType::Factory;
}

Object* scannerSpace(const Object* ship) {
    Object* parent = ship ? ship->parent : nullptr;
    if (parent && station(*parent)) {
        parent = parent->parent;
    }
    return parent && parent->type == MainType::Space ? parent : nullptr;
}

engine3d::Vec3 position(const Object& o) {
    return o.instance ? o.instance->position : o.instancePosition;
}

engine3d::Vec3 worldPosition(const Object& o) {
    return o.instance ? o.instance->worldPosition : o.worldPosition;
}

bool selectable(const Object& o, const Object& ship, const types::ObjectDatabase& database) {
    if (&o == &ship || (o.flags & 0x48000011) || (o.flags2 & 0x20000000)) {
        return false;
    }
    if (o.type != MainType::Special) {
        return true;
    }
    auto* row = database.find(o.type, o.subtype);
    return row && row->common.textId;
}
} // namespace

void Targeting::sound(Word id) const {
    if (events_.playLocal) {
        events_.playLocal(id);
    }
}

void Targeting::notify(std::string_view method, std::span<const int> args) const {
    if (events_.notify) {
        events_.notify(150, method, args);
    }
}

// IC_UpdateAlertSoundFlag. Linux 0x0814aaf0 | Windows in IC_UpdateTrackingLock 0x004273a0
void Targeting::setAlertSoundFlag(Word bit, std::uint16_t value, std::int16_t mode) {
    const auto mask = 1u << (static_cast<unsigned>(bit) & 31);
    bool enabled = value != 0;
    if (value & 0x8000) {
        // ORIGINAL_BUG: Reusing the current bit truncates the whole flag word to 16 bits.
        enabled = (static_cast<std::uint16_t>(manager_.alertSoundFlags) & mask) != 0;
    } else if (mode < 0) {
        mode = static_cast<std::int16_t>(mode & 0x7fff);
    } else {
        if (bool(manager_.alertSoundFlags & mask) == enabled) {
            return;
        }
        if (mode == 2) {
            sound(1);
        }
    }
    if (mode == 1) {
        sound(1);
    }
    if (enabled) {
        manager_.alertSoundFlags |= mask;
    } else {
        manager_.alertSoundFlags &= ~mask;
    }
}

// IC_RaiseAlertLevel. Linux 0x0814a680 | Windows inlined into callers
void Targeting::raiseAlert(std::int16_t level) {
    manager_.requestedAlertLevel = std::max<int>(level, manager_.requestedAlertLevel);
}

// IC_UpdateAlert. Linux 0x0814a6a0 | Windows 0x0042f910
void Targeting::updateAlert() {
    const auto* player = world_.combat.player;
    int threat = 0;
    if (player && player->parent && player->parent->type == MainType::Space) {
        int radius = manager_.alertLevel ? 5000000 : 2500000;
        for (const auto& group : player->parent->children) {
            for (const auto* object : group) {
                if (!sector::isEnemy(*player, object)) {
                    continue;
                }
                if (object->type == MainType::Ship && sector::isMineShipSubtype(object->subtype)) {
                    continue;
                }
                if (object->type == MainType::Missile && object->missileTarget == player) {
                    // ORIGINAL_BEHAVIOR: Later type lists can replace this missile alert with an ordinary enemy alert.
                    threat = 2;
                    break;
                }
                if (engine3d::maxAbs(position(*player) - position(*object)) < radius) {
                    threat = 1;
                }
            }
        }
    }
    int next = std::max(manager_.requestedAlertLevel, threat);
    int previous = manager_.alertLevel;
    if (next != previous) {
        bool previousAlarm = previous == 1 || previous == 2;
        if (previousAlarm && events_.stopLocal) {
            events_.stopLocal(previous == 1 ? 923 : 925);
        }
        int enabled = next == 1 || next == 2;
        if (!enabled || !previousAlarm) {
            notify("NotifyAlert", std::span(&enabled, 1));
        }
        if (enabled) {
            sound(next == 1 ? 923 : 925);
        }
        manager_.alertLevel = next;
    }
    manager_.requestedAlertLevel = 0;
}

// IC_UpdateMissileAlert. Linux 0x0814aa30 | Windows 0x0042fbf0
void Targeting::missileAlert(Object& missile) {
    const auto* player = world_.combat.player;
    if (!player || missile.type != MainType::Missile) {
        return;
    }
    if (missile.missileLauncher && missile.instance && missile.instance->scene) {
        world_.playSound(*missile.missileLauncher, 0);
    }
    if (missile.missileTarget == player) {
        setAlertSoundFlag(2, 1, 0);
        notify("NotifyMissileAlert");
    }
}

// IC_UpdateTrackingLock. Linux 0x08140a10 | Windows 0x004273a0
void Targeting::setTracking(Cockpit& cockpit, TrackingMode mode, Object* target, Word now) {
    switch (mode) {
    case TrackingMode::Off:
    case TrackingMode::SearchCursor:
    case TrackingMode::SearchEnemy:
        if (mode != TrackingMode::Off && cockpit.trackingMode != mode) {
            sound(1);
        }
        setAlertSoundFlag(7, 0, 2);
        setAlertSoundFlag(17, mode != TrackingMode::Off, 2);
        cockpit.trackedObject = {};
        cockpit.targetInLaserRange = false;
        if (mode != TrackingMode::Off) {
            cockpit.trackingStartedAt = now;
        }
        break;
    case TrackingMode::Acquiring:
        if (!target) {
            return;
        }
        sound(1);
        setAlertSoundFlag(7, 1, 0);
        setAlertSoundFlag(17, 1, 2);
        cockpit.targetInLaserRange = false;
        cockpit.trackingStartedAt = now;
        cockpit.trackedObject = {target->id};
        break;
    case TrackingMode::Locked:
        if (!target) {
            return;
        }
        if (cockpit.trackingMode != TrackingMode::Acquiring) {
            cockpit.targetInLaserRange = false;
            cockpit.trackingStartedAt = now;
        }
        cockpit.trackedObject = {target->id};
        cockpit.trackingMode = TrackingMode::Locked;
        if (cockpit.cockpitReference.id) {
            int ids[]{target->id, cockpit.cockpitReference.id};
            notify("NotifyTargetLock", ids);
        }
        return;
    default:
        return;
    }
    cockpit.trackingMode = mode;
}

// IC_FindShipCockpitInstance and O_FindCockpitInstance. Linux 0x08139a00, 0x080fd420 | Windows 0x00421cd0, 0x0044bf70
engine3d::SceneInstance* Targeting::cockpitInstance(const Cockpit& cockpit) const {
    const auto* ship = world_.find(cockpit.cockpitReference.id);
    if (!ship || !ship->instance || ship->type != MainType::Ship || cockpit.cockpitNumber < 0) {
        return nullptr;
    }
    auto* row = world_.data.objects.find(ship->type, ship->subtype);
    if (!row) {
        return nullptr;
    }
    const auto& cockpits = std::get<types::Ship>(row->data).cockpits;
    if (static_cast<unsigned>(cockpit.cockpitNumber) >= cockpits.size()) {
        return nullptr;
    }
    return world_.findCockpitInstance(*ship, cockpit.cockpitNumber);
}

// IC_GetShipCockpitPosition, O_GetLocalCockpitPosition, O_GetWorldCockpitPosition.
// Linux 0x08139a50, 0x080fd5f0, 0x080fd710 | Windows 0x00421d20, 0x0044c210, 0x0044c2e0
engine3d::Vec3 Targeting::cockpitPosition(const Cockpit& cockpit) const {
    const auto* ship = world_.find(cockpit.cockpitReference.id);
    if (!ship) {
        return {};
    }
    auto* node = cockpitInstance(cockpit);
    if (!node || node->bodyId < 0) {
        return position(*ship);
    }
    // ORIGINAL_DEVIATION: Retail succeeds with an unwritten offset if no cockpit component matches.
    // Use a zero offset in that case.
    engine3d::Vec3 offset{};
    for (const auto& set : world_.data.objects.components[1]) {
        if (world_.bodyId(set.body) != node->bodyId) {
            continue;
        }
        if (!set.components.empty()) {
            auto p = set.components.front().position;
            offset = engine3d::scale({p[0], p[1], p[2]}, node->size);
            if (node->parent) {
                offset = engine3d::transformByColumns(offset, node->rotation) + node->position;
            }
        }
        break;
    }
    if (ship->parent && ship->parent->type == MainType::Space) {
        return position(*ship) + engine3d::transformByColumns(offset, ship->instance->rotation);
    }
    return worldPosition(*ship) + engine3d::transformByColumns(offset, ship->instance->worldRotation);
}

// IC_GetShipViewTransform, O_GetWorldCockpitRotation. Linux 0x08139b90, 0x080fdaf0 | Windows 0x00421ea0, 0x0044c4a0
engine3d::Basis Targeting::shipViewTransform(const Cockpit& cockpit) const {
    engine3d::Basis orientation;
    engine3d::setIdentity(orientation);
    const auto* ship = world_.find(cockpit.cockpitReference.id);
    if (!ship || !ship->instance) {
        return orientation;
    }
    const auto* mount = cockpitInstance(cockpit);
    if (!mount) {
        return ship->instance->rotation;
    }
    const auto& parentRotation = ship->parent && ship->parent->type == MainType::Space
                                     ? ship->instance->rotation
                                     : ship->instance->worldRotation;
    if (mount->parent) {
        engine3d::multiply(mount->rotation, parentRotation, orientation);
    } else {
        orientation = parentRotation;
    }
    return orientation;
}

// IC_GetCockpitTransform. Linux 0x08139af0 | Windows 0x00421db0
engine3d::Basis Targeting::cockpitTransform(const Cockpit& cockpit) const {
    engine3d::Basis out{};
    engine3d::setIdentity(out);
    auto* node = cockpitInstance(cockpit);
    if (!node) {
        return out;
    }
    engine3d::Basis view{};
    for (unsigned i = 0; i < 3; ++i) {
        std::copy(cockpit.viewRotationMatrix[i].begin(), cockpit.viewRotationMatrix[i].end(),
                  view.rows[i].begin());
    }
    engine3d::multiply(view, node->rotation, out);
    if (node->parent) {
        engine3d::multiply(out, node->parent->rotation, out);
    }
    return out;
}

// IC_GetEnemyAim. Linux 0x081407c0 | Windows 0x00427250
Object* Targeting::enemyAim(const Cockpit& cockpit) const {
    auto* ship = world_.find(cockpit.cockpitReference.id);
    auto* space = world_.findSpace(cockpit.space.id);
    if (!ship || !space) {
        return nullptr;
    }
    auto eye = cockpitPosition(cockpit);
    Word best = 2500000;
    Object* found = nullptr;
    for (const auto& list : space->children) {
        for (auto* obj : list) {
            if (obj == ship || !sector::isEnemy(*ship, obj) || (obj->flags & 0x48000011) ||
                (obj->flags2 & 0x20000000)) {
                continue;
            }
            Word distance = engine3d::length(eye - position(*obj));
            if (distance < best) {
                best = distance;
                found = obj;
            }
        }
    }
    return found;
}

// IC_FindTrackedOrNearbyObject. Linux 0x081408f0 | Windows in callers
Object* Targeting::trackedOrNearby(const Cockpit& cockpit) const {
    auto* ship = world_.find(cockpit.cockpitReference.id);
    if (!ship) {
        return nullptr;
    }
    if (auto* tracked = world_.find(cockpit.trackedObject.id)) {
        return tracked;
    }
    auto* space = world_.findSpace(cockpit.space.id);
    Word best = 2500000;
    Object* found = nullptr;
    if (space) {
        for (const auto& list : space->children) {
            for (auto* obj : list) {
                if (obj == ship || (obj->flags & 0x40100011) || (obj->flags2 & 0x20000000)) {
                    continue;
                }
                Word distance = engine3d::maxAbs(worldPosition(*ship) - worldPosition(*obj));
                if (distance < best) {
                    best = distance;
                    found = obj;
                }
            }
        }
    }
    return found;
}

// IC_GetCursorAim, after unprojecting the cursor through the camera. Linux 0x08140210 | Windows 0x00426d70
Object* Targeting::cursorAim(const Cockpit& cockpit, engine3d::Basis view, Object* iconHit,
                             bool allowFallback) const {
    auto* ship = world_.find(cockpit.cockpitReference.id);
    auto* space = world_.findSpace(cockpit.space.id);
    if (!ship || !space) {
        return nullptr;
    }
    if (iconHit && selectable(*iconHit, *ship, world_.data.objects)) {
        return iconHit;
    }
    auto eye = cockpitPosition(cockpit);
    for (const auto& list : space->children) {
        Object* found = nullptr;
        Word best = 2500000;
        for (auto* object : list) {
            if (!selectable(*object, *ship, world_.data.objects)) {
                continue;
            }
            auto delta = engine3d::transformByRows(position(*object) - eye, view);
            if (delta.z < 0) {
                continue;
            }
            Word distance = engine3d::length(delta);
            Word width =
                allowFallback ? engine3d::wrap(std::int64_t(object->radius) * 3) / 4 : object->radius / 2;
            if ((!allowFallback || delta.z < engine3d::fixedMul(distance, 64539)) &&
                (std::abs(std::int64_t(delta.x)) > width || std::abs(std::int64_t(delta.y)) > width)) {
                continue;
            }
            if (distance < best) {
                best = distance;
                found = object;
            } else if (best == 2500000 && engine3d::wrap(std::int64_t(object->radius) * 20) >= distance) {
                // ORIGINAL_BEHAVIOR: Leave best unchanged. The last qualifying distant object wins
                // unless this list also contains a hit inside the normal range.
                found = object;
            }
        }
        // ORIGINAL_BEHAVIOR: Type-list priority takes precedence over closer objects in later lists.
        if (found) {
            return found;
        }
    }
    return nullptr;
}

// IC_IsCursorWithinAimTolerance. Linux 0x081406c0 | Windows 0x00427170
bool Targeting::withinAimTolerance(const Cockpit& cockpit, Word x, Word y, Word cx, Word cy) {
    // ORIGINAL_BUG: Lead coordinates above or left of screen centre fail the same check as a missing marker.
    if (cockpit.targetOverlay.aimScreenX < 0 || cockpit.targetOverlay.aimScreenY < 0) {
        return false;
    }
    if (x < 0 || y < 0) {
        x = y = 0;
    } else {
        x = engine3d::sub(x, cx);
        y = engine3d::sub(y, cy);
    }
    return std::abs(std::int64_t(x) - cockpit.targetOverlay.aimScreenX) <= 17 &&
           std::abs(std::int64_t(y) - cockpit.targetOverlay.aimScreenY) <= 17;
}

// IC_SetRadarMode. Linux 0x0813f160 | Windows in INS_SysCall 0x00430540
void Targeting::setRadarRange(Cockpit& cockpit, Word mode, Word range) {
    cockpit.radarMode = mode;
    cockpit.radarRange = range > 999 ? range : 10000000;
}

// IC_CollectScannerContacts. Linux 0x0813d2f0 | Windows 0x004249d0
void Targeting::collectContacts(Cockpit& cockpit) {
    cockpit.contacts.clear();
    cockpit.scannerRange = 0;
    if (cockpit.monitorNumber && (!manager_.drawRadar || !cockpit.cutscene.radarBodyEnabled)) {
        return;
    }
    auto* ship = world_.find(cockpit.cockpitReference.id);
    auto* space = scannerSpace(ship);
    if (!space) {
        return;
    }
    auto eye = cockpitPosition(cockpit);
    if (ship->eventObjectId && events_.queryInteger) {
        cockpit.scannerRange = events_.queryInteger(ship->eventObjectId, "GetScannerRange", {});
    }
    std::array<const Object*, 50> nearbyNebulas{};
    std::size_t nebulaCount = 0;
    bool inside = false;
    for (const auto* nebula : space->children[static_cast<unsigned>(MainType::Nebula)]) {
        Word radius = nebula->nebulaParameters[0];
        if (radius <= 0 || nebula->nebulaParameters[15] <= 0) {
            continue;
        }
        Word distance = engine3d::maxAbs(worldPosition(*ship) - position(*nebula));
        if (distance < radius) {
            inside = true;
        }
        if (engine3d::add(cockpit.scannerRange, radius) > distance) {
            nearbyNebulas[nebulaCount++] = nebula;
            if (nebulaCount == nearbyNebulas.size()) {
                break;
            }
        }
    }
    Word nebulaRange = world_.data.objects.global(types::SG_SCANNER_RANGE_SO_NEBULA, 0);
    const auto* player = world_.combat.player;
    for (const auto& list : space->children) {
        for (auto* object : list) {
            if (object == ship || (object->flags & 0x11) || (object->flags2 & 0x20000000)) {
                continue;
            }
            auto* aim = object->instance;
            Word distance = engine3d::length(eye - position(*object));
            if (station(*object) && engine3d::wrap(std::int64_t(object->radius) * 4) > distance) {
                Word port =
                    ship->flight.course == 27 && ship->courseTarget == object ? ship->dockPortIndex : -1;
                if (player) {
                    if (port < 0 && events_.queryInteger && events_.hasMethod &&
                        events_.hasMethod(object->eventObjectId, "__requestDockPort")) {
                        const auto* type = world_.data.objects.find(player->type, player->subtype);
                        const int args[]{player->eventObjectId, type ? type->common.groupSubType : 0, 1, 0};
                        port = events_.queryInteger(object->eventObjectId, "__requestDockPort", args);
                    }
                    if (port >= 0 && events_.dockPort) {
                        if (auto* dock = events_.dockPort(*object, port, player->subtype)) {
                            auto* parent = dock->parent;
                            if (parent && parent->parent && parent->parent != object->instance) {
                                aim = parent->parent;
                            } else {
                                aim = parent && parent != object->instance ? parent : dock;
                            }
                        }
                    }
                }
                distance = engine3d::length(eye - (aim ? aim->worldPosition : worldPosition(*object)));
            }
            object->originalInstance = aim;
            auto obscured = [&] {
                if (inside && distance > nebulaRange) {
                    return true;
                }
                for (std::size_t i = 0; i < nebulaCount; ++i) {
                    if (engine3d::length(position(*object) - position(*nearbyNebulas[i])) <
                        nearbyNebulas[i]->nebulaParameters[0]) {
                        return true;
                    }
                }
                return false;
            };
            if (object->id == cockpit.trackedObject.id || object->id == cockpit.scanTarget.id) {
                // ORIGINAL_BEHAVIOR: Obscuring either tracked reference clears the primary lock.
                if (obscured()) {
                    cockpit.trackedObject = {};
                    continue;
                }
            } else if (object->group != 10) {
                if (!(object->flags2 & 0x10) || (object->flags & 8)) {
                    if (distance > cockpit.scannerRange || ((object->flags2 & 0x4000) && distance > 250000) ||
                        obscured()) {
                        continue;
                    }
                }
                if ((object->flags & 0x8000008) == 8) {
                    if (object->eventObjectId) {
                        if (events_.notify) {
                            events_.notify(object->eventObjectId, "SetKnown", std::array{1});
                        }
                    } else {
                        object->flags &= ~8u;
                    }
                }
            }
            cockpit.contacts.push_back({{object->id}, distance});
        }
    }
    // The contact order determines which objects fit the HUD limits at equal distances.
    // Windows TC 0x00424f53, AP 0x004237c3, FL 0x00424f3c.
    system::nativeSort(std::span(cockpit.contacts),
                       [](auto a, auto b) { return engine3d::sub(a.distance, b.distance); });
}

// IC_FindMissionOfferObjs. Linux 0x0813db20 | Windows 0x00425010
void Targeting::findMissionOffers(Cockpit& cockpit) {
    cockpit.missionOffers.clear();
    auto* space = scannerSpace(world_.find(cockpit.cockpitReference.id));
    if (!space || !space->eventObjectId || !events_.getMissionOfferArray) {
        return;
    }
    const auto entries = events_.getMissionOfferArray(space->eventObjectId);
    for (std::size_t i = 0; i + 1 < entries.size(); i += 2) {
        if (entries[i] && world_.find(entries[i])) {
            cockpit.missionOffers.push_back({{entries[i]}, entries[i + 1]});
        }
    }
}

} // namespace x3::presentation
