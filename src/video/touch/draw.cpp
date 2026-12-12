#include "draw.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <numbers>
#include <string_view>

namespace x3::video::touch {

namespace {
using enum Control;

struct Color {
    std::uint8_t r, g, b, a;
};

constexpr Color ink{10, 15, 27, 204};
constexpr Color glass{12, 21, 37, 46};
constexpr Color steel{161, 197, 235, 255};
constexpr Color rim{157, 177, 209, 195};
constexpr Color mist{135, 157, 191, 100};
constexpr Color white{241, 247, 252, 255};
constexpr Color amber{255, 183, 57, 255};
constexpr Color dark{7, 9, 21, 252};
constexpr Color cobalt{45, 65, 98, 232};
constexpr float pi = std::numbers::pi_v<float>;

Point polar(float r, float angle) {
    return {r * std::sin(angle), -r * std::cos(angle)};
}

// Uppercase strokes in 4 by 6 cells. Each digit pair is a point, a space lifts the pen.
// The overlay draws at display resolution even when the game is scaled up.
constexpr std::string_view glyphs[] = {"060110304146 0343",
                                       "060030414233033344453606",
                                       "401001051646",
                                       "06003041453606",
                                       "40000646 0333",
                                       "400006 0333",
                                       "401001051636454323",
                                       "0006 4046 0343",
                                       "0040 2026 0646",
                                       "4045361605",
                                       "0006 400346",
                                       "000646",
                                       "0600234046",
                                       "06004640",
                                       "103041453616050110",
                                       "06003041423303",
                                       "103041453616050110 2446",
                                       "06003041423303 2346",
                                       "40100102133344453606",
                                       "0040 2026",
                                       "000516364540",
                                       "0003264340",
                                       "0006234640",
                                       "0046 4006",
                                       "002340 2326",
                                       "00400646"};

struct Canvas {
    std::vector<Vertex>& out;
    float unit;
    Point origin;

    Vertex vertex(Point p, Color c) const {
        return {origin.x + p.x * unit, origin.y + p.y * unit, c.r, c.g, c.b, c.a};
    }

    void face(Vertex a, Vertex b, Vertex c) {
        out.push_back(a);
        out.push_back(b);
        out.push_back(c);
    }

    void triangle(Point a, Point b, Point c, Color color) {
        face(vertex(a, color), vertex(b, color), vertex(c, color));
    }

    void quad(Point a, Point b, Point c, Point d, Color color) {
        triangle(a, b, c, color);
        triangle(c, d, a, color);
    }

    void box(float x, float y, float w, float h, Color color) {
        quad({x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}, color);
    }

    void line(Point a, Point b, float weight, Color color) {
        float dx = b.x - a.x, dy = b.y - a.y;
        float len = std::sqrt(dx * dx + dy * dy);
        if (!len) {
            return;
        }
        float tx = weight * dx / (2 * len), ty = weight * dy / (2 * len);
        a = {a.x - tx, a.y - ty};
        b = {b.x + tx, b.y + ty};
        quad({a.x + ty, a.y - tx}, {b.x + ty, b.y - tx}, {b.x - ty, b.y + tx}, {a.x - ty, a.y + tx}, color);
    }

    void path(std::initializer_list<Point> points, Color color, float weight = 1.8f) {
        for (auto it = points.begin() + 1; it != points.end(); ++it) {
            line(it[-1], *it, weight, color);
        }
    }

    // Outer edges may reflect directional light. The inner color controls the radial gradient.
    void ring(float inner, float outer, float start, float span, Color inside, auto outside) {
        int n = int(std::ceil(std::max(3.f, span * std::sqrt(outer * 2))));
        auto a = vertex(polar(outer, start), outside(start)), b = vertex(polar(inner, start), inside);
        for (int i = 1; i <= n; ++i) {
            float angle = start + span * i / n;
            auto c = vertex(polar(outer, angle), outside(angle)), d = vertex(polar(inner, angle), inside);
            face(a, c, b);
            if (inner > 0) {
                face(b, c, d);
            }
            a = c;
            b = d;
        }
    }

    void band(float inner, float outer, Color color, float start = 0, float span = 2 * pi) {
        ring(inner, outer, start, span, color, [color](float) { return color; });
    }

