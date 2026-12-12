#pragma once

#include <array>
#include <cstddef>

namespace x3::video::touch {

struct Point {
    float x{}, y{};
};

struct Insets {
    float left{}, top{}, right{}, bottom{};
};

struct Zone {
    Point center;
    float w{}, h{};
};

enum class Control {
    None,
    Strafe,
    Steer,
    Fire,
    Throttle,
    Stop,
    Seta,
    Map,
    Menu,
    Wheel,
    Target,
    Missile,
    Back,
    Confirm,
    Keyboard,
    Up,
    Down,
    Left,
    Right,
    Mode,
    Sidebar,
    Count
};

inline constexpr auto controlCount = static_cast<std::size_t>(Control::Count);

struct Visuals {
    bool menu{};
    bool wheel{};
    bool hidden{};
    int selected{-1};
    int sidebarButton{-1};
    Point strafe, steer; // Unit circle, positive Y down.
    float throttle{};    // -1 full reverse, 0 stopped, 1 full ahead.
    std::array<bool, controlCount> pressed{};
};

// Source circles on FL's 768-line HUD. Story owns their artwork, state and actions.
struct SidebarButton {
    Point source;
    float radius;
};

inline constexpr std::array<SidebarButton, 9> sidebarButtons{{
    {{30, 60}, 21},
    {{30, 111}, 21},
    {{30, 162}, 21},
    {{30, 213}, 21},
    {{30, 264}, 21},
    {{24, 618}, 14},
    {{24, 652}, 14},
    {{24, 687}, 14},
    {{24, 743}, 14},
}};

struct Layout {
    float unit{}, travel{};
    float height{};
    std::array<Zone, sidebarButtons.size()> sidebar{};
    int sidebarHit(Point p) const;
    std::array<Zone, controlCount> zones{};

    Zone operator[](Control c) const {
        return zones[static_cast<std::size_t>(c)];
    }

    Control hit(Point p, bool menu) const;
    int sector(Point p) const; // Clockwise from the top, -1 to cancel.
    float throttleAt(Point p) const;
    float throttleY(float value) const;
};

// Coordinates, safe insets and output geometry are in drawable pixels.
// Density is pixels per dp, or zero when display metrics are unavailable.
Layout makeLayout(float width, float height, Insets safe = {}, float density = 0);

} // namespace x3::video::touch
