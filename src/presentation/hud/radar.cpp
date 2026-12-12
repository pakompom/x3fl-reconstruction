#include "presentation/cockpit/cockpits_internal.hpp"
#include "sector/object_subtypes.hpp"
#include "types/icon_ids.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace x3fl::presentation {
namespace {
using engine3d::fixedDiv;
using engine3d::fixedMul;
using engine3d::kFixedOne;
using sector::SectorObject;

constexpr std::array<int, 5> kRings{5000, 50000, 500000, 5000000, 50000000};
constexpr std::array<unsigned, 5> kRingColors{0xbbbbbb, 0x999999, 0x777777, 0x555555, 0x333333};

bool freightOrCelestial(MainType type) {
    return type == MainType::Planet || type == MainType::Laser || type == MainType::Shield ||
           (type >= MainType::Energy && type <= MainType::Asteroid);
}

// IC_DrawNavMap and INS_BuildRadar use parallel palettes, with alpha set only on the radar palette.
struct ContactColor {
    bool hostile;
    unsigned rgb;
};

ContactColor contactColor(const SectorObject& object, const SectorObject& observer, bool selected,
                          bool radar) {
    if (object.type == MainType::Ship && object.flight.courseStage) {
        return {false, 0xffff00};
    }
    if ((object.type == MainType::Missile || (radar && object.type == MainType::Ship)) &&
        (object.flags & 0x1000000)) {
        return {true, 0xff44ff};
    }
    if (freightOrCelestial(object.type) || object.type == MainType::Missile) {
        return {false, selected ? 0x4444ffu : 0x3333aau};
    }
    if (object.type == MainType::WarpGate || object.type == MainType::Special) {
        if (object.type == MainType::Special && object.specialMapColorMode == 2) {
            return {false, selected ? 0xff4444u : 0xaa3333u};
        }
        if (object.type != MainType::Special || object.specialMapColorMode != 1) {
            return {false, selected ? 0xffffffu : 0xffff00u};
        }
    } else if (sector::isEnemy(observer, &object)) {
        return {true, selected ? 0xff4444u : 0xaa3333u};
    }
    return {false, selected ? 0x44ff99u : 0x33aa55u};
}

void rangeRings(video::TextureCanvas& canvas, int texture, int w, int h, int range, bool radar) {
    auto draw = [&](int distance, unsigned color) {
        int fraction = fixedDiv(distance, range);
        if (fraction > 3276 && fraction < (radar ? 2 * kFixedOne : kFixedOne)) {
            drawRadarLine(canvas, texture, w, h, fraction, color | (radar ? 0xff000000u : 0));
        }
    };
    for (std::size_t i = 0; i < kRings.size(); ++i) {
        draw(kRings[i], kRingColors[i]);
    }
    if (radar) {
        draw(30000, 0xffffff);
        draw(200000, 0xff8888);
    }
}
}

// ID_DrawGObjectSymbol2. Linux 0x081358e0 | Windows 0x0041e7e0
void Cockpits::Impl::drawSymbol(int texture, MainType type, int subtype, int x, int baseY, int y,
                                unsigned flags) {
    auto size = game.raster.openBitmap(texture);
    if (!size) {
        return;
    }
    auto& atlas = game.data.rendering.icons[0];
    auto icon = [&](int id) -> const engine3d::AtlasIcon* {
        auto it = std::ranges::find(atlas.icons, id, &engine3d::AtlasIcon::id);
        return it == atlas.icons.end() ? nullptr : &*it;
    };
    int sheet = game.data.rendering.B3D_GetTextureID("effects/menugfx/gui_master");
    auto center = [&](const engine3d::AtlasIcon* entry, int cy) {
        if (entry) {
            game.raster.B3D_TexBltBlock(sheet, texture, entry->x, entry->y, x - entry->width / 2,
                                        cy - entry->height / 2, entry->width, entry->height, -1, 1, true);
        }
    };
    const bool enemy = flags & IconFlag::Enemy;
    const bool owned = flags & IconFlag::Owned;
    if ((flags & IconFlag::RadarStem) && x >= 0 && x < size->width) {
        int first = baseY < y + 6 ? baseY : y + 6;
        int end = baseY < y + 6 ? y - 4 : baseY + 1;
        first = std::max(0, first);
        end = std::min(end, size->height);
        if (first < end) {
            auto* stem = icon(enemy   ? types::ICON_RADAR_LINE_RED_CENTER
                              : owned ? types::ICON_RADAR_LINE_GREEN_CENTER
                                      : types::ICON_RADAR_LINE_BLUE_CENTER);
            auto* tip = icon(enemy   ? types::ICON_RADAR_BASE_RED
                             : owned ? types::ICON_RADAR_BASE_GREEN
                                     : types::ICON_RADAR_BASE_BLUE);
            if (!stem || !tip || stem->height <= 0) {
                return;
            }
            for (int top = first; top < end; top += stem->height) {
                game.raster.B3D_TexBltBlock(sheet, texture, stem->x, stem->y, x - stem->width / 2, top,
                                            stem->width, std::min(stem->height, end - top), -1, 1, true);
            }
            center(tip, baseY);
        }
    }
    if (!(flags & IconFlag::SpecialStation) && (type == MainType::Dock || type == MainType::Factory)) {
        const bool flash = owned && !(flags & IconFlag::BlinkOff);
        if (enemy || (flash && (flags & IconFlag::FlashRed))) {
            center(icon(types::ICON_TRECT_ST_RED2), y);
        } else if (flash && (flags & IconFlag::FlashBlue)) {
            center(icon(types::ICON_TRECT_ST_BLUE2), y);
        } else if (owned) {
            center(icon(types::ICON_TRECT_ST_GREEN2), y);
        }
    }
    center(icon(icons.objectIcon(game.data.objects, type, subtype, flags)), y);
}

