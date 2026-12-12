#include "galaxy_map.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace x3fl::presentation {
namespace {
using namespace engine3d;
using Coord = sector::SectorCoord;
constexpr int kGalaxyCut = 749;
constexpr int kWidth = sector::GalaxyRoutes::kWidth;
constexpr int kHeight = sector::GalaxyRoutes::kHeight;

bool valid(Coord c) {
    return c.x >= 0 && c.x < kWidth && c.y >= 0 && c.y < kHeight;
}

Word sectorPathName(Coord c) {
    return 100 * (c.x + 1) + c.y + 1;
}

// J3D_FindPathByBodyOrCutId searches from the end so duplicate IDs select the last path.
int findPath(const Cut& cut, Word body) {
    for (std::size_t n = cut.paths.size(); n; --n) {
        if (cut.paths[n - 1].bodyOrCutId == body) {
            return static_cast<int>(n - 1);
        }
    }
    return -1;
}

const engine3d::Vec3* firstPosition(const Cut& cut, Word name) {
    const int path = findPath(cut, name);
    if (path < 0 || cut.paths[path].position.empty()) {
        return nullptr;
    }
    return &cut.paths[path].position.front().position;
}

struct Projection {
    Word halfWidth;
    Word halfHeight;
    Word aspectX;
    Word aspectY;

    explicit Projection(const GalaxyMapCamera& c)
        : halfWidth(fixedMul(sub(c.viewportRight, c.viewportLeft), c.screenWidth) / 2),
          halfHeight(fixedMul(sub(c.viewportBottom, c.viewportTop), c.screenHeight) / 2),
          aspectX(c.aspectX ? c.aspectX : c.videoScaleX), aspectY(c.aspectY ? c.aspectY : c.videoScaleY) {}

    Word x(Word value, Word depth) const {
        return fixedDiv(mulDiv(halfWidth, value, depth), aspectX);
    }

    Word y(Word value, Word depth) const {
        return fixedDiv(mulDiv(halfHeight, value, depth), aspectY);
    }
};

bool inView(engine3d::Vec3 offset) {
    return offset.z > std::abs(std::int64_t(offset.x)) && offset.z > std::abs(std::int64_t(offset.y));
}

Word interpolate(Word from, Word to, Word t) {
    return add(add(from, to) / 2, mulDiv(sub(to, from), t - 32768, 65536));
}
} // namespace

// ID_BuildGalaxyMap. Linux 0x08137070 | Windows 0x0041fa30
InstanceRef GalaxyMap::addMarker(SceneRef scene, Word body, Word path) {
    if (path < 0) {
        return {};
    }
    const auto marker = instances_.allocateInstance(false);
    if (marker.id) {
        instances_.addFlags2(marker, 0x400);
        instances_.setBody(marker, body);
        // ORIGINAL_BEHAVIOR: Both builds format a readable sector/connection name, then clear the instance name.
        instances_.clearName(marker);
        instances_.startPath(marker, kGalaxyCut, path);
        instances_.addToScene(marker, scene);
    }
    return marker;
}

// ID_BuildGalaxyMap. Linux 0x08137070 | Windows 0x0041fa30
void GalaxyMap::populate(SceneRef scene, const engine3d::Cut& cut, Word sectorBody) {
    for (int x = 0; x < kWidth; ++x) {
        for (int y = 0; y < kHeight; ++y) {
            const Coord here{x, y};
            if (!story_.sectorState(here)) {
                continue;
            }
            auto& image = sectors_[x][y];
            Word sectorPath = sectorPathName(here);
            image.body = addMarker(scene, sectorBody, findPath(cut, sectorPath));
            // ORIGINAL_BEHAVIOR: Routes can have six exits, but the map only draws the first four.
            for (int gate = 0; gate < 4; ++gate) {
                Coord destination{};
                int arrivalGate;
                if (story_.gateVisible(here, gate) &&
                    routes_.getGateDestination(here, gate, destination, arrivalGate)) {
                    image.gates[gate] = addMarker(
                        scene, 551, findPath(cut, sectorPath * 10000 + sectorPathName(destination)));
                }
            }
        }
    }
    initialized_ = true;
}

