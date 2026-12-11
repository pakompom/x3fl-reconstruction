#pragma once

#include <array>
#include <cstdint>

namespace x3fl::client {

// Control matrix assignments in CL_ProcessPlayerInput. The shipped labels start at text page 1903, entry 7000.
enum AxisAction : int {
    Unassigned = 0,
    ShipYaw = 1,
    ShipPitch = 2,
    ShipRoll = 3,
    TurretYaw = 4,
    TurretPitch = 5,
    StrafeHorizontal = 6,
    StrafeVertical = 7,
    ShipSpeed = 8,
    CameraYaw = 9,
    CameraPitch = 10,
    MouseHorizontal = 11,
    MouseVertical = 12,
    CursorShipYaw = 13,
    CursorShipPitch = 14,
    CursorTurretYaw = 15,
    CursorTurretPitch = 16,
    MapToButtons = 17,
    AbsoluteCameraYaw = 18,
    AbsoluteCameraPitch = 19,
};

// Story InputAction codes. Page 1903 uses text entry 10000 plus the action number.
enum FlightAction : int {
    PitchUp = 524,
    PitchDown = 525,
    YawLeft = 526,
    YawRight = 527,
    RollLeft = 528,
    RollRight = 529,
    Accelerate = 531,
    Decelerate = 532,
    BoostExtension = 534,
    StrafeLeft = 540,
    StrafeRight = 541,
    StrafeUp = 542,
    StrafeDown = 543,
    BrakeToStop = 544,
    MatchSpeedToTarget = 545,
    LockThrottle = 546,
    BoresightFire = 560,
    CursorFire = 568,
    ViewFromWest = 717,
    ViewFromEast = 718,
    ViewFromNorth = 719,
    ViewFromSouth = 720,
    ViewFromNorthwest = 721,
    ViewFromNortheast = 722,
    ViewFromSoutheast = 723,
    ViewFromSouthwest = 724,
};

int CL_MapClampedInputRange(int inputMin, int inputMax, int outputMin, int outputMax, int input);
int CL_GetControlAxisIndex(int control);

struct ControlMatrix {
    ControlMatrix();
    void CL_InitDefaultAxisBindings();
    void X2_SetControlMatrix(int control, int action, bool alternate, bool shifted);
    int X2_GetControlMatrix(int control, bool alternate, bool shifted) const;
    void X2_SetModifierButton(unsigned modifier, int mask);
    int CL_UpdateAxisKeyPress(int axis, int position, bool alternate, bool shifted) const;

    std::array<std::array<int, 8>, 4> joystick{};
    std::array<std::array<int, 2>, 2> mouse{};
    std::array<int, 2> modifierMasks{1024, 2048};
};

struct ViewAxis {
    float filtered{};
    bool keyboardOverride{};
    bool moved{};
    bool enabled{};
    int rawVelocity{};
    int velocityLimit{};
    int positionLimit{};
};

void CL_IntegrateViewAxis(ViewAxis& axis, int& velocity, int& position, int frameDelta);

struct CursorSteering {
    int mode{};
    int flags{};
    int x{};
    int y{};
    void X2_UpdateCursorSteering(int mode, int flags, int x, int y);
    static int CL_GetCursorSteeringGain(int unprojectedAxis, int cameraFocus, int damping);
};

} // namespace x3fl::client
