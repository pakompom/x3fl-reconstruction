#include "engine3d/projection.hpp"
#include "game/profile.hpp"
#include "presentation/cockpit/cockpits_internal.hpp"
#include "sector/object_subtypes.hpp"
#include "system/native_sort.hpp"
#include "types/icon_ids.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace x3::presentation {
namespace {
using engine3d::fixedDiv;
using engine3d::fixedMul;
using engine3d::kFixedOne;
using engine3d::Word;
using sector::SectorObject;
using Node = engine3d::SceneInstance;

struct Viewport {
    Word cx{};
    Word cy{};
    Word width{};
    Word height{}; // half extents, relative to the viewport centre

    Viewport(const Node& cam, const video::Display& display) {
        auto& v = cam.viewport;
        cx = fixedMul(v[2] + v[3], display.width()) / 2;
        cy = fixedMul(v[0] + v[1], display.height()) / 2;
        width = fixedMul(v[3] - v[2], display.width()) / 2;
        height = fixedMul(v[1] - v[0], display.height()) / 2;
    }
};

int sidebarInset(const Node* sidebar) {
    return sidebar ? std::max(0, engine3d::add(sidebar->position.x, 12)) : 0;
}

const engine3d::AtlasIcon* atlasIcon(const engine3d::IconAtlas& atlas, int id) {
    auto it = std::ranges::find(atlas.icons, id, &engine3d::AtlasIcon::id);
    return it == atlas.icons.end() ? nullptr : &*it;
}
}

// IC_GetObjectByTargetOverlayIconPos and IC_GetMenuPosByTargetOverlayIconPos.
// Linux 0x08145b00, 0x08145e40 | Windows 0x0042bae0, 0x0042bd70
SectorObject* Cockpits::Impl::hitTarget(Cockpit& cockpit, int x, int y,
                                        std::optional<std::array<int, 5>>* menu) {
    if (menu) {
        menu->reset();
    }
    if (!cockpit.targetOverlay.scene) {
        return nullptr;
    }
    auto& o = *cockpit.targetOverlay.scene;
    auto* camera = game.data.graph.find(o.camera.id);
    if (!camera) {
        return nullptr;
    }
    Viewport v(*camera, game.video);
    int mx = x - v.cx;
    int my = y - v.cy;
    auto placeMenu = [&](int px, int py, bool vertical) {
        if (menu) {
            *menu = std::array{v.cx + px, v.cy + py, px < 0 ? 1 : -1, py < 0 ? 1 : -1, vertical ? 1 : 0};
        }
    };
    for (std::size_t i = 0; i < o.visible; ++i) {
        auto& m = o.markers[i];
        auto& body = m.bodies[0].visible ? m.bodies[0] : m.bodies[1];
        if (!body.visible || (menu && !m.bodies[0].visible)) {
            continue;
        }
        auto* instance = game.data.graph.find(bodies.ensure(body).id);
        if (!instance) {
            continue;
        }
        auto px = instance->position.x;
        auto py = instance->position.y;
        if (std::abs(std::int64_t(mx) - px) < fixedMul(instance->size, instance->scale.x) &&
            std::abs(std::int64_t(my) - py) < fixedMul(instance->size, instance->scale.y / 2)) {
            if (menu) {
                placeMenu(px, py,
                          fixedDiv(std::abs(px), game.video.width()) <
                              fixedDiv(std::abs(py), game.video.height()));
            }
            return game.world.find(m.object.id);
        }
    }
    auto* icon = menu ? atlasIcon(game.data.rendering.icons[0], types::ICON_CTX_FOLLOW) : nullptr;
    int small = icon ? std::max(icon->width, icon->height) : 21;
    SectorObject* chosen = nullptr;
    int narrowest = INT32_MAX;
    for (std::size_t i = 0; i < o.visible; ++i) {
        auto& m = o.markers[i];
        if (!m.decorations[0].visible) {
            continue;
        }
        auto corner = [&](int index) { return game.data.graph.find(bodies.ensure(m.decorations[index]).id); };
        auto* tl = corner(0);
        auto* tr = corner(1);
        auto* br = corner(2);
        if (!tl || !tr || !br) {
            continue;
        }
        int left = tl->position.x;
        int right = tr->position.x;
        int top = tl->position.y;
        int bottom = br->position.y;
        if (mx < left || mx > right || my < top || my > bottom || right - left >= narrowest) {
            continue;
        }
        narrowest = right - left;
        chosen = game.world.find(m.object.id);
        placeMenu(narrowest <= small ? (right + left) / 2 : mx, narrowest <= small ? (top + bottom) / 2 : my,
                  false);
    }
    return chosen;
}