// ID_BuildGalaxyMap. Linux 0x08137070 | Windows TC 0x41fae0, AP 0x41e350, FL 0x41fa30
bool GalaxyMap::build(SceneRef scene, GalaxyMapCamera& camera, std::variant<engine3d::Vec3, Coord> start,
                      Coord target, Word transition, Word distance) {
    const auto* from = std::get_if<Coord>(&start);
    const int shapeCount = from ? 6 : 7;
    std::array<Word, 7> shapes{};
    for (int i = 0; i < shapeCount; ++i) {
        shapes[i] = scenes_.bodyId("effects/menugfx/galaxy_map_sector_" + std::to_string(i));
    }
    const auto* cut = scenes_.loadCut(kGalaxyCut);
    if (!cut) {
        return false;
    }
    if (!initialized_) {
        populate(scene, *cut, shapes[0]);
    }
    if (valid(target) && sectors_[target.x][target.y].body.id &&
        (!from || (valid(*from) && sectors_[from->x][from->y].body.id))) {
        auto to = instances_.position(sectors_[target.x][target.y].body);
        if (from) {
            // TC resolves both endpoints after populating the map and rounds the scaled delta.
            auto origin = instances_.position(sectors_[from->x][from->y].body);
            camera.position = origin + engine3d::scale(to - origin, transition);
            camera.position.z = engine3d::sub(camera.position.z, distance);
            instances_.setRotation(camera.instance, {});
        } else {
            auto origin = std::get<engine3d::Vec3>(start);
            to.z = engine3d::sub(to.z, distance);
            if (transition <= 0) {
                camera.position = origin;
            } else if (transition >= 65536) {
                camera.position = to;
            } else {
                camera.position = {interpolate(origin.x, to.x, transition),
                                   interpolate(origin.y, to.y, transition),
                                   interpolate(origin.z, to.z, transition)};
            }
        }
        // ORIGINAL_BEHAVIOR: GetMapSectorState can query the new position during the label pass.
        instances_.setPosition(camera.instance, {camera.position.x, camera.position.y, camera.position.z});
    }
    Projection project(camera);
    const auto negativeRoll = static_cast<std::uint16_t>(0u - static_cast<unsigned>(camera.accumulatedRoll));
    const double angle = from ? 0.0 : negativeRoll * (2 * std::numbers::pi / 65536);
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    for (int x = 0; x < kWidth; ++x) {
        for (int y = 0; y < kHeight; ++y) {
            Coord here{x, y};
            const auto marker = sectors_[x][y].body;
            if (!marker.id) {
                continue;
            }
            Word state = story_.sectorState(here);
            if (state >= 1 && state <= shapeCount) {
                instances_.setBody(marker, shapes[state - 1]);
            }
            const auto* label = firstPosition(*cut, sectorPathName(here) + 10000);
            const auto offset = (label ? *label : instances_.position(marker)) - camera.position;
            if (!inView(offset)) {
                continue;
            }
            Word dx = project.x(offset.x, offset.z);
            Word dy = engine3d::sub(project.y(instances_.size(marker), offset.z) / -2,
                                    project.y(offset.y, offset.z));
            story_.writeSectorName(here, engine3d::truncateToWord(c * dx - s * dy),
                                   engine3d::truncateToWord(s * dx + c * dy));
        }
    }
    return true;
}

// ID_BuildGalaxyMapAtOrigin. Linux 0x08136fc0 | Windows 0x0041f9b0
bool GalaxyMap::buildFromSector(SceneRef scene, GalaxyMapCamera& camera, Coord from, Coord target,
                                Word transition, Word distance) {
    auto origin = camera.position;
    if (valid(from) && sectors_[from.x][from.y].body.id) {
        origin = instances_.position(sectors_[from.x][from.y].body);
        origin.z = engine3d::sub(origin.z, distance);
    }
    return build(scene, camera, origin, target, transition, distance);
}

