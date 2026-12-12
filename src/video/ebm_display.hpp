#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace x3fl::video {

struct Bitmap;

struct EBMRect {
    std::int16_t x{};
    std::int16_t y{};
    std::int16_t width{};
    std::int16_t height{};
};

struct EBMDisplayPoint {
    std::int16_t x{};
    std::int16_t y{};
    std::uint32_t pixel{};
};

struct EBMDisplay {
    enum Flag : std::uint16_t { TrackPreviousRegions = 1u << 5 };

    Bitmap& bitmap;
    EBMDisplay* parent{};
    std::vector<EBMDisplay*> children;
    std::string name;
    int priority{};
    std::uint16_t flags{};
    std::int16_t sourceX{};
    std::int16_t sourceY{};
    EBMRect bounds{};
    std::vector<EBMRect> regions;
    int regionCount{};
    std::vector<EBMDisplayPoint> points;
    std::vector<EBMDisplayPoint> previousPoints;

    explicit EBMDisplay(Bitmap& bitmap) : bitmap(bitmap) {}

    ~EBMDisplay();
};

EBMDisplay& X_OpenDisplay(EBMDisplay* parent, Bitmap& bitmap, EBMRect bounds, std::int8_t priority,
                          std::uint16_t flags);
void X_MoveDisplay(EBMDisplay&, std::int16_t x, std::int16_t y);
void X_ResizeDisplay(EBMDisplay&, std::int16_t width, std::int16_t height);
void X_InvalidateDisplayRegion(Bitmap&, EBMRect, bool propagate);
void X_ResetDirtyRectangles(Bitmap&);
void X_InvalidateDisplayOverlap(EBMDisplay& first, EBMDisplay& second, bool propagate);
void X_PropagateDisplayDirtyRects(EBMDisplay& parent);
void X_InvalidateOverlappingDisplays(EBMDisplay&, EBMRect);
} // namespace x3fl::video