// IC_TargetOverlayTrackPrevNext and IC_SelectOverlayTrackingTarget.
// Linux 0x08145ab0, 0x08145660 | Windows 0x00424820, 0x0042b6d0
void Cockpits::Impl::trackNext(Cockpit& cockpit, int direction, int filter) {
    auto* player = game.world.find(cockpit.cockpitReference.id);
    if (cockpit.monitorNumber || !cockpit.targetOverlay.scene || !player || !(cockpit.viewMode & 3)) {
        return;
    }
    const auto& overlay = *cockpit.targetOverlay.scene;
    int count = static_cast<int>(overlay.visible);
    int current = 0;
    if (!count) {
        return;
    }
    for (; current < count; ++current) {
        if (overlay.markers[current].object.id == cockpit.trackedObject.id) {
            break;
        }
    }
    SectorObject* chosen = nullptr;
    if (current < count) {
        // TC 0x0042ade0 and AP 0x00429650 only filter enemies (1) and player property (2).
        // FL 0x0042b6d0 separates incoming fire from the ordinary enemy cycle.
        const bool fl = gameEdition() == GameEdition::FL;
        const bool enemies = filter == 1 || (fl && (filter == 4 || filter == 5));
        auto step = direction > 0 ? 1 : -1;
        for (int pos = (current + count + step) % count; pos != current; pos = (pos + count + step) % count) {
            auto& m = overlay.markers[pos];
            auto* object = game.world.find(m.object.id);
            if (!m.draw || !object || (filter == 2 && object->group != 10)) {
                continue;
            }
            if (enemies && !sector::isEnemy(*player, object)) {
                continue;
            }
            if (fl && enemies) {
                // ORIGINAL_BEHAVIOR: Only armed non-missile objects check their target before being selected by the incoming-fire filters.
                if (object->type == MainType::Missile || !(object->flags & 0x1000000)) {
                    if (filter == 4) {
                        continue;
                    }
                } else if (filter == 1 || !object->missileTarget ||
                           sector::isEnemy(*player, object->missileTarget)) {
                    continue;
                }
            }
            chosen = object;
            break;
        }
    }
    if (!chosen) {
        // ORIGINAL_BEHAVIOR: Filters 4 and 5 lose their hostility and target checks in the
        // nearest-marker fallback, so even a friendly can become the new lock.
        int nearest = INT32_MAX;
        for (std::size_t i = 0; i < overlay.visible; ++i) {
            auto& m = overlay.markers[i];
            auto* object = game.world.find(m.object.id);
            if (!m.draw || !object || m.distance >= nearest || (filter == 2 && object->group != 10) ||
                (filter == 1 && !sector::isEnemy(*player, object))) {
                continue;
            }
            chosen = object;
            nearest = m.distance;
        }
    }
    if (chosen && chosen->id != cockpit.trackedObject.id) {
        targeting.setTracking(cockpit, TrackingMode::Locked, chosen, game.time.gameTimeMs);
    }
}

