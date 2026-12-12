#include "cockpits_internal.hpp"
#include "engine3d/render/render_material.hpp"
#include "engine3d/scene/scene_flags.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::presentation {

// IC_HideTooltip. Linux 0x0814fdc0 | Windows 0x0042ffa0
void Cockpits::Impl::hideTip(Cockpit& cockpit) {
    auto& t = cockpit.tooltip;
    t.active = false;
    t.id = 0;
    if (auto* node = game.data.graph.find(t.display.id)) {
        engine3d::setInvisible(*node, true);
    }
}

// IC_ShowTooltip and IC_CreateTooltipDisplay. Linux 0x0814ad50, 0x0814b0c0 | Windows 0x0042fe00, 0x00430090
void Cockpits::Impl::showTip(Cockpit& cockpit, Word id, std::optional<std::string_view> text, Word x, Word y,
                             Word delay) {
    using namespace engine3d;
    auto& t = cockpit.tooltip;
    if (!text) {
        if (!id || t.id == id) {
            hideTip(cockpit);
        }
        return;
    }
    Word now = game.time.realTimeMs;
    if (delay <= 0) {
        t.visibleAt = now;
    } else if (!t.active || !t.text.hasValue()) {
        t.visibleAt = add(now, delay);
    } else if (t.text.view() != *text) {
        t.visibleAt = sub(now, t.visibleAt) < 0 ? add(now, delay) : now;
    } else if (sub(now, t.visibleAt) > 0) {
        t.visibleAt = now;
    }
    t.id = id;
    t.text = system::GameString<0>(*text, true);
    t.active = true;
    int slot = owner.manager.font;
    Word h = game.fonts.X_GetStyledLineHeight(slot, 1);
    t.width = game.fonts.X_GetTextWidth(slot, *text, 1) + 6;
    t.x = add(x, t.width) > game.video.width() ? game.video.width() - t.width : std::max(2, x);
    t.y = add(y, h + 6) > game.video.height() ? y - h - 22 : std::max(2, y);
    auto& graph = game.data.graph;
    auto* node = graph.find(t.display.id);
    if (!node) {
        node = graph.createInstance();
        if (!node) {
            return;
        }
        t.display = {node->id};
        graph.setBody(*node, game.data.bodies.resolveBody("effects/menugfx/gui/tooltip"));
        node->flags2 |= 0x5600;
        if (auto* s = graph.findScene(t.scene.id)) {
            graph.attach(*node, *s);
        }
    }
    node->position = {t.x + 128, t.y + 128, 0};
    Word skin = game.data.rendering.B3D_GetTextureID("Interface/interface_template_blackpearl_diff");
    auto& r = game.raster;
    r.fill(1230, 0, 0, 256, 256, 0);
    auto block = [&](int sx, int sy, int dx, int dy) {
        r.B3D_TexBltBlock(skin, 1230, sx, sy, dx, dy, 4, 4, -1, 1);
    };
    auto tile = [&](int sx, int sy, int w, int ht, int dx, int dy, int dw, int dh) {
        r.B3D_TexBltTiles(skin, 1230, sx, sy, w, ht, dx, dy, dw, dh, -1);
    };
    block(57, 45, 0, 0);
    tile(74, 45, 15, 4, 4, 0, t.width - 8, 4);
    block(102, 45, t.width - 4, 0);
    tile(57, 65, 4, 15, 0, 4, 4, h - 2);
    tile(74, 65, 15, 15, 4, 4, t.width - 8, h - 2);
    tile(102, 65, 4, 15, t.width - 4, 4, 4, h - 2);
    block(57, 82, 0, h + 2);
    tile(74, 82, 15, 4, 4, h + 2, t.width - 8, 4);
    block(102, 82, t.width - 4, h + 2);
    r.B3D_TexDrawText(1230, *text, slot, 3, 3, 256, 0xffd2d2d2, 1);
}

