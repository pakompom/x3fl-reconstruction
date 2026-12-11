#include "input.hpp"

#include "../engine3d/fixed_math.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::client {
using engine3d::add;
using engine3d::mulDiv;
using engine3d::sub;

// Linux 0x08059960, 0x0804ebb6 | Windows 0x00419fc0
int CL_MapClampedInputRange(int inputMin, int inputMax, int outputMin, int outputMax, int input) {
    const int outputMid = add(outputMin, outputMax) / 2;
    if (inputMin == inputMax) {
        return outputMid;
    }
    if (input <= inputMin) {
        return outputMin;
    }
    if (input >= inputMax) {
        return outputMax;
    }
    const int width = sub(inputMax, inputMin);
    const int height = sub(outputMax, outputMin);
    const int sum = add(inputMin, inputMax);
    // ORIGINAL_BEHAVIOR: Small ranges retain a half-step of precision when the endpoints sum to an odd number.
    if (input < 65536 && width < 65536) {
        return add(outputMid, mulDiv(height, sub(add(input, input), sum), add(width, width)));
    }
    return add(outputMid, mulDiv(height, sub(input, sum / 2), width));
}

// Linux 0x0805cf30 | Windows 0x004d2950
int CL_GetControlAxisIndex(int control) {
    if (control >= 256 && control < 264) {
        return control - 256;
    }
    if (control == 512 || control == 513) {
        return control - 512;
    }
    return -1;
}

ControlMatrix::ControlMatrix() {
    CL_InitDefaultAxisBindings();
}

// Linux 0x080517a0 | Windows initial bindings consumed by CL_ProcessPlayerInput (0x004d0250).
void ControlMatrix::CL_InitDefaultAxisBindings() {
    using enum AxisAction;
    joystick = {
        {{ShipYaw, ShipPitch, StrafeHorizontal, StrafeVertical, ShipRoll, ShipSpeed, ShipSpeed, MapToButtons},
         {CameraYaw, CameraPitch, ShipRoll, ShipSpeed, ShipRoll, ShipSpeed, ShipSpeed, MapToButtons},
         {TurretYaw, TurretPitch, Unassigned, Unassigned, Unassigned, ShipSpeed, ShipSpeed, MapToButtons},
         {TurretYaw, TurretPitch, Unassigned, Unassigned, Unassigned, ShipSpeed, ShipSpeed, MapToButtons}}};
    mouse = {{{MouseHorizontal, MouseVertical}, {MouseHorizontal, MouseVertical}}};
}

// Linux 0x0805cfd0 | Windows 0x004d29d0, CL_SetAxisBinding 0x004cfbb0
void ControlMatrix::X2_SetControlMatrix(int control, int action, bool alternate, bool shifted) {
    int axis = CL_GetControlAxisIndex(control);
    if (axis < 0 || action > AxisAction::AbsoluteCameraPitch) {
        return;
    }
    // ORIGINAL_BEHAVIOR: Negative action numbers survive a set/get round trip. Mouse bindings ignore shift.
    if (control >= 512) {
        mouse[alternate][axis] = action;
    } else {
        joystick[2 * alternate + shifted][axis] = action;
    }
}

// Linux 0x0805d090 | Windows 0x004d2a20
int ControlMatrix::X2_GetControlMatrix(int control, bool alternate, bool shifted) const {
    int axis = CL_GetControlAxisIndex(control);
    if (axis < 0) {
        return 0;
    }
    return control >= 512 ? mouse[alternate][axis] : joystick[2 * alternate + shifted][axis];
}

// Linux 0x0805d140 | Windows in X2_SysCall 0x0047b680
void ControlMatrix::X2_SetModifierButton(unsigned modifier, int mask) {
    if (modifier < modifierMasks.size()) {
        modifierMasks[modifier] = mask;
    }
}

// Linux 0x08059bb0 | Windows in CL_ProcessPlayerInput 0x004d0250
int ControlMatrix::CL_UpdateAxisKeyPress(int axis, int position, bool alternate, bool shifted) const {
    if (axis < 0 || axis >= 8 || joystick[2 * alternate + shifted][axis] != AxisAction::MapToButtons) {
        return 0;
    }
    if (position > 32766) {
        return 478 + 2 * axis;
    }
    if (position < -32766) {
        return 477 + 2 * axis;
    }
    return 0;
}

// Linux 0x0805d160 | Windows 0x004cf480
void CL_IntegrateViewAxis(ViewAxis& axis, int& velocity, int& position, int frameDelta) {
    if (!axis.enabled) {
        return;
    }
    if (axis.rawVelocity > axis.velocityLimit) {
        axis.rawVelocity = axis.velocityLimit;
    } else if (axis.rawVelocity < sub(0, axis.velocityLimit)) {
        axis.rawVelocity = sub(0, axis.velocityLimit);
    }
    const float target = engine3d::fixedDiv(axis.rawVelocity, axis.velocityLimit) * (1.0f / 65536.0f);
    // ORIGINAL_BEHAVIOR: [port] Windows multiplies by 0.001f. Linux divides by 1000.f.
#ifdef _WIN32
    const float step = (static_cast<float>(frameDelta) * 570.f) * 0.001f;
#else
    const float step = (static_cast<float>(frameDelta) * 570.f) / 1000.f;
#endif
    if (target > axis.filtered) {
        axis.filtered += std::min(target - axis.filtered, step);
    } else if (axis.filtered > target) {
        axis.filtered -= std::min(axis.filtered - target, step);
    }
    velocity = engine3d::fixedMul(engine3d::truncateToWord(axis.filtered * 65536.f), axis.velocityLimit);
    int advance = mulDiv(velocity, frameDelta, 1000);
    position = add(position, advance);
    if (advance > 1310 || advance < -1310) {
        axis.moved = true;
    }
    if (position > axis.positionLimit) {
        position = axis.positionLimit;
        velocity = 0;
    }
    if (position < sub(0, axis.positionLimit)) {
        position = sub(0, axis.positionLimit);
        velocity = 0;
    }
}

// Linux 0x08059a30 | Windows in X2_SysCall 0x0047b680
void CursorSteering::X2_UpdateCursorSteering(int newMode, int newFlags, int newX, int newY) {
    mode = newMode;
    flags = newFlags;
    x = newX;
    y = newY;
}

// Linux 0x08059a60 | Windows 0x004ceac0, after the active cockpit camera unprojects the cursor.
int CursorSteering::CL_GetCursorSteeringGain(int unprojectedAxis, int cameraFocus, int damping) {
    const int sign = unprojectedAxis < 0 ? -1 : 1;
    const int magnitude = sign < 0 ? sub(0, unprojectedAxis) : unprojectedAxis;
    const int displacement = std::max(0, sub(magnitude, mulDiv(2621, cameraFocus, 16384)));
    const int numerator = engine3d::wrap(10LL * displacement * sign);
    return damping ? engine3d::wrap(std::int64_t(numerator) / damping) : 0;
}

} // namespace x3fl::client
