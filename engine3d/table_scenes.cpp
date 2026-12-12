#include "table_scenes.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
constexpr std::size_t kAnimated = 0;
constexpr std::size_t kDock = 1;
constexpr std::size_t kGun = 3;
constexpr std::size_t kLaserComponent = 0;
constexpr std::size_t kCockpitComponent = 1;
constexpr std::array<std::size_t, 5> kDefaultState{0, 0, 3, 0, 0};

types::Body numericBody(Word id) {
    return {{}, id};
}
}

// Adaptation of the resource and object-table globals shared by B3DB, J3D and SA.
TableScenes::TableScenes(const vfs::AssetStore& assets, ResourceCatalog& catalog,
                         const types::ObjectDatabase& types, int language)
    : assets_(assets), catalog_(catalog), types_(types), language_(language) {}

Word TableScenes::bodyId(std::string_view name) {
    return catalog_.bodyId(name);
}

Word TableScenes::cutId(std::string_view name) {
    return catalog_.cutId(name);
}

Word TableScenes::resolveBody(std::string_view name) {
    return bodyId(name);
}

Word TableScenes::resolveCut(std::string_view name) {
    return cutId(name);
}

Word TableScenes::idOf(const types::Body& body) {
    return body.id ? *body.id : bodyId(body.name);
}

Word TableScenes::idOf(const types::Cut& cut) {
    return cut.id ? *cut.id : cutId(cut.name);
}

// J3D_FreeAllCuts. Linux 0x08091600 | Windows 0x004af6b0
void TableScenes::freeAllCuts() {
    while (!cuts_.empty()) {
        freeCut(cuts_.begin()->first);
    }
}

void TableScenes::clear() {
    freeAllCuts();
    embedded_.clear();
    ports_.clear();
}

const EmbeddedBody* TableScenes::embeddedBody(Word id) const {
    auto it = embedded_.find(id);
    return it == embedded_.end() ? nullptr : &it->second;
}

bool TableScenes::bodyExists(Word id) const {
    return meshBackend ? meshBackend->bodyExists(id) : embedded_.contains(id);
}

bool TableScenes::loadEmbeddedBody(Word id, std::span<const std::uint8_t> bytes, bool binary,
                                   std::string_view name) {
    if (meshBackend) {
        return meshBackend->loadEmbeddedBody(id, bytes, binary, name);
    }
    embedded_[id] = {{bytes.begin(), bytes.end()}, std::string(name), binary};
    return true;
}

// J3D_FreeCut. Linux 0x08091340 | Windows 0x004af3c0
void TableScenes::releaseEmbeddedBody(Word id) {
    if (meshBackend) {
        meshBackend->releaseEmbeddedBody(id);
    } else {
        embedded_.erase(id);
    }
}

void TableScenes::freeCut(Word id) {
    auto cut = cuts_.extract(id);
    if (cut.empty()) {
        return;
    }
    for (const auto& path : cut.mapped().paths) {
        if (path.bodyOrCutId > 99999) {
            releaseEmbeddedBody(path.bodyOrCutId);
        }
    }
    // The game stores cut IDs in jobs and takes and resolves them again each frame.
    // Keep the address of that ID valid across unload and reload for their C++ references.
    cut.mapped() = {};
    cut.mapped().id = id;
    cut.mapped().unloaded = true;
    unloadedCuts_.insert(std::move(cut));
}

// Linux 0x08091670 | Windows 0x004af710 (J3D_FindCut)
Cut* TableScenes::findLoadedCut(Word id) {
    return const_cast<Cut*>(static_cast<const TableScenes&>(*this).findLoadedCut(id));
}

const Cut* TableScenes::findLoadedCut(Word id) const {
    auto it = cuts_.find(id);
    return it == cuts_.end() ? nullptr : &it->second;
}

// Linux 0x08090c80 | Windows 0x004af000
Cut* TableScenes::loadCut(Word id) {
    if (auto* cached = findLoadedCut(id)) {
        return cached;
    }
    if (catalog_.cutLoadFailure(id)) {
        catalog_.setCutLoadFailure(id, 1);
        return nullptr;
    }
    auto filename = catalog_.cutFilename(id, true);
    // ORIGINAL_DEVIATION: Both executables use the incomplete "cut\\%05" format for an out-of-catalog
    // fallback. Reject that case here; normal B3D_GetCutFilename paths still have five digits.
    if (filename.empty()) {
        catalog_.setCutLoadFailure(id, 1);
        return nullptr;
    }
    std::string stem = "objects\\" + filename;
    auto bytes = assets_.readPreferred(stem, "pbb bob pbd bod", language_);
    if (bytes) {
        bool binary = bytes->size() >= 3 && std::equal(bytes->begin(), bytes->begin() + 3, "CUT");
        // ORIGINAL_BEHAVIOR: Resource tracking records the packed suffix even for a loose BOD/BOB.
        if (trackCutPath && id) {
            trackCutPath(id, stem + (binary ? ".pbb" : ".pbd"));
        }
        auto scene = binary ? readBinaryCut(*bytes, id, *this, report, &keys_)
                            : readTextCut(types::terminateUnpackedText(*bytes), id, *this, report, &keys_);
        if (scene) {
            auto unloaded = unloadedCuts_.extract(id);
            if (!unloaded.empty()) {
                cuts_.insert(std::move(unloaded));
            }
            auto entry = cuts_.insert_or_assign(id, std::move(*scene)).first;
            if (updateMovies) {
                updateMovies();
            }
            return &entry->second;
        }
    }
    catalog_.setCutLoadFailure(id, 1);
    return nullptr;
}

