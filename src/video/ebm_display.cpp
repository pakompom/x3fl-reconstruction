#include "bitmap.hpp"

#include <algorithm>
#include <utility>

namespace x3fl::video {
namespace {
EBMRect clippedToChild(EBMRect area, const EBMRect& child) {
    int left = std::max<int>(area.x, child.x);
    int top = std::max<int>(area.y, child.y);
    int right = std::min(area.x + area.width, child.x + child.width);
    int bottom = std::min(area.y + area.height, child.y + child.height);
    return {std::int16_t(left - child.x), std::int16_t(top - child.y), std::int16_t(right - left),
            std::int16_t(bottom - top)};
}
}

// Linux 0x080c39d0 | Windows inlined in X_MoveDisplay and X_OpenDisplay
void X_InvalidateOverlappingDisplays(EBMDisplay& parent, EBMRect area) {
    for (auto it = parent.children.rbegin(); it != parent.children.rend(); ++it) {
        auto& child = **it;
        auto clipped = clippedToChild(area, child.bounds);
        // ORIGINAL_BEHAVIOR: This walk only recurses into children. A leaf has no invalidation callback.
        if (clipped.width >= 0 && clipped.height >= 0 && !child.children.empty()) {
            X_InvalidateOverlappingDisplays(child, clipped);
        }
    }
}

// X_CloseDisplay. Linux 0x080c6160 | Windows 0x00503390
EBMDisplay::~EBMDisplay() {
    if (parent) {
        std::erase(parent->children, this);
        X_InvalidateOverlappingDisplays(*parent, bounds);
    }
    for (auto* child : children) {
        child->parent = nullptr;
    }
}

// Linux 0x080c5d70 | Windows 0x005030a0
EBMDisplay& X_OpenDisplay(EBMDisplay* parent, Bitmap& bitmap, EBMRect bounds, std::int8_t priority,
                          std::uint16_t flags) {
    std::vector<EBMDisplay*> children;
    if (bitmap.display) {
        children = std::move(bitmap.display->children);
    }
    bitmap.display = std::make_unique<EBMDisplay>(bitmap);
    auto& display = *bitmap.display;
    display.parent = parent;
    display.bounds = bounds;
    display.priority = priority;
    display.flags = flags | ((bitmap.flags & 0x1000) ? 8u : 0u);
    display.children = std::move(children);
    for (auto* child : display.children) {
        child->parent = &display;
    }
    if (parent) {
        display.name = (bitmap.flags & 0x10) ? "SMALL" : bitmap.name.empty() ? "NoName" : bitmap.name;
        auto before = std::find_if(parent->children.begin(), parent->children.end(),
                                   [&](auto* other) { return priority >= other->priority; });
        parent->children.insert(before, &display);
        X_InvalidateOverlappingDisplays(*parent, bounds);
    }
    display.points.reserve(401);
    if (flags & EBMDisplay::TrackPreviousRegions) {
        display.regions.resize(101);
        display.previousPoints.reserve(401);
    }
    return display;
}

// X_MoveDisplay. Linux 0x080c6320 | no separate function identified in Windows
void X_MoveDisplay(EBMDisplay& display, std::int16_t x, std::int16_t y) {
    display.bitmap.dirtyRectCount = 9999;
    if (display.parent) {
        X_InvalidateOverlappingDisplays(*display.parent, display.bounds);
    }
    display.bounds.x = x;
    display.bounds.y = y;
    if (display.parent) {
        X_InvalidateOverlappingDisplays(*display.parent, display.bounds);
    }
}

// X_ResizeDisplay. Linux 0x080c63c0 | no separate function identified in Windows
void X_ResizeDisplay(EBMDisplay& display, std::int16_t width, std::int16_t height) {
    const auto old = display.bounds;
    display.bounds.width = width;
    display.bounds.height = height;
    if (!display.parent) {
        return;
    }
    if (old.width != width) {
        auto changed = EBMRect{std::int16_t(old.x + std::min(old.width, width)), old.y,
                               std::int16_t(std::abs(int(old.width) - width)), std::max(old.height, height)};
        X_InvalidateOverlappingDisplays(*display.parent, changed);
    }
    if (old.height != height) {
        auto changed = EBMRect{old.x, std::int16_t(old.y + std::min(old.height, height)),
                               std::max(old.width, width), std::int16_t(std::abs(int(old.height) - height))};
        X_InvalidateOverlappingDisplays(*display.parent, changed);
    }
}
} // namespace x3fl::video
