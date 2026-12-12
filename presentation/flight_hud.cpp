#include "../client/input.hpp"
#include "../engine3d/projection.hpp"
#include "../engine3d/scene_flags.hpp"
#include "../sector/object_subtypes.hpp"
#include "../types/dock_flags.hpp"
#include "../types/icon_ids.hpp"
#include "cockpits_internal.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace x3fl::presentation {
namespace {
using namespace engine3d;

using types::MainType;

Basis viewRotation(const Cockpit& cockpit) {
    Basis view;
    for (int i = 0; i < 3; ++i) {
        std::copy_n(cockpit.viewRotationMatrix[i].begin(), 3, view.rows[i].begin());
    }
    return view;
}
}

// IC_GetCursorAim. Linux 0x08140210 | Windows 0x00426d70
sector::SectorObject* Cockpits::Impl::cursorAim(Cockpit& cockpit, int x, int y, bool fallback) {
    using namespace engine3d;
    auto& display = game.video;
    Basis look = viewRotation(cockpit);
    if (x >= 0 && y >= 0) {
        if (auto* camera = game.data.graph.find(cockpit.sectorCamera.id)) {
            ProjectionViewport v{display.width(), display.height(), display.scaleX, display.scaleY};
            Basis cursor;
            fromEuler(cursor, directionAngles(unprojectCameraPoint(*camera, v, x, y, 500000)));
            multiply(cursor, look, look);
        }
    } else if (auto* camera = game.data.graph.find(cockpit.camera.id)) {
        x = fixedMul(camera->viewport[2] + camera->viewport[3], display.width()) / 2;
        y = fixedMul(camera->viewport[0] + camera->viewport[1], display.height()) / 2;
    }
    Basis absolute;
    multiply(look, targeting.cockpitTransform(cockpit), absolute);
    return targeting.cursorAim(cockpit, absolute, hitTarget(cockpit, x, y), fallback);
}

// IC_UpdateHUD, weapon lead projection. Linux 0x08146480 | Windows 0x0042c330
void Cockpits::Impl::updateLeadIndicator(Cockpit& cockpit, sector::SectorObject& ship, int colorOffset,
                                         int hudFlags) {
    using namespace engine3d;
    auto& marker = cockpit.targetOverlay.bodies[3];
    auto hide = [&] {
        bodies.hide(marker);
        cockpit.targetOverlay.aimScreenY = -1;
        cockpit.targetOverlay.aimScreenX = -1;
    };
    auto* target = game.world.find(cockpit.trackedObject.id);
    auto* camera = game.data.graph.find(cockpit.camera.id);
    if ((cockpit.trackingMode != TrackingMode::Acquiring && cockpit.trackingMode != TrackingMode::Locked) ||
        !(cockpit.viewMode & 1) || !(hudFlags & 3) || ship.subtype == sector::SS_SH_ASTRON ||
        !ship.instance || !target || !target->instance || !camera ||
        length(target->instance->cameraPosition) >= 2220000) {
        hide();
        return;
    }
    auto origin = targeting.cockpitPosition(cockpit);
    auto& weapons = game.world.weapons;
    int turret = sector::cockpitTurret(game.data.objects, ship, cockpit.cockpitNumber);
    auto& getMask = weapons.lasers.storyFiringMask;
    int mask = ship.eventObjectId && getMask ? getMask(ship, turret) : -1;
    engine3d::Vec3 direction;
    engine3d::Vec3 impact;
    if (!weapons.turretFiringDirection(ship, turret, *target, origin, mask, &direction, &impact)) {
        hide();
        return;
    }
    auto delta = cockpit.cockpitNumber ? scale(direction, 100000) : impact - origin;
    // O_GetWorldCockpitRotation. Linux 0x080fdaf0 | Windows 0x0044c4a0
    auto orientation = ship.instance->rotation;
    if (auto* mount = game.world.findCockpitInstance(ship, cockpit.cockpitNumber); mount && mount->parent) {
        multiply(mount->rotation, ship.instance->rotation, orientation);
    }
    delta = transformByRows(transformByRows(delta, orientation), viewRotation(cockpit));
    auto focus = cockpit.cameraFocus == 0x4000
                     ? kFixedOne
                     : truncateToWord(float(1.0 / std::tan(float(cockpit.cameraFocus) / kFixedOne *
                                                           std::numbers::pi_v<float>)) *
                                      kFixedOne);
    int depth = fixedDiv(delta.z, focus);
    if (depth <= 100) {
        hide();
        return;
    }
    auto* node = game.data.graph.find(bodies.ensure(marker).id);
    int range = weapons.targetInTurretRange(ship, *target, turret, 0x12, &direction);
    int icon = types::ICON_TCROSS_LEADF_BLUE + colorOffset;
    if (range <= 0) {
        if (node) {
            setIdentity(node->rotation);
        }
    } else {
        icon = types::ICON_TCROSS_LEADFAUTO_BLUE + colorOffset;
        auto& phase = cockpit.targetOverlay.leadFlashPhase;
        if (range == 3 && (hudFlags & 2) && std::uint16_t(2u * phase) <= 32767) {
            icon = types::ICON_TCROSS_LEADFAUTO_RED - (colorOffset == 1);
        }
        phase = std::uint16_t(add(phase, mulDiv(kFixedOne, game.time.frameDeltaMs, 1000)));
    }
    auto& viewport = camera->viewport;
    int halfWidth = fixedMul(viewport[3] - viewport[2], game.video.width()) / 2;
    int halfHeight = fixedMul(viewport[1] - viewport[0], game.video.height()) / 2;
    bool aspect = camera->aspectX > 0 && camera->aspectY > 0;
    cockpit.targetOverlay.aimScreenX =
        fixedDiv(mulDiv(halfWidth, delta.x, depth), aspect ? camera->aspectX : game.video.scaleX);
    cockpit.targetOverlay.aimScreenY =
        fixedDiv(mulDiv(halfHeight, sub(0, delta.y), depth), aspect ? camera->aspectY : game.video.scaleY);
    bodies.showPositionedIcon(marker, models.gui, 0, icon, cockpit.scene,
                              {cockpit.targetOverlay.aimScreenX, cockpit.targetOverlay.aimScreenY, 0}, 0x200);
}

