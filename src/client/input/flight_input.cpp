#include "client/game.hpp"
#include "engine3d/fixed_math.hpp"
#include "engine3d/projection.hpp"
#include "game/profile.hpp"
#include "player_input.hpp"

#include <algorithm>
#include <cmath>

namespace x3::client {

namespace InputFlag = system::InputFlag;

namespace fixed = engine3d;
using engine3d::Vec3;

namespace {
using enum AxisAction;
using enum FlightAction;

int sign(int v) {
    return (v > 0) - (v < 0);
}

template <typename Real> Real approach(Real value, Real target, Real amount) {
    if (target > value) {
        return value + std::min(target - value, amount);
    }
    if (target < value) {
        return value - std::min(value - target, amount);
    }
    return value;
}
}

// Control accumulators established each frame in CL_ProcessPlayerInput. Linux 0x08059c40 | Windows 0x004d0250
struct PlayerInput::Frame {
    Game& game;
    sector::SectorObject& ship;
    presentation::Cockpit* cockpit;
    sector::ThrottleInput& throttle;
    bool turret;
    bool autopilotOverride{};
    bool moved{};
    bool digitalGlance{};
    bool analogGlance{};
    bool absoluteGlance{};
    Vec3 steps;
    int strafeLimit;
    std::array<int, 3> turn{};
    std::array<bool, 3> turnKey{};
    std::array<int, 2> strafe{};
    std::array<int, 2> glance{};
    std::optional<int> headRoll;
    std::array<bool, 2> strafeKey{};
    std::array<ViewAxis, 2> view{};

    Frame(Game& game, sector::SectorObject& ship, presentation::Cockpit* cockpit)
        : game(game), ship(ship), cockpit(cockpit), throttle(game.world.throttle),
          turret(cockpit && cockpit->cockpitNumber > 0),
          steps(sector::rotationSteps(game.data.objects, ship)),
          strafeLimit(sector::maxStrafeSpeed(game.data.objects, ship)) {
        throttle.touched = false;
        throttle.accelerationRequested = false;
        throttle.boostRequested = false;
        if (turret && cockpit->viewMode == 1) {
            int yawLimit = 32768;
            int pitchLimit = 32768;
            if (!sector::turretRotationLimits(game.data.objects, ship, cockpit->cockpitNumber, yawLimit,
                                              pitchLimit)) {
                yawLimit = 32768;
                pitchLimit = 32768;
            }
            int viewVelocities[]{cockpit->viewAngularVelocity[0], cockpit->viewAngularVelocity[1]};
            for (int axis = 0; axis < 2; ++axis) {
                auto& axisState = view[axis];
                axisState.enabled = true;
                axisState.velocityLimit = axis ? pitchLimit : yawLimit;
                axisState.positionLimit = axis ? 13107 : 16384;
                axisState.filtered =
                    float(fixed::fixedDiv(viewVelocities[axis], axisState.velocityLimit)) / 65536.f;
            }
        }
    }

    bool autopilot() const {
        return ship.flags & sector::SectorObject::Autopilot;
    }

    void cancelAutopilot() {
        game.queue(150, "SetAutopilot", {1, 0});
        ship.flags &= ~sector::SectorObject::Autopilot;
    }

    int maximum() {
        return sector::maxSpeed(game.world.combat, ship, game.time.gameTimeMs);
    }

    int step(int axis) const {
        return axis == 0 ? steps.x : axis == 1 ? steps.y : steps.z;
    }

    void changeSpeed(int direction) {
        sector::updateThrottleTarget(game.world.combat, ship, throttle, direction, game.time.gameTimeMs,
                                     game.time.realTimeMs, game.time.frameDeltaMs);
    }

