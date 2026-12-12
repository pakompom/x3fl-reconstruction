#include "controls.hpp"

#include "video/input_keys.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace x3::video::touch {
namespace {

using enum Control;

constexpr auto index(Control control) {
    return static_cast<std::size_t>(control);
}

constexpr Controls::Time kHold = 450;

// Use the original default profile so Story can resolve a shortcut in the active menu.
constexpr int kLeftCtrl = 411;
constexpr int kHome = 262;
constexpr std::array<int, 8> kWheelKeys{
    ShiftKey | 'a', ShiftKey | 'd', 'c', 'y', 'r', ShiftKey | 'c', 'f', ','};

int heldKey(Control control) {
    switch (control) {
    case Fire:
        return kLeftCtrl;
    case Up:
        return 259;
    case Down:
        return 258;
    case Left:
        return 260;
    case Right:
        return 261;
    default:
        return 0;
    }
}

int shortcut(Control control, bool held) {
    switch (control) {
    case Stop:
        return 8;
    case Seta:
        return 'j';
    case Map:
        return held ? ',' : '.';
    case Menu:
    case Confirm:
        return 13;
    case Target:
        return held ? kHome : ShiftKey | 't';
    case Missile:
        return held ? 'm' : 'l';
    case Back:
        return 27;
    default:
        return 0;
    }
}

// A radial dead zone and progressive response allow fine steering near the center.
Point stick(Point start, Point p, float travel) {
    float x = p.x - start.x, y = p.y - start.y;
    float distance = std::hypot(x, y);
    float dead = travel * 0.1f;
    if (distance <= dead || travel <= 0) {
        return {};
    }
    float t = std::min(1.f, (distance - dead) / (travel - dead));
    float scale = t * (0.55f + 0.45f * t) / distance;
    return {x * scale, y * scale};
}

} // namespace

void Controls::setLayout(const Layout& layout) {
    reset();
    layout_ = layout;
}

void Controls::setFlight(bool flight) {
    // Keep a manual layout choice until the game actually changes context.
    if (flight_ != flight) {
        reset();
        flight_ = flight;
        state_.menu = !flight;
    }
}

void Controls::reset() {
    pending_ = {};
    deferredClick_ = 0;
    state_.pressed.fill(false);
    state_.wheel = false;
    state_.sidebarButton = -1;
    state_.selected = -1;
    state_.steer = state_.strafe = {};
    state_.throttle = sampledThrottle_;
}

Control Controls::owner(Id id) const {
    // None captures the game's pointer. Count means the finger has no capture.
    for (std::size_t i = 0; i < fingers_.size(); ++i) {
        if (state_.pressed[i] && fingers_[i].id == id) {
            return static_cast<Control>(i);
        }
    }
    return Count;
}

Control Controls::hit(Point point) const {
    if (sidebar_ && !state_.hidden && !state_.menu && layout_.sidebarHit(point) >= 0) {
        return Sidebar;
    }
    auto control = layout_.hit(point, state_.menu);
    return state_.hidden && control != Mode ? None : control;
}

void Controls::pointer(Point point) {
    pending_.pointerMoved = true;
    pending_.mouseX = int(point.x);
    pending_.mouseY = int(point.y);
}

void Controls::down(Id id, float x, float y, Time ms) {
    Point p{x, y};
    Control control = hit(p);
    if (layout_.unit <= 0 || state_.wheel || state_.pressed[index(control)] || owner(id) != Count) {
        return;
    }
    if ((control == None && state_.pressed[index(Sidebar)]) ||
        (control == Sidebar && state_.pressed[index(None)])) {
        return;
    }
    state_.pressed[index(control)] = true;
    fingers_[index(control)] = {id, ms, p, p};
    switch (control) {
    case Sidebar:
        pending_.sidebarButton = state_.sidebarButton = layout_.sidebarHit(p);
        break;
    case None:
        gesture_ = Gesture::Tap;
        scroll_ = 0;
        pointer(p);
        break;
    case Wheel:
        state_.wheel = true;
        break;
    case Throttle:
        state_.throttle = layout_.throttleAt(p);
        pending_.throttleChanged = true;
        break;
    default:
        break;
    }
}

void Controls::drag(Finger& finger, Point point, Time ms) {
    if (gesture_ == Gesture::Tap) {
        float x = std::abs(point.x - finger.start.x);
        float y = std::abs(point.y - finger.start.y);
        if (std::max(x, y) < 7 * layout_.unit) {
            return;
        }
        // A short vertical swipe scrolls. A deliberate hold enables dragging in either direction.
        if (state_.menu && y > x && ms - finger.started < kHold) {
            gesture_ = Gesture::Scroll;
        } else {
            gesture_ = Gesture::Drag;
            pending_.mousePressed = 1;
        }
    }
    if (gesture_ == Gesture::Drag) {
        pointer(point);
    } else {
        scroll_ += (point.y - finger.current.y) / (20 * layout_.unit);
        int ticks = int(scroll_);
        pending_.wheel += ticks;
        scroll_ -= ticks;
    }
}

