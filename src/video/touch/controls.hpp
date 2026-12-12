#pragma once

#include "layout.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace x3::video::touch {

struct Sample {
    float steerX{}, steerY{}, strafeX{}, strafeY{};
    float throttle{};
    bool throttleChanged{};
    int mouseX{}, mouseY{};
    int sidebarButton{-1};
    bool pointerMoved{};
    unsigned mousePressed{}, mouseButtons{};
    int wheel{};           // Notches, positive up.
    std::vector<int> keys; // Game keys, including ShiftKey where applicable.
    bool keyboard{};       // Toggle the system keyboard once.
};

class Controls {
public:
    using Id = std::uint64_t;
    using Time = std::uint64_t;

    void setLayout(const Layout& layout);
    void setFlight(bool flight);

    void setSidebar(bool visible) {
        sidebar_ = visible;
    }

    const Visuals& state() const {
        return state_;
    }

    // Positions use layout pixels. Times are monotonic milliseconds.
    void down(Id id, float x, float y, Time ms);
    void move(Id id, float x, float y, Time ms);
    void up(Id id, float x, float y, Time ms);
    void cancel(Id id);
    void reset();
    Sample sample(Time ms);

private:
    enum class Gesture { Tap, Drag, Scroll };

    struct Finger {
        Id id{};
        Time started{};
        Point start{}, current{};
        bool sampled{};
    };

    Layout layout_;
    Visuals state_{.menu = true};
    bool flight_{};
    bool sidebar_{};
    std::array<Finger, controlCount> fingers_{};
    Sample pending_;
    float sampledThrottle_{};
    Gesture gesture_{};
    float scroll_{};
    unsigned deferredClick_{};

    Control owner(Id id) const;
    Control hit(Point point) const;
    void release(Control control);
    void updateAxes();
    void pointer(Point point);
    void drag(Finger& finger, Point point, Time ms);
};

} // namespace x3::video::touch