const Cut* TableScenes::loadAnimation(const types::Cut& cut) {
    return loadCut(idOf(cut));
}

// Linux 0x080f1af0 | Windows 0x004440b0
const DockPortDefinitions* TableScenes::dockPorts(types::MainType type, Word subtype) const {
    auto found = ports_.find({type, subtype});
    return found == ports_.end() ? nullptr : &found->second;
}

// Linux 0x080f4ad0 | Windows 0x004463f0 (definition-building mode)
void TableScenes::buildDockPorts(types::MainType type, Word subtype, const types::Cut& scene) {
    auto& ports = ports_[{type, subtype}];
    Word id = idOf(scene);
    if (id == 0 || id == -1) {
        return;
    }
    auto* cut = loadCut(id);
    if (!cut) {
        return;
    }
    // ORIGINAL_BUG: Calling the original twice on a populated definition list appends ports,
    // but resets its aggregate flags. A fresh object database owns fresh lists.
    ports.combinedFlags = 0;
    if (buildDefinitionScene) {
        buildDefinitionScene(*cut, ports);
        return;
    }
    std::vector<Word> ancestry{id};
    for (const auto& path : cut->paths) {
        if (!collectPort(path, ports, ancestry)) {
            continue;
        }
        if (consumeRandom && (path.constraints.size() > 1 || path.position.size() > 1 ||
                              path.roll.size() > 1 || path.rotation.size() > 1 || path.target.size() > 1)) {
            Word end = lastKeyTime(path);
            if (end > 2) {
                consumeRandom(end - 1);
            }
        }
    }
}

// Linux 0x080f5000, 0x080f4520 | Windows 0x00446780, 0x00445f80
bool TableScenes::collectPort(const MotionPath& path, DockPortDefinitions& ports,
                              std::vector<Word>& ancestry) {
    Word body = path.bodyOrCutId;
    if (body == -1 || body == -2 || (body >= 1000 && body < 2000)) {
        return false;
    }
    for (const auto& ignored : types_.specialBodies[8]) {
        if (idOf(ignored) == body) {
            return false;
        }
    }

    for (std::size_t kind = 0; kind < types_.dummies.size(); ++kind) {
        const auto& group = types_.dummies[kind];
        auto it = std::find_if(group.begin(), group.end(),
                               [&](const auto& dummy) { return idOf(dummy.body) == body; });
        if (it == group.end()) {
            continue;
        }
        const auto& dummy = *it;
        Word state = dummy.stateCount > 0 ? idOf(dummy.states[kDefaultState[kind]]) : 0;
        Cut* child = state ? loadCut(state) : nullptr;
        // A named state that fails to load takes the plain-body exit, including docking dummies.
        if (state && !child) {
            return true;
        }
        if (kind == kAnimated && (dummy.flags & 0xffff)) {
            ports.animatedDummies.push_back(static_cast<std::size_t>(it - group.begin()));
            ports.combinedFlags |= dummy.flags;
        } else if (child) {
            // The native walk only excludes the current dummy's own body. Also terminate
            // malformed indirect cycles rather than exhausting the host stack.
            if (std::find(ancestry.begin(), ancestry.end(), state) != ancestry.end()) {
                return true;
            }
            ancestry.push_back(state);
            const Word skip = kind == kDock ? 0 : body;
            for (const auto& nested : child->paths) {
                if (nested.bodyOrCutId != skip) {
                    collectPort(nested, ports, ancestry);
                } else if (kind == kGun && !nested.position.empty()) {
                    auto p = nested.position.front().position;
                    setCutPosition(*child, {sub(0, p.x), sub(0, p.y), sub(0, p.z)});
                }
            }
            ancestry.pop_back();
        }
        break; // SA_IsDummyBody prefers the first matching kind, then the first entry.
    }
    return true;
}

// Linux 0x080e7ff0 | Windows 0x0043df30
const types::BodyComponents* TableScenes::components(Word body, std::size_t kind) {
    const auto& sets = types_.components[kind];
    auto found =
        std::find_if(sets.begin(), sets.end(), [&](const auto& set) { return idOf(set.body) == body; });
    return found == sets.end() ? nullptr : &*found;
}