// ID_DrawSectorObjectSymbol. Linux 0x081356b0 | Windows 0x0041e640
void Cockpits::Impl::drawObjectSymbol(const SectorObject& object, int texture, int x, int baseY, int y,
                                      bool enemy, bool tracked, bool radar) {
    unsigned flags = (enemy ? IconFlag::Enemy : 0) | (tracked ? IconFlag::Tracked : 0);
    if (object.flags & 0x8000) {
        flags |= IconFlag::FlashBlue;
    }
    if (object.flags & 0x4000000) {
        flags |= IconFlag::FlashRed;
    }
    if (object.flags & 8) {
        flags |= 4;
    }
    if (object.flags2 & 0x1000) {
        flags |= 0x4000;
    }
    if (object.flags2 & SectorObject::CivilianShip) {
        flags |= IconFlag::CivilianShip;
    }
    if (object.flags2 & 0x2000) {
        flags |= 0x8000;
    }
    if (object.group == 10) {
        flags |= IconFlag::Owned;
        auto* active = find(owner.manager.activeCockpitId);
        if (!(object.flags & SectorObject::PlayerObject) && active && active->reference.id == object.id) {
            flags |= IconFlag::CockpitReference;
        }
    }
    if (game.time.realTimeMs % 2000 >= 1001) {
        flags |= IconFlag::BlinkOff;
    }
    if (radar) {
        flags |= IconFlag::RadarStem | IconFlag::SpecialStation;
    }
    if ((object.type == MainType::Missile ||
         (object.type == MainType::Ship && sector::isMineShipSubtype(object.subtype))) &&
        (object.flags & 0x1000000)) {
        flags |= IconFlag::LaunchedMissile;
    }
    drawSymbol(texture, object.type, object.subtype, std::int16_t(x), std::int16_t(baseY), std::int16_t(y),
               flags);
}

// ID_DrawObjectSymbol3D. Linux 0x08135dd0 | Windows 0x0041ec10
void Cockpits::Impl::drawShipOutline(const SectorObject& object, int texture, int x, int y, unsigned color,
                                     int angle) {
    if (!object.instance) {
        return;
    }
    constexpr engine3d::Vec3 kWire[]{
        {0, 0, kFixedOne}, {0, 13107, -52428}, {26214, 0, -52428}, {0, -13107, -52428}, {-26214, 0, -52428}};
    engine3d::Basis rotation;
    engine3d::fromEuler(rotation, {0, -std::int16_t(angle), 0});
    std::array<std::pair<int, int>, 5> points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        auto p = engine3d::transformByColumns(
            engine3d::transformByColumns(kWire[i], object.instance->worldRotation), rotation);
        points[i] = {x + fixedMul(p.x, 10), y - fixedMul(p.z, 10)};
    }
    auto line = [&](int a, int b) {
        game.raster.B3D_TexLine(texture, points[a].first, points[a].second, points[b].first, points[b].second,
                                color);
    };
    for (int i = 1; i <= 4; ++i) {
        line(0, i);
    }
    for (int i = 1; i <= 4; ++i) {
        line(i, i % 4 + 1);
    }
}

