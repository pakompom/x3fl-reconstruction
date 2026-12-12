#pragma once

#include "video/display.hpp"

#include <SDL3/SDL.h>

namespace x3fl::video {

class SDLInput {
public:
    explicit SDLInput(Display& display) : display_(display), input_(display.input) {}

    ~SDLInput();
    void initialize(SDL_Window*, const system::SystemState&);
    void close();
    void poll();
    void grab(bool enabled);

private:
    Display& display_;
    InputState& input_;
    SDL_Window* window_{};
    SDL_Joystick* joystick_{};
    const system::SystemState* settings_{};
    int axisCount_{};
    int buttonCount_{};
    unsigned heldMouse_{};
    double remainderX_{};
    double remainderY_{};
    double wheelRemainder_{};
    std::array<std::array<char, 5>, SDL_SCANCODE_COUNT> scanText_{};
    std::vector<unsigned> releaseNextPoll_;
    bool resetButtons_{};
    void S_WaitForSDLEvent();
    void pollKeyboard();
    void pollMouse();
    void pollJoystick();
};

} // namespace x3fl::video
