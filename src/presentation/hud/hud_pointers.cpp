#include "engine3d/scene/scene_flags.hpp"
#include "presentation/cockpit/cockpits_internal.hpp"
#include "types/icon_ids.hpp"

#include <algorithm>

namespace x3fl::presentation {
using engine3d::add;
using engine3d::atan2FromTable;
using engine3d::fixedMul;
using engine3d::mulDiv;
using engine3d::sub;
using engine3d::wrap;

// IC_UpdateHUD, offscreen tracked-object and mission arrows. Linux 0x08146480 | Windows 0x0042c330
void Cockpits::Impl::updatePointerPair(Cockpit& cockpit, sector::SectorObject* target, int firstBody,
                                       int icon) {
    auto& outer = cockpit.targetOverlay.bodies[firstBody];
    auto& inner = cockpit.targetOverlay.bodies[firstBody + 1];
    bodies.ensure(outer);
    bodies.ensure(inner);
    if (!target || !target->originalInstance) {
        bodies.hide(outer);
        bodies.hide(inner);
        return;
    }
    int pixelScaleX = game.video.width() / 2;
    // ORIGINAL_BEHAVIOR: B3D_SetFrameBitmap derives the Y projection scale from width, even for a widescreen target.
    int pixelScaleY = fixedMul(pixelScaleX, 81920);
    constexpr int kWidth = 5000;
    int height = mulDiv(kWidth, pixelScaleX, pixelScaleY);
    const auto p = target->originalInstance->cameraPosition;
    int angle = atan2FromTable(p.x, p.y);
    int corner = atan2FromTable(kWidth, height);
    int x{};
    int y{};
    bool visibleInside = false;
    if (angle <= corner || angle >= 65536 - corner) {
        visibleInside = p.z > 0 && fixedMul(p.x, kWidth) <= fixedMul(kWidth, p.z);
        if (!visibleInside) {
            x = kWidth;
            y = mulDiv(kWidth, p.y, add(p.x, 1));
        }
    } else if (angle < 32768 - corner) {
        visibleInside = p.z > 0 && fixedMul(p.y, kWidth) <= fixedMul(height, p.z);
        if (!visibleInside) {
            x = mulDiv(height, p.x, add(p.y, 1));
            y = height;
        }
    } else if (angle < 32768 + corner) {
        visibleInside = p.z > 0 && fixedMul(sub(0, p.x), kWidth) <= fixedMul(kWidth, p.z);
        if (!visibleInside) {
            x = -kWidth;
            y = mulDiv(kWidth, p.y, sub(1, p.x));
        }
    } else {
        visibleInside = p.z > 0 && fixedMul(sub(0, p.y), kWidth) <= fixedMul(height, p.z);
        if (!visibleInside) {
            x = mulDiv(height, p.x, sub(1, p.y));
            y = sub(0, height);
        }
    }
    if (visibleInside) {
        x = mulDiv(kWidth, p.x, p.z);
        y = mulDiv(kWidth, p.y, p.z);
    }
    auto rotation = std::uint16_t(0 - atan2FromTable(y / 2, x / 2));
    auto arrow = [&](InstrumentBody& body, int divisor, int limitX, int limitY) {
        int px = x / divisor;
        int py = y / divisor;
        scene.setRotation(body.instance, {0, 0, rotation});
        if (std::abs(std::int64_t(px)) < limitX && std::abs(std::int64_t(py)) < limitY) {
            bodies.hide(body);
            return;
        }
        bodies.showPositionedIcon(
            body, models.gui, 0, icon, cockpit.scene,
            {mulDiv(pixelScaleX, px, kWidth), sub(0, mulDiv(pixelScaleY, py, kWidth)), 0},
            engine3d::InstanceFlag2::ScreenSpace);
    };
    arrow(outer, 2, 2500, height / 2);
    arrow(inner, 3, 1250, height / 4);
}

// IC_UpdateHUD, Farnham's Legacy low-frequency locator pointer. Linux 0x08146480 | Windows 0x0042c330
void Cockpits::Impl::updateLocator(Cockpit& cockpit) {
    enum LocatorSlot { Pointer = 36, Logo, LeftBar, RightBar, Circle };

    auto& overlay = cockpit.targetOverlay.bodies;
    sector::SectorObject* target = nullptr;
    if ((cockpit.viewMode & 1) && hasMethod(150, "GetCurrentLFLTargetID")) {
        target = game.world.find(queryInteger(150, "GetCurrentLFLTargetID"));
    }
    if (!target || !target->originalInstance) {
        cockpit.locatorActive = false;
        for (int i = Pointer; i <= Circle; ++i) {
            bodies.hide(overlay[i]);
        }
        return;
    }
    const auto& database = game.data.objects;
    int far = database.global(types::SG_LFLPOINTER_ICON_FAR_DISTANCE, 20000);
    int near = database.global(types::SG_LFLPOINTER_ICON_NEAR_DISTANCE, 5000);
    int maxSpeed = database.global(types::SG_LFLPOINTER_VELOCITY_MAX, 65536);
    int maxAccel = database.global(types::SG_LFLPOINTER_ACCEL_MAX, 2621440);
    int friction = database.global(types::SG_LFLPOINTER_FRICTION_DEFAULT, 65536);
    int minFriction = database.global(types::SG_LFLPOINTER_FRICTION_MIN, 655);
    int threshold = database.global(types::SG_LFLPOINTER_ONTARGET_THRESHOLD_ANGLE, 2184);
    int falloff = database.global(types::SG_LFLPOINTER_FALLOFF_THRESHOLD_ANGLE, 3276);
    int deadZone = database.global(types::SG_LFLPOINTER_ANGLE_DEADZONE, 327);
    auto delta = target->originalInstance->cameraPosition;
    int distance = engine3d::length(delta);
    int bearing = atan2FromTable(delta.y, delta.x);
    int offset = atan2FromTable(delta.z, engine3d::length({delta.x, delta.y, 0}));
    int elapsed = sub(game.time.realTimeMs, cockpit.locatorTime);
    int ang = cockpit.locatorAngle;
    int speed = cockpit.locatorVelocity;
    if (!cockpit.locatorActive || elapsed < 0) {
        ang = game.data.random.X_LongRandom(65536);
        speed = sub(game.data.random.X_LongRandom(maxSpeed), maxSpeed / 2);
        elapsed = 0;
    } else if (speed) {
        elapsed = std::min(elapsed, 1000);
        auto old = std::int16_t(ang - bearing);
        ang = std::uint16_t(add(ang, mulDiv(speed, elapsed, 1000)));
        int damping =
            add(minFriction, mulDiv(sub(friction, minFriction), std::min(offset, falloff), falloff));
        int drag = mulDiv(damping, elapsed, 1000);
        int previousSpeed = speed;
        speed = speed < 0 ? std::min(0, add(speed, drag)) : std::max(0, sub(speed, drag));
        auto step = std::int16_t(ang - bearing);
        if (!speed &&
            ((step > 0 && old < 0 && previousSpeed > 0) || (step < 0 && old > 0 && previousSpeed < 0))) {
            ang = bearing;
        }
    }
    int error = std::int16_t(bearing - ang);
    if (error > deadZone) {
        error -= deadZone;
    } else if (error < -std::int64_t(deadZone)) {
        error = add(error, deadZone);
    } else {
        error = 0;
    }
    int acceleration = fixedMul(fixedMul(maxAccel, engine3d::sine(std::uint16_t(error))), offset * 2);
    int next = add(speed, mulDiv(acceleration, elapsed, 1000));
    cockpit.locatorAngle = ang;
    cockpit.locatorVelocity = std::max(sub(0, maxSpeed), std::min(next, maxSpeed));
    cockpit.locatorTime = game.time.realTimeMs;
    cockpit.locatorActive = true;
    auto show = [&](LocatorSlot slot, types::IconId icon, int x, int y) {
        bodies.showPositionedIcon(overlay[slot], models.gui, 0, icon, cockpit.scene, {x, y, 0},
                                  engine3d::InstanceFlag2::ScreenSpace);
    };
    constexpr types::IconId kBars[][2] = {{types::ICON_ACT_LFL_BAR1_LEFT, types::ICON_ACT_LFL_BAR1_RIGHT},
                                          {types::ICON_ACT_LFL_BAR2_LEFT, types::ICON_ACT_LFL_BAR2_RIGHT},
                                          {types::ICON_ACT_LFL_BAR3_LEFT, types::ICON_ACT_LFL_BAR3_RIGHT}};
    const int range = distance > wrap(500LL * far) ? 0 : distance > wrap(500LL * near) ? 1 : 2;
    const auto& [left, right] = kBars[range];
    show(Logo, types::ICON_ACT_LFL_LOGO, 0, 120);
    show(LeftBar, left, -60, 86);
    show(RightBar, right, 60, 86);
    if (offset <= threshold) {
        bodies.hide(overlay[Pointer]);
        show(Circle, types::ICON_ACT_LFL_CIRCLE, 0, 10);
    } else {
        bodies.hide(overlay[Circle]);
        scene.setRotation(bodies.ensure(overlay[Pointer]), {0, 0, -std::int16_t(ang)});
        show(Pointer, types::ICON_ACT_LFL_TARGET_PTR, fixedMul(95, engine3d::sine(ang)),
             fixedMul(95, -engine3d::cosine(ang)));
    }
}
} // namespace x3fl::presentation
