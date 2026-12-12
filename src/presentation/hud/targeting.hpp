#pragma once

#include "presentation/cockpit/cockpit_state.hpp"
#include "sector/sector_world.hpp"

namespace x3fl::presentation {

using Word = std::int32_t;

struct InstrumentEvents {
    std::function<void(Word sound)> playLocal;
    std::function<void(Word sound)> stopLocal;
    std::function<Word(Word, std::string_view, std::span<const int>)> queryInteger;
    std::function<bool(Word, std::string_view)> hasMethod;
    std::function<void(Word, std::string_view, std::span<const int>)> notify;
    std::function<engine3d::SceneInstance*(const sector::SectorObject& station, Word port, Word shipSubtype)>
        dockPort;
    // GetMissionOfferArray returns alternating sector-object IDs and icon IDs.
    std::function<std::vector<Word>(Word eventObject)> getMissionOfferArray;
};

class Targeting {
public:
    Targeting(InstrumentManager& manager, sector::SectorWorld& world, InstrumentEvents& events)
        : manager_(manager), world_(world), events_(events) {}

    void setAlertSoundFlag(Word bit, std::uint16_t value, std::int16_t soundMode);
    void raiseAlert(std::int16_t level);
    void updateAlert();
    void missileAlert(sector::SectorObject& missile);
    void setTracking(Cockpit&, TrackingMode mode, sector::SectorObject* target, Word gameTime);
    void collectContacts(Cockpit&);
    void findMissionOffers(Cockpit&);
    sector::SectorObject* enemyAim(const Cockpit&) const;
    sector::SectorObject* trackedOrNearby(const Cockpit&) const;
    sector::SectorObject* cursorAim(const Cockpit&, engine3d::Basis view, sector::SectorObject* iconHit,
                                    bool allowFallback) const;
    engine3d::Vec3 cockpitPosition(const Cockpit&) const;
    engine3d::Basis shipViewTransform(const Cockpit&) const;
    engine3d::Basis cockpitTransform(const Cockpit&) const;
    engine3d::SceneInstance* cockpitInstance(const Cockpit&) const;
    static bool withinAimTolerance(const Cockpit&, Word cursorX, Word cursorY, Word centerX, Word centerY);
    static void setRadarRange(Cockpit&, Word mode, Word range);

private:
    InstrumentManager& manager_;
    sector::SectorWorld& world_;
    InstrumentEvents& events_;
    void sound(Word id) const;
    void notify(std::string_view name, std::span<const int> args = {}) const;
};

} // namespace x3fl::presentation