    // CL_ApplyBoundControl. Linux 0x0805dac0 | Windows CL_ProcessPlayerInput at 0x004d0250
    void button(int action, int value) {
        auto flags = game.video.input.flags;
        if (action >= ShipYaw && action <= ShipRoll) {
            if (autopilot() || !value) {
                return;
            }
            int i = action - ShipYaw;
            int direction =
                (action == ShipYaw || (action == ShipPitch && (flags & InputFlag::InvertStickPitch)))
                    ? -sign(value)
                    : sign(value);
            turnKey[i] = true;
            turn[i] = fixed::add(turn[i], direction * step(i));
            if (action == ShipYaw) {
                moved = true;
            }
        } else if (action == TurretYaw || action == TurretPitch) {
            auto& a = view[action - TurretYaw];
            if (a.enabled) {
                a.rawVelocity = fixed::add(a.rawVelocity, sign(value) * a.velocityLimit);
                a.keyboardOverride = true;
            }
        } else if ((action == StrafeHorizontal || action == StrafeVertical) && !turret) {
            int i = action - StrafeHorizontal;
            strafe[i] = sign(value) * strafeLimit;
            if (value) {
                strafeKey[i] = true;
            }
        } else if (action == ShipSpeed) {
            changeSpeed(value);
        } else if (action == CameraYaw || action == CameraPitch) {
            digitalGlance = true;
            glance[action - CameraYaw] = sign(value) * fixed::kFixedOne;
        }
    }

    // CL_ApplyBoundAxis. Linux 0x0805d4e0 | Windows 0x004cfc00
    void axis(int action, int raw) {
        int axisValue = fixed::fixedDiv(raw, 65535);
        auto flags = game.video.input.flags;
        if (action >= ShipYaw && action <= ShipRoll) {
            int i = action - ShipYaw;
            if (autopilot() || turnKey[i]) {
                autopilotOverride |= std::abs(axisValue) > 32767;
                return;
            }
            int limit = std::min(step(i), fixed::mulDiv(fixed::kFixedOne, game.settings.joySensitivity, 100));
            int amount = fixed::fixedMul(axisValue, limit);
            if ((action == ShipYaw && !(flags & InputFlag::InvertStickYaw)) ||
                (action == ShipPitch && (flags & InputFlag::InvertStickPitch)) || action == ShipRoll) {
                amount = fixed::sub(0, amount);
            }
            turn[i] = fixed::add(turn[i], amount);
        } else if (action == TurretYaw || action == TurretPitch) {
            auto& viewAxis = view[action - TurretYaw];
            if (!viewAxis.keyboardOverride) {
                viewAxis.rawVelocity =
                    fixed::add(viewAxis.rawVelocity,
                               fixed::fixedMul((action == TurretYaw || (flags & InputFlag::InvertStickPitch))
                                                   ? -axisValue
                                                   : axisValue,
                                               viewAxis.velocityLimit));
            }
        } else if ((action == StrafeHorizontal || action == StrafeVertical) && !turret) {
            int i = action - StrafeHorizontal;
            if (autopilot() || strafeKey[i]) {
                autopilotOverride |= std::abs(axisValue) > 32767;
                return;
            }
            strafe[i] = fixed::fixedMul(i ? -axisValue : axisValue, strafeLimit);
        } else if (action == ShipSpeed && axisValue) {
            if (autopilot()) {
                autopilotOverride |= std::abs(axisValue) > 32767;
                return;
            }
            int max = maximum();
            int increment = fixed::mulDiv(max, std::min(100, game.time.frameDeltaMs), 750);
            if (max) {
                increment = fixed::mulDiv(increment, fixed::add(std::abs(ship.flight.speed), max / 4), max);
            }
            throttle.accelerationRequested |= increment > 250;
            throttle.inputFlags &= ~InputFlag::ThrottleActive;
            ship.flight.desiredSpeed = std::max(
                -5000,
                std::min(max, fixed::sub(ship.flight.desiredSpeed, fixed::fixedMul(increment, axisValue))));
        } else if (!digitalGlance) {
            if (action == CameraYaw || action == CameraPitch) {
                glance[action - CameraYaw] = axisValue;
                analogGlance = true;
            } else if ((action == AbsoluteCameraYaw || action == AbsoluteCameraPitch) && axisValue) {
                glance[action - AbsoluteCameraYaw] = axisValue / 4;
                absoluteGlance = true;
            }
        }
    }

    void throttleLever(int raw) {
        int axisValue = fixed::fixedDiv(raw, 65535);
        if (autopilot()) {
            return;
        }
        constexpr int kFullReverseAxis = 64225;
        constexpr int kReverseStartAxis = 32768;
        constexpr int kNeutralStartAxis = 26215;
        constexpr int kMaxReverseSpeed = -5000;

        int target;
        if (axisValue >= kFullReverseAxis) {
            target = kMaxReverseSpeed;
        } else if (axisValue >= kReverseStartAxis) {
            target = fixed::mulDiv(kMaxReverseSpeed, 2 * axisValue - 96992, 62916) - 2500;
        } else if (axisValue >= kNeutralStartAxis) {
            target = 0;
        } else {
            target = fixed::mapClampedRange(-kFullReverseAxis, kNeutralStartAxis, maximum(), 0, axisValue);
        }
        throttle.accelerationRequested |= std::abs(fixed::sub(target, ship.flight.desiredSpeed)) > 250;
        ship.flight.desiredSpeed = target;
    }

