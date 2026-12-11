#include "display.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace x3fl::video {
namespace {
constexpr int kMaxRectangles = 100;

// X_AppendDirtyRectangle. Linux 0x080c5030 | Windows in X_InvalidateDisplayRegion 0x00501800
void append(std::vector<EBMRect>& result, int x, int y, int width, int height) {
    if (width > 0 && height > 0 && result.size() < kMaxRectangles) {
        result.push_back({std::int16_t(x), std::int16_t(y), std::int16_t(width), std::int16_t(height)});
    }
}

void subtract(std::vector<EBMRect>& result, EBMRect old, EBMRect cut) {
    const int l = old.x;
    const int t = old.y;
    const int r = std::int16_t(l + old.width);
    const int b = std::int16_t(t + old.height);
    const int x = cut.x;
    const int y = cut.y;
    const int right = std::int16_t(x + cut.width);
    const int bottom = std::int16_t(y + cut.height);
    if (r < x || b < y || t > bottom || l > right) {
        if (result.size() < kMaxRectangles) {
            result.push_back(old);
        }
        return;
    }
    if (x <= l) {
        if (y > t) {
            append(result, l, t, old.width, y - t);
        }
        if (b > bottom) {
            append(result, l, bottom, old.width, b - bottom);
        }
        if (r > right) {
            append(result, right, std::max(y, t), r - right, std::min(bottom, b) - std::max(y, t));
        }
    } else if (y <= t) {
        append(result, l, t, x - l, old.height);
        if (b > bottom) {
            append(result, x, bottom, r - x, b - bottom);
        }
        // ORIGINAL_BEHAVIOR: When the cut ends inside on both axes, the right strip overlaps the bottom strip.
        if (r > right) {
            append(result, right, t, r - right, old.height);
        }
    } else if (b <= bottom && r <= right) {
        append(result, l, t, x - l, old.height);
        append(result, x, t, r - x, y - t);
    } else {
        append(result, l, t, old.width, y - t);
        append(result, l, y, x - l, b - y);
        if (r > right) {
            append(result, right, y, r - right, b - y);
        }
        if (b > bottom) {
            append(result, x, bottom, std::min(right, r) - x, b - bottom);
        }
    }
}

EBMRect intersection(EBMRect first, EBMRect second) {
    int x = std::max(first.x, second.x);
    int y = std::max(first.y, second.y);
    return {std::int16_t(x), std::int16_t(y),
            std::int16_t(std::min(first.x + first.width, second.x + second.width) - x),
            std::int16_t(std::min(first.y + first.height, second.y + second.height) - y)};
}
}

// Linux 0x080c50c0 | Windows 0x00501800
void X_InvalidateDisplayRegion(Bitmap& bitmap, EBMRect area, bool propagate) {
    if (bitmap.flags & 0x10) {
        return;
    }
    auto* display = bitmap.display.get();
    if (propagate && display && !display->children.empty()) {
        auto visible = area;
        // ORIGINAL_BUG: The starting sibling supplies the source offset for the entire sibling walk.
        visible.x -= display->children.back()->sourceX;
        visible.y -= display->children.back()->sourceY;
        for (auto it = display->children.rbegin(); it != display->children.rend(); ++it) {
            auto* child = *it;
            auto box = intersection(visible, child->bounds);
            if (box.width > 0 && box.height > 0) {
                box.x += child->sourceX - child->bounds.x;
                box.y += child->sourceY - child->bounds.y;
                X_InvalidateDisplayRegion(child->bitmap, box, true);
            }
        }
    }
    if (!bitmap.dirtyRectCount || !bitmap.tables || bitmap.tables->dirtyRects.empty()) {
        return;
    }
    auto& rects = bitmap.tables->dirtyRects;
    if (bitmap.dirtyRectCount >= kMaxRectangles) {
        if (!display) {
            return;
        }
        int sx = display->sourceX;
        int sy = display->sourceY;
        int right = sx + display->bounds.width;
        int bottom = sy + display->bounds.height;
        int x = area.x;
        int y = area.y;
        int lastX = x + area.width;
        int lastY = y + area.height;
        bitmap.dirtyRectCount = 0;
        auto emit = [&](int l, int t, int w, int h) {
            rects[bitmap.dirtyRectCount++] = {std::int16_t(l), std::int16_t(t), std::int16_t(w),
                                              std::int16_t(h)};
        };
        if (x != sx) {
            emit(sx, sy, x - sx, display->bounds.height);
        }
        if (y != sy) {
            emit(x, sy, right - x, y - sy);
        }
        if (lastX < right) {
            emit(lastX, y, right - lastX, bottom - y);
        }
        if (lastY < bottom) {
            emit(x, lastY, area.width, bottom - lastY);
        }
        return;
    }
    std::vector<EBMRect> remaining;
    for (int i = 0; i < bitmap.dirtyRectCount; ++i) {
        subtract(remaining, rects[i], area);
    }
    bitmap.dirtyRectCount = std::int16_t(remaining.size());
    std::copy(remaining.begin(), remaining.end(), rects.begin());
}

