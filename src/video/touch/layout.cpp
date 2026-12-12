#include "layout.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace x3::video::touch {

namespace {
using enum Control;
constexpr float reverse = 0.20f;
constexpr float neutral = 0.04f;

bool contains(Zone z, Point p) {
    return std::abs(p.x - z.center.x) <= z.w / 2 && std::abs(p.y - z.center.y) <= z.h / 2;
}
} // namespace

Layout makeLayout(float width, float height, Insets safe, float density) {
    Layout layout;
    float w = std::max(0.f, width - safe.left - safe.right);
    float h = std::max(0.f, height - safe.top - safe.bottom);
    // Keep both thumb clusters within reach on tablets. On small screens
    // shrink them together, leaving room for the open wheel and a clear reticle.
    float unit = density > 0 ? density : std::min(w / 716, h / 380);
    unit = std::min({unit, w / 548, h / 320});
    if (unit <= 0) {
        return layout;
    }
    layout.unit = unit;
    layout.travel = 40 * unit;
    auto place = [&](Control c, float x, float y, float widthDp = 50, float heightDp = 50) {
        layout.zones[static_cast<std::size_t>(c)] = {
            {safe.left + (x < 0 ? w : 0) + x * unit, safe.top + (y < 0 ? h : 0) + y * unit},
            widthDp * unit,
            heightDp * unit};
    };

    layout.height = height;
    // Keep the five navigation buttons and four status buttons in two groups.
    // The full row is tappable, including the space around each circular icon.
    const float row = std::min(52 * unit, (h - 23 * unit) / 9);
    const float rail = std::max(52 * unit, 54 * height / 768 - safe.left);
    for (int i = 0; i < int(layout.sidebar.size()); ++i) {
        float y = i < 5 ? 7 * unit + (i + .5f) * row : h - 7 * unit - (8.5f - i) * row;
        layout.sidebar[i] = {{safe.left + rail * .5f, safe.top + y}, rail, row};
    }
    const float inset = rail / unit;
    place(Mode, -54, 35, 88, 48);
    place(Menu, inset + 42, 35, 68, 48);
    place(Map, inset + 112, 35, 68, 48);

    place(Strafe, inset + 120, -93, 120, 120);
    place(Throttle, inset + 30, -154, 48, 150);
    place(Stop, inset + 30, -42);
    place(Wheel, inset + 126, -187, 56, 56);
    place(Seta, inset + 209, w < 660 * unit ? -96 : -158, 56, 56);

    place(Steer, -95, -93, 120, 120);
    place(Fire, -190, -139, 66, 66);
    place(Target, -119, -190, 56, 56);
    place(Missile, -49, -181, 56, 56);

    // Keep the title menu and the lower rows of in-game lists tappable.
    place(Left, 41, -48, 52, 56);
    place(Up, 93, -48, 52, 56);
    place(Down, 145, -48, 52, 56);
    place(Right, 197, -48, 52, 56);
    place(Back, -126, -48, 70, 56);
    place(Confirm, -50, -48, 70, 56);
    place(Keyboard, -202, -48, 70, 56);
    return layout;
}

int Layout::sidebarHit(Point p) const {
    for (int i = 0; i < int(sidebar.size()); ++i) {
        if (contains(sidebar[i], p)) {
            return i;
        }
    }
    return -1;
}

Control Layout::hit(Point p, bool menu) const {
    if (unit <= 0) {
        return None;
    }
    if (contains((*this)[Mode], p)) {
        return Mode;
    }
    if (menu) {
        for (auto c : {Up, Down, Left, Right, Back, Confirm, Keyboard}) {
            if (contains((*this)[c], p)) {
                return c;
            }
        }
    } else {
        for (auto c : {Menu, Map, Stop, Seta, Wheel, Target, Missile, Fire, Strafe, Steer}) {
            if (contains((*this)[c], p)) {
                return c;
            }
        }
        auto track = (*this)[Throttle];
        track.h += 20 * unit;
        if (contains(track, p)) {
            return Throttle;
        }
    }
    return None;
}

int Layout::sector(Point p) const {
    auto center = (*this)[Wheel].center;
    float dx = p.x - center.x, dy = p.y - center.y;
    if (std::hypot(dx, dy) < 32 * unit) {
        return -1;
    }
    return (int(std::round(std::atan2(dx, -dy) * 4 / std::numbers::pi_v<float>)) + 8) % 8;
}

float Layout::throttleAt(Point p) const {
    auto z = (*this)[Throttle];
    if (!z.h) {
        return 0;
    }
    float t = std::clamp(0.5f - (p.y - z.center.y) / z.h, 0.f, 1.f);
    if (t < reverse - neutral) {
        return t / (reverse - neutral) - 1;
    }
    return std::max(0.f, (t - reverse - neutral) / (1 - reverse - neutral));
}

float Layout::throttleY(float value) const {
    auto z = (*this)[Throttle];
    float t = reverse;
    if (value > 0) {
        t += neutral + value * (1 - reverse - neutral);
    } else if (value < 0) {
        t += -neutral + value * (reverse - neutral);
    }
    return z.center.y + z.h * (0.5f - t);
}

} // namespace x3::video::touch