// IC_UpdateTooltipDisplay. Linux 0x0814b5b0 | Windows 0x00430340
void Cockpits::Impl::updateTip(Cockpit& cockpit) {
    auto& t = cockpit.tooltip;
    auto& graph = game.data.graph;
    auto* s = graph.findScene(t.scene.id);
    auto* camera = graph.find(t.camera.id);
    if (!s || !camera || !t.active || !t.text.hasValue()) {
        return;
    }
    if (auto* parent = graph.findScene(cockpit.scene.id)) {
        if (auto* source = graph.find(cockpit.camera.id)) {
            camera->aspectX = source->aspectX;
            camera->aspectY = source->aspectY;
            if (camera->viewport != source->viewport) {
                const auto& v = source->viewport;
                graph.setViewportRect(*camera, v[2], v[3], v[0], v[1]);
                graph.detach(*camera);
                graph.attach(*camera, *s);
            }
            camera->focus = source->focus;
            if (bool(parent->flags & 1) != bool(s->flags & 1)) {
                graph.setActive(*s, (parent->flags & 1) != 0);
            }
        }
    }
    Word elapsed = engine3d::sub(game.time.realTimeMs, t.visibleAt);
    if (elapsed > 0) {
        t.active = false;
    }
    // ORIGINAL_BEHAVIOR: A tooltip is drawn on exact time equality and expires on the next tick.
    if (auto* display = graph.find(t.display.id)) {
        engine3d::setInvisible(*display, elapsed != 0);
    }
}

// INS_InitDustScene. Linux 0x08137f00 | Windows 0x004204f0
void Cockpits::Impl::initDust(engine3d::JobScene& s) {
    auto& g = game.data.graph;
    auto& rng = game.data.random;
    if (auto* l = g.createLight()) {
        l->lightColor = {};
        l->flags |= 0x4404000;
        l->lightAttenuation = {65536, 655360, 0};
        l->lightRange = 1000000;
        g.attach(*l, s);
    }
    for (int i = 0; i < 512; ++i) {
        if (auto* instance = g.createInstance()) {
            instance->position = {rng.X_LongRandom(524288), rng.X_LongRandom(524288),
                                  rng.X_LongRandom(524288)};
            g.setBody(*instance, models.dust);
            instance->flags |= 0x4004000;
            instance->name.overwrite({});
            g.attach(*instance, s);
        }
    }
    s.ambientColor = {255, 0, 0};
}

