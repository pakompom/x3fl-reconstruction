#include "player_input.hpp"

#include "client/game.hpp"
#include "story/native/native_commands.hpp"

namespace x3::client {

namespace InputFlag = system::InputFlag;
using video::GameKey;
using video::KeyModifier;

namespace {
bool axisEnabled(const video::InputState& in, int axis) {
    switch (axis) {
    case 0:
    case 1:
        return (in.flags & InputFlag::AnalogPrimaryStick) == InputFlag::AnalogPrimaryStick;
    case 2:
    case 3:
        return (in.flags & InputFlag::AnalogSecondaryStick) == InputFlag::AnalogSecondaryStick &&
               (in.joystickAxisFlags & (axis == 2 ? 4 : 16));
    case 4:
        return in.flags & InputFlag::RudderPresent;
    case 5:
        return (in.flags & InputFlag::ActiveThrottle) == InputFlag::ActiveThrottle;
    case 6:
        return (in.joystickAxisFlags & 0xc0) == 0xc0;
    case 7:
        return (in.joystickAxisFlags & 0x300) == 0x300;
    default:
        return false;
    }
}
}

// Linux 0x08052e30 | Windows in CL_SynthesizeKeyPress at 0x004d0190 and CL_ProcessPlayerInput at 0x004d0250.
int Game::CL_TranslateKey(int key) {
    callInput(150, "TranslateKey", {key});
    return story::nativeInteger(state.replyValue);
}

// Linux 0x08052cb0 | Windows in CL_PollPlayerInput at 0x004787b0 and CL_SynthesizeKeyPress at 0x004d0190.
int Game::CL_InvokeStoryInput(int key) {
    callInput(150, "Input", {key});
    const int result = story::nativeInteger(state.replyValue);
    if (result == -1) {
        state.exitLocation = true;
    }
    return result;
}

// Linux 0x08052e90 | Windows in CL_ProcessPlayerInput at 0x004d0250.
int Game::CL_CheckEquipment(int ware) {
    callInput(150, "CheckEquipment", {ware});
    return story::nativeInteger(state.replyValue);
}

// Linux 0x08059b50 | Windows 0x004d0190
void PlayerInput::CL_SynthesizeKeyPress(Game& game, int raw, int shift) {
    const int key = raw | shift;
    const int action = game.CL_TranslateKey(key);
    game.CL_InvokeStoryInput(key);
    synthesized = true;
    game.video.input.keyPressed[raw] = 1;
    if (unsigned(action) < actionCount_.size()) {
        ++actionCount_[action];
    }
}

// Device processing in CL_ProcessPlayerInput. Linux 0x08059c40 | Windows 0x004d0250.
void PlayerInput::translateDevices(Game& game, bool hasShip) {
    auto& input = game.video.input;
    auto& matrix = game.state.matrix;
    auto count = [&](int action) {
        if (unsigned(action) < actionCount_.size()) {
            ++actionCount_[action];
        }
    };
    const int shift = input.shift ? KeyModifier::ShiftKey : 0;
    actionCount_.fill(0);
    for (unsigned button = 0; button < 30; ++button) {
        if ((input.joystickButtons & (1u << button)) && !game.settings.ignoredButtons[button]) {
            CL_SynthesizeKeyPress(game, GameKey::JoystickButton1 + button, shift);
        }
    }
    // Joystick buttons can switch the active cockpit before the axis bindings are read.
    auto& manager = game.instruments.manager;
    auto* cockpit = hasShip ? manager.find(manager.activeCockpitId) : nullptr;
    const bool turret = cockpit && cockpit->cockpitNumber > 0;
    for (int axis = 0; axis < 8; ++axis) {
        if (axisEnabled(input, axis)) {
            bool modifier = (input.joystickButtons & matrix.modifierMasks[axis == 2 || axis == 3]) != 0;
            if (int raw = matrix.CL_UpdateAxisKeyPress(axis, input.joystickAxes[axis], turret, modifier)) {
                CL_SynthesizeKeyPress(game, raw, input.shift ? KeyModifier::ShiftKey : 0);
            }
        }
    }
    for (unsigned button = 0; button < 8; ++button) {
        if (input.mouseButtons & (1u << button)) {
            CL_SynthesizeKeyPress(game, GameKey::MouseLeft + button, shift);
        }
    }
    if (input.wheel >= video::kWheelDeltaPerNotch || input.wheel <= -video::kWheelDeltaPerNotch) {
        const int step = input.wheel > 0 ? video::kWheelDeltaPerNotch : -video::kWheelDeltaPerNotch;
        const int key = shift | KeyModifier::ShortPress | (step > 0 ? GameKey::WheelUp : GameKey::WheelDown);
        const int action = game.CL_TranslateKey(key);
        while (step > 0 ? input.wheel >= video::kWheelDeltaPerNotch
                        : input.wheel <= -video::kWheelDeltaPerNotch) {
            input.wheel -= step;
            game.CL_InvokeStoryInput(key);
            count(action);
        }
        synthesized = true;
    }
    constexpr int kHatKeys[]{GameKey::PovUp,   GameKey::PovUpRight,  GameKey::PovRight, GameKey::PovDownRight,
                             GameKey::PovDown, GameKey::PovDownLeft, GameKey::PovLeft,  GameKey::PovUpLeft};
    if ((input.flags & InputFlag::ActivePov) == InputFlag::ActivePov && input.hat >= 0 &&
        input.hat <= 31500 && input.hat % 4500 == 0) {
        CL_SynthesizeKeyPress(game, kHatKeys[input.hat / 4500], shift);
    }
    for (int raw = 0; raw < 512; ++raw) {
        if (input.keyPressed[raw]) {
            int action = game.CL_TranslateKey(raw | (input.shift ? KeyModifier::ShiftKey : 0));
            if (action && action != raw && unsigned(action) < actionCount_.size()) {
                count(action);
            } else if (!pressedAt_[raw]) {
                pressedAt_[raw] = game.time.realTimeMs;
            }
        } else if (pressedAt_[raw] && raw != GameKey::LeftShift && raw != GameKey::RightShift) {
            int elapsed = engine3d::sub(game.time.realTimeMs, pressedAt_[raw]);
            // ORIGINAL_BEHAVIOR: A backward real-time adjustment counts as a short press in the signed comparison.
            game.CL_InvokeStoryInput(raw | (input.shift ? KeyModifier::ShiftKey : 0) |
                                     (elapsed < 501 ? KeyModifier::ShortPress : KeyModifier::LongPress));
            synthesized = true;
            pressedAt_[raw] = 0;
        }
    }
}

// CL_ProcessPlayerInput. Linux 0x08059c40 | Windows 0x004d0250
void PlayerInput::CL_ProcessPlayerInput(Game& game, sector::SectorObject* ship, bool processControls) {
    const int shipId = ship ? ship->id : 0;
    translateDevices(game, ship != nullptr);
    // Input runs immediately. Keep the poll's ship, but look up the cockpit again for flight.
    // Windows TC 0x0041230f, AP 0x00410cff, FL 0x004d0f6a.
    auto& manager = game.instruments.manager;
    ship = shipId ? game.world.find(shipId) : nullptr;
    auto* cockpit = ship ? manager.find(manager.activeCockpitId) : nullptr;
    const bool turret = cockpit && cockpit->cockpitNumber > 0;
    auto& bindings = game.state.matrix.mouse[turret];
    int delta[2]{};
    for (int axis = 0; axis < 2; ++axis) {
        int binding = bindings[axis];
        if (binding >= AxisAction::MouseHorizontal && binding <= AxisAction::CursorTurretPitch) {
            delta[(binding - AxisAction::MouseHorizontal) % 2] =
                engine3d::add(delta[(binding - AxisAction::MouseHorizontal) % 2],
                              axis ? game.video.input.dy : game.video.input.dx);
        }
    }
    if (ship) {
        flight(game, cockpit, *ship, processControls);
    }
    if (delta[0] || delta[1]) {
        game.queue(150, "InputMouseDelta", {delta[0], delta[1]});
    }
}
} // namespace x3::client
