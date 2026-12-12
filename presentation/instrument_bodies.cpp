#include "instrument_bodies.hpp"

#include "../engine3d/fixed_math.hpp"
#include "../engine3d/scene_flags.hpp"

#include <algorithm>

namespace x3fl::presentation {
namespace {

constexpr Word kPanelOpenCut = 800;
constexpr Word kPanelLoopCut = 801;
constexpr Word kPanelCloseCut = 802;

} // namespace

// Linux 0x08141270, 0x081412c0 | Windows folded into 0x004279f0
void InstrumentBodies::init(InstrumentBody& body, Word id, std::optional<Word> parameter) {
    body.visible = false;
    body.bodyId = id;
    body.instance = scene_.allocateInstance(id == -1);
    if (body.instance.id) {
        scene_.clearName(body.instance);
    }
    body.ownedCockpit = 0;
    if (parameter) {
        body.parameter = *parameter;
    }
}

// Linux 0x081416e0 | Windows 0x00427c40
InstanceRef InstrumentBodies::ensure(InstrumentBody& body) {
    if (!body.instance.id) {
        body.visible = false;
        body.bodyId = -1;
        body.instance = scene_.allocateInstance(false);
    }
    return body.instance;
}

// Linux 0x08141320 | Windows 0x00427a40 (IC_DestroyInstrumentBody)
void InstrumentBodies::destroy(InstrumentBody& body) {
    if (body.instance.id) {
        scene_.freeInstance(body.instance);
    }
    body.instance = {};
    if (body.ownedCockpit && destroyOwnedCockpit) {
        destroyOwnedCockpit(body.ownedCockpit);
    }
    body.ownedCockpit = 0;
    body.visible = false;
    body.bodyId = -1;
}

// Linux 0x08141370, 0x08141420, 0x08141450 | Windows 0x00427aa0, 0x00427b20
void InstrumentBodies::show(InstrumentBody& body, Word id, Word size, SceneRef scene) {
    if (!body.instance.id) {
        body.visible = false;
        body.bodyId = -1;
        body.instance = scene_.allocateInstance(id == -1);
    }
    if (!body.instance.id) {
        return;
    }
    if (!body.visible || body.bodyId != id) {
        if (body.visible) {
            scene_.removeFromScene(body.instance, scene);
        }
        // ORIGINAL_BEHAVIOR: A newly shown light passes -1 to InstSetBody. Replacing
        // a visible model with that same light skips InstSetBody.
        if (!body.visible || id >= 0) {
            scene_.setBody(body.instance, id);
        }
        scene_.addToScene(body.instance, scene);
    }
    if (size >= 0) {
        scene_.setSize(body.instance, size);
    }
    body.visible = true;
    body.bodyId = id;
}

// Linux 0x081415f0 | Windows 0x00427c20
void InstrumentBodies::hide(InstrumentBody& body) {
    if (body.visible && body.instance.id) {
        scene_.removeFromScene(body.instance, scene_.sceneOf(body.instance));
    }
    body.visible = false;
}

// Linux 0x08141480 | Windows 0x00427b90
void InstrumentBodies::showIcon(InstrumentBody& b, Word body, Word atlas, Word icon, SceneRef scene) {
    show(b, body, -1, scene);
    if (b.instance.id) {
        scene_.setIcon(b.instance, atlas, icon);
    }
}

// Linux 0x081414e0 | Windows in IC_BuildTargetOverlayScene 0x00429a40
void InstrumentBodies::showIconSubrect(InstrumentBody& b, Word body, Word atlas, Word icon, Word x, Word y,
                                       Word u, Word v, SceneRef scene) {
    show(b, body, -1, scene);
    if (b.instance.id) {
        scene_.setIconSubrect(b.instance, atlas, icon, x, y, u, v);
    }
}

// Linux 0x08141580 | Windows in IC_BuildTargetOverlayScene 0x00429a40
void InstrumentBodies::showPositionedIcon(InstrumentBody& b, Word body, Word atlas, Word icon, SceneRef scene,
                                          Vec3 pos, std::uint32_t flags) {
    showIcon(b, body, atlas, icon, scene);
    if (b.instance.id) {
        scene_.setPosition(b.instance, pos);
        scene_.addFlags2(b.instance, flags);
    }
}

// Linux 0x08141720, 0x08141790 | Windows in IC_UpdateHUD 0x0042c330
void InstrumentBodies::startPath(InstrumentBody& body, Word cut, Word path) {
    auto instance = ensure(body);
    if (scene_.loadCut(cut) && instance.id) {
        scene_.startPath(instance, cut, path);
    }
}

// Linux 0x081417c0 | Windows in IC_UpdateMessageInstruments 0x00428d90
void InstrumentBodies::stopPath(InstrumentBody& body) {
    if (body.instance.id) {
        scene_.stopPath(body.instance);
    }
}

// Linux 0x081417e0 | Windows in IC_UpdateMessageInstruments 0x00428d90
bool InstrumentBodies::finished(const InstrumentBody& body) const {
    return !body.instance.id || !engine3d::JobFlag::running(scene_.jobFlags(body.instance));
}

// Linux 0x08138cf0 | Windows 0x00420ec0 (IC_ConstructCockpit, instrument members)
void HudInstruments::init(Cockpit& cockpit, Word gameTime) {
    bodies_.init(cockpit.grid, 481);
    cockpit.gridEnabled = false;
    cockpit.cutscene.bodyOverride = -1;
    // IC_InitMenuInstruments. Linux 0x0814a1e0 | Windows 0x0042f660
    constexpr std::array<Word, 6> kModels{481, 705, 49, 49, 456, 113};
    constexpr std::array<Word, 6> kPaths{2, 3, 5, 6, 7, 8};
    for (std::size_t i = 0; i < kModels.size(); ++i) {
        bodies_.init(cockpit.menu.bodies[i], kModels[i], kPaths[i]);
    }
    bodies_.init(cockpit.cameraDisplay, 260);
    // IC_InitTargetOverlay. Linux 0x081458f0 | Windows 0x0042b930
    for (auto& body : cockpit.targetOverlay.activeBodies()) {
        if (auto instance = bodies_.ensure(body); instance.id) {
            bodies_.scene().addFlags2(instance, 0x18);
        }
    }
    cockpit.targetOverlay.enabled = true;
    cockpit.viewRotationMatrix = {{{65536, 0, 0}, {0, 65536, 0}, {0, 0, 65536}}};
    cockpit.monitorNumber = -1;
    cockpit.trackingFlag = true;
    cockpit.damageFeedbackUntil = cockpit.extraShakeUntil = gameTime;
    cockpit.damageFeedbackIntensity = 0;
    cockpit.radarMode = 1;
    cockpit.radarRange = cockpit.desiredRadarRange = 10000000;
    cockpit.currentMissile = -1;
    cockpit.cameraFocus = manager_.focus;
    cockpit.enable2DDraw = true;
    cockpit.zoomScale = 65536;
}

// IC_FreeCutsceneInstrument. Linux 0x081421c0 | Windows 0x00428670
void HudInstruments::freeCutsceneBodies(Cockpit& cockpit) {
    for (auto& b : cockpit.cutscene.bodies) {
        if (b) {
            bodies_.hide(*b);
            bodies_.destroy(*b);
        }
    }
    cockpit.cutscene.bodies.clear();
}

// Linux within 0x081393b0 | Windows within 0x00421820
void HudInstruments::destroyEmbeddedBodies(Cockpit& cockpit,
                                           const std::function<void()>& destroyOverlayScene) {
    auto release = [&](std::span<InstrumentBody> bodies) {
        for (auto it = bodies.rbegin(); it != bodies.rend(); ++it) {
            bodies_.destroy(*it);
        }
    };
    release(cockpit.navMap.bodies);
    release(cockpit.messages.bodies);
    release(cockpit.distanceLines);
    if (destroyOverlayScene) {
        destroyOverlayScene();
    }
    release(cockpit.targetOverlay.activeBodies());
    bodies_.destroy(cockpit.cameraDisplay);
    release(cockpit.menu.bodies);
    bodies_.destroy(cockpit.grid);
}

// Linux 0x0814a360 | Windows separate symbol unconfirmed
void HudInstruments::setMenu(Cockpit& cockpit, bool show, Word now) {
    auto& menu = cockpit.menu;
    if (show) {
        if (menu.state) {
            return;
        }
        menu.state = PanelPhase::Opening;
        menu.phaseStartedAt = now;
        for (auto& b : menu.bodies) {
            bodies_.showDefault(b, cockpit.scene);
            bodies_.startPath(b, 824, b.parameter);
        }
    } else if (menu.state) {
        menu.state = PanelPhase::Closing;
        menu.phaseStartedAt = now;
        for (auto& b : menu.bodies) {
            bodies_.stopPath(b);
            bodies_.startPath(b, 826, b.parameter);
        }
    }
}

// Linux 0x0814a460 | Windows separate symbol unconfirmed
void HudInstruments::toggleMenu(Cockpit& cockpit, Word now) {
    if (cockpit.menu.state == PanelPhase::Hidden) {
        setMenu(cockpit, true, now);
    } else if (cockpit.menu.state == PanelPhase::Open) {
        setMenu(cockpit, false, now);
    }
}

// Linux 0x0814a4c0 | Windows separate symbol unconfirmed
void HudInstruments::updateMenu(Cockpit& cockpit, Word now) {
    auto& menu = cockpit.menu;
    if (!menu.state || !std::all_of(menu.bodies.begin(), menu.bodies.end(),
                                    [&](const auto& b) { return bodies_.finished(b); })) {
        return;
    }
    if (menu.state == PanelPhase::Opening || menu.state == PanelPhase::Open) {
        menu.state = PanelPhase::Open;
        menu.phaseStartedAt = now;
        for (auto& b : menu.bodies) {
            bodies_.startPath(b, 825, b.parameter);
        }
    } else if (menu.state == PanelPhase::Closing) {
        menu.state = PanelPhase::Hidden;
        for (auto& b : menu.bodies) {
            bodies_.hide(b);
        }
    }
}

// Linux within 0x08142540 and 0x08142c30 | Windows within 0x00428940 and 0x00428f90
void HudInstruments::beginPanel(Panel& panel, SceneRef scene) {
    auto& renderer = bodies_.scene();
    bool loaded = renderer.loadCut(kPanelOpenCut);
    std::array<InstanceRef, 3> instances;
    for (unsigned i = 0; i < 3; ++i) {
        instances[i] = bodies_.ensure(panel[i]);
    }
    constexpr std::array<Word, 3> kModels{258, 60, 482};
    for (unsigned i = 0; i < 3; ++i) {
        if (loaded && instances[i].id) {
            renderer.startPath(instances[i], kPanelOpenCut, i + 1);
        }
        bodies_.show(panel[i], kModels[i], -1, scene);
    }
}

void HudInstruments::runPanelPaths(Panel& panel, Word cut, bool stopFirst) {
    if (stopFirst) {
        for (auto& b : panel) {
            bodies_.ensure(b);
            bodies_.stopPath(b);
        }
    }
    if (bodies_.scene().loadCut(cut)) {
        for (unsigned i = 0; i < 3; ++i) {
            if (auto instance = bodies_.ensure(panel[i]); instance.id) {
                bodies_.scene().startPath(instance, cut, i + 1);
            }
        }
    }
}

bool HudInstruments::panelFinished(Panel& panel) {
    for (auto& b : panel) {
        bodies_.ensure(b);
    }
    return std::all_of(panel.begin(), panel.end(), [&](const auto& b) { return bodies_.finished(b); });
}

// Linux 0x0814fd20 | Windows in IC_SetCameraMessage 0x004287b0
void HudInstruments::drawMessage(std::optional<std::string_view> text) {
    // ORIGINAL_BEHAVIOR: Camera messages, panel messages and the navigation map share
    // texture 61. Opening the map clears the current message even before the first redraw.
    if (auto bitmap = textures_.openBitmap(61)) {
        textures_.fill(61, 0, 0, bitmap->width, bitmap->height, 0x010101);
        if (text) {
            textures_.textBlock(61, *text, manager_.font, 2, 2, bitmap->width, 0xffffff, 1);
        }
    }
}

// Linux 0x08142540, 0x08142510 | Windows 0x00428940 and INS_SysCall 0x00430540
void HudInstruments::displayMessage(Cockpit& cockpit, std::optional<std::string_view> text, Word now,
                                    Word duration) {
    auto& message = cockpit.messages;
    message.phaseStartedAt = now;
    message.duration = duration;
    if (!text) {
        if (message.bodies[0].visible) {
            message.state = PanelPhase::Closing;
            runPanelPaths(message.bodies, kPanelCloseCut, true);
        }
        return;
    }
    if (!message.bodies[0].visible) {
        message.state = PanelPhase::Opening;
        beginPanel(message.bodies, cockpit.scene);
    } else if (message.state == PanelPhase::Closing) {
        message.state = PanelPhase::ReopenAfterClosing;
    }
    for (auto& b : message.bodies) {
        if (auto instance = bodies_.ensure(b); instance.id) {
            bodies_.scene().makeCollisionBox(instance, 0);
        }
    }
    drawMessage(text);
}

// Linux 0x08142900 | Windows 0x00428d90
void HudInstruments::updateMessage(Cockpit& cockpit, Word now) {
    auto& message = cockpit.messages;
    if (!message.bodies[0].visible) {
        return;
    }
    auto done = panelFinished(message.bodies);
    if (message.state == PanelPhase::Open && message.duration &&
        engine3d::sub(now, message.phaseStartedAt) > message.duration) {
        message.state = PanelPhase::Closing;
        message.phaseStartedAt = now;
        runPanelPaths(message.bodies, kPanelCloseCut, true);
    } else if (done && (message.state == PanelPhase::Opening || message.state == PanelPhase::Open ||
                        message.state == PanelPhase::ReopenAfterClosing)) {
        bool restart = message.state == PanelPhase::ReopenAfterClosing;
        message.state = restart ? PanelPhase::Opening : PanelPhase::Open;
        // ORIGINAL_BEHAVIOR: Each repeat of cut 801 restarts the timeout as well as the animation.
        message.phaseStartedAt = now;
        runPanelPaths(message.bodies, restart ? kPanelOpenCut : kPanelLoopCut, false);
    } else if (done && message.state == PanelPhase::Closing) {
        message.state = PanelPhase::Hidden;
        for (auto& b : message.bodies) {
            bodies_.hide(b);
        }
    }
}

// Linux 0x08142c30 | Windows 0x00428f90
void HudInstruments::setNavMap(Cockpit& cockpit, bool enabled, Word now) {
    auto& navMap = cockpit.navMap;
    if (enabled) {
        if (!navMap.bodies[0].visible) {
            navMap.state = PanelPhase::Opening;
            navMap.phaseStartedAt = now;
            beginPanel(navMap.bodies, cockpit.scene);
        }
        for (auto& b : navMap.bodies) {
            if (auto instance = bodies_.ensure(b); instance.id) {
                bodies_.scene().makeCollisionBox(instance, 0);
            }
        }
        drawMessage({});
    } else if (navMap.bodies[0].visible) {
        navMap.state = PanelPhase::Closing;
        navMap.phaseStartedAt = now;
        runPanelPaths(navMap.bodies, kPanelCloseCut, true);
    }
}

// Linux 0x08143140 | Windows separate symbol unconfirmed
void HudInstruments::toggleNavMap(Cockpit& cockpit, Word now) {
    setNavMap(cockpit, cockpit.navMap.state == PanelPhase::Hidden, now);
}

// Linux 0x08142f70 | Windows 0x00429350
void HudInstruments::updateNavMap(Cockpit& cockpit, Word now,
                                  const std::function<void(Word, ObjectRef)>& draw) {
    auto& navMap = cockpit.navMap;
    if (!navMap.bodies[0].visible) {
        return;
    }
    if (panelFinished(navMap.bodies)) {
        if (navMap.state == PanelPhase::Opening || navMap.state == PanelPhase::Open) {
            navMap.state = PanelPhase::Open;
            navMap.phaseStartedAt = now;
            runPanelPaths(navMap.bodies, kPanelLoopCut, false);
        } else if (navMap.state == PanelPhase::Closing) {
            navMap.state = PanelPhase::Hidden;
            for (auto& b : navMap.bodies) {
                bodies_.hide(b);
            }
        }
    }
    if (navMap.state == PanelPhase::Open && cockpit.cockpitReference.id && draw) {
        draw(61, cockpit.cockpitReference);
    }
}

// Linux 0x08142340 | Windows 0x004287b0
void HudInstruments::setCameraMessage(Cockpit& cockpit, std::optional<std::string_view> text) {
    cockpit.cameraDisplayEnabled = text.has_value();
    if (text) {
        drawMessage(text);
    } else {
        bodies_.hide(cockpit.cameraDisplay);
    }
}

// Linux 0x081423a0 | Windows 0x00428860
void HudInstruments::updateCameraMessage(Cockpit& cockpit) {
    auto& b = cockpit.cameraDisplay;
    if (!cockpit.cameraDisplayEnabled) {
        bodies_.hide(b);
        return;
    }
    bodies_.showDefault(b, cockpit.scene);
    if (b.instance.id) {
        auto& renderer = bodies_.scene();
        renderer.setPosition(b.instance, {0, 0, 300});
        renderer.setRotation(b.instance, {});
        renderer.setSize(b.instance, 300);
    }
}

// Linux 0x0814a0f0 | Windows 0x0042f510
void HudInstruments::setGrid(Cockpit& cockpit, bool enabled) {
    cockpit.gridEnabled = enabled;
    if (!enabled) {
        bodies_.hide(cockpit.grid);
    }
}

// Linux 0x08149b30 | Windows in IC_ClearDistanceLines 0x0042f0d0
void HudInstruments::setDistanceLines(Cockpit& cockpit, bool enabled) {
    cockpit.distanceLinesEnabled = enabled;
    if (!enabled) {
        for (auto& b : cockpit.distanceLines) {
            bodies_.hide(b);
        }
    }
}

// Linux 0x08145a50 | Windows 0x0042ba60
void HudInstruments::setTargetBodies(Cockpit& cockpit, bool enabled,
                                     const std::function<void()>& clearOverlayScene) {
    cockpit.targetOverlay.enabled = enabled;
    if (!enabled) {
        for (auto& b : cockpit.targetOverlay.activeBodies()) {
            bodies_.hide(b);
        }
        if (clearOverlayScene) {
            clearOverlayScene();
        }
    }
}

// Linux 0x0813ec70 | Windows 0x00425e40
void drawRadarLine(HudTextures& textures, Word texture, Word width, Word height, Word radius,
                   std::uint32_t rgb) {
    using engine3d::fixedMul;
    Word cx = width / 2;
    Word cy = height / 2;
    Word rx = fixedMul(radius, width);
    Word ry = engine3d::fixedDiv(fixedMul(radius, height), 131072);
    auto pair = [&](Word x, Word y) {
        textures.pixel(texture, x, y, rgb);
        textures.pixel(texture, x + 1, y, rgb);
    };
    pair(cx + rx, cy);
    pair(cx - rx, cy);
    pair(cx, cy + ry);
    pair(cx, cy - ry);
    auto quadrant = [&](Word x, Word y) {
        pair(cx + x, cy + y);
        pair(cx - x, cy + y);
        pair(cx + x, cy - y);
        pair(cx - x, cy - y);
    };
    Word dx = fixedMul(46340, rx);
    Word dy = fixedMul(46340, ry);
    if (dx <= 2 && dy <= 2) {
        return;
    }
    quadrant(dx, dy);
    Word sx = fixedMul(25080, rx);
    Word sy = fixedMul(25080, ry);
    if (sx <= 2 && sy <= 2) {
        return;
    }
    quadrant(sx, fixedMul(60548, ry));
    quadrant(fixedMul(60548, rx), sy);
}

// Linux 0x08143640 | Windows 0x00429990
std::pair<Word, Word> statusBarAtlasCoordinates(Word current, Word maximum, Word width, Word row) {
    Word filled = maximum > 0 ? engine3d::mulDiv(current, width - width / 5, maximum) : 0;
    Word remainder = filled % 4;
    Word x = 252 - 5 * (filled / 4) - remainder;
    switch (remainder) {
    case 0:
        return {x + 4, row};
    case 1:
        return {x, row + 21};
    case 2:
        return {x + 1, row + 14};
    case 3:
        return {x + 2, row + 7};
    default:
        return {x, row};
    }
}
} // namespace x3fl::presentation
