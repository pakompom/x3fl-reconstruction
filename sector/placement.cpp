#include "../game_data.hpp"
#include "object_subtypes.hpp"
#include "sector_world.hpp"

#include <algorithm>
#include <cstdlib>

namespace x3fl::sector {
using namespace engine3d;

namespace {
void place(SectorObject& object, Vec3 pos) {
    object.instancePosition = pos;
    if (object.instance) {
        object.instance->position = pos;
    }
}

Vec3 randomDirection(system::GameRandom& random) {
    auto part = [&] { return random.X_RandomBounded(10000) - 5000; };
    Vec3 p{part(), part(), part()};
    if (!p.x && !p.y && !p.z) {
        p.y = 1000;
    }
    return p;
}
}

// Linux 0x0810b190 | Windows 0x00456a00
bool SectorWorld::checkPlacement(SectorObject& object) {
    if (!object.parent || object.parent->type != MainType::Space) {
        return false;
    }
    for (;;) {
        bool repositioned = false;
        for (const auto& list : object.parent->children) {
            for (auto* obstacle : list) {
                if (obstacle == &object || !obstacle->instance || (obstacle->flags & 0x400) ||
                    obstacle->type == MainType::Camera || obstacle->type == MainType::Planet ||
                    obstacle->type == MainType::Nebula) {
                    continue;
                }
                auto diff = object.instancePosition - obstacle->instancePosition;
                int range = length(diff);
                if (obstacle->type == MainType::Special && obstacle->subtype == SS_SPECIAL_HUB_EXT) {
                    if (range <= obstacle->radius) {
                        continue;
                    }
                    // ORIGINAL_BEHAVIOR: Candidates outside the Hub are moved inside its shell before the full check restarts.
                    auto newPos = obstacle->instancePosition +
                                  normalizeTo(diff, sub(obstacle->radius, wrap(2ll * object.radius)));
                    // ORIGINAL_DEVIATION: Retail retries an unchanged projection. Treat it as blocked.
                    if (newPos.x == object.instancePosition.x && newPos.y == object.instancePosition.y &&
                        newPos.z == object.instancePosition.z) {
                        return true;
                    }
                    place(object, newPos);
                    repositioned = true;
                    break;
                }
                if (range <= fixedMul(add(obstacle->radius, object.radius), 72089)) {
                    return true;
                }
            }
            if (repositioned) {
                break;
            }
        }
        if (!repositioned) {
            return false;
        }
    }
}

// Linux 0x080fe230 | Windows 0x0044c930
bool SectorWorld::findClearPosition(SectorObject& object, const SectorObject* anchor) {
    int radii = add(object.radius, anchor ? anchor->radius : 0);
    int spread = add(radii, 100000);
    int base = anchor ? wrap(3ll * radii) : 0;
    for (int attempt = 0; attempt < 20; ++attempt) {
        Vec3 random = randomDirection(data.random);
        int r = add(base, wrap(std::int64_t(spread) * data.random.X_RandomBounded(64)) / 64);
        place(object, (anchor ? anchor->instancePosition : Vec3{}) + normalizeTo(random, r));
        spread = add(spread, spread / 2);
        if (!checkPlacement(object)) {
            return true;
        }
    }
    return false;
}

// O_FindSafePosition. Linux 0x080fe080 | Windows 0x0044c750
bool SectorWorld::findSafePosition(SectorObject& object, Vec3 desired) {
    place(object, desired);
    if (!checkPlacement(object)) {
        return true;
    }
    int spread = object.radius;
    for (int attempt = 0; attempt < 20; ++attempt) {
        Vec3 dir = randomDirection(data.random);
        int divisor = 16 * std::max({std::abs(dir.x), std::abs(dir.y), std::abs(dir.z)});
        int reach = add(spread, wrap(2ll * object.radius));
        // ORIGINAL_BEHAVIOR: Each axis gets an independent random radius.
        auto offset = [&](int axis) {
            return mulDiv(axis, wrap(std::int64_t(data.random.X_RandomBounded(16) + 1) * reach), divisor);
        };
        place(object, desired + Vec3{offset(dir.x), offset(dir.y), offset(dir.z)});
        spread = add(spread, spread);
        if (!checkPlacement(object)) {
            return true;
        }
    }
    return false;
}
} // namespace x3fl::sector
