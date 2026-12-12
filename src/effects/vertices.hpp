#pragma once

#include "engine3d/scene/scene_jobs.hpp"

#include <optional>

namespace x3fl {
class GameData;
}

namespace x3fl::effects {

struct VertexFilter {
    std::uint32_t flags{};
    std::uint32_t flags2{};
    std::uint32_t special{};
    bool exclude{};
    int lod{};
};

struct InstanceVertex {
    engine3d::SceneInstance* node{};
    int index{};
    int distance{};
    engine3d::Vec3 position; // root-local coordinates
};

std::optional<InstanceVertex> pickRandomVertex(GameData&, engine3d::SceneInstance&, VertexFilter);
std::optional<InstanceVertex> nearestVertex(GameData&, engine3d::SceneInstance&, VertexFilter,
                                            engine3d::Vec3 origin);
int B3D_FindDistanceToNearestBodyVertex(GameData&, engine3d::SceneInstance&, VertexFilter,
                                        engine3d::Vec3 origin);
std::vector<InstanceVertex> verticesInRange(GameData&, engine3d::SceneInstance&, VertexFilter,
                                            engine3d::Vec3 origin, int minimum, int maximum,
                                            std::size_t limit);
} // namespace x3fl::effects