// IC_DrawNavMap. Linux 0x0813f190 | Windows 0x00426210
void Cockpits::Impl::drawNavMap(Cockpit& cockpit, int texture, SectorObject* observer) {
    if (!texture) {
        return;
    }
    auto size = game.raster.openBitmap(texture);
    if (!size) {
        return;
    }
    const int range = fixedMul(10000000, 72089);
    const int cx = size->width / 2;
    const int cy = size->height / 2;
    game.raster.B3D_TexRectStretch(158, texture, 0, 0, 128, 128, 0, 0, 256, 256);
    rangeRings(game.raster, texture, size->width - 1, size->height - 1, range, false);
    game.raster.pixel(texture, cx, cy, 0xffffff);
    game.raster.pixel(texture, cx + 1, cy, 0xffffff);
    if (!observer || !observer->parent || observer->parent->type != MainType::Space) {
        return;
    }
    for (const auto& list : observer->parent->children) {
        for (auto* object : list) {
            if (!object->instance || (object->flags & 0x11) || (object->flags2 & 0x20000000)) {
                continue;
            }
            auto pos = object->instance->worldPosition;
            if (std::abs(std::int64_t(pos.x)) >= range || std::abs(std::int64_t(pos.z)) >= range) {
                continue;
            }
            int px = cx + fixedMul(fixedDiv(pos.x, range), cx);
            int py = cy - fixedMul(fixedDiv(pos.z, range), cy);
            bool tracked = cockpit.trackedObject.id == object->id;
            auto color = contactColor(*object, *observer, tracked, false);
            if (object == observer) {
                drawShipOutline(
                    *object, texture, px, py,
                    object->type == MainType::Ship && !object->flight.courseStage ? 0xffffff : color.rgb, 0);
            } else {
                drawObjectSymbol(*object, texture, px, 0, py, color.hostile, tracked, false);
            }
        }
    }
}

