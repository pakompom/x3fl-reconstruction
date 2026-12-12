#pragma once

#include "../types/object_types.hpp"
#include "../vfs/asset_store.hpp"

namespace x3fl::presentation {
using Word = std::int32_t;
using types::MainType;

// Shared by INS_DrawObjectSymbol, INS_GetObjectIcon and the cockpit radar.
namespace IconFlag {
inline constexpr unsigned Tracked = 1u << 0;
inline constexpr unsigned Enemy = 1u << 1;
inline constexpr unsigned Owned = 1u << 3;
inline constexpr unsigned LaunchedMissile = 1u << 7;
inline constexpr unsigned FlashRed = 1u << 8;
inline constexpr unsigned FlashBlue = 1u << 9;
inline constexpr unsigned BlinkOff = 1u << 11;
inline constexpr unsigned RadarStem = 1u << 12;
inline constexpr unsigned CockpitReference = 1u << 13;
inline constexpr unsigned CivilianShip = 1u << 16;
inline constexpr unsigned SpecialStation = 1u << 18;
} // namespace IconFlag

struct IconVariants {
    Word normal{};
    Word enemy{};
    Word owned{};
    Word select(unsigned flags) const;
};

struct SectorIconStyle {
    IconVariants defaults{};
    IconVariants special{};
    std::vector<IconVariants> subtype;
    std::vector<IconVariants> group;
};

class IconTypes {
public:
    bool load(const vfs::AssetStore& assets, const types::ObjectDatabase& types, int language = 44,
              const types::Report& report = {});
    bool read(types::EgoReader& file, const types::ObjectDatabase& types, const types::Report& report = {});
    Word objectIcon(const types::ObjectDatabase&, MainType, Word subtype, unsigned flags) const;
    Word sectorObjectIcon(const types::ObjectDatabase&, MainType, Word subtype, unsigned objectFlags,
                          bool enemy, bool owned, bool special) const;
    static Word weaponIcon(const types::ObjectDatabase&, MainType type, Word subtype);
    static Word ammunitionIcon(MainType type, Word subtype);
    std::array<SectorIconStyle, 32> styles{};
};
} // namespace x3fl::presentation
