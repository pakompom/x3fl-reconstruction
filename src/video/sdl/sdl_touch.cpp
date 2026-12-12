#include "sdl_input.hpp"

#include <algorithm>
#include <cmath>

namespace x3::video {

namespace InputFlag = system::InputFlag;

// SDL's Android pump can block before the main loop gets to read the queue.
bool SDLCALL SDLInput::lifecycle(void* context, SDL_Event* event) {
    auto& display = static_cast<SDLInput*>(context)->display_;
    if (event->type == SDL_EVENT_WILL_ENTER_BACKGROUND && display.suspendAudio) {
        display.suspendAudio();
    } else if (event->type == SDL_EVENT_DID_ENTER_FOREGROUND && display.resumeAudio) {
        display.resumeAudio();
    }
    return true;
}

void SDLInput::updateLayout() {
    const auto pixels = display_.drawableBounds();
    int w{}, h{};
    if (!SDL_GetWindowSize(window_, &w, &h) || w <= 0 || h <= 0 || pixels.right <= 0 || pixels.bottom <= 0) {
        return;
    }
    SDL_Rect safe{};
    if (!SDL_GetWindowSafeArea(window_, &safe) || safe.w <= 0 || safe.h <= 0) {
        safe = {0, 0, w, h};
    }
    float density = SDL_GetWindowDisplayScale(window_);
    if (pixels.right == pixelWidth_ && pixels.bottom == pixelHeight_ && density == density_ &&
        SDL_RectsEqual(&safe, &safeArea_)) {
        return;
    }
    pixelWidth_ = pixels.right;
    pixelHeight_ = pixels.bottom;
    safeArea_ = safe;
    density_ = density;
    float sx = float(pixelWidth_) / w, sy = float(pixelHeight_) / h;
    touch::Insets insets{safe.x * sx, safe.y * sy, (w - safe.x - safe.w) * sx, (h - safe.y - safe.h) * sy};
    layout_ = touch::makeLayout(pixelWidth_, pixelHeight_, insets, density * touchScale_);
    controls_.setLayout(layout_);
}

void SDLInput::drawTouchControls(std::vector<touch::Vertex>& out) {
    auto state = controls_.state();
    if (!state.pressed[std::size_t(touch::Control::Throttle)]) {
        state.throttle = input_.commandedThrottle;
    }
    touch::draw(layout_, state, out);
    if (enlargeSidebar_ && input_.flightSidebar && !state.hidden && !state.menu) {
        touch::drawSidebar(layout_, state, display_.width(), out);
    }
}

void SDLInput::pollTouch() {
    updateLayout();
    controls_.setFlight(input_.flightControls);
    controls_.setSidebar(enlargeSidebar_ && input_.flightSidebar);
    SDL_Event event;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_FINGER_DOWN, SDL_EVENT_FINGER_CANCELED) > 0) {
        const auto& finger = event.tfinger;
        const float x = finger.x * pixelWidth_, y = finger.y * pixelHeight_;
        const auto ms = SDL_NS_TO_MS(finger.timestamp);
        switch (event.type) {
        case SDL_EVENT_FINGER_DOWN:
            controls_.down(finger.fingerID, x, y, ms);
            break;
        case SDL_EVENT_FINGER_MOTION:
            controls_.move(finger.fingerID, x, y, ms);
            break;
        case SDL_EVENT_FINGER_UP:
            controls_.up(finger.fingerID, x, y, ms);
            break;
        case SDL_EVENT_FINGER_CANCELED:
            controls_.cancel(finger.fingerID);
            break;
        }
    }

    auto sample = controls_.sample(SDL_GetTicks());
    auto& in = input_;
    if (sample.keyboard) {
        if (SDL_TextInputActive(window_)) {
            SDL_StopTextInput(window_);
        } else {
            SDL_StartTextInput(window_);
        }
    }
    if (sample.sidebarButton >= 0) {
        auto source = touch::sidebarButtons[sample.sidebarButton].source;
        in.x = int(source.x);
        in.y = int(source.y);
        in.dx = in.x - in.storyCursorX;
        in.dy = in.y - in.storyCursorY;
    } else if (sample.pointerMoved) {
        auto view = display_.drawableViewport();
        auto project = [](int p, int start, int end, int size) {
            return std::clamp(int(std::int64_t(p - start) * size / std::max(1, end - start)), 0, size - 1);
        };
        in.x = project(sample.mouseX, view.left, view.right, display_.width());
        in.y = project(sample.mouseY, view.top, view.bottom, display_.height());
        in.dx = in.x - in.storyCursorX;
        in.dy = in.y - in.storyCursorY;
    }
    if (sample.mouseButtons) {
        in.updateMouseButtons(sample.mousePressed | in.pressedMouseButtons,
                              sample.mouseButtons | in.mouseButtons);
    }
    in.wheel += sample.wheel * kWheelDeltaPerNotch;
    // Story reads the latest queued key. Continuous actions such as firing
    // are also polled in keyPressed, so give a simultaneous shortcut priority.
    for (int key : sample.keys) {
        in.keyPressed[key & kKeyCodeMask] = 1;
    }
    if (!sample.keys.empty()) {
        int key = sample.keys.front();
        in.shift |= (key & ShiftKey) != 0;
        in.queueKey(key & kKeyCodeMask);
    }

    // The flight model uses positive pitch for nose up, positive screen Y for strafe down.
    auto axis = [](float v) { return int(std::lround(65535.f * v)); };
    if (!joystick_ || sample.steerX || sample.steerY) {
        in.joystickAxes[0] = axis(sample.steerX);
        in.joystickAxes[1] = axis(-sample.steerY);
    }
    if (!joystick_ || sample.strafeX || sample.strafeY) {
        in.joystickAxes[2] = axis(sample.strafeX);
        in.joystickAxes[3] = axis(sample.strafeY);
    }
    // Send an absolute lever change only while dragging. On release the ship
    // retains its speed and autopilot or match-speed commands can take over.
    in.touchThrottle = sample.throttleChanged;
    if (sample.throttleChanged) {
        in.flags |= InputFlag::ActiveThrottle;
        float t = sample.throttle;
        in.joystickAxes[5] = t > 0 ? int(26215 - t * 90440) : t < 0 ? int(32768 - t * 31457) : 28000;
    } else if (!joystick_) {
        in.flags &= ~InputFlag::ActiveThrottle;
    }
}