    // A polished edge catches the light at the top right, as on the sidebar.
    void bezel(float r, Color highlight = white) {
        band(r - 3, r + 1, dark);
        ring(r - 2.5f, r, 0, 2 * pi, dark, [&](float angle) {
            float light = .5f + .5f * std::cos(angle - .85f);
            light *= light;
            auto shade = [&](int base, int top) { return std::uint8_t(base + (top - base) * light); };
            return Color{shade(44, highlight.r), shade(48, highlight.g), shade(80, highlight.b), 245};
        });
    }

    void dome(float r, bool active, bool fire = false) {
        auto middle = vertex({0, r * .24f}, active ? amber : fire ? Color{129, 64, 34, 250} : cobalt);
        Color base = active ? Color{128, 69, 10, 255} : Color{13, 19, 39, 242};
        auto previous = vertex(polar(r, 0), base);
        for (int i = 1; i <= 40; ++i) {
            auto next = vertex(polar(r, 2 * pi * i / 40), base);
            face(middle, previous, next);
            previous = next;
        }
        // Curved reflection across the upper face.
        auto arc = [&](int i, bool top) {
            auto p = polar(r - 2, pi * i / 20);
            if (!top) {
                p.y *= .47f;
            }
            return vertex(p, {193, 209, 235, std::uint8_t(top ? 87 : 44)});
        };
        for (int i = -10; i < 10; ++i) {
            auto a = arc(i, true), b = arc(i + 1, true), c = arc(i + 1, false), d = arc(i, false);
            face(a, b, d);
            face(b, c, d);
        }
        bezel(r, fire || active ? amber : white);
    }

    void label(std::string_view text, Point p, Color color, float size = 9) {
        float s = size / 6;
        float x = p.x - (float(text.size()) * 3 - 1) * s;
        for (char ch : text) {
            Point previous{};
            bool pen = false;
            auto glyph = glyphs[ch - 'A'];
            for (std::size_t i = 0; i < glyph.size();) {
                if (glyph[i] == ' ') {
                    pen = false;
                    ++i;
                    continue;
                }
                Point next{x + (glyph[i] - '0') * s, p.y + (glyph[i + 1] - '3') * s};
                i += 2;
                if (pen) {
                    line(previous, next, s * .92f, color);
                }
                previous = next;
                pen = true;
            }
            x += 6 * s;
        }
    }

    void panel(float w, float h, Color fill, Color edge) {
        float x = w / 2, y = h / 2;
        float cut = std::min(7.f, y * .6f);
        Point points[] = {{-x, -y},      {x - cut, -y}, {x, -y + cut}, {x, y},
                          {-x + cut, y}, {-x, y - cut}, {-x, -y}};
        for (int i = 0; i < 6; ++i) {
            triangle({}, points[i], points[i + 1], fill);
        }
        auto top = [&](Point p) { return vertex(p, {152, 176, 217, 96}); };
        auto mid = [&](float px) { return vertex({px, 0}, {68, 87, 130, 0}); };
        face(top(points[0]), top(points[1]), mid(-x));
        face(top(points[1]), mid(x), mid(-x));
        face(top(points[1]), top(points[2]), mid(x));
        line({-x + cut, y - 1}, {x - 1, y - 1}, 1, dark);
        for (int i = 0; i < 6; ++i) {
            line(points[i], points[i + 1], 1, i < 3 ? edge : mist);
        }
    }
};

struct Overlay : Canvas {
    const Layout& layout;
    const Visuals& state;

    bool pressed(Control c) const {
        return state.pressed[static_cast<std::size_t>(c)];
    }

    void at(Control c) {
        origin = layout[c].center;
    }

    void offset(float x, float y) {
        origin.x += x * unit;
        origin.y += y * unit;
    }

    Color key(Control c, float w, float h) {
        at(c);
        panel(w, h, pressed(c) ? amber : ink, pressed(c) ? white : rim);
        return pressed(c) ? dark : white;
    }

    void mode() {
        Color color = key(Mode, 77, 35);
        if (state.hidden) {
            label("SHOW", {}, color);
        } else if (state.menu) {
            path({{-20, -8}, {-12, 8}, {-20, 4}, {-28, 8}, {-20, -8}}, color);
            label("FLY", {10, 0}, color);
        } else {
            path({{-29, -8}, {-14, -2}, {-20, 1}, {-23, 7}, {-29, -8}}, color);
            label("UI", {10, 0}, color);
        }
    }

