#pragma once

namespace x3fl::video {

// Internal key codes used by S_FormatKeyCombination and Story input.
enum GameKey : int {
    MouseLeft = 280,
    MouseRight = 281,
    MouseMiddle = 282,
    MouseDeltaX = 285,
    MouseDeltaY = 286,
    MouseButton8 = 287,
    WheelUp = 294,
    WheelDown = 295,
    JoystickButton1 = 296,
    PovUp = 320,
    PovDown = 321,
    PovLeft = 322,
    PovRight = 323,
    PovUpLeft = 324,
    PovUpRight = 325,
    PovDownLeft = 326,
    PovDownRight = 327,
    LeftShift = 413,
    RightShift = 414,
};

enum KeyModifier : int { ShiftKey = 0x1000, ShortPress = 0x2000, LongPress = 0x4000 };

inline constexpr int kKeyCodeMask = 0x0fff;
inline constexpr int kWheelDeltaPerNotch = 120;

} // namespace x3fl::video