// INS_BuildRadar. Linux 0x0813dd70 | Windows 0x00425130
void Cockpits::Impl::buildRadar(Cockpit& cockpit, int texture, SectorObject& observer) {
    if (!game.raster.TC_GetTextureEBM(texture, true) || !cockpit.radarRange) {
        return;
    }
    // ORIGINAL_BEHAVIOR: The output rectangle is sized from texture 66 even if drawing into a different texture.
    auto size = game.raster.openBitmap(66);
    if (!size) {
        return;
    }
    int cx = (size->width - 1) / 2;
    int cy = (size->height - 1) / 2;
    game.raster.fill(texture, 0, 0, size->width, size->height, 0);
    rangeRings(game.raster, texture, size->width - 2, size->height - 2, cockpit.radarRange, true);
    game.raster.pixel(texture, cx, cy, 0xffffffff);
    auto* space = observer.parent;
    if (space && (space->type == MainType::Dock || space->type == MainType::Factory)) {
        space = space->parent;
    }
    if (!space || space->type != MainType::Space || !observer.instance) {
        return;
    }
    if (cockpit.radarTrackedObject.id != cockpit.trackedObject.id) {
        cockpit.radarTrackedObject = cockpit.trackedObject;
        if (cockpit.radarTrackedObject.id) {
            cockpit.radarBlinksRemaining = 3;
            cockpit.nextRadarBlink = engine3d::add(game.time.realTimeMs, 1000);
        }
    }
    while (cockpit.radarBlinksRemaining && engine3d::sub(game.time.realTimeMs, cockpit.nextRadarBlink) >= 0) {
        --cockpit.radarBlinksRemaining;
        cockpit.nextRadarBlink = engine3d::add(cockpit.nextRadarBlink, 1000);
    }
    auto relative = [&](const SectorObject& object) {
        return (cockpit.viewMode & 4)
                   ? engine3d::transformByRows(object.instance->position - observer.instance->worldPosition,
                                               observer.instance->worldRotation)
                   : object.instance->cameraPosition;
    };
    const int range = cockpit.radarRange;
    const int depthRange = fixedMul(range, 2 * kFixedOne);
    std::array<int, 20> nearest{};
    int inserted = 0;
    for (const auto& contact : cockpit.contacts) {
        auto* object = game.world.find(contact.object.id);
        if (!object || object == &observer || !object->instance || object->type == MainType::Asteroid) {
            continue;
        }
        int distance = contact.distance >= 0 ? std::min(contact.distance, 22200000) : 22200000;
        if (!nearest.back() || distance < nearest.back()) {
            auto it = std::ranges::find_if(nearest, [&](int d) { return !d || distance < d; });
            if (it != nearest.end()) {
                std::move_backward(it, nearest.end() - 1, nearest.end());
                *it = distance;
                // ORIGINAL_BEHAVIOR: Replacing a farther contact increments the insertion count even when all twenty slots are occupied.
                ++inserted;
            }
        }
        auto p = relative(*object);
        int nx{};
        int nz{};
        int ny{};
        int gateLimit = fixedMul(range, 55705);
        if (object->type == MainType::WarpGate &&
            (std::abs(std::int64_t(p.x)) >= gateLimit ||
             std::abs(std::int64_t(p.z)) >= fixedMul(gateLimit, 2 * kFixedOne))) {
            auto z = fixedDiv(p.z, 2 * kFixedOne);
            double magnitude = std::hypot(double(p.x), double(z));
            if (magnitude) {
                nx = static_cast<int>(55705. * p.x / magnitude);
                nz = static_cast<int>(55705. * z / magnitude);
            }
            ny = nz;
        } else {
            if (std::abs(std::int64_t(p.x)) >= range || std::abs(std::int64_t(p.z)) >= depthRange) {
                continue;
            }
            nx = fixedDiv(p.x, range);
            nz = fixedDiv(p.z, depthRange);
            ny = engine3d::add(nz, engine3d::mulDiv(p.y, kFixedOne, range));
        }
        bool tracked = cockpit.radarTrackedObject.id == object->id &&
                       (!cockpit.radarBlinksRemaining ||
                        engine3d::sub(cockpit.nextRadarBlink, game.time.realTimeMs) > 600);
        int x = cx + fixedMul(nx, cx);
        int baseY = cy - fixedMul(nz, cy);
        int y = cy - fixedMul(ny, cy);
        if (object->type == MainType::Factory && object->factoryHub && object->factoryHub->instance) {
            auto hub = relative(*object->factoryHub);
            int hx = cx + fixedMul(fixedDiv(hub.x, range), cx);
            int hy = cy - fixedMul(engine3d::add(fixedDiv(hub.z, depthRange),
                                                 engine3d::mulDiv(hub.y, kFixedOne, range)),
                                   cy);
            game.raster.B3D_TexLine(texture, x, y, hx, hy, 0xffbbbbbb);
        }
        drawObjectSymbol(*object, texture, x, baseY, y,
                         contactColor(*object, observer, tracked, true).hostile, tracked, true);
    }
    if (!cockpit.radarMode) {
        return;
    }
    auto& desired = cockpit.desiredRadarRange;
    int closest = fixedDiv(nearest[0], desired);
    if (closest <= 13106) {
        desired = std::max(1000, fixedDiv(nearest[0], 14417));
    } else if (inserted > 4) {
        int minimum = fixedMul(nearest[4], 72089);
        if (minimum <= desired) {
            if (inserted > 10 && fixedMul(nearest[10], 72089) < desired) {
                desired = fixedMul(nearest[9], 72089);
            }
        } else if (closest > 16384) {
            desired = minimum;
        }
    } else if (inserted && closest > 16384) {
        desired = fixedMul(nearest[inserted - 1], 72089);
    }
    int step = fixedMul(range, fixedDiv(game.time.frameDeltaMs, 2000));
    if (range > desired) {
        cockpit.radarRange = std::max(desired, engine3d::sub(range, step));
    } else if (range < desired) {
        cockpit.radarRange = std::min(desired, engine3d::add(range, step));
    }
}

namespace {
std::string displayDistance(int distance, bool raw, text::TextDatabase& texts) {
    char value[64]{};
    if (raw) {
        if (distance > 99999999) {
            std::snprintf(value, sizeof(value), "%d M", distance / 1000000);
        } else if (distance > 9999999) {
            std::snprintf(value, sizeof(value), "%3.1f M", distance / 1000000.);
        } else if (distance > 999999) {
            std::snprintf(value, sizeof(value), "%1.3f M", distance / 1000000.);
        } else if (distance > 99999) {
            std::snprintf(value, sizeof(value), "%3.1f K", distance / 1000.);
        } else if (distance > 10000) {
            std::snprintf(value, sizeof(value), "%2.2f K", distance / 1000.);
        } else if (distance > 1000) {
            std::snprintf(value, sizeof(value), "%1.3f K", distance / 1000.);
        } else {
            return std::to_string(distance);
        }
        return value;
    }
    int meters = distance / 500;
    if (meters <= 999) {
        return std::to_string(meters) + " " + std::string(texts.get(35, 967));
    }
    std::string result = std::to_string(meters / 1000);
    if (meters <= 99999) {
        if (meters <= 9999) {
            std::snprintf(value, sizeof(value), "%02d", meters % 1000 / 10);
        } else {
            std::snprintf(value, sizeof(value), "%d", meters % 1000 / 100);
        }
        result += texts.get(35, 4285);
        result += value;
    }
    return result + std::string(texts.get(35, 966));
}
}