// Linux 0x080c5c40 | Windows 0x00502fc0
void X_ResetDirtyRectangles(Bitmap& bitmap) {
    if (!bitmap.tables) {
        bitmap.tables = std::make_unique<EBMTables>();
    }
    auto& rects = bitmap.tables->dirtyRects;
    const int prior = bitmap.dirtyRectCount;
    std::vector<EBMRect> saved;
    if (prior > 0 && prior < kMaxRectangles && std::size_t(prior) <= rects.size()) {
        saved.assign(rects.begin(), rects.begin() + prior);
    }
    rects.resize(kMaxRectangles + 1);
    bitmap.dirtyRectCount = 0;
    if (prior < kMaxRectangles) {
        rects[0] = {0, 0, std::int16_t(bitmap.width), std::int16_t(bitmap.height)};
        bitmap.dirtyRectCount = 1;
        for (auto cut : saved) {
            X_InvalidateDisplayRegion(bitmap, cut, false);
        }
    }
}

// Linux 0x080c4c20 | Windows 0x00501490
void X_InvalidateDisplayOverlap(EBMDisplay& first, EBMDisplay& second, bool propagate) {
    const bool invert = (second.flags & 2) != 0;
    auto& affected = invert ? second : first;
    if (invert) {
        X_ResetDirtyRectangles(affected.bitmap);
    }
    auto region = intersection(first.bounds, second.bounds);
    if (region.width >= 0 && region.height >= 0) {
        region.x += affected.sourceX - affected.bounds.x;
        region.y += affected.sourceY - affected.bounds.y;
        X_InvalidateDisplayRegion(affected.bitmap, region, propagate);
    }
    if (invert) {
        X_ResetDirtyRectangles(affected.bitmap);
    }
}

// Linux 0x080c4a60 | Windows 0x005013d0
void X_PropagateDisplayDirtyRects(EBMDisplay& parent) {
    auto& children = parent.children;
    auto old = parent.bounds;
    parent.bounds.y = 0;
    parent.bounds.x = 0;
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        auto& child = **it;
        if (!(child.flags & 2)) {
            continue;
        }
        if (child.bitmap.dirtyRectCount >= kMaxRectangles) {
            X_InvalidateOverlappingDisplays(parent, child.bounds);
        } else if (child.bitmap.tables) {
            for (int i = 0; i < child.bitmap.dirtyRectCount; ++i) {
                auto area = child.bitmap.tables->dirtyRects[i];
                area.x += child.bounds.x;
                area.y += child.bounds.y;
                X_InvalidateOverlappingDisplays(parent, area);
            }
        }
    }
    for (auto it = children.rbegin(); it != children.rend(); ++it) {
        auto& child = **it;
        X_InvalidateDisplayOverlap(parent, child, false);
        for (auto lower = std::next(it); lower != children.rend(); ++lower) {
            X_InvalidateDisplayOverlap(child, **lower, true);
        }
        if (!child.children.empty()) {
            X_PropagateDisplayDirtyRects(child);
        }
    }
    parent.bounds = old;
}

