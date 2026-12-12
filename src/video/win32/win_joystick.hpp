#pragma once
#include "video/display.hpp"
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>
#include <xinput.h>

namespace x3fl::video {
class WinJoystick {
public:
    explicit WinJoystick(InputState& input) : input_(input) {}

    ~WinJoystick();
    void initialize(IDirectInput8W&, HWND, const system::SystemState&);
    bool xboxConnected() const;
    void poll();
    void setAcquired(bool active);
    void deadzone(int percent);
    void playForce(int effect, int x, int z);

private:
    InputState& input_;
    IDirectInputDevice8W* device_{};
    IDirectInput8W* directInput_{};
    HWND window_{};
    const system::SystemState* settings_{};
    HMODULE xinput_{};
    using ReadPad = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    ReadPad readPad_{};
    int padIndex_{-1};
    int filteredRudder_{};
    unsigned failedPolls_{};
    std::array<IDirectInputEffect*, 4> effects_{};
    bool create(REFGUID);
    void prepare();
    void releaseDevice();
    void createEffects();
    void useXInput();
    void readXInput();
    static BOOL CALLBACK enumerateObject(const DIDEVICEOBJECTINSTANCEW*, void*);
};
} // namespace x3fl::video