    void trigger(int raw, int& latch) {
        int axisValue = fixed::fixedDiv(raw, 65535);
        if (throttle.inputFlags & InputFlag::ThrottleActive) {
            latch = axisValue;
        } else if (latch < -5) {
            if (!axisValue) {
                return;
            }
            throttle.inputFlags |= InputFlag::ThrottleActive;
        } else {
            latch = (axisValue || latch > 0) ? axisValue : latch - 1;
            return;
        }
        if (autopilot()) {
            autopilotOverride |= axisValue > 32767;
            return;
        }
        int maxSpeed = maximum();
        constexpr int kFullThrottleAxis = 64880;
        int target = 0;
        if (axisValue >= kFullThrottleAxis) {
            target = maxSpeed;
        } else if (axisValue > 0) {
            target =
                fixed::add(fixed::mulDiv(maxSpeed, 2 * axisValue - kFullThrottleAxis, 2 * kFullThrottleAxis),
                           maxSpeed / 2);
        }
        throttle.accelerationRequested |= std::abs(fixed::sub(target, ship.flight.desiredSpeed)) > 250;
        ship.flight.desiredSpeed = target;
    }

    void mouse(int action, int raw, MouseSamples& history) {
        bool inverted = game.video.input.flags & InputFlag::InvertMouseTilt;
        if (action >= ShipYaw && action <= TurretPitch) {
            // Turrets store signed samples. Ship pitch applies the current inversion to the entire
            // history after filtering (Windows TC 0x00410373, AP 0x0040ed43, FL 0x004cefa4).
            if (action == TurretYaw || (action == TurretPitch && inverted)) {
                raw = fixed::sub(0, raw);
            }
            int dt = game.time.frameDeltaMs;
            if (dt < 10) {
                if (dt + history.time <= 10) {
                    history.time += dt;
                    history.delta = fixed::add(history.delta, raw);
                } else {
                    // ORIGINAL_BEHAVIOR: A new bucket starts at frame time minus ten, even when negative.
                    history.previous = history.delta;
                    history.delta = raw;
                    history.time = dt - 10;
                }
                dt = history.time + 10;
                raw = fixed::add(history.delta, history.previous);
            } else {
                history = {};
            }
            if (!raw) {
                return;
            }
            if (action == ShipYaw || (action == ShipPitch && inverted)) {
                raw = fixed::sub(0, raw);
            }
            int limit = action <= ShipRoll ? fixed::kFixedOne : fixed::kFixedOne / 2;
            int v = std::clamp(fixed::mulDiv(32768, raw, dt ? dt : 1), -limit, limit);
            if (action <= ShipRoll) {
                if (!autopilot()) {
                    turn[action - ShipYaw] = fixed::add(turn[action - ShipYaw], v);
                }
            } else {
                auto& a = view[action - TurretYaw];
                a.rawVelocity = fixed::add(a.rawVelocity, v);
            }
        } else if (action == CameraYaw && std::abs(raw) > 14) {
            digitalGlance = true;
            glance[0] = sign(raw) * fixed::kFixedOne;
        } else if (action == CameraPitch && std::abs(raw) > 11) {
            digitalGlance = true;
            glance[1] = (inverted ? sign(raw) : -sign(raw)) * fixed::kFixedOne;
        } else if (action >= CursorShipYaw && action <= CursorTurretPitch && cockpit) {
            auto* camera = game.data.graph.find(cockpit->camera.id);
            if (!camera) {
                return;
            }
            engine3d::ProjectionViewport viewport{game.video.width(), game.video.height(), game.video.scaleX,
                                                  game.video.scaleY};
            auto& cursor = game.state.cursor;
            auto ray = unprojectCameraPoint(*camera, viewport, cursor.x, cursor.y, fixed::kFixedOne);
            int i = (action - CursorShipYaw) % 2;
            int gain = CursorSteering::CL_GetCursorSteeringGain(
                i ? ray.y : ray.x, camera->focus,
                game.data.objects.global(types::SG_CURSORSTEERING_DAMPING, 30));
            if (action <= CursorShipPitch) {
                if (!autopilot()) {
                    turn[i] = fixed::add(turn[i], i ? gain : -gain);
                }
            } else if (view[i].enabled) {
                view[i].rawVelocity = fixed::add(view[i].rawVelocity, i ? gain : -gain);
            }
        }
    }