// Android IMEs generate both synthetic ASCII scancodes and committed UTF-8.
// Preserve composition edits and drain one character per Story poll.
void SDLInput::pollTextInput() {
    input_.keyPressed.fill(0);
    input_.shift = input_.control = input_.alt = false;
    SDL_Event event;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_EVENT_KEY_DOWN, SDL_EVENT_TEXT_INPUT) > 0) {
        if (event.type == SDL_EVENT_TEXT_INPUT) {
            const char* cursor = event.text.text;
            while (cursor && *cursor) {
                const char* start = cursor;
                auto cp = SDL_StepUTF8(&cursor, nullptr);
                if (cp >= 32) {
                    auto key = cp < 127 ? SDL_tolower(int(cp)) : ' ';
                    textInput_.push_back({std::uint16_t(key), 0, std::string(start, cursor)});
                }
            }
        } else if (event.type == SDL_EVENT_KEY_DOWN) {
            auto scan = event.key.scancode;
            int key = S_SDLScancodeToGameKey(scan);
            if (scan == SDL_SCANCODE_AC_BACK || key == 27) {
                SDL_StopTextInput(window_);
            } else if (key == 8 || key == 13 || (key >= 258 && key <= 261)) {
                textInput_.push_back({std::uint16_t(key), 0, {}});
                if (key == 13) {
                    SDL_StopTextInput(window_);
                }
            }
        }
    }
    if (!textInput_.empty()) {
        const auto& entry = textInput_.front();
        input_.queueKey(entry.key);
        input_.queueText(entry.text);
        input_.keyPressed[entry.key] = 1;
        textInput_.pop_front();
    }
}

} // namespace x3::video
