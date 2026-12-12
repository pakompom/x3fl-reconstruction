#include "../engine3d/projection.hpp"
#include "../game/profile.hpp"
#include "../story/native_commands.hpp"
#include "cockpits_internal.hpp"

#include <algorithm>

namespace x3fl::presentation {
namespace {

using story::Value;
using Result = story::NativeResult;

Result array(std::span<const Word> numbers) {
    auto a = story::makeArray();
    a->elements.allocateZeroes(numbers.size());
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        a->elements.writeCell(i) = numbers[i];
    }
    return {story::NativeAction::Return, a};
}

Vec3 vector(engine3d::Vec3 p) {
    return {p.x, p.y, p.z};
}
}

// INS_SysCall. Linux 0x0814b800 | Windows 0x00430540
story::NativeResult Cockpits::dispatch(std::uint16_t command, std::span<Value> args) {
    auto& instruments = *impl_;
    auto& game = instruments.game;
    auto& graph = game.data.graph;
    auto integerArg = [&](std::size_t i = 0) { return story::nativeInteger(args, i); };
    auto boolArg = [&](std::size_t i = 0) { return i < args.size() && story::truth(args[i]); };
    auto stringArg = [&](std::size_t i) {
        return i < args.size() && game.program() ? story::stringValue(*game.program(), args[i])
                                                 : std::optional<std::string_view>();
    };
    auto vectorArg = [&] { return Vec3{integerArg(1), integerArg(2), integerArg(3)}; };
    auto sectorArg = [&](std::size_t i) {
        return sector::SectorCoord{std::int16_t(integerArg(i)), std::int16_t(integerArg(i + 1))};
    };
    auto camera = [&](int key) {
        auto* node = graph.find(key);
        return node && (node->flags & 1) ? node : nullptr;
    };
    engine3d::ProjectionViewport viewport{game.video.width(), game.video.height(), game.video.scaleX,
                                          game.video.scaleY};
    auto now = game.time.gameTimeMs;
    if (!instruments.initialized) {
        initialize();
    }
    auto* cockpit = instruments.find(integerArg());
    auto* scene = graph.findScene(integerArg());
    switch (command) {
    case story::INS_CockpitAlloc:
        return story::nativeReturn(instruments.allocate());

    case story::INS_CockpitFree:
        instruments.release(integerArg());
        break;

    case story::INS_SetTimeWarpFactor:
        manager.timeWarpFactor = integerArg();
        break;

    case story::INS_SetFocus:
        manager.focus = integerArg();
        break;

    case story::INS_SetActiveControlCockpit:
        manager.activeCockpitId = cockpit ? cockpit->id : 0;
        break;

    case story::INS_SetUnitDisplay:
        manager.unitDisplay = boolArg();
        break;

    case story::INS_GetUnitDisplay:
        return story::nativeReturn(manager.unitDisplay);

    case story::INS_DrawObjectSymbol:
        if (game.raster.TC_GetTextureEBM(integerArg(), true)) {
            instruments.drawSymbol(integerArg(), static_cast<MainType>(integerArg(1)), integerArg(2),
                                   std::int16_t(integerArg(3)), 0, std::int16_t(integerArg(4)),
                                   integerArg(5) | (integerArg(6) ? IconFlag::BlinkOff : 0));
        }
        break;

    case story::INS_DrawObjectSymbol3D:
        if (auto* object = game.world.find(integerArg());
            object && game.raster.TC_GetTextureEBM(integerArg(1), true)) {
            instruments.drawShipOutline(*object, integerArg(1), std::int16_t(integerArg(2)),
                                        std::int16_t(integerArg(3)), 0xffffffff, std::int16_t(integerArg(4)));
        }
        break;

    case story::INS_DrawRadar:
        manager.drawRadar = boolArg();
        break;

    case story::INS_AutoDoc:
        return {story::NativeAction::Wait, 0};

    case story::INS_GetObjectIcon:
        return story::nativeReturn(instruments.icons.objectIcon(
            game.data.objects, static_cast<MainType>(integerArg()), integerArg(1), integerArg(2)));

    case story::INS_GetWeaponIcon:
        return story::nativeReturn(
            IconTypes::weaponIcon(game.data.objects, static_cast<MainType>(integerArg()), integerArg(1)));

    case story::INS_GetAmmunitionIcon:
        return story::nativeReturn(
            IconTypes::ammunitionIcon(static_cast<MainType>(integerArg()), integerArg(1)));

    case story::INS_GalaxyMapFindSector: {
        auto cam = instruments.mapCamera(scene);
        sector::SectorCoord found;
        if (cam && instruments.map.findSector(*cam, integerArg(1), integerArg(2), found)) {
            return array(std::array{found.x, found.y});
        }
        break;
    }

    case story::INS_BuildGalaxyMap:
    case story::INS_BuildGalaxyMapPos: {
        auto cam = instruments.mapCamera(scene);
        if (!cam) {
            break;
        }
        if (gameEdition() == GameEdition::TC) {
            // TC INS_SysCall (0x42eab0) passes a separate fixed-point scale for the map distance.
            instruments.map.build({scene->id}, *cam, sectorArg(1), sectorArg(3), integerArg(5),
                                  engine3d::fixedMul(integerArg(6), integerArg(7)));
        } else if (command == story::INS_BuildGalaxyMap) {
            instruments.map.buildFromSector({scene->id}, *cam, sectorArg(1), sectorArg(3), integerArg(5),
                                            integerArg(6));
        } else {
            instruments.map.build({scene->id}, *cam,
                                  engine3d::Vec3{integerArg(1), integerArg(2), integerArg(3)}, sectorArg(4),
                                  integerArg(6), integerArg(7));
        }
        break;
    }

    case story::INS_GetGalaxyMapPos: {
        if (!scene || scene->cameras.empty() || args.size() < 2) {
            break;
        }
        auto a = args[1].getIf<story::ArrayRef>();
        if (!a || !*a) {
            break;
        }
        auto v = vector(scene->cameras.front()->position);
        for (std::size_t i = 0; i < 3 && i < (*a)->elements.size(); ++i) {
            (*a)->elements.writeCell(i) = v[i];
        }
        break;
    }

    case story::INS_ClearGalaxyMap:
        if (scene) {
            instruments.map.clear();
        }
        break;

    case story::INS_GetGalaxyMapNextSector: {
        sector::SectorCoord next;
        if (instruments.map.nextSector(sectorArg(0), static_cast<MapDirection>(integerArg(2)),
                                       integerArg(3) != 0, next)) {
            return array(std::array{next.x, next.y});
        }
        break;
    }

    case story::INS_InitDustScene:
        if (scene) {
            instruments.initDust(*scene);
        }
        break;

    case story::INS_UpdateDustScene: {
        auto* dust = camera(integerArg());
        auto* space = game.world.find(integerArg(1));
        auto* sector = camera(integerArg(2));
        if (dust && sector && space && space->type == MainType::Space) {
            instruments.updateDust(*dust, *space, *sector);
        }
        break;
    }

    case story::INS_ShowOverlayBrackets:
        manager.displayFlag = true;
        break;

    case story::INS_HideOverlayBrackets:
        manager.displayFlag = false;
        break;

    case story::INS_SetSidebarInstance: {
        auto* node = graph.find(integerArg());
        manager.displayInstance = {node ? node->id : 0};
        break;
    }

    default:
        if (!cockpit) {
            // ORIGINAL_DEVIATION: INS_CockpitSetTracking never replies for a missing cockpit
            // in retail. Return zero here too so a stale ID cannot stall a task.
            return story::nativeReturn(command == story::INS_CockpitGetMonitorNumber ? -1 : 0);
        }
        auto& h = instruments.hud;
        switch (command) {
        case story::INS_CockpitGetCamera:
            return story::nativeReturn(cockpit->camera.id);

        case story::INS_CockpitGetScene:
            return story::nativeReturn(cockpit->scene.id);

        case story::INS_CockpitEnableCamera: {
            auto* node = camera(cockpit->camera.id);
            auto* s = graph.findScene(cockpit->scene.id);
            if (node && s) {
                if (boolArg(1) && node->scene != s) {
                    graph.attach(*node, *s);
                } else if (!boolArg(1) && node->scene == s) {
                    graph.detach(*node);
                }
            }
            break;
        }

        case story::INS_CockpitSetSectorCamera:
        case story::INS_CockpitSetGalaxyCamera:
        case story::INS_CockpitSetDustCamera: {
            auto* node = camera(integerArg(1));
            CameraRef ref{node ? node->id : 0};
            if (command == story::INS_CockpitSetSectorCamera) {
                cockpit->sectorCamera = ref;
            } else if (command == story::INS_CockpitSetGalaxyCamera) {
                cockpit->galaxyCamera = ref;
            } else {
                cockpit->dustCamera = ref;
            }
            if (node) {
                node->focus = cockpit->cameraFocus;
                if (command == story::INS_CockpitSetDustCamera) {
                    node->cameraFlags |= 0x8000;
                }
            }
            break;
        }

        case story::INS_CockpitGetSectorCamera:
            return story::nativeReturn(cockpit->sectorCamera.id);

        case story::INS_CockpitGetGalaxyCamera:
            return story::nativeReturn(cockpit->galaxyCamera.id);

        case story::INS_CockpitGetDustCamera:
            return story::nativeReturn(cockpit->dustCamera.id);

        case story::INS_CockpitSetSectorSpace: {
            if (auto* space = game.world.findSpace(integerArg(1))) {
                instruments.setSpace(*cockpit, space);
            }
            break;
        }

        case story::INS_CockpitSetRefObject:
        case story::INS_CockpitSetCockpitRefObject:
        case story::INS_CockpitSetRefViewObject: {
            auto* node = game.world.find(integerArg(1));
            ObjectRef ref{node ? node->id : 0};
            if (command == story::INS_CockpitSetRefObject) {
                cockpit->reference = ref;
            } else if (command == story::INS_CockpitSetCockpitRefObject) {
                cockpit->cockpitReference = ref;
            } else {
                cockpit->referenceView = ref;
            }
            break;
        }

        case story::INS_CockpitGetRefObject:
            return story::nativeReturn(cockpit->reference.id);

        case story::INS_CockpitGetCockpitRefObject:
            return story::nativeReturn(cockpit->cockpitReference.id);

        case story::INS_CockpitSetShading:
            cockpit->cutscene.shading = integerArg(1);
            break;

        case story::INS_CockpitSetCameraMessage:
            h.setCameraMessage(*cockpit, stringArg(1));
            break;

        case story::INS_CockpitSetNavMap:
            h.setNavMap(*cockpit, integerArg(1) != 0, now);
            break;

        case story::INS_CockpitSetGrid:
            h.setGrid(*cockpit, integerArg(1) != 0);
            break;

        case story::INS_CockpitGetGrid:
            return story::nativeReturn(cockpit->gridEnabled);

        case story::INS_CockpitSetRadarMode:
            Targeting::setRadarRange(*cockpit, integerArg(1), integerArg(2));
            break;

        case story::INS_CockpitGetRadarMode:
            return story::nativeReturn(cockpit->radarMode);

        case story::INS_CockpitGetRadarRange:
            return story::nativeReturn(cockpit->radarRange);

        case story::INS_CockpitMoveCockpit:
            cockpit->cutscene.setMovementMode(integerArg(1));
            break;

        case story::INS_CockpitSetCockpitNumber:
            cockpit->cockpitNumber = std::max(integerArg(1), 0);
            break;

        case story::INS_CockpitGetCockpitNumber:
            return story::nativeReturn(cockpit->cockpitNumber);

        case story::INS_CockpitSetMonitorNumber:
            cockpit->monitorNumber = integerArg(1);
            break;

        case story::INS_CockpitGetMonitorNumber:
            return story::nativeReturn(cockpit->monitorNumber);

        case story::INS_CockpitDisplayMessage:
            h.displayMessage(*cockpit, stringArg(1), now);
            break;

        case story::INS_CockpitDisplayMessageWithDuration:
            h.displayMessage(*cockpit, stringArg(1), now, stringArg(1) ? integerArg(2) : 0);
            break;

        case story::INS_CockpitSetZooming:
            if (integerArg(1)) {
                cockpit->zoomFlags |= 1;
            } else {
                cockpit->zoomFlags &= ~1u;
            }
            break;

        case story::INS_CockpitDoTracking:
            instruments.targeting.setTracking(*cockpit, TrackingMode::SearchCursor, nullptr, now);
            break;

        case story::INS_CockpitDoEnemyTracking:
            instruments.targeting.setTracking(*cockpit, TrackingMode::SearchEnemy, nullptr, now);
            break;

        case story::INS_CockpitIsTracking:
            return story::nativeReturn(cockpit->trackingMode == TrackingMode::SearchCursor);

        case story::INS_CockpitIsEnemyTracking:
            return story::nativeReturn(cockpit->trackingMode == TrackingMode::SearchEnemy);

        case story::INS_CockpitSetTracking:
            if (!integerArg(1)) {
                instruments.targeting.setTracking(*cockpit, TrackingMode::Off, nullptr, now);
            } else if (auto* object = game.world.find(integerArg(1))) {
                instruments.targeting.setTracking(*cockpit, TrackingMode::Locked, object, now);
            }
            break;

        case story::INS_CockpitGetTracking:
            return story::nativeReturn(cockpit->trackedObject.id);

        case story::INS_CockpitGetCursorAim: {
            auto* object =
                instruments.cursorAim(*cockpit, args.size() > 2 ? integerArg(1) : -1,
                                      args.size() > 2 ? integerArg(2) : -1, args.size() > 3 && boolArg(3));
            return story::nativeReturn(object ? object->id : 0);
        }

        case story::INS_CockpitProjectPosition: {
            auto* cam = camera(cockpit->sectorCamera.id);
            if (!cam) {
                break;
            }
            return array(vector(
                engine3d::unprojectWorldPoint(*cam, viewport, integerArg(1), integerArg(2), integerArg(3))));
        }

        case story::INS_CockpitTargetOverlayTrackPrevNext:
            instruments.trackNext(*cockpit, integerArg(1), integerArg(2));
            break;

        case story::INS_CockpitGetObjectByTargetOverlayIconPos: {
            auto* object = instruments.hitTarget(*cockpit, integerArg(1), integerArg(2));
            return story::nativeReturn(object ? object->id : 0);
        }

        case story::INS_CockpitGetMenuPosByTargetOverlayIconPos: {
            std::optional<std::array<int, 5>> menu;
            // ORIGINAL_BEHAVIOR: The bracket can still anchor a menu after its object reference has gone.
            instruments.hitTarget(*cockpit, integerArg(1), integerArg(2), &menu);
            if (menu) {
                return array(*menu);
            }
            break;
        }

        case story::INS_CockpitGetEnemyAim: {
            auto* object = instruments.targeting.enemyAim(*cockpit);
            return story::nativeReturn(object ? object->id : 0);
        }

        case story::INS_CockpitGetDistanceToObj: {
            auto* object = game.world.find(integerArg(1));
            if (!object || !object->instance || !cockpit->cockpitReference.id || cockpit->viewMode != 1) {
                break;
            }
            return story::nativeReturn(engine3d::distance(instruments.targeting.cockpitPosition(*cockpit),
                                                          object->instance->position));
        }

        case story::INS_CockpitChangeView:
            cockpit->targetViewRotation = vectorArg();
            if (cockpit->viewLocked) {
                cockpit->viewRotation = cockpit->targetViewRotation;
            }
            break;

        case story::INS_CockpitSetViewConnectMode:
            instruments.changeConnectMode(*cockpit, integerArg(1));
            break;

        case story::INS_CockpitRefreshViewConnectMode:
            if (cockpit->viewConnectMode == 5) {
                instruments.refreshConnectMode(*cockpit);
            }
            break;

        case story::INS_CockpitLockView:
            cockpit->viewLocked = integerArg(1) != 0;
            if (cockpit->viewLocked) {
                cockpit->viewRotation = cockpit->targetViewRotation;
            }
            break;

        case story::INS_CockpitSetViewPos:
            cockpit->viewPosition = vectorArg();
            break;

        case story::INS_CockpitSetViewMode:
            cockpit->viewMode = integerArg(1);
            break;

        case story::INS_CockpitEnable2DDraw:
            cockpit->enable2DDraw = integerArg(1) != 0;
            break;

        case story::INS_CockpitEnableCockpitBody:
            cockpit->cutscene.cockpitBodyEnabled = integerArg(1) != 0;
            break;

        case story::INS_CockpitEnableRadarBody:
            cockpit->cutscene.radarBodyEnabled = integerArg(1) != 0;
            break;

        case story::INS_CockpitEnableDisplayBody:
            cockpit->cutscene.displayBodyEnabled = integerArg(1) != 0;
            break;

        case story::INS_CockpitEnableTargetBodies:
            h.setTargetBodies(*cockpit, integerArg(1) != 0, [&] { instruments.clearOverlay(*cockpit); });
            break;

        case story::INS_CockpitSetViewCameraOffset:
            cockpit->viewCameraOffset = vectorArg();
            break;

        case story::INS_CockpitGetViewCameraOffsetX:
        case story::INS_CockpitGetViewCameraOffsetY:
        case story::INS_CockpitGetViewCameraOffsetZ:
            return story::nativeReturn(
                cockpit->viewCameraOffset[command - story::INS_CockpitGetViewCameraOffsetX]);

        case story::INS_CockpitGetViewAlpha:
        case story::INS_CockpitGetViewBeta:
        case story::INS_CockpitGetViewGamma:
            return story::nativeReturn(cockpit->viewRotation[command - story::INS_CockpitGetViewAlpha]);

        case story::INS_CockpitSetCurrentMissile:
            cockpit->currentMissile = integerArg(1);
            cockpit->missileValue1 = integerArg(2);
            cockpit->missileValue2 = integerArg(3);
            break;

        case story::INS_CockpitSetViewCameraOffset2:
            cockpit->viewCameraOffset2 = vectorArg();
            break;

        case story::INS_CockpitSetViewPointOffset:
            cockpit->viewPointOffset = vectorArg();
            break;

        case story::INS_CockpitSetViewPointOffset2:
            cockpit->viewPointOffset2 = vectorArg();
            break;

        case story::INS_CockpitSetViewDuration:
            cockpit->viewDuration = integerArg(1);
            cockpit->viewStartedAt = now;
            break;

        case story::INS_CockpitSetPosDuration:
            cockpit->positionDuration = integerArg(1);
            cockpit->positionStartedAt = now;
            break;

        case story::INS_CockpitSetViewAngle1:
            cockpit->viewAngle1 = vectorArg();
            break;

        case story::INS_CockpitSetViewAngle2:
            cockpit->viewAngle2 = vectorArg();
            break;

        case story::INS_CockpitSetPosAngle1:
            cockpit->positionAngle1 = vectorArg();
            break;

        case story::INS_CockpitSetPosAngle2:
            cockpit->positionAngle2 = vectorArg();
            break;

        case story::INS_CockpitSetFlags:
            cockpit->flags = integerArg(1);
            break;

        case story::INS_CockpitGetFlags:
            return story::nativeReturn(static_cast<Word>(cockpit->flags));

        case story::INS_CockpitGetViewPos:
            return array(cockpit->viewPosition);

        case story::INS_CockpitGetViewPointPos:
            return array(cockpit->viewPointPosition);

        case story::INS_CockpitSetRefViewPos:
            cockpit->referenceViewPosition = vectorArg();
            break;

        case story::INS_CockpitSetRefPos:
            cockpit->referencePosition = vectorArg();
            break;

        case story::INS_CockpitGetRefPos:
            return array(cockpit->referencePosition);

        case story::INS_CockpitGetRefViewPos:
            return array(cockpit->referenceViewPosition);

        case story::INS_CockpitSetCinematicLoopTime:
            cockpit->cinematicLoopTime = integerArg(1);
            break;

        case story::INS_CockpitNoDecay:
            cockpit->noDecay = integerArg(1) != 0;
            break;

        case story::INS_ShowTooltip:
            instruments.showTip(*cockpit, integerArg(1), stringArg(2), integerArg(3), integerArg(4),
                                integerArg(5));
            break;

        case story::INS_HideTooltip:
            if (!integerArg(1) || integerArg(1) == cockpit->tooltip.id) {
                instruments.hideTip(*cockpit);
            }
            break;

        case story::INS_IsTooltipVisible:
            return story::nativeReturn(cockpit->tooltip.active &&
                                       engine3d::sub(game.time.realTimeMs, cockpit->tooltip.visibleAt) >= 0);

        case story::INS_GetTooltipVisibleTime:
            return story::nativeReturn(cockpit->tooltip.active ? cockpit->tooltip.visibleAt : 0);

        default:
            break;
        }
    }
    return story::nativeReturn();
}
} // namespace x3fl::presentation