    void apply();
};

// Second half of CL_ProcessPlayerInput. Linux 0x08059c40 | Windows 0x004d0250
void PlayerInput::Frame::apply() {
    auto& flight = ship.flight;
    int dt = game.time.frameDeltaMs;
    const bool fl = gameEdition() == GameEdition::FL;
    if (!autopilot()) {
        int sum = fixed::add(fixed::add(steps.x, steps.y), steps.z);
        int* speeds[]{&flight.rotationSpeed.x, &flight.rotationSpeed.y, &flight.rotationSpeed.z};
        for (int i = 0; i < 3; ++i) {
            float acceleration = ship.type == sector::MainType::Ship
                                     ? fixed::fixedMul(sum, i == 2 ? 16384 : 31129) / 65536.f
                                     : 52428.f / 65536.f;
            int limit = step(i);
            int target = std::max(-limit, std::min(limit, turn[i]));
            float previous = *speeds[i] / 65536.f;
            // TC 0x0041021f and AP 0x0040ebef store the acceleration step as a float
            // only after both multiplies. FL rounds the first product too.
            float amount = float((fl ? dt * acceleration : dt * double(acceleration)) * 0.001);
            float current = approach(previous, target / 65536.f, amount);
            moved |= std::abs(current - previous) > 327.f / 65536.f;
            if (i == 2 && (game.world.clientDataFlags & 2) && unsigned(flight.angles.beta - 8192) > 49152u) {
                if (!target) {
                    game.world.clientDataFlags &= ~4;
                    continue;
                }
                game.world.clientDataFlags |= 4;
            }
            *speeds[i] = fixed::truncateToWord(current * 65536.f);
        }
    }
    if (ship.instance && strafeLimit) {
        int byAxis[2]{};
        for (int i = 0; i < 2; ++i) {
            if (strafe[i]) {
                // FL 0x004d2450 shares a single-precision reciprocal. TC 0x004133b6 and
                // AP 0x00411e16 keep the quotients and final product in x87 registers.
                if (fl) {
                    const float inverse = 1.f / strafeLimit;
                    float increment = float((dt * 20000.f) * 0.001) * inverse;
                    byAxis[i] =
                        fixed::truncateToWord(approach(0.f, strafe[i] * inverse, increment) * strafeLimit);
                } else {
                    double increment = dt * 20000. * 0.001 / strafeLimit;
                    byAxis[i] = fixed::truncateToWord(
                        approach(0., double(strafe[i]) / strafeLimit, increment) * strafeLimit);
                }
                moved = true;
            }
        }
        flight.glide =
            flight.glide + fixed::transformByColumns({byAxis[0], byAxis[1], 0}, ship.instance->rotation);
    }
    if (view[0].enabled) {
        auto& activeCockpit = *cockpit;
        CL_IntegrateViewAxis(view[0], activeCockpit.viewAngularVelocity[0], activeCockpit.viewRotation[0],
                             dt);
        CL_IntegrateViewAxis(view[1], activeCockpit.viewAngularVelocity[1], activeCockpit.viewRotation[1],
                             dt);
        activeCockpit.targetViewRotation = {activeCockpit.viewRotation[0], activeCockpit.viewRotation[1], 0};
        activeCockpit.viewRotation = activeCockpit.targetViewRotation;
        activeCockpit.viewLocked = true;
        moved |= view[0].moved || view[1].moved;
    }
    if (!ship.parent || ship.parent->type != sector::MainType::Space) {
        flight.rotationSpeed = {};
    }
    if (absoluteGlance) {
        if (cockpit) {
            cockpit->targetViewRotation = {fixed::sub(0, glance[0]), fixed::sub(0, glance[1]), 0};
            if (cockpit->viewLocked) {
                cockpit->viewRotation = cockpit->targetViewRotation;
            }
        }
    } else if (headRoll) {
        // CL_InputHeadTracked6DOF. Linux 0x08052d20 | Windows 0x004cf9b0
        // ORIGINAL_BEHAVIOR: Windows reads six hardware axes and passes zero for all three translations.
        game.callInput(150, "InputHeadTracked6DOF", {glance[0], glance[1], *headRoll, 0, 0, 0});
    } else if ((analogGlance || digitalGlance) &&
               (std::abs(glance[0]) > 16384 || std::abs(glance[1]) > 16384)) {
        constexpr int kGlanceDirections[]{ViewFromEast, ViewFromSoutheast, ViewFromSouth, ViewFromSouthwest,
                                          ViewFromWest, ViewFromNorthwest, ViewFromNorth, ViewFromNortheast};
        double angle = std::atan2(double(glance[1]) / 65536., double(glance[0]) / 65536.);
        // TC 0x00410f56 and AP 0x0040f940 keep FPATAN on the stack. FL 0x004cfaf3
        // stores the angle as a float before choosing the glance direction.
        constexpr float octantsPerRadian = 1.2732395f;
        int octant =
            (fl ? int(float(angle) * octantsPerRadian + 8.5f) : int(angle * octantsPerRadian + 8.5)) % 8;
        game.queue(150, "InputAction", {kGlanceDirections[octant]});
        moved = true;
    }
    if ((moved || throttle.accelerationRequested) && game.time.timeScale != fixed::kFixedOne) {
        game.queue(150, "StopFastForward");
    }
    if (autopilot() && autopilotOverride) {
        cancelAutopilot();
    }
}

void PlayerInput::flight(Game& game, presentation::Cockpit* cockpit, sector::SectorObject& object,
                         bool processControls) {
    Frame frame(game, object, cockpit);
    auto& input = game.video.input;
    auto& bindings = game.state.matrix;
    bool shipCommands = !frame.turret && !(game.settings.inputModeMask & 2) &&
                        !((game.settings.inputModeMask & 1) && input.shift);
    if (shipCommands && frame.autopilot()) {
        constexpr int kAutopilotInterruptActions[]{
            StrafeUp, StrafeDown, StrafeLeft, StrafeRight, PitchUp,    PitchDown,   YawLeft,
            YawRight, RollLeft,   RollRight,  Accelerate,  Decelerate, BrakeToStop, MatchSpeedToTarget};
        bool interrupt =
            std::any_of(std::begin(kAutopilotInterruptActions), std::end(kAutopilotInterruptActions),
                        [&](int actionCode) { return actionCount_[actionCode] != 0; });
#ifdef __ANDROID__
        interrupt |= processControls && input.touchThrottle;
#endif
        if (interrupt) {
            frame.cancelAutopilot();
        } else {
            shipCommands = false;
        }
    }

    auto binding = [&](int i) {
        bool modifierPressed = (input.joystickButtons & bindings.modifierMasks[i == 2 || i == 3]) != 0;
        return bindings.joystick[2 * frame.turret + modifierPressed][i];
    };

    if (processControls) {
        if ((input.flags & InputFlag::DigitalPrimaryStick) == InputFlag::DigitalPrimaryStick) {
            for (int i : {1, 0}) {
                int direction = input.joystickAxes[i];
                if (direction == 1 || direction == -1) {
                    frame.button(binding(i), i ? -direction : direction);
                }
            }
        }
        auto applyButton = [&](int actionCode, int action, int direction) {
            for (unsigned n = actionCount_[actionCode]; n; --n) {
                frame.button(action, direction);
            }
        };
        if (frame.turret) {
            applyButton(PitchUp, TurretPitch, 1);
            applyButton(PitchDown, TurretPitch, -1);
            applyButton(YawRight, TurretYaw, -1);
            applyButton(YawLeft, TurretYaw, 1);
        } else {
            applyButton(StrafeUp, StrafeVertical, 1);
            applyButton(StrafeDown, StrafeVertical, -1);
            applyButton(StrafeRight, StrafeHorizontal, 1);
            applyButton(StrafeLeft, StrafeHorizontal, -1);
            applyButton(PitchUp, ShipPitch, 1);
            applyButton(PitchDown, ShipPitch, -1);
            applyButton(YawRight, ShipYaw, 1);
            applyButton(YawLeft, ShipYaw, -1);
            applyButton(RollLeft, ShipRoll, 1);
            applyButton(RollRight, ShipRoll, -1);
        }
        if ((input.flags & InputFlag::AnalogPrimaryStick) == InputFlag::AnalogPrimaryStick) {
            frame.axis(binding(0), input.joystickAxes[0]);
            frame.axis(binding(1), input.joystickAxes[1]);
        }
        if ((input.flags & InputFlag::AnalogSecondaryStick) == InputFlag::AnalogSecondaryStick) {
            for (int i : {2, 3}) {
                if (input.joystickAxisFlags & (i == 2 ? 4 : 16)) {
                    frame.axis(binding(i), input.joystickAxes[i]);
                }
            }
        }
        if (input.flags & InputFlag::RudderPresent) {
            frame.axis(binding(4), input.joystickAxes[4]);
        }
        if ((input.flags & InputFlag::ActiveThrottle) == InputFlag::ActiveThrottle) {
            if (binding(5) == ShipSpeed) {
                frame.throttleLever(input.joystickAxes[5]);
            }
            // ORIGINAL_BUG: Other throttle assignments pass through the fixed-point normalization twice.
            else {
                frame.axis(binding(5), fixed::fixedDiv(input.joystickAxes[5], 65535));
            }
        }
        if ((input.joystickAxisFlags & 0xc0) == 0xc0 && binding(6) == ShipSpeed) {
            frame.trigger(input.joystickAxes[6], triggerLatch_);
        }
        if ((input.joystickAxisFlags & 0x300) == 0x300 && binding(7) == ShipSpeed) {
            frame.trigger(input.joystickAxes[7], triggerLatch_);
        }
    }

    for (int i = 0; i < 2; ++i) {
        int action = bindings.mouse[frame.turret][i];
        frame.mouse(action, i ? input.dy : input.dx,
                    mouseHistory_[action >= ShipYaw && action <= TurretPitch ? action - ShipYaw : 0]);
    }
    // AP added InputHeadTracked6DOF. TC handles the POV solely through glance controls.
    if (processControls && gameEdition() != GameEdition::TC) {
        if (auto pose = game.video.readHeadPose()) {
            frame.throttle.inputFlags |= InputFlag::PovPresent;
            if (!frame.digitalGlance) {
                // AP 0x00411b97 and FL 0x004d209a overwrite the two shared look axes
                // even when an absolute camera binding will consume them directly.
                frame.glance = {pose->rotation[0], pose->rotation[1]};
                frame.headRoll = pose->rotation[2];
            }
        }
    }

    if (processControls && shipCommands) {
        for (unsigned n = actionCount_[Accelerate]; n; --n) {
            frame.changeSpeed(1);
        }
        for (unsigned n = actionCount_[Decelerate]; n; --n) {
            frame.changeSpeed(-1);
        }
        if (actionCount_[BrakeToStop]) {
            frame.changeSpeed(0);
        }
        if (actionCount_[MatchSpeedToTarget]) {
            frame.throttle.inputFlags &= ~InputFlag::ThrottleActive;
            auto* tracked = cockpit ? game.world.find(cockpit->trackedObject.id) : nullptr;
            if (tracked) {
                object.flight.desiredSpeed = std::min(frame.maximum(), tracked->flight.speed);
            }
        } else if (actionCount_[BoostExtension]) {
            if (game.CL_CheckEquipment(40)) {
                sector::increaseThrottle(game.world.combat, object, frame.throttle, game.time.gameTimeMs,
                                         game.time.frameDeltaMs);
            } else {
                frame.throttle.inputFlags &= ~InputFlag::ThrottleActive;
                object.flight.desiredSpeed = frame.maximum();
            }
        }
        if (actionCount_[LockThrottle]) {
            frame.throttle.inputFlags &= ~InputFlag::ThrottleActive;
        }
    }
    if (processControls) {
        if (actionCount_[CursorFire]) {
            game.queue(150, "InputAction", {CursorFire});
        } else if (actionCount_[BoresightFire]) {
            game.queue(150, "InputAction", {BoresightFire});
        }
    }
    frame.apply();
#ifdef __ANDROID__
    // Autopilot and commands can move the setpoint while the lever is idle.
    int desired = object.flight.desiredSpeed;
    int limit = desired < 0 ? 5000 : std::max(1, frame.maximum());
    input.commandedThrottle = std::clamp(float(desired) / limit, -1.f, 1.f);
#endif
}
} // namespace x3::client
