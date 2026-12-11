#include "type_queries.hpp"

#include <algorithm>

namespace x3fl::types {

namespace {
template <class T> const T* payload(const ObjectDatabase& database, TypeId id) {
    auto record = database.find(id.main, id.sub);
    return record ? std::get_if<T>(&record->data) : nullptr;
}

bool stationOrShip(MainType t) {
    return t == MainType::Dock || t == MainType::Factory || t == MainType::Ship;
}

Word bodyId(const ObjectDatabase& database, TypeId id) {
    auto record = database.find(id.main, id.sub);
    return record ? record->common.body.id.value_or(-1) : -1;
}

bool canCarry(const ObjectType& weapon, const Ship& ship, Word classMask) {
    auto group = static_cast<std::uint32_t>(weapon.common.groupSubType) & 31;
    return ship.maxTransportClass >= weapon.common.transportClass && (classMask & (1u << group)) != 0;
}
} // namespace

// Linux 0x080f45b0 | Windows 0x00445ff0
Word defaultRace(const ObjectDatabase& database, TypeId id) {
    if (auto ship = payload<Ship>(database, id)) {
        return ship->defaultRace;
    }
    if (auto dock = payload<Dock>(database, id)) {
        return dock->race;
    }
    if (auto fab = payload<Factory>(database, id)) {
        return fab->race;
    }
    return 0;
}

// Linux 0x080f1a20 | Windows 0x00443fa0
Word sceneId(const ObjectDatabase& database, TypeId id) {
    const auto* record = database.find(id.main, id.sub);
    if (!record || id.main == MainType::Sun || id.main == MainType::Cockpit) {
        return -1;
    }
    return std::visit(
        [](const auto& data) -> Word {
            if constexpr (requires { data.scene; }) {
                const Word cut = data.scene.id.value_or(-1);
                return cut == 0 ? -1 : cut;
            } else {
                return -1;
            }
        },
        record->data);
}

// Linux 0x080e77e0, 0x080e7860 | Windows 0x0043d7d0, 0x0043d850
std::optional<TypeId> typeFromBody(const ObjectDatabase& database, Word body, std::optional<Word> race) {
    for (unsigned main = 0; main < database.tables.size(); ++main) {
        const auto& table = database.tables[main];
        for (std::size_t i = 0; i < table.size(); ++i) {
            TypeId id{MainType(main), static_cast<Word>(i)};
            const auto& h = table[i].common;
            if ((!race || *race == defaultRace(database, id)) &&
                (h.body.id == body || (body > 0 && h.componentBody.id == body))) {
                return id;
            }
        }
    }
    return {};
}

// Linux 0x080e7930 / 0x08133cd0, 0x080e7960 | Windows 0x0043d960, 0x0043da20
std::optional<TypeId> typeFromScene(const ObjectDatabase& database, Word cut, std::optional<Word> race) {
    if (!cut) {
        return {};
    }
    constexpr std::array kOrder{MainType::Ship,      MainType::Factory,   MainType::Dock,
                                MainType::WarpGate,  MainType::Planet,    MainType::Asteroid,
                                MainType::Debris,    MainType::DockWreck, MainType::FactoryWreck,
                                MainType::ShipWreck, MainType::Special};
    for (auto t : kOrder) {
        auto& records = database.tables[static_cast<unsigned>(t)];
        for (std::size_t i = 0; i < records.size(); ++i) {
            TypeId id{t, static_cast<Word>(i)};
            if (race) {
                if (defaultRace(database, id) != *race) {
                    continue;
                }
                // ORIGINAL_BEHAVIOR: The race-filtered scan only reads scene fields for ships and stations.
                // Other classes compare against -1; ships/stations compare their raw cut, including zero.
                if (!stationOrShip(t)) {
                    if (cut == -1) {
                        return id;
                    }
                    continue;
                }
                const auto raw = std::visit(
                    [](const auto& v) -> std::optional<Word> {
                        if constexpr (requires { v.scene; }) {
                            return v.scene.id;
                        } else {
                            return {};
                        }
                    },
                    records[i].data);
                if (raw == cut) {
                    return id;
                }
            } else if (sceneId(database, id) == cut) {
                return id;
            }
        }
    }
    return {};
}

// Linux 0x080e7b20 | Windows counterpart unlocated (SA_FindObjectTypeFromCut itself is at 0x0043d960)
Word sceneTextId(const ObjectDatabase& database, Word cut) {
    auto id = typeFromScene(database, cut);
    return id ? database.find(id->main, id->sub)->common.textId : 3751;
}

// Linux 0x080f4780, 0x080f4910 | Windows 0x00446150, 0x00446280
std::optional<TypeId> matchMine(const ObjectDatabase& database, TypeId first, TypeId second,
                                std::optional<Word> race) {
    const auto& table = database.mineMatches;
    auto a = (table.flags & 1) ? sceneId(database, first) : bodyId(database, first);
    auto b = (table.flags & 2) ? sceneId(database, second) : bodyId(database, second);
    auto resolved = [](const TypeMatches::Resource& ref) {
        return std::visit([](const auto& v) { return v.id; }, ref);
    };
    for (const auto& row : table.rows) {
        if (resolved(row[0]) != a) {
            continue;
        }
        // ORIGINAL_BUG: Without a race filter, both retail builds compare the second input with
        // the first column again and ignore the second column.
        if (b != (race ? resolved(row[1]) : resolved(row[0]))) {
            continue;
        }
        auto result = resolved(row[2]);
        if (!result) {
            return {};
        }
        return (table.flags & 4) ? typeFromScene(database, *result, race)
                                 : typeFromBody(database, *result, race);
    }
    return {};
}

// Linux 0x080f1e40 | Windows 0x00444420
std::optional<TypeId> wreckFor(const ObjectDatabase& database, TypeId id) {
    MainType wreck;
    switch (id.main) {
    case MainType::Dock:
        wreck = MainType::DockWreck;
        break;
    case MainType::Factory:
        wreck = MainType::FactoryWreck;
        break;
    case MainType::Ship:
        wreck = MainType::ShipWreck;
        break;
    default:
        return {};
    }
    return database.find(wreck, id.sub) ? std::optional{TypeId{wreck, id.sub}} : std::nullopt;
}

// Linux 0x080f1d50 | Windows 0x00444370
Word debrisMap(const ObjectDatabase& database, TypeId id) {
    if (auto a = payload<Asteroid>(database, id)) {
        return a->debrisMap.id.value_or(0);
    }
    if (auto d = payload<Debris>(database, id)) {
        return d->debrisMap.id.value_or(0);
    }
    return 0;
}

// Linux 0x080f1d00 | Windows 0x00444330
Word density(const ObjectDatabase& database, TypeId id) {
    if (auto d = payload<Debris>(database, id)) {
        return d->density;
    }
    if (auto w = payload<Wreck>(database, id)) {
        return w->density;
    }
    return 0;
}

// Linux 0x080f17f0 | Windows 0x00443e00
bool canInstallLaser(const ObjectDatabase& database, Word shipSubtype, Word turret, Word laserSubtype) {
    const auto* ship = payload<Ship>(database, {MainType::Ship, shipSubtype});
    const auto* weapon = database.find(MainType::Laser, laserSubtype);
    return ship && weapon && turret >= 0 && std::size_t(turret) < ship->turrets.size() &&
           canCarry(*weapon, *ship, ship->turrets[turret].laserClassMask);
}

// Linux 0x080f1880 | Windows 0x00443e80
bool canInstallMissile(const ObjectDatabase& database, Word shipSubtype, Word missileSubtype) {
    const auto* ship = payload<Ship>(database, {MainType::Ship, shipSubtype});
    const auto* weapon = database.find(MainType::Missile, missileSubtype);
    return ship && weapon && canCarry(*weapon, *ship, ship->missileClassMask);
}

// Linux 0x080e7b80 | Windows 0x0043dba0
BackgroundPart backgroundPart(const ObjectDatabase& database, Word body) {
    for (const auto& record : database.tables[unsigned(MainType::Background)]) {
        auto* b = std::get_if<Background>(&record.data);
        if (!b) {
            continue;
        }
        auto equal = [body](const Body& model) { return model.id == body; };
        if (std::ranges::any_of(b->stars, equal)) {
            return BackgroundPart::Stars;
        }
        if (std::ranges::any_of(b->nebulae, equal)) {
            return BackgroundPart::Nebula;
        }
    }
    return BackgroundPart::Other;
}

// Linux 0x080e7f60 | Windows in SA_ApplySpecialBodyFlags (0x0043ddd0)
Word specialBodyFlags(const ObjectDatabase& database, Word body) {
    constexpr std::array<std::pair<unsigned, Word>, 4> kGroups{
        {{0, 0x4000}, {1, 0x10000000}, {2, 0x200}, {4, 0x20}}};
    for (auto [group, flag] : kGroups) {
        if (std::ranges::any_of(database.specialBodies[group],
                                [body](const Body& b) { return b.id == body; })) {
            return flag;
        }
    }
    return 0;
}
} // namespace x3fl::types
