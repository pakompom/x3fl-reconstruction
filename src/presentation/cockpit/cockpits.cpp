#include "cockpits_internal.hpp"
#include "engine3d/scene/scene_flags.hpp"

#include <algorithm>

namespace x3fl::presentation {

using types::MainType;
using Object = sector::SectorObject;

namespace {
template <typename T> Word id(const T* value) {
    return value ? value->id : 0;
}

std::vector<story::Value> integerArguments(std::span<const int> args) {
    return {args.begin(), args.end()};
}

Vec3 saveVec(engine3d::Vec3 v) {
    return {v.x, v.y, v.z};
}
}

Cockpits::Impl::Impl(Cockpits& parent, client::Game& g)
    : owner(parent), game(g), scene(g.data.graph, g.data.scenes), bodies(scene),
      hud(bodies, g.raster, parent.manager), targeting(parent.manager, g.world, events),
      map(g.data.scenes, scene, g.routes, *this) {
    events.playLocal = [&g](int sample) { g.sound.playSound({}, sample); };
    events.stopLocal = [&g](int sample) { g.sound.stopSample(sample); };
    events.queryInteger = [this](int object, auto name, auto args) {
        return queryInteger(object, name, args);
    };
    events.hasMethod = [this](int object, auto name) { return hasMethod(object, name); };
    events.notify = [this](int object, auto name, auto args) { notify(object, name, args); };
    events.getMissionOfferArray = [this](int object) {
        std::vector<int> result;
        if (!hasMethod(object, "GetMissionOfferArray")) {
            return result;
        }
        game.runtime()->launch(object, "GetMissionOfferArray", {}, game.natives()->dispatch(), {},
                               {10, 0, 3});
        if (auto a = storyReply.getIf<story::ArrayRef>()) {
            if (*a) {
                for (const auto& v : (*a)->elements) {
                    const auto n = v.getIf<int>();
                    result.push_back(n ? *n : 0);
                }
            }
            storyReply = {};
        }
        return result;
    };
    events.dockPort = [&g](const Object& station, int port, int shipSubtype) {
        return g.world.dockNodeForShipType(station, port, shipSubtype);
    };
    bodies.destroyOwnedCockpit = [this](int value) { release(value); };
}

Cockpits::Cockpits(client::Game& g) : impl_(std::make_unique<Impl>(*this, g)) {}

Cockpits::~Cockpits() = default;

// INS_ReturnInteger. Linux 0x0814b7b0 | Windows 0x004304e0
void Cockpits::returnInteger(int n) {
    impl_->hasStoryReply = true;
    impl_->storyReply = n;
}

// INS_ReturnValue. Linux 0x0814b7d0 | Windows 0x00430520
void Cockpits::returnValue(const story::Value& v) {
    impl_->hasStoryReply = true;
    impl_->storyReply = story::copyValue(v);
}

bool Cockpits::Impl::hasMethod(int object, std::string_view method) const {
    const auto* type = game.runtime() ? game.runtime()->classOf(object) : nullptr;
    return type && game.program()->findMethod(*type, method);
}

// SB_CallStoryFunctionImmediate. Linux 0x080a1380 | Windows 0x004bbaf0
Word Cockpits::Impl::queryInteger(int object, std::string_view method, std::span<const int> args) {
    game.call(object, method, integerArguments(args), 10);
    // ORIGINAL_BEHAVIOR: A suspended Story getter leaves the most recent instrument reply in place.
    const auto integer = storyReply.getIf<int>();
    return integer ? *integer : 0;
}

// SB_QueueStoryFunction. Linux 0x080a12a0 | Windows 0x004bba40
void Cockpits::Impl::notify(int object, std::string_view method, std::span<const int> args) {
    game.call(object, method, integerArguments(args));
}

// ID_LoadInstrumentResources. Linux 0x08134f30 | Windows 0x0041df90
void Cockpits::initialize() {
    if (impl_->initialized) {
        return;
    }
    auto& p = *impl_;
    p.initialized = true;
    auto body = [&](std::string_view name) { return p.game.data.bodies.resolveBody(name); };
    manager = {};
    p.storyReply = {};
    p.hasStoryReply = false;
    manager.drawRadar = true;
    manager.focus = 16384;
    manager.font = openFont("Tahoma", 16, 13, 0x21, true);
    p.models = {body("effects/menugfx/GUI/gui_master"), body("effects/menugfx/GUI/blackpearl"),
                body("effects/menugfx/hud_icon_text"),  body("effects/menugfx/hud_target_text"),
                body("effects/menugfx/docked"),         body("effects/menugfx/dockhere"),
                body("environments/others/dust")};
    p.icons.load(p.game.data.assets, p.game.data.objects, p.game.data.language());
    p.game.world.weapons.lasers.activeCockpit = [this] { return impl_->firingView(); };
    p.game.world.services.activeViewObject = [this] {
        auto* c = impl_->find(manager.activeCockpitId);
        return c ? impl_->game.world.find((c->viewMode & 4 ? c->cockpitReference : c->reference).id)
                 : nullptr;
    };
    p.game.world.services.sectorCamera = [this]() -> const engine3d::SceneInstance* {
        auto* c = impl_->find(manager.activeCockpitId);
        return c ? impl_->game.data.graph.find(c->sectorCamera.id) : nullptr;
    };
    p.game.world.services.internalView = [this](const Object& object) {
        const auto* cockpit = manager.findByReference(object.id, true, 0);
        return cockpit && (cockpit->viewMode & 1);
    };
    p.game.world.services.damageFeedback = [this](Object& o, int strength) {
        impl_->damageFeedback(o, strength);
    };
    p.game.world.services.missileThreat = [this](bool threat) {
        impl_->targeting.setAlertSoundFlag(2, threat, 2);
    };
    p.game.world.services.missileAlert = [this](Object& missile) { impl_->targeting.missileAlert(missile); };
}

// ID_DestroyInstrumentManager. Linux 0x08135430 | Windows 0x0041e330
void Cockpits::shutdown() {
    auto& p = *impl_;
    while (auto key = manager.cockpits.nextKey()) {
        p.release(key);
    }
    p.game.world.weapons.lasers.activeCockpit = {};
    p.game.world.services.internalView = {};
    p.game.world.services.damageFeedback = {};
    p.game.world.services.activeViewObject = {};
    p.game.world.services.sectorCamera = {};
    p.game.world.services.missileThreat = {};
    p.game.world.services.missileAlert = {};
    p.map.clear();
    p.icons.styles = {};
    p.initialized = false;
    p.storyReply = {};
    p.hasStoryReply = false;
    manager = {};
}

// ID_FindCockpitById. Linux 0x08135520 | Windows in INS_SysCall 0x00430540
Cockpit* Cockpits::Impl::find(Word id) {
    return owner.manager.find(id);
}

// IC_CreateTooltipScene and IC_InitTooltip. Linux 0x0814afa0 | Windows 0x0042fff0
void Cockpits::Impl::constructTooltip(Cockpit& cockpit) {
    auto& graph = game.data.graph;
    auto* s = graph.createScene();
    if (!s) {
        return;
    }
    s->name = "Tooltip Scene";
    s->systemScale = 0.01f;
    s->flags |= 8;
    cockpit.tooltip.scene = {s->id};
    if (auto* camera = graph.createCamera(*s)) {
        cockpit.tooltip.camera = {camera->id};
        camera->priority = 195;
        camera->flags2 |= 0x400;
    }
}

// IC_ConstructCockpit. Linux 0x08138cf0 | Windows 0x00420ec0
void Cockpits::Impl::construct(Cockpit& cockpit) {
    hud.init(cockpit, game.time.gameTimeMs);
    constructTooltip(cockpit);
}

// IC_CreateSceneAndCamera. Linux 0x08139640 | Windows 0x00421b60
void Cockpits::Impl::createScene(Cockpit& cockpit) {
    auto& g = game.data.graph;
    auto* s = g.createScene();
    if (!s) {
        return;
    }
    cockpit.scene = {s->id};
    s->name = "Cockpit Scene";
    s->systemScale = 0.01f;
    if (auto* camera = g.createCamera(*s)) {
        cockpit.camera = {camera->id};
        camera->cameraFlags |= 0x24;
        camera->priority = 0;
    }
    for (auto& light : cockpit.sceneLights) {
        if (auto* l = g.createLight()) {
            light = {l->id};
            l->position.z = 65536;
            l->lightColor = {128, 128, 128};
            l->flags |= engine3d::InstanceFlag::DirectionalLight;
        }
    }
}

// ID_RegisterCockpit, inlined in INS_CockpitAlloc. Linux 0x081354d0, 0x0814b800 | Windows in INS_SysCall 0x00430540
int Cockpits::Impl::allocate() {
    Cockpit cockpit;
    construct(cockpit);
    createScene(cockpit);
    const auto key = owner.manager.cockpits.allocateKey(std::move(cockpit));
    if (auto* stored = owner.manager.find(key)) {
        stored->id = key;
    }
    return key;
}

void Cockpits::constructForLoad(Cockpit& cockpit) {
    impl_->construct(cockpit);
}

// ID_UnregisterCockpit and IC_DestructCockpit. Linux 0x08135500, 0x081393b0 | Windows in 0x00430540, 0x00421820
void Cockpits::Impl::release(int id) {
    auto released = owner.manager.cockpits.remove(id);
    if (!released) {
        return;
    }
    auto& cockpit = *released;
    hud.setGrid(cockpit, false);
    cockpit.cutscene.setMovementMode(1);
    hud.setTargetBodies(cockpit, false, [&] { clearOverlay(cockpit); });
    hud.setDistanceLines(cockpit, false);
    hud.setCameraMessage(cockpit, {});
    hud.displayMessage(cockpit, {}, game.time.gameTimeMs);
    hud.setNavMap(cockpit, false, game.time.gameTimeMs);
    hud.freeCutsceneBodies(cockpit);
    auto& graph = game.data.graph;
    if (auto* scene = graph.findScene(cockpit.scene.id)) {
        while (!scene->instances.empty()) {
            graph.destroy(*scene->instances.front());
        }
        if (auto* camera = graph.find(cockpit.camera.id)) {
            graph.destroy(*camera);
        }
        graph.destroy(*scene);
    }
    // IC_DestroyTooltip. Linux 0x0814ad20 | Windows 0x0042fd60
    cockpit.tooltip.text = {};
    if (auto* display = graph.find(cockpit.tooltip.display.id)) {
        graph.destroy(*display);
    }
    if (auto* scene = graph.findScene(cockpit.tooltip.scene.id)) {
        graph.destroy(*scene);
    }
    hud.destroyEmbeddedBodies(cockpit, [&] { owner.resetTargetOverlay(cockpit); });
    // ORIGINAL_BEHAVIOR: Detached lights from IC_CreateSceneAndCamera outlive the cockpit.
}

// INS_RemoveObjectReferences / IC_RemoveObjectReferences. Linux 0x0814ac10, 0x08140da0 | Windows 0x0042fc70, 0x00427640
void Cockpits::removedObject(const Object& o) {
    for (auto key = manager.cockpits.nextKey(); key; key = manager.cockpits.nextKey(key)) {
        auto& cockpit = *manager.find(key);
        for (auto* field : {&cockpit.reference, &cockpit.cockpitReference, &cockpit.radarTrackedObject,
                            &cockpit.trackedObject, &cockpit.scanTarget}) {
            if (field->id == o.id) {
                *field = {};
            }
        }
        if (!cockpit.targetOverlay.scene) {
            continue;
        }
        auto& overlay = *cockpit.targetOverlay.scene;
        auto end = overlay.markers.begin() + overlay.visible;
        auto it =
            std::find_if(overlay.markers.begin(), end, [&](const auto& m) { return m.object.id == o.id; });
        if (it != end) {
            std::rotate(it, it + 1, end);
            auto& removed = overlay.markers[--overlay.visible];
            impl_->hideMarker(removed);
        }
    }
}

// IC_DestroyTargetOverlayScene. Linux 0x08143530 | Windows 0x00429870
void Cockpits::resetTargetOverlay(Cockpit& cockpit) {
    if (!cockpit.targetOverlay.scene) {
        return;
    }
    auto& p = *impl_;
    for (auto& marker : cockpit.targetOverlay.scene->markers) {
        for (auto i = marker.decorations.rbegin(); i != marker.decorations.rend(); ++i) {
            p.bodies.destroy(*i);
        }
        for (auto i = marker.bodies.rbegin(); i != marker.bodies.rend(); ++i) {
            p.bodies.destroy(*i);
        }
    }
    if (auto* s = p.game.data.graph.findScene(cockpit.targetOverlay.scene->scene.id)) {
        p.game.data.graph.destroy(*s);
    }
    cockpit.targetOverlay.scene.reset();
}

int Cockpits::openFont(std::string_view name, int w, int h, unsigned flags, bool preload) {
    return impl_->game.fonts.B3D_OpenFont(name, w, h, flags, preload);
}

std::optional<save::TextureFrameRange> Cockpits::textureFrames(int id) const {
    const auto* d = impl_->game.data.animations.find(id);
    if (!d) {
        return {};
    }
    save::TextureFrameRange r{std::uint16_t(d->first), std::uint16_t(d->last), {}};
    if (!d->frames.empty() || !d->steps.empty() || !d->tiles.empty()) {
        r.timedTextureIds = d->savedFrameIds;
    }
    return r;
}

// IC_SetSectorSpace. Linux 0x081397d0 | Windows 0x00421c70
void Cockpits::Impl::setSpace(Cockpit& cockpit, Object* space) {
    cockpit.space = {id(space)};
    auto* s = game.data.graph.findScene(cockpit.scene.id);
    if (!s || !space || space->type != MainType::Space) {
        return;
    }
    if (auto* typeRecord = game.data.objects.find(MainType::Background, space->backgroundType)) {
        auto a = std::get<types::Background>(typeRecord->data).ambient;
        s->ambientColor = {a[0], a[1], a[2]};
    }
}

// IC_RefreshViewConnectMode. Linux 0x0814fc50 | Windows 0x00424720
void Cockpits::Impl::refreshConnectMode(Cockpit& cockpit) {
    auto* object = game.world.find(cockpit.reference.id);
    if (!object || !object->instance) {
        return;
    }
    engine3d::Basis turn;
    engine3d::fromEuler(turn, {0, 0, cockpit.orbitAngle});
    Word distance = cockpit.viewCameraOffset[2];
    engine3d::Vec3 pos{object->radius, 0, distance < 0 ? engine3d::sub(0, distance) : distance};
    pos = engine3d::transformByColumns(engine3d::transformByColumns(pos, turn), object->instance->rotation);
    cockpit.viewPosition = saveVec(pos + object->instance->position);
}

// IC_SetViewConnectMode. Linux 0x0813cea0 | Windows 0x00424570
void Cockpits::Impl::changeConnectMode(Cockpit& cockpit, Word mode) {
    cockpit.viewConnectMode = mode;
    auto* ship = game.world.find(cockpit.cockpitReference.id);
    auto* ref = game.world.find(cockpit.reference.id);
    auto now = game.time.gameTimeMs;
    if (!mode && cockpit.viewMode == 1 && ship && ship->type == MainType::Ship) {
        auto turret = sector::cockpitTurret(game.data.objects, *ship, cockpit.cockpitNumber);
        cockpit.targetViewRotation = {};
        if (turret >= 0 && std::size_t(turret) < ship->turrets.size()) {
            cockpit.targetViewRotation = {ship->turrets[turret].alpha, ship->turrets[turret].beta, 0};
        }
        cockpit.viewRotation = cockpit.targetViewRotation;
    } else if (mode == 4 || mode == 5) {
        cockpit.viewStartedAt = now;
        if (mode == 4) {
            if (ref && !ref->creationParent) {
                cockpit.viewConnectFlags |= 1;
            } else {
                cockpit.viewConnectFlags &= ~1;
            }
        }
        cockpit.orbitAngle = game.data.random.X_ScaleRandomInteger(65536);
        if (mode == 5) {
            refreshConnectMode(cockpit);
        }
    } else if (mode == 6) {
        cockpit.positionStartedAt = cockpit.viewStartedAt = now;
    } else if (mode == 8 || mode == 9) {
        cockpit.viewStartedAt = now;
    }
}

// ID_BuildGalaxyMap and ID_GetGalaxyMapNextSector. Linux 0x08137070, 0x08137c10 | Windows 0x0041fa30, 0x00420260
Word Cockpits::Impl::sectorState(sector::SectorCoord p) {
    return queryInteger(150, "GetMapSectorState", std::array{p.x, p.y});
}

bool Cockpits::Impl::gateVisible(sector::SectorCoord p, int gate) {
    return queryInteger(150, "GetMapGateState", std::array{p.x, p.y, gate}) != 0;
}

bool Cockpits::Impl::sectorVisible(sector::SectorCoord p) {
    return queryInteger(150, "GetMapSectorVisibility", std::array{p.x, p.y}) != 0;
}

void Cockpits::Impl::writeSectorName(sector::SectorCoord p, Word x, Word y) {
    game.call(0, "WriteGalaxyMapSectorName", std::array<story::Value, 4>{p.x, p.y, x, y}, 10);
}

std::optional<GalaxyMapCamera> Cockpits::Impl::mapCamera(engine3d::JobScene* scene) const {
    if (!scene || scene->cameras.empty()) {
        return {};
    }
    auto& c = *scene->cameras.front();
    return GalaxyMapCamera{c.position,
                           c.viewport[2],
                           c.viewport[0],
                           c.viewport[3],
                           c.viewport[1],
                           c.aspectX,
                           c.aspectY,
                           game.video.scaleX,
                           game.video.scaleY,
                           game.video.width(),
                           game.video.height(),
                           c.accumulatedRoll,
                           {c.id}};
}

// ID_UpdateCockpits. Linux 0x08135620 | Windows 0x0041e550
void Cockpits::update() {
    if (!impl_->initialized) {
        return;
    }
    impl_->targeting.updateAlert();
    for (Word id = manager.cockpits.nextKey(); id; id = manager.cockpits.nextKey(id)) {
        if (auto* cockpit = impl_->find(id)) {
            impl_->updateCockpit(*cockpit);
        }
    }
}
} // namespace x3fl::presentation