// O_ShipFireLasers and O_UpdateTurretAimAndModels read the active cockpit directly.
// Linux 0x080fff80, 0x081037d0 | Windows 0x0044e310, 0x00450800
std::optional<sector::CockpitFiringView> Cockpits::Impl::firingView() {
    auto* cockpit = find(owner.manager.activeCockpitId);
    if (!cockpit) {
        return {};
    }
    auto& display = game.video;
    sector::CockpitFiringView view;
    view.reference = game.world.find(cockpit->cockpitReference.id);
    view.tracked = game.world.find(cockpit->trackedObject.id);
    view.cockpit = cockpit->cockpitNumber;
    view.viewMode = cockpit->viewMode;
    view.viewAngles = {cockpit->viewRotation[0], cockpit->viewRotation[1], cockpit->viewRotation[2]};
    for (int r = 0; r < 3; ++r) {
        std::copy_n(cockpit->viewRotationMatrix[r].begin(), 3, view.viewRotation.rows[r].begin());
    }
    int x = display.input.x;
    int y = display.input.y;
    if (auto* cam = game.data.graph.find(cockpit->camera.id)) {
        Viewport v(*cam, display);
        view.cursorWithinTolerance = [cockpit, x, y, v] {
            return Targeting::withinAimTolerance(*cockpit, x, y, v.cx, v.cy);
        };
    }
    view.objectUnderCursor = [this, cockpit, x, y] { return hitTarget(*cockpit, x, y); };
    if (auto* cam = game.data.graph.find(cockpit->sectorCamera.id)) {
        engine3d::ProjectionViewport viewport{display.width(), display.height(), display.scaleX,
                                              display.scaleY};
        view.unproject = [cam, viewport, x, y](int d) {
            return engine3d::unprojectCameraPoint(*cam, viewport, x, y, d);
        };
    }
    view.setTurretView = [cockpit](int yaw, int pitch) {
        cockpit->targetViewRotation = {yaw, pitch, 0};
        if (cockpit->viewLocked) {
            cockpit->viewRotation = cockpit->targetViewRotation;
        }
        cockpit->viewLocked = false;
    };
    return view;
}

namespace {
// Indices into the consecutive SG_TRACKER_NUM_* limits in Globals.
enum class TrackerClass : int {
    Hidden = -1,
    Ship = 0,
    PlayerShip,
    EnemyShip,
    HugeShip,
    HugePlayerShip,
    HugeEnemyShip,
    Station,
    Mine,
    Beacon,
    Container,
    IncomingMissile,
    Civilian,
    Gate,
    Asteroid,
    Other
};

TrackerClass markerClass(const SectorObject& object, const SectorObject& observer,
                         const types::ObjectDatabase& definitions) {
    using enum TrackerClass;
    switch (object.type) {
    case MainType::Dock:
        return Station;
    case MainType::Factory:
        return object.factoryHub ? Hidden : Station;

    case MainType::Ship:
        if (sector::isMineShipSubtype(object.subtype)) {
            return Mine;
        }
        if (object.subtype == sector::SS_SH_BEACON || object.subtype == sector::SS_SH_JUMP_BEACON ||
            (object.subtype == sector::SS_SH_RELAY_BEACON && gameEdition() == GameEdition::FL)) {
            return Beacon;
        }
        if (object.group == 10) {
            return sector::isCapitalShip(object, definitions) ? HugePlayerShip : PlayerShip;
        }
        if (sector::isEnemy(observer, &object)) {
            return sector::isCapitalShip(object, definitions) ? HugeEnemyShip : EnemyShip;
        }
        if (object.flags2 & SectorObject::CivilianShip) {
            return Civilian;
        }
        return sector::isCapitalShip(object, definitions) ? HugeShip : Ship;

    case MainType::Laser:
    case MainType::Shield:
    case MainType::Energy:
    case MainType::Natural:
    case MainType::Bio:
    case MainType::Food:
    case MainType::Minerals:
    case MainType::Tech:
        return Container;
    case MainType::Missile:
        return (object.flags & SectorObject::LaunchedMissile)
                   ? (object.missileTarget == &observer ? IncomingMissile : Hidden)
                   : Container;
    case MainType::WarpGate:
        return Gate;
    case MainType::Asteroid:
        return Asteroid;
    default:
        return Other;
    }
}

engine3d::Vec3 overlayAnchor(const SectorObject& object, int distance) {
    auto p = object.instance->cameraPosition;
    if (!object.originalInstance || object.originalInstance == object.instance ||
        distance >= std::int64_t(object.radius) * 3) {
        return p;
    }
    auto center = object.originalInstance->cameraPosition;
    if (distance <= object.radius) {
        return center;
    }
    auto axis = [&](int a, int b) {
        if (!object.radius) {
            return (a + b) / 2;
        }
        return (a + b) / 2 + engine3d::mulDiv(a - b, distance - 2 * object.radius, 2 * object.radius);
    };
    return {axis(p.x, center.x), axis(p.y, center.y), axis(p.z, center.z)};
}
}