    void menu() {
        for (int i = 0; auto c : {Up, Right, Down, Left}) {
            Color color = key(c, 45, 43);
            float a = i++ * pi / 2;
            path({polar(9, a - 2), polar(6, a), polar(9, a + 2)}, color, 2.4f);
        }
        Color color = key(Keyboard, 59, 43);
        path({{-14, -9}, {14, -9}, {14, 9}, {-14, 9}, {-14, -9}}, color);
        for (int i = -10; i <= 10; i += 5) {
            box(i - 1, -6, 2, 2, color);
            box(i - 1, -1, 2, 2, color);
        }
        box(-7, 4, 14, 2, color);

        color = key(Back, 59, 43);
        path({{0, -8}, {-9, 0}, {0, 8}}, color, 2.2f);
        line({-9, 0}, {10, 0}, 2.2f, color);
        color = key(Confirm, 59, 43);
        path({{-10, 0}, {-3, 7}, {10, -7}}, pressed(Confirm) ? dark : amber, 2.6f);
    }

    void stick(Control c, Point value) {
        at(c);
        bool active = pressed(c) || (c == Steer && pressed(Fire));
        // The cockpit radar and weapons panel remain visible under idle sticks.
        band(0, 58, glass);
        for (int i = 0; i < 4; ++i) {
            float a = i * pi / 2;
            band(55, 59, glass, a + .15f, pi / 2 - .3f);
            band(56.5f, 58, active ? amber : rim, a + .15f, pi / 2 - .3f);
            path({polar(51, a - .1f), polar(56, a), polar(51, a + .1f)}, active ? white : rim);
        }
        band(39, 40, mist);
        Point delta{value.x * layout.travel / unit, value.y * layout.travel / unit};
        if (active) {
            line({}, delta, 3, steel);
        }
        offset(delta.x, delta.y);
        band(0, 18, active ? amber : glass);
        bezel(18, active ? amber : white);
        band(0, 3.5f, active ? dark : white);
        at(c);
        offset(0, 70);
        panel(67, 17, ink, mist);
        label(c == Steer ? "STEER" : "STRAFE", {}, white, 8);
    }

    void throttle() {
        at(Throttle);
        float half = layout[Throttle].h / (2 * unit);
        float zero = (layout.throttleY(0) - origin.y) / unit;
        float current = (layout.throttleY(state.throttle) - origin.y) / unit;
        panel(32, 2 * half + 20, ink, mist);
        box(-1.5f, -half, 3, 2 * half, mist);
        for (int i = 0; i <= 10; ++i) {
            float y = half * (i / 5.f - 1);
            float len = i % 2 ? 3 : 6;
            box(-12, y - .5f, len, 1, rim);
            box(12 - len, y - .5f, len, 1, rim);
        }
        box(-2, std::min(zero, current), 4, std::abs(zero - current), current <= zero ? steel : amber);
        line({-13, zero}, {13, zero}, 2, white);
        offset(0, current);
        panel(38, 13, pressed(Throttle) ? white : steel, dark);
        box(-9, -1, 18, 2, dark);
    }

    Color button(Control c, float radius) {
        at(c);
        dome(radius, pressed(c), c == Fire);
        return pressed(c) ? dark : white;
    }

    void leftGroup() {
        Color color = key(Menu, 64, 35);
        label("MENU", {}, color);
        color = key(Map, 64, 35);
        label("MAP", {}, color);

        stick(Strafe, state.strafe);
        throttle();
        color = button(Stop, 21);
        box(-6, -6, 12, 12, color);

        color = button(Seta, 25);
        triangle({-10, -12}, {-10, 0}, {-1, -6}, color);
        triangle({1, -12}, {1, 0}, {10, -6}, color);
        label("SETA", {0, 9}, color, 7.5f);

        color = button(Wheel, 25);
        for (int i = 0; i < 8; ++i) {
            band(8, 14, color, i * pi / 4 - .28f, .56f);
        }
        band(0, 3, amber);
    }

