#include "sdl_input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace x3::video {

namespace InputFlag = system::InputFlag;

namespace {
// Linux 0x0819bed0, 0x0819bf90, 0x0819c000. Windows configures its axes through DirectInput.
int S_ScaleJoystickAxisWithDeadzone(int raw, float scale, int percent) {
    int edge = int(std::int64_t(percent) * 32768 / 100);
    if (raw <= edge && raw >= -std::int64_t(edge)) {
        return 0;
    }
    double fraction =
        raw > edge ? (double(raw) - edge) / (32767.0 - edge) : (double(raw) + edge) / (32768.0 - edge);
    return int(std::clamp((scale * 65535.f) * float(fraction), -65535.f, 65535.f));
}

int S_ScaleJoystickAxis(int raw, float scale) {
    float fraction = raw > 0 ? raw / 32767.f : raw / 32768.f;
    return int(std::clamp((scale * 65535.f) * fraction, -65535.f, 65535.f));
}

int S_ScaleJoystickThrottle(int raw, float scale, int percent) {
    int edge = int(std::int64_t(percent) * 65535 / 100);
    if (raw + 32768 <= edge) {
        return 0;
    }
    float fraction = float(raw + 32768 - edge) / float(65535 - edge);
    return int(std::clamp((scale * 65535.f) * fraction, 0.f, 65535.f));
}

}

SDLInput::~SDLInput() {
    close();
}

void SDLInput::close() {
#ifdef __ANDROID__
    if (window_) {
        SDL_RemoveEventWatch(lifecycle, this);
        window_ = nullptr;
    }
#endif
    if (joystick_) {
        SDL_CloseJoystick(joystick_);
        joystick_ = nullptr;
    }
}

// S_InitIO2. Linux 0x0819c4e0 | Windows 0x004eef40
void SDLInput::initialize(SDL_Window* window, const system::SystemState& settings) {
    window_ = window;
    settings_ = &settings;
    auto& input = input_;
    input.flags &= ~InputFlag::PrimaryStick;
    if (settings.joystickIndex >= 0) {
        SDL_SetJoystickEventsEnabled(false);
        int count{};
        auto* devices = SDL_GetJoysticks(&count);
        if (count > 0) {
            joystick_ =
                SDL_OpenJoystick(devices[settings.joystickIndex < count ? settings.joystickIndex : 0]);
        }
        SDL_free(devices);
        if (joystick_) {
            axisCount_ = SDL_GetNumJoystickAxes(joystick_);
            buttonCount_ = SDL_GetNumJoystickButtons(joystick_);
            input.flags &= 0xf7e07fffu;
            if ((input.flags & InputFlag::UsePovHat) && SDL_GetNumJoystickHats(joystick_)) {
                input.flags |= InputFlag::ActivePov;
            }
            const auto present = [&](unsigned i) {
                return settings.axisMap[i] >= 0 && settings.axisMap[i] < axisCount_;
            };
            if (present(0) || present(1)) {
                input.flags |= InputFlag::AnalogPrimaryStick;
            }
            if (present(2) || present(3)) {
                input.flags |= InputFlag::AnalogSecondaryStick;
            }
            if (present(2)) {
                input.joystickAxisFlags |= 0xc;
            }
            if (present(3)) {
                input.joystickAxisFlags |= 0x30;
            }
            if ((input.flags & InputFlag::UseRudder) && present(4)) {
                input.flags |= InputFlag::ActiveRudder;
            }
            if ((input.flags & InputFlag::UseThrottle) && present(5)) {
                input.flags |= InputFlag::ActiveThrottle;
            }
            if (present(6)) {
                input.joystickAxisFlags |= 0xc0;
            }
            if (present(7)) {
                input.joystickAxisFlags |= 0x300;
            }
            if ((input.flags & InputFlag::UseAsGamepad) && (present(6) || present(7))) {
                input.flags |= InputFlag::ThrottleActive;
            }
        }
    }
#ifdef __ANDROID__
    input.mouseGrabMode = 0;
    input.flags |= InputFlag::AnalogPrimaryStick | InputFlag::AnalogSecondaryStick;
    input.joystickAxisFlags |= 0x14;
    if (const char* size = std::getenv("X3_TOUCH_SIZE")) {
        touchScale_ = std::clamp(std::atoi(size), 85, 115) / 100.f;
    }
    if (const char* sidebar = std::getenv("X3_TOUCH_SIDEBAR")) {
        enlargeSidebar_ = *sidebar != '0';
    }
    SDL_AddEventWatch(lifecycle, this);
    updateLayout();
#else
    SDL_StartTextInput(window_);
    input.mouseGrabMode = (settings.videoFlags & system::VideoFlag::Windowed) ? settings.mouseGrab : 2;
    if (unsigned(input.mouseGrabMode) > 1) {
        input.relative = true;
        grab(true);
    }
#endif
}