// IC_HideOverlayMarker. Linux 0x081432d0 | Windows 0x004295c0
void Cockpits::Impl::hideMarker(OverlayMarker& m) {
    for (auto& body : m.bodies) {
        bodies.hide(body);
    }
    for (auto& body : m.decorations) {
        bodies.hide(body);
    }
}

// IC_ClearOverlayScene. Linux 0x0814fdf0 | Windows in IC_UpdateTargetOverlayScene 0x0042c240
void Cockpits::Impl::clearOverlay(Cockpit& cockpit) {
    if (!cockpit.targetOverlay.scene) {
        return;
    }
    for (std::size_t i = 0; i < cockpit.targetOverlay.scene->visible; ++i) {
        hideMarker(cockpit.targetOverlay.scene->markers[i]);
    }
    cockpit.targetOverlay.scene->visible = 0;
}

// IC_UpdateTargetOverlayScene, IC_CreateTargetOverlayScene, IC_BuildTargetOverlayScene.
// Linux 0x081463d0, 0x08143420, 0x08143720 | Windows 0x0042c240, 0x00429780, 0x00429a40
void Cockpits::Impl::updateOverlay(Cockpit& cockpit) {
    auto& graph = game.data.graph;
    auto* observer = game.world.find(cockpit.cockpitReference.id);
    if (!cockpit.targetOverlay.enabled || !observer || !observer->parent ||
        observer->parent->type != MainType::Space || observer->type != MainType::Ship) {
        clearOverlay(cockpit);
        return;
    }
    if (cockpit.monitorNumber) {
        return;
    }
    if (!cockpit.targetOverlay.scene) {
        auto& overlay = cockpit.targetOverlay.scene.emplace();
        if (auto* s = graph.createScene()) {
            overlay.scene = {s->id};
            s->systemScale = 0.01f;
            s->flags |= 8;
            s->name = "Cockpit Target Overlay Scene";
            if (auto* cam = graph.createCamera(*s)) {
                overlay.camera = {cam->id};
                cam->priority = 30;
                cam->name.overwrite({});
            }
        }
    }
    auto& o = *cockpit.targetOverlay.scene;
    auto* space = game.world.find(cockpit.space.id);
    if (!(cockpit.viewMode & 3) || (space && (space->flags2 & 0x8000))) {
        clearOverlay(cockpit);
        return;
    }
    auto* camera = graph.find(o.camera.id);
    auto* scene = graph.findScene(o.scene.id);
    if (!camera || !scene) {
        return;
    }
    if (auto* base = graph.findScene(cockpit.scene.id)) {
        if (auto* cam = graph.find(cockpit.camera.id)) {
            camera->aspectX = cam->aspectX;
            camera->aspectY = cam->aspectY;
            if (cam->viewport != camera->viewport) {
                const auto& v = cam->viewport;
                graph.setViewportRect(*camera, v[2], v[3], v[0], v[1]);
                graph.detach(*camera);
                graph.attach(*camera, *scene);
            }
            camera->focus = cam->focus;
            if ((base->flags & 1) != (scene->flags & 1)) {
                graph.setActive(*scene, base->flags & 1);
            }
        }
    }
    Viewport v(*camera, game.video);
    if (v.width < 21 || v.height < 21) {
        clearOverlay(cockpit);
        return;
    }
    auto* view = graph.find(cockpit.sectorCamera.id);
    bool explicitAspect = camera->aspectX > 0 && camera->aspectY > 0;
    float sx = float(explicitAspect ? camera->aspectX : game.video.scaleX) / kFixedOne;
    float sy = float(explicitAspect ? camera->aspectY : game.video.scaleY) / kFixedOne;
    if (sx <= 0 || sy <= 0) {
        clearOverlay(cockpit);
        return;
    }
    float focus =
        cockpit.cameraFocus == 16384
            ? 1.f
            : float(1. / std::tan(float(cockpit.cameraFocus) / kFixedOne * std::numbers::pi_v<float>));
    constexpr std::array<int, 15> kDefaults{10, 16, 8, 10, 10, 8, 8, 4, 2, 2, 2, 2, 16, 3, 3};
    if (!overlayLimits) {
        auto& limits = overlayLimits.emplace();
        for (std::size_t i = 0; i < kDefaults.size(); ++i) {
            limits[i] =
                game.data.objects.global(types::SG_TRACKER_NUM_SHIP + static_cast<int>(i), kDefaults[i]);
        }
    }
    auto* sidebar = graph.find(owner.manager.displayInstance.id);
    int sideWidth = sidebarInset(sidebar);
    std::array<int, 15> counts{};
    std::size_t count = 0;
    for (auto contact : cockpit.contacts) {
        auto* target = game.world.find(contact.object.id);
        if (!target || target == observer || !target->instance) {
            continue;
        }
        if (target->originalInstance && view) {
            target->originalInstance->cameraPosition = engine3d::transformByRows(
                target->originalInstance->worldPosition - view->position, view->rotation);
        }
        int group = static_cast<int>(markerClass(*target, *observer, game.data.objects));
        bool missionTarget = target->id == cockpit.scanTarget.id;
        if (group < 0 || (counts[group] >= (*overlayLimits)[group] &&
                          target->id != cockpit.trackedObject.id && !missionTarget)) {
            continue;
        }
        ++counts[group];
        if (count == o.markers.size()) {
            // IC_InitOverlayMarker. Linux 0x08143180 | Windows 0x004294d0
            auto& m = o.markers.emplace_back();
            for (auto& b : m.bodies) {
                if (auto* instance = graph.find(bodies.ensure(b).id)) {
                    instance->flags2 |= 0x600;
                }
            }
            for (auto& b : m.decorations) {
                if (auto* instance = graph.find(bodies.ensure(b).id)) {
                    instance->flags2 |= 0x600;
                }
            }
        }
        auto& m = o.markers[count++];
        m.object = {target->id};
        m.distance = contact.distance;
        // ORIGINAL_BEHAVIOR: An over-limit tracked object still renders. The flag controls
        // eligibility for target cycling, which only mission targets retain above the limit.
        m.draw = missionTarget || counts[group] <= (*overlayLimits)[group];
        if ((target->flags2 & SectorObject::HitByWeaponThisFrame) && !target->hudFlashRemaining) {
            target->hudFlashRemaining = 1000;
        } else if (target->hudFlashRemaining > 0) {
            target->hudFlashRemaining = std::max(0, target->hudFlashRemaining - game.time.frameDeltaMs);
        }
        auto pos = overlayAnchor(*target, contact.distance);
        m.projectedX = m.projectedY = 100.f;
        if (pos.z > 100) {
            m.projectedX = pos.x * focus / pos.z;
            m.projectedY = -float(pos.y) * focus / pos.z;
        }
        auto dir = (std::abs(std::int64_t(pos.x)) > 99 || std::abs(std::int64_t(pos.y)) > 99)
                       ? engine3d::normalize({pos.x, pos.y, 0})
                       : engine3d::Vec3{0, kFixedOne, 0};
        int w = v.width - 21;
        int h = v.height - 21;
        float aspectX = sx;
        if (dir.x < 0 && sidebar &&
            (std::abs(m.projectedX) > .9f * sx || std::abs(m.projectedY) > .9f * sy)) {
            aspectX = w > 0 ? float(w - sideWidth) / w * sx : sx;
            w -= sideWidth;
        }
        w = std::max(0, w);
        if (aspectX * std::abs(dir.y) <= sy * std::abs(dir.x) && dir.x) {
            m.x = dir.x > 0 ? w : -w;
            m.y = std::clamp(-engine3d::mulDiv(dir.y, w, std::abs(dir.x)), -h, h);
        } else {
            m.x = dir.y ? std::clamp(engine3d::mulDiv(dir.x, h, std::abs(dir.y)), -w, w) : 0;
            m.y = dir.y > 0 ? -h : h;
        }
        // ORIGINAL_BEHAVIOR: IC_CompareOverlayMarkerDepth sorts the bearing around the screen, including offscreen targets.
        m.angle = std::atan2(float(m.y), float(m.x));
    }
    for (std::size_t i = count; i < o.visible; ++i) {
        hideMarker(o.markers[i]);
    }
    o.visible = count;
    // Target cycling follows the CRT order even when several markers share a bearing.
    // Windows TC 0x00429ed7, AP 0x00428747, FL 0x0042a4bd.
    system::nativeSort(std::span(o.markers).first(count), [](const auto& a, const auto& b) {
        return (a.angle > b.angle) - (a.angle < b.angle);
    });
    for (std::size_t i = 0; i < count; ++i) {
        renderMarker(cockpit, o.markers[i], i + 1, v.width, v.height, sx, sy, focus);
    }
}