void Controls::move(Id id, float x, float y, Time ms) {
    Control control = owner(id);
    if (control == Count) {
        return;
    }
    auto& finger = fingers_[index(control)];
    Point point{x, y};
    if (control == None) {
        drag(finger, point, ms);
    } else if (control == Wheel) {
        // The corners of the square touch target extend past the wheel's central dead zone.
        bool tap = std::hypot(x - finger.start.x, y - finger.start.y) < 8 * layout_.unit;
        state_.selected = tap ? -1 : layout_.sector(point);
    } else if (control == Throttle) {
        state_.throttle = layout_.throttleAt(point);
        pending_.throttleChanged = true;
    }
    finger.current = point;
    updateAxes();
}

void Controls::updateAxes() {
    auto axis = [&](Control control) {
        auto& finger = fingers_[index(control)];
        return state_.pressed[index(control)] ? stick(finger.start, finger.current, layout_.travel) : Point{};
    };
    state_.strafe = axis(Strafe);
    // One thumb can steer from the fire button. A separate steering finger takes priority.
    state_.steer = axis(state_.pressed[index(Steer)] ? Steer : Fire);
}

void Controls::release(Control control) {
    state_.pressed[index(control)] = false;
    if (control == Sidebar) {
        state_.sidebarButton = -1;
    } else if (control == Wheel) {
        state_.wheel = false;
        state_.selected = -1;
    }
    updateAxes();
}

void Controls::up(Id id, float x, float y, Time ms) {
    Control control = owner(id);
    if (control == Count) {
        return;
    }
    move(id, x, y, ms);
    auto& finger = fingers_[index(control)];
    bool held = ms - finger.started >= kHold;
    if (control == Sidebar) {
        if (hit({x, y}) == Sidebar && layout_.sidebarHit({x, y}) == state_.sidebarButton) {
            if (finger.sampled) {
                pending_.mousePressed = 1;
            } else {
                deferredClick_ = 1;
            }
        }
    } else if (control == None) {
        if (gesture_ == Gesture::Tap && (!held || state_.menu)) {
            // Story handles button input before moving its cursor. Give even a sub-frame
            // tap a separate poll to position the pointer before sending its click.
            unsigned button = held ? 2 : 1;
            if (finger.sampled) {
                pending_.mousePressed = button;
            } else {
                deferredClick_ = button;
            }
        }
    } else if (control == Wheel) {
        if (state_.selected >= 0) {
            pending_.keys.push_back(kWheelKeys[state_.selected]);
        }
    } else if (int key = heldKey(control)) {
        if (!finger.sampled) {
            pending_.keys.push_back(key);
        }
    } else if (hit({x, y}) == control) {
        if (control == Mode) {
            reset();
            if (held || state_.hidden) {
                state_.hidden = !state_.hidden;
            } else {
                state_.menu = !state_.menu;
            }
        } else if (control == Keyboard) {
            pending_.keyboard = true;
        } else if (int key = shortcut(control, held)) {
            if (control == Stop) {
                release(Throttle);
                state_.throttle = 0;
                pending_.throttleChanged = true;
            }
            pending_.keys.push_back(key);
        }
    }
    release(control);
}

void Controls::cancel(Id id) {
    if (auto control = owner(id); control != Count) {
        // SDL can cancel a gesture in the same event batch as its first motion.
        if (control == Sidebar) {
            pending_.sidebarButton = -1;
        } else if (control == None) {
            pending_.pointerMoved = false;
            pending_.wheel = 0;
            pending_.mousePressed = 0;
        } else if (control == Throttle) {
            pending_.throttleChanged = false;
            state_.throttle = sampledThrottle_;
        }
        release(control);
    }
}

Sample Controls::sample(Time) {
    Sample sample = std::exchange(pending_, {});
    pending_.mousePressed = std::exchange(deferredClick_, 0u);
    sample.mouseButtons = sample.mousePressed;
    if (state_.pressed[index(None)] && gesture_ == Gesture::Drag) {
        sample.mouseButtons |= 1;
    }
    for (std::size_t i = 0; i < fingers_.size(); ++i) {
        if (state_.pressed[i]) {
            fingers_[i].sampled = true;
            if (int key = heldKey(static_cast<Control>(i))) {
                sample.keys.push_back(key);
            }
        }
    }
    sample.steerX = state_.steer.x;
    sample.steerY = state_.steer.y;
    sample.strafeX = state_.strafe.x;
    sample.strafeY = state_.strafe.y;
    sample.throttle = sampledThrottle_ = state_.throttle;
    return sample;
}

} // namespace x3::video::touch