void SDLInput::grab(bool enabled) {
    SDL_SetWindowRelativeMouseMode(window_, enabled);
    SDL_SetWindowMouseGrab(window_, enabled);
    remainderX_ = remainderY_ = 0;
    if (!enabled) {
        resetButtons_ = true;
    }
}

// S_WaitForSDLEvent. Linux 0x0819c750
void SDLInput::S_WaitForSDLEvent() {
    SDL_ShowCursor();
    if (display_.suspendAudio) {
        display_.suspendAudio();
    }
    SDL_Event event;
    while (SDL_WaitEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            input_.quit = true;
            return;
        }
        if (event.type == SDL_EVENT_WINDOW_FOCUS_GAINED) {
            break;
        }
    }
    SDL_FlushEvents(SDL_EVENT_KEY_DOWN, SDL_EVENT_MOUSE_WHEEL);
    // ORIGINAL_DEVIATION: [port] Linux flushes the event queue before and after the wait.
    // Clear held keys and buttons here because the wait can consume their releases.
    input_.keyDown.fill(0);
    resetButtons_ = true;
    SDL_HideCursor();
    if (display_.resumeAudio) {
        display_.resumeAudio();
    }
}

// S_PollSDLInputEvents. Linux 0x0819c810 | Windows DirectInput pump 0x004ef2d0
void SDLInput::poll() {
    SDL_PumpEvents();
    SDL_Event events[256];
    int count = SDL_PeepEvents(events, 256, SDL_GETEVENT, SDL_EVENT_QUIT, SDL_EVENT_WINDOW_LAST);
    bool lostFocus = false;
    for (int i = 0; i < count; ++i) {
        const auto type = events[i].type;
        if (type == SDL_EVENT_QUIT || type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            input_.quit = true;
            return;
        }
        if (type == SDL_EVENT_WINDOW_FOCUS_GAINED || type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            lostFocus = type == SDL_EVENT_WINDOW_FOCUS_LOST;
#ifdef __ANDROID__
            if (lostFocus) {
                controls_.reset();
                textInput_.clear();
                input_.keyDown.fill(0);
                resetButtons_ = true;
                SDL_FlushEvents(SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED);
            }
#endif
        }
    }
    // A close request can precede focus loss in the same batch.
#ifndef __ANDROID__
    // Android's event pump already blocks on pause until the activity resumes.
    if (lostFocus && !(input_.flags & InputFlag::RunInBackground)) {
        S_WaitForSDLEvent();
        if (input_.quit) {
            return;
        }
    }
#endif
    if (resetButtons_) {
        heldMouse_ = 0;
        input_.mouseButtons = 0;
        resetButtons_ = false;
    }
    pollKeyboard();
    pollMouse();
    pollJoystick();
#ifdef __ANDROID__
    pollTouch();
#endif
}

