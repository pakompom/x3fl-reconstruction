#include "../engine3d/cut_scene.hpp"
#include "../game_profile.hpp"
#include "../vfs/asset_store.hpp"
#include "dock_flags.hpp"
#include "ego_writer.hpp"
#include "object_types.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <stdexcept>

namespace x3fl::types {
namespace {
constexpr NameValue kDummyKinds[] = {
    {"SDTYPE_DOCK", 1},       {"SDTYPE_DOORWAY", 2},  {"SDTYPE_GUN", 3},
    {"SDTYPE_CONNECTION", 4}, {"SDTYPE_ANIMATED", 0},
};
constexpr NameValue kDummyFlags[] = {
    {"ANIMATEDF_DOCKPORT_TL", DockPortFlag::TL},
    {"ANIMATEDF_DOCKPORT_TS", DockPortFlag::TS},
    {"ANIMATEDF_DOCKPORT_M0", DockPortFlag::M0},
    {"ANIMATEDF_DOCKPORT_M1", DockPortFlag::M1},
    {"ANIMATEDF_DOCKPORT_M2", DockPortFlag::M2},
    {"ANIMATEDF_DOCKPORT_M3", DockPortFlag::M3},
    {"ANIMATEDF_DOCKPORT_M4", DockPortFlag::M4},
    {"ANIMATEDF_DOCKPORT_M5", DockPortFlag::M5},
    {"ANIMATEDF_DOCKPORT_TL_P", DockPortFlag::TL_P},
    {"ANIMATEDF_DOCKPORT_TS_P", DockPortFlag::TS_P},
    {"ANIMATEDF_DOCKPORT_GO", DockPortFlag::GO},
    {"ANIMATEDF_DOCKPORT_M6", DockPortFlag::M6},
    {"ANIMATEDF_DOCKPORT_TP", DockPortFlag::TP},
    {"ANIMATEDF_DOCKPORT_M7", DockPortFlag::M7},
    {"ANIMATEDF_DOCKPORT_TM", DockPortFlag::TM},
    {"ANIMATEDF_DOCKPORT_M8", DockPortFlag::M8},
    {"ANIMATEDF_DOCKPORT_FIGHTER", DockPortFlag::Fighter},
    {"ANIMATEDF_DOCKPORT_TRANSPORT", DockPortFlag::Transport},
    {"ANIMATEDF_DOCKPORT_LITTLESHIP", DockPortFlag::LittleShip},
    {"ANIMATEDF_DOCKPORT_HUGESHIP", DockPortFlag::HugeShip},
    {"ANIMATEDF_DOCKPORT_BIGSHIP", DockPortFlag::BigShip},
    {"ANIMATEDF_DOCKPORT_STANDARD", DockPortFlag::Standard},
    {"ANIMATEDF_DOCKPORT_UDREV", DockPortFlag::UndockReverse},
    {"ANIMATEDF_DOCKPORT_UDFWD", DockPortFlag::UndockForward},
    {"ANIMATEDF_DOCKPORT_STARTONLY", DockPortFlag::LaunchOnly},
    {"ANIMATEDF_DOCKPORT_LANDONLY", DockPortFlag::LandOnly},
    {"ANIMATEDF_DOCKPORT_HANGAR", DockPortFlag::Hangar},
    {"ANIMATEDF_DOCKPORT_QUICKLAUNCH", DockPortFlag::QuickLaunch},
    {"ANIMATEDF_DOCKPORT_UDDOWN", DockPortFlag::UndockDown},
    {"ANIMATEDF_DOCKPORT_BELOW30", DockPortFlag::Below30},
    {"ANIMATEDF_DOCKPORT_BELOW60", DockPortFlag::Below60},
    {"ANIMATEDF_DOCKPORT_UDBACK", DockPortFlag::UndockBack},
    {"ANIMATEDF_DOCKPORT_FWDPUSH", DockPortFlag::ForwardPush},
    {"DWF_OUTERDOCK", 1},
    {"DWF_INNERDOCK", 2},
    {"DWF_PLATFORM", 4},
    {"DWF_CARRIER", 8},
    {"GUNF_FIXED", 1},
    {"GUNF_ROTATE", 2},
    {"NULL", 0},
};
constexpr NameValue kDummyStates[] = {
    {"ANIMATEDSTATUS_NORMAL", 0}, {"DOORSTATUS_OPENING", 0},
    {"DOORSTATUS_CLOSING", 1},    {"DOORSTATUS_OPEN", 2},
    {"DOORSTATUS_CLOSED", 3},     {"GUNSTATUS_INITIAL", 0},
    {"GUNSTATUS_FIRING", 1},      {"NULL", 0},
};
constexpr NameValue kGunPartFlags[] = {
    {"GUNPARTF_ROTATEALPHA", 1},
    {"GUNPARTF_ROTATEBETA", 2},
    {"GUNPARTF_ROTATEGAMMA", 4},
    {"NULL", 0},
};
constexpr NameValue kSpecialBodyKinds[] = {
    {"SBTYPE_2D", 0},        {"SBTYPE_2D2", 1},     {"SBTYPE_2DY", 2},        {"SBTYPE_LOGO", 3},
    {"SBTYPE_FC", 4},        {"SBTYPE_TURRET", 5},  {"SBTYPE_JET", 6},        {"SBTYPE_RADAR", 7},
    {"SBTYPE_CONTAINER", 8}, {"SBTYPE_DISPLAY", 9}, {"SBTYPE_DOCKPOINT", 10}, {"SBTYPE_FACECAMERA", 11},
    {"SBTYPE_SMALLJET", 12},
};
constexpr NameValue kComponentKinds[] = {
    {"SCTYPE_LASER", 0},
    {"SCTYPE_COCKPIT", 1},
    {"SCTYPE_DOCKING", 2},
};
constexpr NameValue kComponentFlags[] = {
    {"LASERF_ROTATE", 1},
    {"NULL", 0},
};
constexpr NameValue kMatchKinds[] = {
    {"SMTYPE_MINE", 0},
};
constexpr NameValue kMatchFlags[] = {
    {"MATCHF_CUT1", 1},
    {"MATCHF_CUT2", 2},
    {"MATCHF_CUTMATCH", 4},
    {"NULL", 0},
};

Body readBody(EgoReader& reader, SceneHost* host) {
    auto name = reader.string();
    auto id = host ? std::optional{host->bodyId(name)} : std::nullopt;
    return {std::move(name), id};
}

Cut readCut(EgoReader& reader, SceneHost* host) {
    auto name = reader.string();
    auto id = host ? std::optional{host->cutId(name)} : std::nullopt;
    return {std::move(name), id};
}

Triple threeFixed(EgoReader& reader) {
    return {reader.fixed(), reader.fixed(), reader.fixed()};
}

bool eventIs(std::string_view event, std::string_view name) {
    return std::ranges::equal(event, name, [](unsigned char a, unsigned char b) {
        return (a >= 'A' && a <= 'Z' ? a + 'a' - 'A' : a) == b;
    });
}

// Linux 0x080e9780 | Windows 0x0043e710 (animated dock dummy, start/end event scan)
void readAnimationRanges(Dummy& d, const engine3d::Cut* scene) {
    bool hadEvents = false;
    if (scene) {
        for (const auto& path : scene->paths) {
            if (path.events.empty()) {
                continue;
            }
            hadEvents = true;
            // ORIGINAL_BEHAVIOR: Each event-bearing path rebuilds all five slots. The last path wins.
            for (std::size_t i = 0; i < d.animationRanges.size(); ++i) {
                const auto suffix = std::to_string(i + 1);
                const auto start = "start " + suffix;
                const auto end = "end " + suffix;
                auto& range = d.animationRanges[i];
                range = {0, 0};
                bool found = false;
                for (const auto& event : path.events) {
                    if (eventIs(event.command, start)) {
                        range.first = event.time;
                        found = true;
                    } else if (eventIs(event.command, end)) {
                        range.second = std::max(1, event.time);
                        found = true;
                    }
                }
                if (!found && i) {
                    range = d.animationRanges[i - 1];
                }
            }
        }
    }
    if (!hadEvents) {
        d.animationRanges.fill({0, 1});
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (Dummies)
void readDummies(ObjectDatabase& database, EgoReader& in, SceneHost* host) {
    for (;;) {
        const auto kind = in.namedInteger(kDummyKinds);
        if (in.failed() || kind < 0 || std::size_t(kind) >= database.dummies.size()) {
            return;
        }
        auto& dummies = database.dummies[kind];
        dummies.clear();
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& dummy = dummies.emplace_back();
            dummy.body = readBody(in, host);
            // ORIGINAL_BEHAVIOR: All dummy kinds share the same flag and state dictionaries.
            // On an animated dummy, GUNF_FIXED sets the same bit as ANIMATEDF_DOCKPORT_TL.
            dummy.flags = in.flags(kDummyFlags);
            dummy.stateCount = in.integer();
            for (Word j = 0; j < dummy.stateCount && !in.failed(); ++j) {
                const auto state = in.namedInteger(kDummyStates);
                if (in.failed()) {
                    break;
                }
                auto cut = readCut(in, host);
                if (state >= 0 && std::size_t(state) < dummy.states.size()) {
                    dummy.states[state] = std::move(cut);
                }
            }
            if (kind == 3) {
                for (Word j = 0, parts = in.integer(); j < parts && !in.failed(); ++j) {
                    auto body = readBody(in, host);
                    dummy.gunParts.emplace_back(std::move(body), in.flags(kGunPartFlags));
                }
            }
            if (kind == 0 && (dummy.flags & 65535)) {
                const auto* scene =
                    host && dummy.stateCount > 0 ? host->loadAnimation(dummy.states[0]) : nullptr;
                readAnimationRanges(dummy, scene);
            }
        }
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (Bodies)
void readSpecialBodies(ObjectDatabase& database, EgoReader& in, SceneHost* host) {
    for (;;) {
        const auto kind = in.namedInteger(kSpecialBodyKinds);
        if (in.failed() || kind < 0 || std::size_t(kind) >= database.specialBodies.size()) {
            return;
        }
        const auto count = in.integer();
        if (!count) {
            continue;
        }
        auto& group = database.specialBodies[kind];
        group.clear();
        for (Word i = 0; i < count && !in.failed(); ++i) {
            group.push_back(readBody(in, host));
        }
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (Components)
void readComponents(ObjectDatabase& database, EgoReader& in, SceneHost* host) {
    for (;;) {
        const auto kind = in.namedInteger(kComponentKinds);
        if (in.failed() || kind < 0 || std::size_t(kind) >= database.components.size()) {
            return;
        }
        auto& group = database.components[kind];
        group.clear();
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& set = group.emplace_back();
            set.body = readBody(in, host);
            for (Word j = 0, size = in.shortInteger(); j < size && !in.failed(); ++j) {
                auto& c = set.components.emplace_back();
                c.flags = in.flags(kComponentFlags);
                c.position = threeFixed(in);
                if (kind != 2) {
                    c.direction = threeFixed(in);
                }
            }
        }
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (Matches)
void readMatches(ObjectDatabase& database, EgoReader& in, SceneHost* host) {
    for (;;) {
        const auto kind = in.namedInteger(kMatchKinds);
        if (in.failed() || kind != 0) {
            return;
        }
        auto& table = database.mineMatches;
        table.flags = in.flags(kMatchFlags);
        table.rows.clear();
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& row = table.rows.emplace_back();
            for (unsigned col = 0; col < row.size(); ++col) {
                if (table.flags & (1 << col)) {
                    row[col] = readCut(in, host);
                } else {
                    row[col] = readBody(in, host);
                }
            }
        }
    }
}
} // namespace

// Linux 0x08065630 | Windows 0x00488260 (B3DB_OpenTypesFile)
void ObjectDatabase::load(const vfs::AssetStore& assets, SceneHost* host, const Report& report,
                          int language) {
    loadTables(
        [&](std::string_view stem) {
            return assets.readPreferred(gamePath("types/") + std::string(stem), "pck txt", language);
        },
        host, report,
        [&] {
            auto path = assets.resolvePath(gamePath("types/Components.txt"));
            std::ofstream file(path, std::ios::binary);
            if (file) {
                writeComponents(file);
            } else if (report) {
                report("SA_LoadObjectDB(): Can't save file " + path.string());
            }
        });
}

// Linux 0x080e86d0 | Windows 0x0043e490
void ObjectDatabase::readGlobals(EgoReader& in, const Report& report) {
    globals.clear();
    const auto names = globalNames();
    for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
        std::string unknown;
        auto id = in.namedInteger(names, &unknown);
        globals.emplace_back(id, in.integer());
        if (!unknown.empty() && report) {
            report("Unknown global '" + unknown + "'");
        }
    }
}

// Linux 0x080e9780 | Windows 0x0043e710 (SA_LoadTypeDefinitions)
// Linux 0x080e86d0 | Windows 0x0043e490 (SA_ParseGlobals, input records)
void ObjectDatabase::load(const ReadTable& source, SceneHost* host, const Report& report,
                          const std::function<void()>& writeGeneratedComponents) {
    loadTables(source, host, report, writeGeneratedComponents);
}

template <class Source>
void ObjectDatabase::loadTables(Source&& source, SceneHost* host, const Report& report,
                                const std::function<void()>& writeGeneratedComponents) {
    // SA_FreeTypeDefinitions. Linux 0x080f03b0 | Windows 0x00442b80
    *this = {};
    auto read = [&](std::string_view stem, auto consume, bool required = true) {
        auto bytes = source(stem);
        if (!bytes) {
            if (required) {
                throw std::runtime_error("Missing " + gamePath("types/") + std::string(stem));
            }
            return;
        }
        EgoReader in(terminateUnpackedText(*bytes));
        consume(in);
    };
    read("Globals", [&](EgoReader& in) { readGlobals(in, report); });
    read("Flight", [&](EgoReader& in) {
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& profile = flight.emplace_back();
            for (auto& mode : profile) {
                mode.angles = threeFixed(in);
                // ORIGINAL_BEHAVIOR: Positive half a turn stays positive. Larger angles wrap only once.
                for (auto& angle : mode.angles) {
                    if (angle > 32768) {
                        angle -= 65536;
                    }
                }
                mode.flags = in.integer();
            }
        }
    });
    read("Videos", [&](EgoReader& in) {
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& v = videos.emplace_back();
            for (auto& ch : v.channels) {
                ch = in.integer();
                if (ch > 0) {
                    ++v.channelCount;
                }
            }
            v.movie = in.integer();
            v.start = {in.integer(), in.integer(), in.integer()};
            v.end = {in.integer(), in.integer(), in.integer()};
        }
    });
    read("VideoLists", [&](EgoReader& in) {
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& list = videoLists.emplace_back();
            for (Word j = 0, size = in.integer(); j < size && !in.failed(); ++j) {
                list.push_back(in.integer());
            }
        }
    });
    read("Dummies", [&](EgoReader& in) { readDummies(*this, in, host); });
    read("Bodies", [&](EgoReader& in) { readSpecialBodies(*this, in, host); });
    bool generateComponents = true;
    read(
        "Components",
        [&](EgoReader& in) {
            generateComponents = false;
            readComponents(*this, in, host);
        },
        false);
    std::unordered_set<Word> componentSearch;
    read("Matches", [&](EgoReader& in) { readMatches(*this, in, host); });
    for (unsigned slot = 0; slot < tables.size(); ++slot) {
        // ORIGINAL_BEHAVIOR: Cockpits take the ship slot in the load order, then ships take the cockpit slot.
        const auto type = slot == 7 ? MainType::Cockpit : slot == 25 ? MainType::Ship : MainType(slot);
        auto stem = tableStem(type);
        if (!stem.empty()) {
            read(
                stem,
                [&](EgoReader& in) {
                    readTable(type, in, host, report, generateComponents ? &componentSearch : nullptr);
                },
                false);
        }
    }
    if (generateComponents && host && writeGeneratedComponents) {
        writeGeneratedComponents();
    }
    auto& camera = tables[static_cast<unsigned>(MainType::Camera)].emplace_back().common;
    camera.body = {"174", 174};
    camera.componentBody = {"0", 0};
    camera.rotationStep = {29491, 29491, 22937};
    camera.groupSubType = -1;
    auto& nebula = tables[static_cast<unsigned>(MainType::Nebula)].emplace_back().common;
    nebula.body = {"-1", -1};
    nebula.componentBody = {"-1", -1};
    nebula.textId = -1;
    nebula.transportClass = 1;
    nebula.secondaryPriceVariation = 1;
    nebula.primaryPriceVariation = 1;
    read("WareLists", [&](EgoReader& in) {
        for (Word i = 0, count = in.integer(); i < count && !in.failed(); ++i) {
            auto& list = wareLists.emplace_back();
            for (Word j = 0, size = in.integer(); j < size && !in.failed(); ++j) {
                list.push_back(typeCode(in.string(), report));
            }
        }
    });
}

// SA_LoadTypeDefinitions, missing Components file. Linux 0x080e9780 | Windows 0x0043e710
void ObjectDatabase::writeComponents(std::ostream& destination) const {
    EgoWriter out(destination, false, true);
    out.text("// Autogenerated Components File\r\n");
    out.text("// - delete this file and run game to regenerate from body/cut data\r\n");
    for (std::size_t kind = 0; kind < components.size(); ++kind) {
        const auto& groups = components[kind];
        if (groups.empty()) {
            continue;
        }
        out.namedInteger(static_cast<Word>(kind), kComponentKinds);
        out.integer(static_cast<Word>(groups.size()));
        out.text("\r\n");
        for (auto& group : groups) {
            out.string(group.body.name);
            out.shortInteger(static_cast<std::int16_t>(group.components.size()));
            out.text("\r\n");
            for (auto& component : group.components) {
                out.dwordFlags(component.flags, kComponentFlags);
                for (auto axis : component.position) {
                    out.fixed(axis);
                }
                if (kind != 2) {
                    for (auto axis : component.direction) {
                        out.fixed(axis);
                    }
                }
                out.text("\r\n");
            }
        }
        out.text("\r\n");
    }
}

} // namespace x3fl::types
