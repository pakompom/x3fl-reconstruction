#pragma once

#include "engine3d/assets/table_scenes.hpp"
#include "presentation/cockpit/instrument_bodies.hpp"
#include "sector/galaxy_routes.hpp"

#include <variant>

namespace x3fl::presentation {

struct GalaxyMapCamera {
    engine3d::Vec3 position{};
    Word viewportLeft{};
    Word viewportTop{};
    Word viewportRight{65536};
    Word viewportBottom{65536};
    Word aspectX{};
    Word aspectY{};
    Word videoScaleX{65536};
    Word videoScaleY{65536};
    Word screenWidth{};
    Word screenHeight{};
    Word accumulatedRoll{};
    InstanceRef instance;
};
enum class MapDirection { Up, Down, Left, Right };

class GalaxyMapStory {
public:
    virtual ~GalaxyMapStory() = default;
    virtual Word sectorState(sector::SectorCoord) = 0;
    virtual bool gateVisible(sector::SectorCoord, int gate) = 0;
    virtual bool sectorVisible(sector::SectorCoord) = 0;
    virtual void writeSectorName(sector::SectorCoord, Word screenX, Word screenY) = 0;
};

class GalaxyMap {
public:
    using Coord = sector::SectorCoord;

    GalaxyMap(engine3d::TableScenes& scenes, InstrumentScene& instances, const sector::GalaxyRoutes& routes,
              GalaxyMapStory& story)
        : scenes_(scenes), instances_(instances), routes_(routes), story_(story) {}

    bool build(SceneRef, GalaxyMapCamera&, std::variant<engine3d::Vec3, Coord> origin, Coord target,
               Word transition, Word distance);
    bool buildFromSector(SceneRef, GalaxyMapCamera&, Coord from, Coord target, Word transition,
                         Word distance);
    bool findSector(const GalaxyMapCamera&, Word screenX, Word screenY, Coord& found) const;
    bool nextSector(Coord from, MapDirection, bool revealAll, Coord& found);
    void clear();

private:
    struct SectorImage {
        InstanceRef body;
        std::array<InstanceRef, 4> gates{};
    };

    std::array<std::array<SectorImage, sector::GalaxyRoutes::kHeight>, sector::GalaxyRoutes::kWidth>
        sectors_{};
    bool initialized_{};
    engine3d::TableScenes& scenes_;
    InstrumentScene& instances_;
    const sector::GalaxyRoutes& routes_;
    GalaxyMapStory& story_;
    InstanceRef addMarker(SceneRef, Word bodyId, Word path);
    void populate(SceneRef, const engine3d::Cut&, Word sectorBody);
};

} // namespace x3fl::presentation