void SDLInput::pollKeyboard() {
#ifdef __ANDROID__
    if (SDL_TextInputActive(window_) || !textInput_.empty()) {
        pollTextInput();
        return;
    }
#endif
    input_.keyPressed.fill(0);
    for (unsigned scan : releaseNextPoll_) {
        input_.keyDown[scan] = 0;
    }
    releaseNextPoll_.clear();
    SDL_Event events[50];
    int count = SDL_PeepEvents(events, 50, SDL_PEEKEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT);
    if (count < 0) {
        return;
    }
    unsigned last = 0;
    int keyDowns = 0;
    int consumed = 0;
    const int limit = input_.averageFps > 10 ? 1 : 4;
    for (; consumed < count; ++consumed) {
        const auto& event = events[consumed];
        if (event.type == SDL_EVENT_TEXT_INPUT) {
            SDL_strlcpy(scanText_[last].data(), event.text.text, scanText_[last].size());
            continue;
        }
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) {
            continue;
        }
        unsigned scan = event.key.scancode;
#ifdef __ANDROID__
        if (scan == SDL_SCANCODE_AC_BACK) {
            scan = SDL_SCANCODE_ESCAPE;
        }
#endif
        if (scan >= input_.keyDown.size()) {
            continue;
        }
        if (event.type == SDL_EVENT_KEY_UP) {
            bool pressedInBatch = std::any_of(events, events + consumed, [&](const SDL_Event& previous) {
                return previous.type == SDL_EVENT_KEY_DOWN && previous.key.scancode == event.key.scancode;
            });
            if (pressedInBatch) {
                releaseNextPoll_.push_back(scan);
            } else {
                input_.keyDown[scan] = 0;
            }
            continue;
        }
        auto key = event.key.key;
        if (key == SDLK_RETURN && (event.key.mod & SDL_KMOD_ALT)) {
            bool full = (SDL_GetWindowFlags(window_) & SDL_WINDOW_FULLSCREEN) == 0;
            if (!SDL_SetWindowFullscreen(window_, full)) {
                continue;
            }
            input_.mouseGrabMode = full ? 2 : settings_->mouseGrab;
            input_.relative = true;
            grab(true);
            continue;
        }
        if (key == SDLK_TAB && (event.key.mod & SDL_KMOD_ALT)) {
            SDL_MinimizeWindow(window_);
            continue;
        }
        if (key == SDLK_G && (event.key.mod & SDL_KMOD_CTRL)) {
            grab(!SDL_GetWindowMouseGrab(window_));
            continue;
        }
        // ORIGINAL_BEHAVIOR: The strict comparison admits two keydowns at normal FPS and five below 11 FPS.
        if (keyDowns > limit) {
            break;
        }
        ++keyDowns;
        last = scan;
        input_.keyDown[scan] = 0x80;
        scanText_[scan][0] = 0;
        if (scan == SDL_SCANCODE_PAUSE) {
            releaseNextPoll_.push_back(scan);
        }
    }
    auto mods = SDL_GetModState();
    input_.shift = mods & SDL_KMOD_SHIFT;
    input_.control = mods & SDL_KMOD_CTRL;
    input_.alt = mods & SDL_KMOD_ALT;
    // ORIGINAL_BEHAVIOR: Held scancodes and their last text are enqueued every poll, in order, except the two shifts.
    for (unsigned scan = 0; scan < input_.keyDown.size(); ++scan) {
        if (input_.keyDown[scan] & 0x80) {
            int key = S_SDLScancodeToGameKey(scan);
            input_.keyPressed[key] = 1;
            if (scan == SDL_SCANCODE_LSHIFT || scan == SDL_SCANCODE_RSHIFT) {
                continue;
            }
            input_.queueKey(key, scan);
            input_.queueText(scanText_[scan].data());
        }
    }
    if (consumed) {
        SDL_PeepEvents(events, consumed, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT);
    }
}

void SDLInput::pollMouse() {
    input_.wheel = 0;
    input_.dy = 0;
    input_.dx = 0;
    unsigned pressed = 0;
    SDL_Event events[256];
    int count = SDL_PeepEvents(events, 256, SDL_GETEVENT, SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_WHEEL);
    if (count < 0) {
        return;
    }
    if (!input_.relative) {
        input_.dx = std::int16_t(unsigned(input_.x) - unsigned(input_.storyCursorX));
        input_.dy = std::int16_t(unsigned(input_.y) - unsigned(input_.storyCursorY));
    }
    int pointsW{}, pointsH{};
    SDL_GetWindowSize(window_, &pointsW, &pointsH);
    const auto pixels = display_.drawableBounds();
    const auto view = display_.drawableViewport();
    const int w = view.right - view.left, h = view.bottom - view.top;
    // Map window coordinates through the same viewport as the HUD, including any fullscreen bars.
    const double scaleX = pointsW > 0 && w > 0 ? double(pixels.right) / pointsW * display_.width() / w : 1.0;
    const double scaleY =
        pointsH > 0 && h > 0 ? double(pixels.bottom) / pointsH * display_.height() / h : 1.0;
    const double offsetX = w > 0 ? double(view.left) * display_.width() / w : 0.0;
    const double offsetY = h > 0 ? double(view.top) * display_.height() / h : 0.0;
    auto accumulate = [](double delta, double& remainder) {
        double whole{};
        remainder = std::modf(delta + remainder, &whole);
        return int(whole);
    };
    for (int i = 0; i < count; ++i) {
        auto& event = events[i];
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            if (input_.relative) {
                const int dx = accumulate(event.motion.xrel * scaleX, remainderX_);
                const int dy = accumulate(event.motion.yrel * scaleY, remainderY_);
                input_.dx = std::int16_t(unsigned(input_.dx) + unsigned(dx));
                input_.dy = std::int16_t(unsigned(input_.dy) + unsigned(dy));
            } else {
                const int x = std::clamp(int(event.motion.x * scaleX - offsetX), 0, display_.width() - 1);
                const int y = std::clamp(int(event.motion.y * scaleY - offsetY), 0, display_.height() - 1);
                input_.dx = std::int16_t(unsigned(input_.dx) + unsigned(x) - unsigned(input_.x));
                input_.dy = std::int16_t(unsigned(input_.dy) + unsigned(y) - unsigned(input_.y));
                input_.x = std::int16_t(x);
                input_.y = std::int16_t(y);
            }
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            const int ticks = accumulate(event.wheel.y, wheelRemainder_);
            input_.wheel = std::int16_t(unsigned(input_.wheel) + kWheelDeltaPerNotch * unsigned(ticks));
        } else if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) {
            if (!input_.relative && event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                const double x = event.button.x * scaleX - offsetX;
                const double y = event.button.y * scaleY - offsetY;
                if (x < 0 || y < 0 || x >= display_.width() || y >= display_.height()) {
                    continue;
                }
            }
            auto b = event.button.button;
            if (!b) {
                continue;
            }
            unsigned mask = b == SDL_BUTTON_MIDDLE ? 4u : b == SDL_BUTTON_RIGHT ? 2u : 1u << ((b - 1) & 31);
            if (event.button.down) {
                pressed |= mask;
                heldMouse_ |= mask;
            } else {
                heldMouse_ &= ~mask;
            }
        }
    }
    input_.updateMouseButtons(pressed, heldMouse_);
}