// Linux 0x080e9780 | Windows 0x0043e710 (odd-version TShips component search)
void TableScenes::deriveShipCockpitsAndGuns(types::Ship& ship, const types::Body& mainBody) {
    ship.cockpits.clear();
    ship.turrets.clear();
    ship.maxLasers = 0;
    Word root = idOf(mainBody);
    if (root < 0) {
        return;
    }
    Word sceneId = idOf(ship.scene);
    if (sceneId <= 0) {
        auto lasers = components(root, kLaserComponent);
        auto cockpit = components(root, kCockpitComponent);
        bool hasCockpit = cockpit && !cockpit->components.empty();
        Word count = lasers ? static_cast<Word>(lasers->components.size()) : 0;
        if (!count && !hasCockpit) {
            return;
        }
        ship.maxLasers = count;
        auto& turret = ship.turrets.emplace_back();
        turret.index = 1;
        turret.firstLaserPosition = 1;
        turret.laserClassMask = ship.laserClassMask;
        turret.laserCount = count;
        turret.guns.push_back({1, count, numericBody(count > 0 ? root : 0), 0, numericBody(-1), -1});
        if (hasCockpit) {
            ship.cockpits.push_back({1, count > 0 ? 0 : -1, numericBody(root), 0, -1, 0});
        }
        return;
    }

    auto scene = loadCut(sceneId);
    if (!scene) {
        return;
    }
    Word nextLaser = 1;
    for (Word station = 1;; ++station) {
        bool found = false;
        types::Turret* turret = nullptr;
        if (station >= 2 && station <= 7) {
            auto type = ship.cockpitTypesAndText[station - 2].first;
            auto def = types_.find(types::MainType::Cockpit, type);
            auto cockpit = def ? std::get_if<types::Cockpit>(&def->data) : nullptr;
            if (!cockpit || !cockpit->laserClassMask) {
                break;
            }
        }
        auto addGuns = [&](Word parentBody, Word parentPath, Word childBody, Word childPath,
                           const types::BodyComponents* set) {
            if (!set) {
                return;
            }
            Word count = static_cast<Word>(set->components.size());
            if (!count) {
                return;
            }
            if (!turret) {
                turret = &ship.turrets.emplace_back();
                turret->index = station;
                turret->firstLaserPosition = nextLaser;
            }
            found = true;
            turret->guns.push_back(
                {nextLaser, count, numericBody(parentBody), parentPath, numericBody(childBody), childPath});
            turret->laserCount = add(turret->laserCount, count);
            ship.maxLasers = add(ship.maxLasers, count);
            nextLaser = add(nextLaser, count);
        };
        for (std::size_t pathIndex = 0; pathIndex < scene->paths.size(); ++pathIndex) {
            const auto& path = scene->paths[pathIndex];
            Word body = path.bodyOrCutId;
            if (body < 0 || std::max<Word>(1, path.cockpit) != station) {
                continue;
            }
            Word index = static_cast<Word>(pathIndex);
            if (auto set = components(body, kCockpitComponent); set && !set->components.empty()) {
                found = true;
                ship.cockpits.push_back({station, -1, numericBody(body), index, 0, 0});
            }
            addGuns(body, index, -1, -1, components(body, kLaserComponent));
            // Unlike SA_IsDummyBody this search visits every gun dummy with the same body.
            for (auto& dummy : types_.dummies[kGun]) {
                if (idOf(dummy.body) != body) {
                    continue;
                }
                auto child = loadCut(idOf(dummy.states[0]));
                if (!child) {
                    continue;
                }
                for (std::size_t i = 0; i < child->paths.size(); ++i) {
                    Word part = child->paths[i].bodyOrCutId;
                    if (part >= 0) {
                        addGuns(body, index, part, static_cast<Word>(i), components(part, kLaserComponent));
                    }
                }
            }
        }
        if (station == 1 && !ship.maxLasers && !ship.cockpits.empty()) {
            // ORIGINAL_BEHAVIOR: An unarmed cockpit produces a turret carrying a single zero-count gun.
            auto& empty = ship.turrets.emplace_back();
            empty.index = 1;
            empty.firstLaserPosition = nextLaser;
            empty.guns.push_back({nextLaser, 0, numericBody(0), 0, numericBody(-1), -1});
        }
        // ORIGINAL_BEHAVIOR: Later numbered cockpits disappear after the first empty group.
        if (!found) {
            break;
        }
    }
    for (auto& cockpit : ship.cockpits) {
        auto match = std::find_if(ship.turrets.begin(), ship.turrets.end(),
                                  [&](const auto& entry) { return cockpit.index == entry.index; });
        if (match != ship.turrets.end()) {
            cockpit.turretIndex = static_cast<Word>(match - ship.turrets.begin());
        }
    }
    freeCut(sceneId);
}

} // namespace x3fl::engine3d