// IC_UpdateHUD, docking speed warning and landing marker. Linux 0x08146480 | Windows 0x0042c330
void Cockpits::Impl::updateLandingIndicators(Cockpit& cockpit, sector::SectorObject& ship) {
    using namespace engine3d;
    auto& warning = cockpit.targetOverlay.bodies[31];
    auto& marker = cockpit.targetOverlay.bodies[32];
    const int now = game.time.gameTimeMs;
    int& start = cockpit.targetOverlay.landingWarningTime;
    if (!(cockpit.viewMode & 3) || (cockpit.reference.id && cockpit.reference.id != ship.id)) {
        bodies.hide(warning);
        start = now;
        bodies.hide(marker);
        return;
    }
    bool landing = ship.flight.course == sector::PlayerLand;
    bool tooFast = landing && sector::dockingSpeed(game.world.combat, ship, now) < ship.flight.speed;
    bool missileWarning = owner.manager.alertSoundFlags & 4;
    if (missileWarning || tooFast) {
        auto elapsed = std::uint32_t(sub(now, start));
        bool first = elapsed < 1000;
        if (first ? missileWarning : tooFast) {
            bodies.showPositionedIcon(warning, models.gui, 0,
                                      first ? types::ICON_TCROSS_MISSILE : types::ICON_TCROSS_DOCKINGSPEED,
                                      cockpit.scene, {0, 9, 0}, 0x200);
        } else {
            bodies.hide(warning);
        }
        if (elapsed >= 2000) {
            start = now;
        }
    } else {
        bodies.hide(warning);
        start = now;
    }
    auto* station = ship.courseTarget;
    int port = ship.dockPortIndex;
    auto* def = landing && station && station->type >= MainType::Dock && station->type <= MainType::Ship
                    ? game.world.dockDefinition(*station, port)
                    : nullptr;
    auto* camera = game.data.graph.find(cockpit.sectorCamera.id);
    if (!def || (def->flags & types::DockPortFlag::QuickLaunch) || !camera) {
        bodies.hide(marker);
        return;
    }
    auto& dock = station->dockPorts[port];
    int half = dock.pathCount / 2;
    int path = (def->flags & types::DockPortFlag::Hangar) && half >= 0 && half < int(dock.path.size()) &&
                       dock.path[half]
                   ? half
                   : -1;
    // ORIGINAL_BUG: The docking HUD passes the TShips subtype directly in the ship-class argument.
    auto* portNode = game.world.dockNode(*station, port, ship.subtype, path);
    if (!portNode) {
        bodies.hide(marker);
        return;
    }
    auto local = transformByRows(engine3d::absolutePosition(*portNode) - camera->position, camera->rotation);
    bodies.show(marker, models.docked, local.z / 20, cockpit.scene);
    if (auto* instance = game.data.graph.find(marker.instance.id)) {
        auto view = viewRotation(cockpit);
        instance->position = transformByColumns(local, view);
        Basis spin;
        fromEuler(spin, {0, 0, fixedDiv(now % 2000, 2000)});
        multiply(spin, view, instance->rotation);
    }
}