void SDLInput::pollJoystick() {
    auto& input = input_;
    input.joystickButtons = 0;
    if ((input.flags & InputFlag::PrimaryStick) && joystick_) {
        SDL_UpdateJoysticks();
        for (unsigned i = 0; i < settings_->buttonMap.size(); ++i) {
            int deviceButton = settings_->buttonMap[i];
            if (deviceButton >= 0 && deviceButton < buttonCount_ &&
                SDL_GetJoystickButton(joystick_, deviceButton)) {
                input.joystickButtons |= 1u << i;
            }
        }
        const bool gamepad = input.flags & InputFlag::UseAsGamepad;
        if (gamepad) {
            constexpr unsigned kPairs[]{6, 10, 5, 9};
            for (unsigned i = 0; i < 4; ++i) {
                if ((input.joystickButtons & kPairs[i]) == kPairs[i]) {
                    input.joystickButtons = (input.joystickButtons & ~kPairs[i]) | (1u << (16 + i));
                }
            }
        }
        for (unsigned i = 0; i < 8; ++i) {
            int axis = settings_->axisMap[i];
            if (axis < 0 || axis >= axisCount_ ||
                (i == 4 && (input.flags & InputFlag::ActiveRudder) != InputFlag::ActiveRudder)) {
                input.joystickAxes[i] = 0;
                continue;
            }
            int raw = SDL_GetJoystickAxis(joystick_, axis);
            float scale = settings_->axisScale[i];
            if (gamepad && i < 4) {
                int value = InputState::scaleGamepadStick(raw, settings_->axisDeadzone[i]);
                input.joystickAxes[i] = int(std::clamp(scale * value, -65535.f, 65535.f));
            } else if (gamepad && i >= 6) {
                // SDL maps the trigger's full travel to a signed axis. Restore XInput's byte range.
                int value =
                    InputState::scaleGamepadTrigger((raw + 32768 + 128) / 257, settings_->axisDeadzone[i]);
                input.joystickAxes[i] = int(std::clamp(scale * value, 0.f, 65535.f));
            } else if (i == 4) {
                input.updateRudder(S_ScaleJoystickAxisWithDeadzone(raw, scale, settings_->joyDeadzone));
            } else if (i < 4) {
                input.joystickAxes[i] = S_ScaleJoystickAxisWithDeadzone(raw, scale, settings_->joyDeadzone);
            } else if (i >= 6) {
                input.joystickAxes[i] = S_ScaleJoystickThrottle(raw, scale, settings_->joyDeadzone);
            } else {
                input.joystickAxes[i] = 0;
                if (!(input.flags & InputFlag::ThrottlePresent)) {
                    continue;
                }
                int value = S_ScaleJoystickAxis(raw, scale) & ~255;
                if (input.flags & InputFlag::ThrottleActive) {
                    input.previousJoystickThrottle = input.joystickAxes[i] = value;
                } else if (value != input.previousJoystickThrottle) {
                    input.flags |= InputFlag::ThrottleActive;
                    input.joystickAxes[i] = value;
                }
            }
        }
        // DirectInput measures hundredths of a degree clockwise from up.
        // CL_ProcessPlayerInput: TC 0x00411ed7, AP 0x004108c7, FL 0x004d09d4.
        constexpr int kPov[]{-1,    0,     9000, 4500, 18000, -1, 13500, -1,
                             27000, 31500, -1,   -1,   22500, -1, -1,    -1};
        input.hat = (input.flags & InputFlag::ActivePov) == InputFlag::ActivePov
                        ? kPov[SDL_GetJoystickHat(joystick_, 0) & 15]
                        : -1;
    }
}

} // namespace x3::video
