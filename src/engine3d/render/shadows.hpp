#pragma once
#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/scene_jobs.hpp"

namespace x3fl::engine3d {

struct ShadowVolume {
    Vec3 lightDirection{};
    Word lightRange{};
    std::vector<std::array<Word, 3>> caps;
    std::vector<std::array<Word, 2>> silhouette;
};

struct ShadowFace {
    std::array<Word, 3> vertices{};

    struct Edge {
        Word face{};
        Word edgePlusOne{};
    };

    std::array<Edge, 3> edges{};
    Vec3 normal{};
    bool facing{};
};

struct ShadowMesh {
    Vec3 lightDirection{};
    Word lightRange{};
    Word facingFaces{};
    Word silhouetteEdges{};
    std::vector<ShadowFace> faces;
};

// The Linux image retains both CPU builders. Neither retail frame loop submits their geometry.
bool createInstanceShadow(std::optional<ShadowVolume>& cache, BodyStore& bodies,
                          const SceneInstance& instance, const SceneInstance& light, Word& rebuilt);
bool createInstanceShadow2(std::optional<ShadowMesh>& cache, BodyStore& bodies, const SceneInstance& instance,
                           const SceneInstance& light, Word& rebuilt);

} // namespace x3fl::engine3d