// IC_UpdateTargetRangeDisplay. Linux 0x0813f890 | Windows 0x004266f0
void Cockpits::Impl::updateRangeDisplay(Cockpit& cockpit, int texture, SectorObject& ship) {
    auto* scene = game.data.graph.findScene(cockpit.scene.id);
    if (!scene || !(scene->flags & 1) || !game.raster.TC_GetTextureEBM(texture, true)) {
        return;
    }
    auto row = [&](int y, std::string_view label, unsigned color) {
        game.raster.fill(texture, 0, y, 64, 16, 0);
        if (!label.empty()) {
            int width = game.fonts.X_GetTextWidth(owner.manager.font, label, 1);
            game.raster.textBlock(texture, label, owner.manager.font, 32 - width / 2, y, 64, color, 1);
        }
    };
    auto* tracked = game.world.find(cockpit.trackedObject.id);
    if (tracked && ship.instance && tracked->instance) {
        int range = engine3d::distance(cockpit.viewMode == 1 ? targeting.cockpitPosition(cockpit)
                                                             : ship.instance->position,
                                       tracked->instance->position);
        bool inRange =
            game.world.weapons.targetInTurretRange(
                ship, *tracked, sector::cockpitTurret(game.data.objects, ship, cockpit.cockpitNumber), 0x10,
                nullptr) != 0;
        bool hostile = sector::isEnemy(ship, game.world.find(cockpit.trackedObject.id));
        if (inRange != cockpit.targetInLaserRange) {
            if (hostile && cockpit.trackingMode == TrackingMode::Locked) {
                notify(150, inRange ? "NotifyIntoLaserRange" : "NotifyOutofLaserRange");
            }
            cockpit.targetInLaserRange = inRange;
        }
        unsigned color = hostile ? 0xffd20101u : 3433103u;
        row(32, displayDistance(range, owner.manager.unitDisplay, game.texts), color);
        tracked = game.world.find(cockpit.trackedObject.id);
        row(0,
            tracked && tracked->type == MainType::Ship && !(tracked->flags2 & 0x10)
                ? std::to_string(tracked->flight.speed / 500)
                : "",
            color);
    } else {
        row(0, "", 0);
        row(32, "", 0);
    }
    row(16, std::to_string(ship.flight.desiredSpeed / 500),
        ship.flight.speed == ship.flight.desiredSpeed ? 3433103u : 0xffe5ae38u);
    row(48,
        ship.type == MainType::Ship && ship.flight.course == sector::PlayerLand
            ? std::to_string(sector::dockingSpeed(game.world.combat, ship, game.time.gameTimeMs) / 500)
            : "",
        0xff01aa55u);
}

// IC_UpdateLaserLowAlert. Linux 0x0813d140 | Windows 0x00424860
void Cockpits::Impl::updateInstruments(Cockpit& cockpit) {
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    if (!ship || !cockpit.enable2DDraw) {
        return;
    }
    if (owner.manager.drawRadar && cockpit.cutscene.radarBodyEnabled) {
        buildRadar(cockpit, 66, *ship);
    }
    if (!cockpit.cutscene.displayBodyEnabled) {
        return;
    }
    updateRangeDisplay(cockpit, 15, *ship);
    auto* scene = game.data.graph.findScene(cockpit.scene.id);
    if (!scene || !(scene->flags & 1) || ship->type != MainType::Ship) {
        return;
    }
    const auto* typeRecord = game.data.objects.find(ship->type, ship->subtype);
    if (!typeRecord) {
        return;
    }
    int charge = ship->laserEnergyTimes1000 / 1000;
    int maximum = std::get<types::Ship>(typeRecord->data).laserPowerMax;
    if (!cockpit.laserLow && charge < fixedMul(maximum, 6553)) {
        notify(150, "NotifyLaserLow");
        cockpit.laserLow = true;
    } else if (cockpit.laserLow && charge > fixedMul(maximum, 19660)) {
        cockpit.laserLow = false;
    }
}
} // namespace x3fl::presentation