// IC_UpdateHUD. Linux 0x08146480 | Windows 0x0042c330
void Cockpits::Impl::updateHud(Cockpit& cockpit) {
    using namespace engine3d;
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    const int now = game.time.gameTimeMs;
    if (!cockpit.targetOverlay.enabled || !ship || !ship->parent || ship->parent->type != MainType::Space ||
        ship->type != MainType::Ship) {
        for (auto& marker : cockpit.targetOverlay.activeBodies()) {
            bodies.hide(marker);
        }
        cockpit.targetOverlay.lastDisabledTime = cockpit.targetOverlay.landingWarningTime = now;
        clearOverlay(cockpit);
        return;
    }
    updateOverlay(cockpit);
    int hudFlags = queryInteger(150, "GetHUDInfo", std::array{ship->eventObjectId});
    while (
        (cockpit.trackingMode == TrackingMode::Acquiring || cockpit.trackingMode == TrackingMode::Locked) &&
        !game.world.find(cockpit.trackedObject.id)) {
        targeting.setTracking(cockpit, TrackingMode::SearchCursor, nullptr, now);
        notify(150, "NotifyTargetLost", std::array{cockpit.cockpitReference.id});
    }
    ship = game.world.find(cockpit.cockpitReference.id);
    if (!ship) {
        return;
    }
    auto* tracked = game.world.find(cockpit.trackedObject.id);
    const bool missionTracked = cockpit.trackingMode > TrackingMode::Off &&
                                cockpit.trackingMode <= TrackingMode::SearchEnemy && tracked &&
                                tracked->id == cockpit.scanTarget.id;
    int elapsed = sub(now, cockpit.trackingStartedAt);
    int colorOffset = 0;
    if (cockpit.trackingMode == TrackingMode::SearchCursor ||
        cockpit.trackingMode == TrackingMode::SearchEnemy) {
        if (cockpit.trackingMode == TrackingMode::SearchEnemy) {
            colorOffset = 1;
        } else if (tracked && tracked->group == 10) {
            colorOffset = 2;
        }
        if (std::uint32_t(elapsed) >= 1000) {
            auto* target = cockpit.trackingMode == TrackingMode::SearchEnemy
                               ? targeting.enemyAim(cockpit)
                               : cursorAim(cockpit, -1, -1, true);
            if (target) {
                targeting.setTracking(cockpit, TrackingMode::Acquiring, target, now);
            }
        }
    } else if ((cockpit.trackingMode == TrackingMode::Acquiring ||
                cockpit.trackingMode == TrackingMode::Locked) &&
               tracked) {
        if (sector::isEnemy(*ship, tracked)) {
            colorOffset = 1;
        } else if (tracked->group == 10) {
            colorOffset = 2;
        }
        if (cockpit.trackingMode == TrackingMode::Acquiring && elapsed >= 1000) {
            targeting.setTracking(cockpit, TrackingMode::Locked, tracked, now);
        }
    }
    if (cockpit.viewMode & 1) {
        int phase = 0;
        if (cockpit.trackingMode == TrackingMode::Acquiring) {
            phase = 2 * client::CL_MapClampedInputRange(0, 333, 0, 4, sub(now, cockpit.trackingStartedAt));
        } else if (cockpit.trackingMode == TrackingMode::SearchCursor ||
                   cockpit.trackingMode == TrackingMode::SearchEnemy) {
            cockpit.targetOverlay.lockAnimationTime =
                add(cockpit.targetOverlay.lockAnimationTime, game.time.frameDeltaMs) % 1000;
            phase = 2 * (cockpit.targetOverlay.lockAnimationTime / 200);
        } else {
            cockpit.targetOverlay.lockAnimationTime = 0;
        }
        int icon = types::ICON_TANIM_BLUE_L_1 + 10 * colorOffset + phase;
        bodies.showPositionedIcon(cockpit.targetOverlay.bodies[29], models.gui, 0, icon, cockpit.scene,
                                  {-70, -4, 0}, 0x200);
        bodies.showPositionedIcon(cockpit.targetOverlay.bodies[30], models.gui, 0, icon + 1, cockpit.scene,
                                  {70, -4, 0}, 0x200);
    } else {
        bodies.hide(cockpit.targetOverlay.bodies[29]);
        bodies.hide(cockpit.targetOverlay.bodies[30]);
    }
    updateLeadIndicator(cockpit, *ship, colorOffset, hudFlags);
    if (cockpit.viewMode & 1) {
        int crosshair = types::ICON_TCROSS_NORMAL_BLUE;
        if (!cockpit.cockpitNumber && !cockpit.monitorNumber &&
            (ship->flags & sector::SectorObject::Autopilot)) {
            crosshair = types::ICON_TCROSS_AUTOPILOT_BLUE;
        } else if (game.state.cursor.mode) {
            crosshair = types::ICON_TCROSS_SCREEN_CENTER_BLUE;
        }
        bodies.showPositionedIcon(cockpit.targetOverlay.bodies[0], models.gui, 0, crosshair + colorOffset,
                                  cockpit.scene, {0, 9, 0}, 0x200);
        auto* active = find(owner.manager.activeCockpitId);
        bool duplicate = active && (active == &cockpit ||
                                    (cockpit.reference.id && cockpit.reference.id == active->reference.id &&
                                     cockpit.cockpitNumber == active->cockpitNumber));
        if ((cockpit.cockpitNumber > 0 && !duplicate) || (!cockpit.cockpitNumber && cockpit.monitorNumber &&
                                                          (ship->flags & sector::SectorObject::Autopilot))) {
            bodies.showPositionedIcon(cockpit.targetOverlay.bodies[33], models.gui, 0,
                                      types::ICON_AUTOPILOT_BLUE + colorOffset, cockpit.scene, {1, -25, 0},
                                      0x200);
        } else {
            bodies.hide(cockpit.targetOverlay.bodies[33]);
        }
        constexpr Vec3 kPositions[] = {{-70, -10, 0}, {70, -10, 0}, {0, 40, 0}};
        for (int row = 0; row < 3; ++row) {
            auto& body = cockpit.targetOverlay.bodies[26 + row];
            bodies.show(body, models.targetText, -1, cockpit.scene);
            if (auto* node = game.data.graph.find(body.instance.id)) {
                node->position = {kPositions[row][0], kPositions[row][1], 0};
                node->flags2 |= engine3d::InstanceFlag2::ScreenSpace;
                engine3d::Basis uv;
                engine3d::setIdentity(uv);
                uv.rows[1][1] = kFixedOne / 4;
                uv.rows[2][1] = row * kFixedOne / 4;
                game.data.animations.setTextureCoords(*node, 15, uv, game.time.gameTimeMs);
            }
        }
    } else {
        for (int i : {0, 26, 27, 28, 33, 14, 16, 15}) {
            bodies.hide(cockpit.targetOverlay.bodies[i]);
        }
    }
    updateLandingIndicators(cockpit, *ship);
    auto* mission = game.world.find(cockpit.scanTarget.id);
    tracked = game.world.find(cockpit.trackedObject.id);
    updatePointerPair(cockpit, tracked, 8,
                      missionTracked ? types::ICON_ACT_TARGET_PTR_ORANGE
                                     : types::ICON_ACT_TARGET_PTR_GREY + colorOffset);
    updatePointerPair(cockpit, (cockpit.viewMode & 4) || mission == tracked ? nullptr : mission, 34,
                      types::ICON_ACT_TARGET_PTR_ORANGE);
    if (gameEdition() == GameEdition::FL) {
        updateLocator(cockpit);
    }
}
} // namespace x3fl::presentation