// INS_UpdateDustScene. Linux 0x081380f0 | Windows 0x00420660
void Cockpits::Impl::updateDust(engine3d::SceneInstance& camera, sector::SectorObject& space,
                                engine3d::SceneInstance& source) {
    using namespace engine3d;
    auto* scene = camera.scene;
    if (!scene || space.type != MainType::Space) {
        return;
    }
    const auto* row = game.data.objects.find(MainType::Background, space.backgroundType);
    if (!row) {
        return;
    }
    const auto& d = std::get<types::Background>(row->data);
    scene->ambientColor = {d.stardustColor[0], d.stardustColor[1], d.stardustColor[2]};
    std::array<Word, 8> rates{};
    Word total = 0;
    Word limit = 0;
    for (auto rate : d.dustRates) {
        total = add(total, rate);
    }
    if (total > 0) {
        for (int i = 0; i < 8; ++i) {
            rates[i] = mulDiv(kFixedOne, d.dustRates[i], total);
            limit = add(limit, rates[i]);
        }
    }
    auto& graph = game.data.graph;
    auto& rng = game.data.random;
    auto configure = [&](SceneInstance& instance, bool existing) {
        auto draw = rng.X_LongRandom(limit);
        Word sum = 0;
        const types::Body* body = nullptr;
        for (int i = 0; i < 8; ++i) {
            if ((sum = add(sum, rates[i])) > draw) {
                body = &d.dust[i];
                break;
            }
        }
        if (!body) {
            return false;
        }
        Word model = body->id ? *body->id : game.data.bodies.resolveBody(body->name);
        if (!game.data.bodies.canLoad(model)) {
            return false;
        }
        graph.setBody(instance, model);
        if (existing) {
            if (auto* loaded = game.data.bodies.load(model)) {
                loaded->flags |= 0x20;
            }
        }
        graph.setSize(instance, wrap(std::int64_t(instance.size) * 4));
        instance.flags |= engine3d::InstanceFlag::UseCameraRoll;
        instance.name.overwrite({});
        fromEuler(instance.rotation, {0, 0, fixedDiv(rng.X_RandomBounded(360), 360)});
        return true;
    };
    int stardust = 0;
    int clouds = 0;
    int visibleStars = wrap(std::int64_t(d.stardustDensity) * 512) / 100;
    for (auto* instance : scene->instances) {
        auto hide = (instance->flags & engine3d::InstanceFlag::StarfieldStreak) ? stardust++ >= visibleStars
                                                                                : clouds++ >= d.dustCount;
        if (hide) {
            instance->flags |= engine3d::InstanceFlag::Invisible;
            continue;
        }
        instance->flags &= ~engine3d::InstanceFlag::Invisible;
        if (!(instance->flags & engine3d::InstanceFlag::StarfieldStreak) &&
            (instance->flags2 & engine3d::InstanceFlag2::FadedStarfield) && configure(*instance, true)) {
            instance->flags |= engine3d::InstanceFlag::Invisible;
        }
    }
    // Two interleaved eight-point lattices from the shared constant table.
    constexpr std::array<engine3d::Vec3, 8> kOffsets{
        {{0, 0, 0}, {4, 4, 0}, {4, 0, 4}, {0, 4, 4}, {4, 4, 4}, {0, 0, 4}, {0, 4, 0}, {4, 0, 0}}};
    for (int i = clouds; i < d.dustCount; ++i) {
        if (auto* instance = graph.createInstance()) {
            auto q = kOffsets[i & 7];
            Word shift = i & 8 ? 2 : 0;
            instance->position = {(q.x + shift) * kFixedOne, (q.y + shift) * kFixedOne,
                                  (q.z + shift) * kFixedOne};
            if (configure(*instance, false)) {
                graph.attach(*instance, *scene);
            }
        }
    }
    camera.velocity = source.velocity;
    camera.cameraFlags |= engine3d::CameraFlag::AnimateStarfieldStreaks;
    auto speed = length(camera.velocity);
    if (speed <= 100) {
        camera.dustScale = {kFixedOne, kFixedOne, kFixedOne};
    } else if (speed > 99999) {
        camera.dustScale = {13107, 13107, 1310720};
    } else {
        Word xy = 39321 + mulDiv(-52429, speed - 50050, 99900);
        camera.dustScale = {xy, xy, 688128 + mulDiv(1245184, speed - 50050, 99900)};
    }
    auto v = camera.velocity;
    if (engine3d::maxAbs64(v) < 100) {
        setIdentity(camera.dustRotation);
    } else {
        fromEuler(camera.dustRotation, directionAngles(v));
    }
    camera.rotation = source.rotation;
    camera.position = {source.position.x & 0x7ffff, source.position.y & 0x7ffff, source.position.z & 0x7ffff};
}

// IC_CopySceneLights. Linux 0x0813b2e0 | Windows 0x00422fb0
void Cockpits::Impl::copyLights(Cockpit& cockpit) {
    auto& graph = game.data.graph;
    auto* dest = graph.findScene(cockpit.scene.id);
    if (!dest) {
        return;
    }
    for (auto id : cockpit.sceneLights) {
        if (auto* node = graph.find(id.id); node && node->scene) {
            graph.detach(*node);
        }
    }
    auto* space = game.world.find(cockpit.space.id);
    auto* observer = game.world.find(cockpit.cockpitReference.id);
    if (!space || !space->primaryScene || !observer || !observer->instance) {
        return;
    }
    auto& ref = *observer->instance;
    auto candidates = engine3d::collectCameraLights(*space->primaryScene, ref);
    auto lights = engine3d::selectLightNodes(ref, candidates, graph.lightSlots);
    for (std::size_t i = 0; i < lights.count && i < cockpit.sceneLights.size(); ++i) {
        auto* light = lights.slots[i].node;
        auto* copy = graph.find(cockpit.sceneLights[i].id);
        if (!copy || (light->flags & engine3d::InstanceFlag::SpotLight)) {
            continue;
        }
        copy->bodyId = -1;
        copy->size = -1;
        copy->scaledSize = 0;
        copy->flags = engine3d::InstanceFlag::Light | (light->flags & 0xc00000);
        copy->shadowRange = 0x20000;
        light->cameraPosition = engine3d::transformByRows(light->worldPosition - ref.position, ref.rotation);
        copy->position = light->cameraPosition;
        copy->lightColor = light->lightColor;
        copy->lightRange = light->lightRange;
        copy->lightAttenuation = light->lightAttenuation;
        graph.attach(*copy, *dest);
    }
}