    void rightGroup() {
        stick(Steer, state.steer);
        Color color = button(Target, 25);
        band(9, 11, color);
        for (int i = 0; i < 4; ++i) {
            line(polar(7, i * pi / 2), polar(14, i * pi / 2), 2, color);
        }
        band(0, 2.5f, pressed(Target) ? dark : amber);

        color = button(Missile, 25);
        path({{-6, 3}, {4, -7}, {11, -11}, {8, -4}, {-2, 6}, {-6, 3}}, color);
        path({{-2, -1}, {-8, -1}, {-12, 3}, {-6, 3}}, color);
        path({{2, 2}, {2, 8}, {-2, 12}, {-2, 6}}, color);
        line({-7, 7}, {-11, 11}, 2, pressed(Missile) ? dark : amber);

        button(Fire, 30);
        color = pressed(Fire) ? dark : amber;
        for (float x : {-8.f, 0.f, 8.f}) {
            float tip = x == 0 ? -18.f : -13.f;
            triangle({x - 2, -1}, {x, tip}, {x + 2, -1}, color);
        }
        label("FIRE", {0, 11}, pressed(Fire) ? dark : white);
    }

    void wheel() {
        static constexpr std::string_view items[] = {"AUTO",   "DOCK", "COMMS", "SHIP",
                                                     "ASSETS", "CMDS", "CARGO", "GALAXY"};
        at(Wheel);
        band(0, 121, dark);
        bezel(121);
        for (int i = 0; i < 8; ++i) {
            at(Wheel);
            float a = i * pi / 4;
            bool selected = i == state.selected;
            ring(33, 116, a - .38f, .76f, selected ? Color{173, 88, 14, 255} : ink,
                 [selected](float) { return selected ? amber : cobalt; });
            line(polar(105, a), polar(110, a), 2, selected ? dark : steel);
            auto center = polar(79, a);
            offset(center.x, center.y);
            label(items[i], {}, selected ? dark : white, 8);
        }
        at(Wheel);
        dome(31, false);
        line({-6, -6}, {6, 6}, 2, white);
        line({-6, 6}, {6, -6}, 2, white);
    }
};
} // namespace

// Sample the retained game image so disabled actions, messages and hover
// highlights stay in sync with Story. Only the flight HUD has this arrangement.
void drawSidebar(const Layout& layout, const Visuals& state, int logicalWidth, std::vector<Vertex>& out) {
    if (layout.unit <= 0 || logicalWidth <= 0) {
        return;
    }
    const auto& first = layout.sidebar.front();
    float right = first.center.x + first.w / 2;
    Canvas bar{out, 1, {}};
    auto strip = [&](float x0, float x1, Color left, Color right) {
        auto a = bar.vertex({x0, 0}, left), b = bar.vertex({x1, 0}, right);
        auto c = bar.vertex({x1, layout.height}, right), d = bar.vertex({x0, layout.height}, left);
        bar.face(a, b, d);
        bar.face(b, c, d);
    };
    Color edge{8, 12, 21, 255}, highlight{47, 64, 89, 255};
    strip(0, first.center.x, edge, {18, 26, 39, 255});
    strip(first.center.x, right - layout.unit, {18, 26, 39, 255}, highlight);
    strip(right - layout.unit, right, steel, edge);

    for (int i = 0; i < int(sidebarButtons.size()); ++i) {
        auto [p, w, h] = layout.sidebar[i];
        auto [source, radius] = sidebarButtons[i];
        float r = std::min(w, h) * .44f;
        Canvas icon{out, r / 22, p};
        auto texel = [&](Point delta) {
            Vertex v = icon.vertex({delta.x * 20, delta.y * 20}, white);
            v.u = (source.x + delta.x * radius) / logicalWidth;
            v.v = (source.y + delta.y * radius) / 768;
            return v;
        };
        icon.bezel(22);
        for (int n = 0; n < 40; ++n) {
            icon.face(texel({}), texel(polar(1, n * pi / 20)), texel(polar(1, (n + 1) * pi / 20)));
        }
        if (state.sidebarButton == i) {
            icon.band(20, 23, amber);
        }
    }
}

void draw(const Layout& layout, const Visuals& state, std::vector<Vertex>& out) {
    out.clear();
    if (layout.unit <= 0) {
        return;
    }
    Overlay hud{{out, layout.unit, {}}, layout, state};
    if (!state.hidden) {
        if (state.menu) {
            hud.menu();
        } else {
            if (state.wheel) {
                hud.wheel();
            } else {
                hud.leftGroup();
            }
            hud.rightGroup();
        }
    }
    hud.mode();
}

} // namespace x3::video::touch