namespace {
// X_BuildDirtyRectangleRuns. Linux in 0x080c3c30 | Windows 0x005029e0
void buildRuns(Bitmap& bitmap) {
    auto& list = bitmap.tables->dirtyRects;
    auto end = list.begin() + bitmap.dirtyRectCount;
    std::stable_sort(list.begin(), end,
                     [](EBMRect a, EBMRect b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
}

// X_MergeDirtyRectangleRuns. Linux in 0x080c3c30 | Windows 0x00502be0
void mergeRuns(Bitmap& bitmap) {
    auto& list = bitmap.tables->dirtyRects;
    const int n = bitmap.dirtyRectCount;
    bool changed;
    do {
        changed = false;
        for (int axis = 0; axis < 2; ++axis) {
            for (int i = 1; i < n; ++i) {
                auto& current = list[i];
                if (current.width == -2) {
                    continue;
                }
                for (int j = i - 1; j >= 0; --j) {
                    auto& old = list[j];
                    if (old.width == -2) {
                        continue;
                    }
                    if (old.y + old.height < current.y) {
                        break;
                    }
                    if (axis == 0) {
                        if (current.y != old.y || current.height != old.height) {
                            continue;
                        }
                        if (old.x + old.width == current.x) {
                            current.x = old.x;
                        }
                        // ORIGINAL_BUG: The reverse-direction merge tolerates one extra pixel, but omits it from the width.
                        else if (current.x + current.width != old.x &&
                                 current.x + current.width + 1 != old.x) {
                            continue;
                        }
                        current.width += old.width;
                    } else {
                        if (current.x != old.x || current.width != old.width ||
                            old.y + old.height != current.y) {
                            continue;
                        }
                        current.y = old.y;
                        current.height += old.height;
                    }
                    old.width = old.height = -2;
                    changed = true;
                }
            }
        }
    } while (changed);
    auto end = std::remove_if(list.begin(), list.begin() + n, [](EBMRect r) { return r.width == -2; });
    bitmap.dirtyRectCount = std::int16_t(end - list.begin());
}

// W_Clear. Linux 0x0819ad50 | Windows 0x004f4730
void clearRegion(Display& screen, Bitmap* source, EBMRect area) {
#ifdef _WIN32
    if (!source) {
        screen.fill(screen.full(), 0);
        return;
    }
    // ORIGINAL_BUG: [port] Windows derives the memory-surface clear byte count from source X, leaving pixels
    // intact when the display callback passes zero. Linux logs the stub diagnostic and aborts.
    (void)area;
#else
    (void)screen;
    (void)source;
    (void)area;
    std::fputs("../X3/s_linux/sdl2/svideo.cpp : W_Clear : 1379 : dStub\n", stderr);
    std::abort();
#endif
}

void blitRegion(Display& screen, EBMDisplay& layer, EBMRect area, int x, int y) {
    if (area.width <= 0 || area.height <= 0) {
        return;
    }
    if (layer.flags & 8) {
        clearRegion(screen, nullptr, {std::int16_t(x), std::int16_t(y), area.width, area.height});
        return;
    }
    screen.stretch(layer.bitmap, {area.x, area.y, area.x + area.width, area.y + area.height},
                   {x, y, x + area.width, y + area.height}, false);
}

// X_BlitDisplayRegion. Linux 0x080c3b80 | Windows 0x00500d50
void blitFullRegion(Display& screen, EBMDisplay& layer, int x, int y) {
    x = std::max(0, x);
    y = std::max(0, y);
    // ORIGINAL_BUG: Clipping a negative destination clamps its origin without advancing the source.
    EBMRect area{layer.sourceX, layer.sourceY,
                 std::int16_t(std::min<int>(layer.bounds.width, screen.width() - x)),
                 std::int16_t(std::min<int>(layer.bounds.height, screen.height() - y))};
    blitRegion(screen, layer, area, x, y);
}

// S_UpdatePointArray. Linux 0x0819b3f0 | Windows 0x004f52f0
void updatePoints(Display& screen, EBMDisplay& layer, const std::vector<EBMDisplayPoint>& points, int x,
                  int y) {
#ifdef _WIN32
    for (auto p : points) {
        blitRegion(screen, layer, {p.x, p.y, 1, 1}, p.x + x, p.y + y);
    }
#else
    (void)screen;
    (void)layer;
    (void)points;
    (void)x;
    (void)y;
    std::fputs("../X3/s_linux/sdl2/svideo.cpp : S_UpdatePointArray : 1716 : dStub\n", stderr);
#endif
}

// X_OptimizeDirtyRectangles. Linux 0x080c3c30 | Windows 0x00500e00
void optimize(Display& screen, EBMDisplay& layer, int x, int y,
              const std::function<void(const Bitmap&)>& frameRate) {
    auto& bitmap = layer.bitmap;
    if ((bitmap.flags & 0x10) || bitmap.dirtyRectCount <= 0 || !bitmap.tables ||
        bitmap.tables->dirtyRects.empty()) {
        return;
    }
    auto& rects = bitmap.tables->dirtyRects;
    if (bitmap.dirtyRectCount >= kMaxRectangles) {
        blitFullRegion(screen, layer, x, y);
        if (layer.flags & EBMDisplay::TrackPreviousRegions) {
            clearRegion(screen, &bitmap,
                        {layer.sourceX, layer.sourceY, layer.bounds.width, layer.bounds.height});
        }
        layer.regionCount = -1;
        layer.previousPoints.clear();
    } else {
        const int dx = x - layer.sourceX;
        const int dy = y - layer.sourceY;
        if (layer.flags & EBMDisplay::TrackPreviousRegions) {
            updatePoints(screen, layer, layer.previousPoints, dx, dy);
            layer.previousPoints.clear();
            if (layer.regionCount < 0) {
                blitFullRegion(screen, layer, x, y);
            } else if (layer.regionCount > 0) {
                int current = bitmap.dirtyRectCount;
                std::swap(layer.regions, rects);
                bitmap.dirtyRectCount = std::int16_t(layer.regionCount);
                for (int i = 0; i < current; ++i) {
                    X_InvalidateDisplayRegion(bitmap, layer.regions[i], false);
                }
                for (int i = 0; i < bitmap.dirtyRectCount; ++i) {
                    auto area = rects[i];
                    area.x += dx;
                    area.y += dy;
                    clearRegion(screen, nullptr, area);
                }
                std::swap(layer.regions, rects);
                bitmap.dirtyRectCount = std::int16_t(current);
            }
            layer.regionCount = 0;
        }
        if (bitmap.dirtyRectCount > 1) {
            buildRuns(bitmap);
            mergeRuns(bitmap);
        }
        updatePoints(screen, layer, layer.points, dx, dy);
        for (int i = 0; i < bitmap.dirtyRectCount; ++i) {
            auto area = rects[i];
            blitRegion(screen, layer, area, area.x + dx, area.y + dy);
        }
        if (layer.flags & EBMDisplay::TrackPreviousRegions) {
            for (auto point : layer.points) {
                clearRegion(screen, &bitmap, {point.x, point.y, 1, 1});
            }
            for (int i = 0; i < bitmap.dirtyRectCount; ++i) {
                clearRegion(screen, &bitmap, rects[i]);
            }
            layer.regionCount = bitmap.dirtyRectCount;
            std::swap(rects, layer.regions);
            std::swap(layer.previousPoints, layer.points);
        }
    }
    if (frameRate) {
        frameRate(bitmap);
    }
    bitmap.dirtyRectCount = 0;
    layer.points.clear();
}
}

// Linux 0x080c4ec0 | Windows 0x005016d0
void Display::X_ClipDisplayDirtyRegions(EBMDisplay& parent, int x, int y,
                                        const std::function<void(const Bitmap&)>& frameRate) {
    for (auto it = parent.children.rbegin(); it != parent.children.rend(); ++it) {
        auto& child = **it;
        auto r = child.bounds;
        int right = r.x + r.width;
        int bottom = r.y + r.height;
        if (right > parent.bounds.width) {
            X_InvalidateDisplayRegion(child.bitmap,
                                      {std::int16_t(parent.bounds.width - r.x), 0,
                                       std::int16_t(right - parent.bounds.width), r.height},
                                      false);
        }
        if (bottom > parent.bounds.height) {
            X_InvalidateDisplayRegion(child.bitmap,
                                      {0, std::int16_t(parent.bounds.height - r.y), r.width,
                                       std::int16_t(bottom - parent.bounds.height)},
                                      false);
        }
        if (!child.children.empty()) {
            X_ClipDisplayDirtyRegions(child, x + r.x, y + r.y, frameRate);
        }
        optimize(*this, child, x + r.x, y + r.y, frameRate);
    }
}
} // namespace x3fl::video