// IC_UpdateGrid. Linux 0x0814a110 | Windows 0x0042f540
void Cockpits::Impl::updateGrid(Cockpit& cockpit) {
    auto* grid = game.data.graph.find(bodies.ensure(cockpit.grid).id);
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    auto* space = game.world.find(cockpit.space.id);
    if (!grid || !ship || !ship->parent || ship->parent->type != MainType::Space || cockpit.monitorNumber ||
        !cockpit.gridEnabled) {
        bodies.hide(cockpit.grid);
        return;
    }
    grid->size = 10000000;
    grid->position = {};
    engine3d::setIdentity(grid->rotation);
    if (space && space->primaryScene) {
        bodies.showDefault(cockpit.grid, {space->primaryScene->id});
    } else {
        bodies.hide(cockpit.grid);
    }
}

// IC_UpdateDistanceLines. Linux 0x08149b80 | Windows 0x0042f110
void Cockpits::Impl::updateDistanceLines(Cockpit& cockpit) {
    std::array<engine3d::SceneInstance*, 4> nodes{};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        nodes[i] = game.data.graph.find(bodies.ensure(cockpit.distanceLines[i]).id);
    }
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    sector::SectorObject* nearest = nullptr;
    int clearance = 520000;
    if (ship && ship->instance && ship->parent && ship->parent->type == MainType::Space &&
        ship->type == MainType::Ship && cockpit.viewMode == 1) {
        int n = std::min(ship->closeObjectCount, static_cast<int>(ship->closeObjects.size()));
        for (int i = 0; i < n; ++i) {
            auto* other = ship->closeObjects[i];
            if (!other || !other->instance) {
                continue;
            }
            auto d = ship->instance->position - other->instance->position;
            auto distance = engine3d::maxAbs64(d) - other->radius;
            if (distance < clearance) {
                nearest = other;
                clearance = static_cast<int>(distance);
            }
        }
    }
    if (!nearest || !cockpit.distanceLinesEnabled) {
        for (auto& b : cockpit.distanceLines) {
            bodies.hide(b);
        }
        return;
    }
    int center = clearance + nearest->radius;
    int limit = ship->radius + nearest->radius + 20000;
    int extent = 500;
    if (limit) {
        if (center <= 0) {
            extent = 0;
        } else if (center >= limit) {
            extent = 1000;
        } else {
            extent += center <= 65535 && limit <= 65535
                          ? engine3d::mulDiv(1000, 2 * center - limit, 2 * limit)
                          : engine3d::mulDiv(1000, center - limit / 2, limit);
        }
    }
    bool hostile = sector::isEnemy(*ship, nearest);
    int x = nearest->instance->cameraPosition.x > 99 ? extent : -extent;
    int y = nearest->instance->cameraPosition.y > 99 ? extent : -extent;
    std::array<engine3d::Vec3, 4> p{{{-50, y, 1000}, {50, y, 1000}, {x, -62, 1000}, {x, 62, 1000}}};
    constexpr int kRolls[]{49152, 16384, 0, 32768};
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        bodies.show(cockpit.distanceLines[i], 10, -1, cockpit.scene);
        if (auto* instance = nodes[i]) {
            instance->flags |= engine3d::InstanceFlag::FixedBodyPart;
            instance->position = p[i];
            instance->bodyPartIndex = !hostile;
            engine3d::fromEuler(instance->rotation, {0, 0, kRolls[i]});
        }
    }
}
} // namespace x3fl::presentation
