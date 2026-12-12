#pragma once
#include "client/game.hpp"
#include "cockpits.hpp"
#include "presentation/galaxy_map.hpp"
#include "presentation/hud/icon_types.hpp"
#include "presentation/hud/targeting.hpp"

namespace x3fl::presentation {
class Cockpits::Impl final : public GalaxyMapStory {
public:
    Impl(Cockpits&, client::Game&);
    Cockpits& owner;
    client::Game& game;
    InstrumentScene scene;
    InstrumentBodies bodies;
    HudInstruments hud;
    InstrumentEvents events;
    Targeting targeting;
    GalaxyMap map;
    IconTypes icons;
    std::optional<std::array<int, 15>> overlayLimits;

    struct BodyIds {
        Word gui{};
        Word blackPearl{};
        Word iconText{};
        Word targetText{};
        Word docked{};
        Word dockHere{};
        Word dust{};
    } models;

    bool initialized{};
    story::Value storyReply;
    bool hasStoryReply{};
    bool hasMethod(int object, std::string_view method) const;
    Word queryInteger(int object, std::string_view method, std::span<const int> args = {});
    void notify(int object, std::string_view method, std::span<const int> args = {});
    Cockpit* find(int id);
    int allocate();
    void release(int id);
    void construct(Cockpit&);
    void createScene(Cockpit&);
    void constructTooltip(Cockpit&);
    void changeConnectMode(Cockpit&, Word);
    void refreshConnectMode(Cockpit&);
    void setSpace(Cockpit&, sector::SectorObject*);
    Word sectorState(sector::SectorCoord) override;
    bool gateVisible(sector::SectorCoord, int) override;
    bool sectorVisible(sector::SectorCoord) override;
    void writeSectorName(sector::SectorCoord, Word, Word) override;
    std::optional<GalaxyMapCamera> mapCamera(engine3d::JobScene*) const;
    void updateCockpit(Cockpit&);
    void updateView(Cockpit&);
    void updateSectorCamera(Cockpit&, engine3d::SceneInstance&, sector::SectorObject& reference,
                            sector::SectorObject* ship, sector::SectorObject* space,
                            const engine3d::Basis& view, const engine3d::Basis& shake);
    void drawSymbol(Word texture, MainType, Word subtype, Word x, Word baseY, Word y, unsigned flags);
    void drawObjectSymbol(const sector::SectorObject&, Word texture, Word x, Word baseY, Word y, bool enemy,
                          bool tracked, bool radar);
    void drawShipOutline(const sector::SectorObject&, Word texture, Word x, Word y, unsigned color,
                         Word angle);
    void drawNavMap(Cockpit&, Word texture, sector::SectorObject*);
    void buildRadar(Cockpit&, Word texture, sector::SectorObject&);
    void updateInstruments(Cockpit&);
    void updateRangeDisplay(Cockpit&, Word texture, sector::SectorObject&);
    std::optional<sector::CockpitFiringView> firingView();
    sector::SectorObject* hitTarget(Cockpit&, Word x, Word y,
                                    std::optional<std::array<int, 5>>* menu = nullptr);
    void trackNext(Cockpit&, int direction, int filter);
    void damageFeedback(sector::SectorObject&, int intensity);
    void updateCutscene(Cockpit&, sector::SectorObject*);
    void updateMotion(Cockpit&, sector::SectorObject&);
    engine3d::Basis cockpitShake(Cockpit&, const sector::SectorObject*);
    void copyLights(Cockpit&);
    void updateGrid(Cockpit&);
    void updateDistanceLines(Cockpit&);
    void clearOverlay(Cockpit&);
    void updateOverlay(Cockpit&);
    void updateHud(Cockpit&);
    sector::SectorObject* cursorAim(Cockpit&, int x, int y, bool fallback);
    void updateLeadIndicator(Cockpit&, sector::SectorObject&, int colorOffset, int hudFlags);
    void updateLandingIndicators(Cockpit&, sector::SectorObject&);
    void updatePointerPair(Cockpit&, sector::SectorObject*, int firstBody, int icon);
    void updateLocator(Cockpit&);
    void renderMarker(Cockpit&, OverlayMarker&, std::size_t, Word halfWidth, Word halfHeight, float sx,
                      float sy, float focus);
    void hideMarker(OverlayMarker&);
    void updateTip(Cockpit&);
    void showTip(Cockpit&, Word, std::optional<std::string_view>, Word, Word, Word);
    void hideTip(Cockpit&);
    void initDust(engine3d::JobScene&);
    void updateDust(engine3d::SceneInstance&, sector::SectorObject&, engine3d::SceneInstance&);
};
} // namespace x3fl::presentation
