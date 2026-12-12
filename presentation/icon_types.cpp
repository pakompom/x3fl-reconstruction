#include "icon_types.hpp"

#include "../game/profile.hpp"
#include "../sector/object.hpp"
#include "../types/icon_ids.hpp"

namespace x3fl::presentation {
namespace {
constexpr types::NameValue kMainTypes[] = {
    {"SSTYPE_BULLET", 0},        {"SSTYPE_SPACE", 1},      {"SSTYPE_BACKGROUND", 2},
    {"SSTYPE_SUN", 3},           {"SSTYPE_PLANET", 4},     {"SSTYPE_DOCK", 5},
    {"SSTYPE_FACTORY", 6},       {"SSTYPE_SHIP", 7},       {"SSTYPE_LASER", 8},
    {"SSTYPE_SHIELD", 9},        {"SSTYPE_MISSILE", 10},   {"SSTYPE_W_ENERGY", 11},
    {"SSTYPE_W_NATURAL", 12},    {"SSTYPE_W_BIO", 13},     {"SSTYPE_W_FOOD", 14},
    {"SSTYPE_W_MINERALS", 15},   {"SSTYPE_W_TECH", 16},    {"SSTYPE_ASTEROID", 17},
    {"SSTYPE_WARPGATE", 18},     {"SSTYPE_CAMERA", 19},    {"SSTYPE_SPECIAL", 20},
    {"SSTYPE_NEBULA", 21},       {"SSTYPE_INSTATION", 22}, {"SSTYPE_DUMMY", 23},
    {"SSTYPE_COMMAND", 24},      {"SSTYPE_COCKPIT", 25},   {"SSTYPE_DATATYPE", 26},
    {"SSTYPE_EXPLBODY", 27},     {"SSTYPE_DEBRIS", 28},    {"SSTYPE_DOCKWRECK", 29},
    {"SSTYPE_FACTORYWRECK", 30}, {"SSTYPE_SHIPWRECK", 31}, {"NULL", 0}};

// Linux 0x081363d0, 0x081364c0 | Windows 0x0041ef20, inlined in 0x0041f020
IconVariants readVariants(types::EgoReader& file, const types::Report& report) {
    auto readIcon = [&] {
        std::string unknown;
        Word id = file.namedInteger(types::iconNames(), &unknown);
        if (!unknown.empty() && report) {
            report("Unknown instrument icon '" + unknown + "'");
        }
        return id;
    };
    return {readIcon(), readIcon(), readIcon()};
}

bool inRange(Word i, std::size_t size) {
    return i >= 0 && static_cast<std::size_t>(i) < size;
}
}

// Linux 0x08136530 | Windows 0x0041f020 (ID_LoadIconTypes)
bool IconTypes::load(const vfs::AssetStore& assets, const types::ObjectDatabase& database, int language,
                     const types::Report& report) {
    auto bytes = assets.readPreferred(gamePath("types/icontypes"), "pck txt", language);
    if (!bytes) {
        styles = {};
        return false;
    }
    types::EgoReader file(types::terminateUnpackedText(*bytes));
    return read(file, database, report);
}

bool IconTypes::read(types::EgoReader& file, const types::ObjectDatabase& database,
                     const types::Report& report) {
    styles = {};
    while (!file.failed()) {
        Word main = file.namedInteger(kMainTypes);
        if (file.failed()) {
            break;
        }
        if (!inRange(main, styles.size())) {
            if (report) {
                report("Invalid object type in icontypes: " + std::to_string(main));
            }
            break;
        }
        auto type = static_cast<MainType>(main);
        auto& style = styles[main];
        style.defaults = readVariants(file, report);
        style.special = readVariants(file, report);
        Word subtypes = file.integer();
        if (subtypes) {
            style.subtype.assign(database.tables[main].size(), {});
        }
        for (Word i = 0; i < subtypes && !file.failed(); ++i) {
            auto subtype = database.subtype(type, file.string(), report);
            // ORIGINAL_BEHAVIOR: Invalid subtypes still consume their three icon entries.
            auto icons = readVariants(file, report);
            if (inRange(subtype, style.subtype.size())) {
                style.subtype[subtype] = icons;
            }
        }
        Word groups = file.integer();
        auto names = types::groupNames(type);
        if (groups) {
            style.group.assign(names.empty() ? 0 : names.size() - 1, {});
        }
        for (Word i = 0; i < groups && !file.failed(); ++i) {
            std::string unknown;
            Word group = file.namedInteger(names, &unknown);
            auto icons = readVariants(file, report);
            if (unknown.empty() && inRange(group, style.group.size())) {
                style.group[group] = icons;
            } else if (report) {
                report("Invalid instrument icon group '" +
                       (unknown.empty() ? std::to_string(group) : unknown) + "'");
            }
        }
    }
    // ORIGINAL_BUG: A successfully opened icontypes returns success even on a parse error.
    return true;
}

// Linux in ID_GetObjectIcon 0x08136a50 | Windows in 0x0041f440
Word IconVariants::select(unsigned flags) const {
    // ORIGINAL_BEHAVIOR: The enemy request suppresses the owned variant even when the enemy slot is empty.
    if (flags & IconFlag::Enemy) {
        return enemy ? enemy : normal;
    }
    if ((flags & IconFlag::Owned) && owned) {
        return owned;
    }
    return normal;
}

// Linux 0x080f4650 and 0x08136cd0 | Windows 0x00446060 and INS_SysCall 0x00430540
Word IconTypes::weaponIcon(const types::ObjectDatabase& database, MainType type, Word subtype) {
    auto* row = database.find(type, subtype);
    if (!row) {
        return 0;
    }
    switch (type) {
    case MainType::Dock:
        return std::get<types::Dock>(row->data).iconId;
    case MainType::Factory:
        return std::get<types::Factory>(row->data).iconId;
    case MainType::Laser:
        return std::get<types::Laser>(row->data).iconId;
    case MainType::Missile:
        return std::get<types::Missile>(row->data).iconId;
    default:
        return 0;
    }
}

// Linux 0x08136a50 | Windows 0x0041f440 (ID_GetObjectIcon)
Word IconTypes::objectIcon(const types::ObjectDatabase& database, MainType type, Word subtype,
                           unsigned flags) const {
    auto main = static_cast<unsigned>(type);
    constexpr Word kCivilianIcon = types::ICON_TRG_CIVILIAN;
    if (main >= styles.size()) {
        return kCivilianIcon;
    }
    const auto& style = styles[main];
    if (style.special.normal &&
        ((type == MainType::Ship && (flags & IconFlag::CivilianShip)) ||
         (type == MainType::Missile && (flags & IconFlag::LaunchedMissile)) ||
         ((type == MainType::Dock || type == MainType::Factory) && (flags & IconFlag::SpecialStation)))) {
        return style.special.select(flags);
    }
    // ORIGINAL_BEHAVIOR: A station's type-table icon outranks subtype, group, and general defaults.
    if (type != MainType::Laser && type != MainType::Missile) {
        if (auto icon = weaponIcon(database, type, subtype)) {
            return icon;
        }
    }
    if (inRange(subtype, style.subtype.size()) && style.subtype[subtype].normal) {
        return style.subtype[subtype].select(flags);
    }
    if (auto* row = database.find(type, subtype)) {
        auto group = row->common.groupSubType;
        if (inRange(group, style.group.size()) && style.group[group].normal) {
            return style.group[group].select(flags);
        }
    }
    if (style.defaults.normal) {
        return style.defaults.select(flags);
    }
    const auto& fallback = styles[0].defaults;
    return fallback.normal ? fallback.select(flags) : kCivilianIcon;
}

// Linux 0x08136c50 | Windows inlined in IC_BuildTargetOverlayScene 0x00429a40
Word IconTypes::sectorObjectIcon(const types::ObjectDatabase& database, MainType type, Word subtype,
                                 unsigned objectFlags, bool enemy, bool owned, bool special) const {
    unsigned flags = (enemy ? IconFlag::Enemy : 0u) | (owned ? IconFlag::Owned : 0u) |
                     (special ? IconFlag::CivilianShip : 0u);
    if (type == MainType::Missile && (objectFlags & sector::SectorObject::LaunchedMissile)) {
        flags |= IconFlag::LaunchedMissile;
    }
    return objectIcon(database, type, subtype, flags);
}

// Linux 0x08136cf0 | Windows 0x0041f600 (ID_GetAmmunitionIcon)
Word IconTypes::ammunitionIcon(MainType type, Word subtype) {
    if (type == MainType::Energy) {
        return types::ICON_AMMUNITION_ENERGY;
    }
    if (type != MainType::Tech) {
        return 0;
    }
    switch (subtype) {
    case 42:
        return types::ICON_AMMUNITION_ALPHA;
    case 91:
        return types::ICON_AMMUNITION_TR_TECH7;
    case 93:
        return types::ICON_AMMUNITION_BETA;
    case 94:
        return types::ICON_AMMUNITION_GAMMA;
    default:
        return 0;
    }
}
} // namespace x3fl::presentation