// IC_BuildTargetOverlayScene and IC_SetOverlayMarkerIcons.
// Linux 0x08143720, 0x08143380 | Windows 0x00429a40, 0x00429630
void Cockpits::Impl::renderMarker(Cockpit& cockpit, OverlayMarker& marker, std::size_t order, int halfW,
                                  int halfH, float sx, float sy, float focus) {
    auto& graph = game.data.graph;
    auto* target = game.world.find(marker.object.id);
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    if (!target || !ship) {
        hideMarker(marker);
        return;
    }
    const bool tracked = cockpit.trackedObject.id == target->id;
    const bool missionTarget = cockpit.scanTarget.id == target->id;
    const bool hostile = sector::isEnemy(*ship, target);
    const bool owned = target->group == 10;
    const bool station = target->type == MainType::Dock || target->type == MainType::Factory;
    auto scene = cockpit.targetOverlay.scene->scene;
    int layer = tracked ? 0 : 120 * static_cast<int>(order);
    int alpha = 0;
    if (!tracked && !missionTarget && !station && marker.distance > 10000000) {
        alpha = marker.distance > 19999999
                    ? 80
                    : 167 + engine3d::mulDiv(-175, marker.distance - 15000000, 10000000);
    }
    auto* sidebar = graph.find(owner.manager.displayInstance.id);
    int edgeW = halfW - 21 - (marker.x < 0 ? sidebarInset(sidebar) : 0);
    int edgeH = halfH - 21;
    auto mx = std::abs(marker.x);
    auto my = std::abs(marker.y);
    if (mx >= edgeW - 18 && my >= edgeH - 18) {
        auto angle = std::atan2(double(my - edgeH + 19), double(mx - edgeW + 19));
        marker.x = int((edgeW - 19 + 19 * std::cos(angle)) * (marker.x <= 0 ? -1 : 1));
        marker.y = int((edgeH - 19 + 19 * std::sin(angle)) * (marker.y <= 0 ? -1 : 1));
    }
    int icon = icons.sectorObjectIcon(game.data.objects, target->type, target->subtype, target->flags,
                                      hostile, owned, target->flags2 & SectorObject::CivilianShip);
    int jitterX = 0;
    int jitterY = 0;
    int flash = target->hudFlashRemaining;
    if (flash > 0) {
        jitterX = game.data.random.X_LongRandom(3) - 1;
        jitterY = game.data.random.X_LongRandom(3) - 1;
    }
    int style = missionTarget ? 3 : (flash % 300 > 150 ? !hostile : hostile ? 1 : owned ? 2 : 0);
    int variant = (station ? 2 : 0) + (tracked ? 1 : 0);
    auto place = [&](InstrumentBody& b, int x, int y, int z) {
        if (auto* node = graph.find(b.instance.id)) {
            node->position = {x, y, z};
            node->alphaOverride = alpha;
        }
    };
    auto show = [&](InstrumentBody& b, int id, int x, int y, int z, int atlas = 0) {
        if (id < 0) {
            bodies.hide(b);
            return;
        }
        bodies.showIcon(b, atlas == 2 ? models.blackPearl : models.gui, atlas, id, scene);
        place(b, x, y, z);
    };
    auto bar = [&](InstrumentBody& b, int width, int x, int y, int z, bool hull) {
        auto& combat = game.world.combat;
        auto [ax, ay] = statusBarAtlasCoordinates(hull ? target->hull : combat.shield(*target),
                                                  hull ? combat.maxHull(*target) : combat.maxShield(*target),
                                                  width, hull ? 4 : 0);
        bodies.show(b, models.gui, -1, scene);
        place(b, x, y, z);
        if (auto* instance = graph.find(b.instance.id)) {
            graph.setAtlasRect(*instance, 0, ax, ay, width, 2);
        }
    };
    auto& gui = game.data.rendering.icons[0];
    if (std::abs(marker.projectedX) > .9f * sx || std::abs(marker.projectedY) > .9f * sy) {
        constexpr int kPanel[4][4]{
            {346, 382, 528, 564}, {347, 383, 529, 565}, {348, 384, 530, 566}, {349, 385, 531, 567}};
        int id = kPanel[style][variant];
        show(marker.bodies[0], missionTarget || tracked || (variant == 2 && style != 0) ? id : -1,
             marker.x + jitterX, marker.y + jitterY, layer + 100);
        show(marker.bodies[1], icon, marker.x, marker.y, layer + 90);
        auto* entry = atlasIcon(gui, id);
        if ((tracked || (target->type == MainType::Ship && (hostile || missionTarget || owned))) && entry) {
            int width = entry->width - (tracked ? 10 : 7);
            for (int i = 0; i < 2; ++i) {
                bar(marker.bodies[i + 2], width, marker.x + jitterX,
                    marker.y + jitterY - entry->height / 2 + 2 * i - 1, layer + 70, i != 0);
            }
        } else {
            bodies.hide(marker.bodies[2]);
            bodies.hide(marker.bodies[3]);
        }
        for (auto& b : marker.decorations) {
            bodies.hide(b);
        }
        return;
    }
    auto* reference = target->originalInstance ? target->originalInstance : target->instance;
    int radius = engine3d::mulDiv(int(focus * (halfW / sx)), target->radius, reference->cameraPosition.z);
    int maximum = std::clamp(int((halfW / sx) * .14f), 60, 120);
    radius = std::min(radius, maximum);
    if (radius < 40) {
        radius = std::max(10, 10 + engine3d::mulDiv(30, radius, 40));
    }
    int x = int(halfW * marker.projectedX / sx);
    int y = int(halfH * marker.projectedY / sy);
    auto& decor = marker.decorations;
    int dx = x + jitterX;
    int dy = y + jitterY;
    constexpr std::array<int, 4> kCornerX{-1, 1, 1, -1};
    constexpr std::array<int, 4> kCornerY{-1, -1, 1, 1};
    constexpr std::array<int, 4> kCornerIcon{350, 351, 355, 354};
    constexpr int kVariantOffset[]{0, 2, 182, 184};
    for (int i = 0; i < 4; ++i) {
        show(decor[i], kCornerIcon[i] + 8 * style + kVariantOffset[variant], dx + kCornerX[i] * radius,
             dy + kCornerY[i] * radius, layer + (tracked ? 30 : 60));
    }
    bool bars = tracked || missionTarget || (target->type == MainType::Ship && (hostile || owned));
    if (bars) {
        for (int i = 0; i < 2; ++i) {
            bar(decor[5 + i], 2 * radius + 7, dx, dy - radius - 9 + 3 * i, layer + (tracked ? 10 : 40),
                i != 0);
        }
    } else {
        bodies.hide(decor[5]);
        bodies.hide(decor[6]);
    }
    if (station) {
        bodies.hide(decor[4]);
    } else {
        auto* entry = atlasIcon(gui, icon);
        show(decor[4], icon, x - radius, y - radius - (entry ? entry->height / 2 : 10) - (bars ? 9 : 3),
             layer + (tracked ? 20 : 50));
    }
    auto offer =
        std::ranges::find_if(cockpit.missionOffers, [&](auto& m) { return m.object.id == target->id; });
    if (offer != cockpit.missionOffers.end() && offer->icon != -1) {
        int id = offer->icon + 84;
        auto* entry = atlasIcon(game.data.rendering.icons[2], id);
        bool small = entry && radius < entry->width;
        if (small) {
            id += 5;
            entry = atlasIcon(game.data.rendering.icons[2], id);
        }
        show(decor[7], id, std::max(x, x + radius - (entry ? entry->width / 2 : 10)),
             y - radius - (entry ? entry->height / 2 : 10) - (bars ? 9 : 3) - (small ? 3 : 0),
             layer + (tracked ? 20 : 50), 2);
    } else {
        bodies.hide(decor[7]);
    }
    for (auto& b : marker.bodies) {
        bodies.hide(b);
    }
}
} // namespace x3::presentation
