#pragma once

#include "layout.hpp"

#include <cstdint>
#include <vector>

namespace x3::video::touch {

struct Vertex {
    float x, y;
    std::uint8_t r, g, b, a;
    float u{-1}, v{}; // Nonnegative U samples the original HUD.
};

// Triangle list in drawable pixels, top left origin, straight alpha.
void drawSidebar(const Layout&, const Visuals&, int logicalWidth, std::vector<Vertex>&);
void draw(const Layout& layout, const Visuals& state, std::vector<Vertex>& out);

} // namespace x3::video::touch