// ID_GalaxyMapFindSector. Linux 0x08136d50 | Windows 0x0041f6b0
bool GalaxyMap::findSector(const GalaxyMapCamera& camera, Word screenX, Word screenY, Coord& found) const {
    found = {};
    if (!initialized_) {
        return false;
    }
    Projection project(camera);
    for (int x = 0; x < kWidth; ++x) {
        for (int y = 0; y < kHeight; ++y) {
            const auto marker = sectors_[x][y].body;
            if (!marker.id) {
                continue;
            }
            const auto offset = instances_.position(marker) - camera.position;
            if (!inView(offset)) {
                continue;
            }
            Word size = instances_.size(marker);
            Word dx = project.x(offset.x, offset.z);
            Word dy = engine3d::sub(0, project.y(offset.y, offset.z));
            Word rx = project.x(size, offset.z);
            Word ry = project.y(size, offset.z);
            // ORIGINAL_BUG: Labels rotate with camera roll. The unrotated hit boxes select the first matching sector.
            if (screenX >= engine3d::sub(dx, rx) && screenX < engine3d::add(dx, rx) &&
                screenY >= engine3d::sub(dy, ry) && screenY < engine3d::add(dy, ry)) {
                found = {x, y};
                return true;
            }
        }
    }
    return false;
}

// ID_GetGalaxyMapNextSector. Linux 0x08137c10 | Windows 0x00420260
bool GalaxyMap::nextSector(Coord from, MapDirection direction, bool revealAll, Coord& found) {
    const auto* cut = scenes_.loadCut(kGalaxyCut);
    if (!cut) {
        return false;
    }
    const auto* origin = firstPosition(*cut, sectorPathName(from));
    if (!origin) {
        return false;
    }
    Word best = std::numeric_limits<Word>::max();
    for (int x = 0; x < kWidth; ++x) {
        for (int y = 0; y < kHeight; ++y) {
            Coord here{x, y};
            if (!revealAll && !story_.sectorVisible(here)) {
                continue;
            }
            bool vertical = direction == MapDirection::Up || direction == MapDirection::Down;
            // ORIGINAL_BEHAVIOR: The grid excludes the current row or column even when
            // the CUT places another sector in that row or column ahead of the cursor.
            if (vertical ? from.y == y : from.x == x) {
                continue;
            }
            const auto* p = firstPosition(*cut, sectorPathName(here));
            if (!p) {
                continue;
            }
            switch (direction) {
            case MapDirection::Up:
                if (p->y <= origin->y) {
                    continue;
                }
                break;
            case MapDirection::Down:
                if (p->y >= origin->y) {
                    continue;
                }
                break;
            case MapDirection::Left:
                if (p->x >= origin->x) {
                    continue;
                }
                break;
            case MapDirection::Right:
                if (p->x <= origin->x) {
                    continue;
                }
                break;
            default:
                continue;
            }
            const auto delta = *p - *origin;
            Word dx = engine3d::fixedMul(delta.x, delta.x);
            Word dy = engine3d::fixedMul(delta.y, delta.y);
            Word cost =
                engine3d::add(vertical ? engine3d::add(dx, dx) : dx, vertical ? dy : engine3d::add(dy, dy));
            if (cost < best) {
                best = cost;
                found = here;
            }
        }
    }
    return best < std::numeric_limits<Word>::max();
}

// ID_ClearGalaxyMap. Linux 0x08137b40 | Windows 0x004201d0
void GalaxyMap::clear() {
    if (!initialized_) {
        return;
    }
    for (auto& column : sectors_) {
        for (auto& image : column) {
            if (image.body.id) {
                instances_.freeInstance(image.body);
            }
            for (auto gate : image.gates) {
                if (gate.id) {
                    instances_.freeInstance(gate);
                }
            }
            image = {};
        }
    }
    initialized_ = false;
}
} // namespace x3fl::presentation
