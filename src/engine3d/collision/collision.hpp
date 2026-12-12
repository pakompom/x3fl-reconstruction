#pragma once

#include "engine3d/render/render_mesh.hpp"
#include "engine3d/scene/scene_jobs.hpp"

namespace x3fl::engine3d {

class BodyStore;
using FloatTriangle = std::array<Float3, 3>;

struct BoxAxes {
    std::array<Float3, 3> axis{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Float3 rotate(Float3 p) const;
    Float3 inverseRotate(Float3 p) const;
};

struct CollisionBox {
    BoxAxes axes;
    Float3 center{};
    Float3 half{};
    Word triangle{-1};
    Word positive{-1};
    Word negative{-1};
};

struct CollisionTree {
    std::vector<CollisionBox> boxes;
};

struct CollisionContact {
    Float3 first{};
    Float3 second{};
    Word count{};
    Word boxTests{};
    Word triangleTests{};
};

struct CollisionOptions {
    bool firstContact{true};
    bool keepNearestZ{};
    bool restrictZ{};
    Word contactLimit{1};
    float range{};
    float* nearestZ{};
};

struct CollisionPlacement {
    BoxAxes axes;
    Float3 center{};
    float size{1.f};
};

struct CollisionState {
    CollisionContact contact;
    CollisionStatus collideScaled(const CollisionPlacement& left, const ModelCollision& a,
                                  const CollisionPlacement& right, const ModelCollision& b,
                                  const CollisionOptions& options = {});
};

// Separating axes 1–6 are box normals, 7–15 are edge cross products. Zero means overlap.
Word separatingBoxAxis(const BoxAxes& orientation, const Float3& center, const Float3& leftHalf,
                       const Float3& rightHalf);
bool triangleOverlap(const FloatTriangle& left, const FloatTriangle& right, Float3& normal);
void buildCollisionTree(ModelCollision& mesh);
Word distanceToLine(Vec3 start, Vec3 end, Vec3 point, Diagnostic report = nullptr);
void buildProjectileCollisionModel(BodyStore& bodies, SceneInstance& instance, Vec3 dimensions, Word offset,
                                   bool eightTriangles);
void buildSegmentedCollisionModel(BodyStore& bodies, SceneInstance& instance, Vec3 dimensions,
                                  Word segmentLength);
CollisionContact collide(const SceneInstance& first, ModelCollision& a, const SceneInstance& second,
                         ModelCollision& b, const CollisionOptions& options = {});

inline CollisionContact collide(const SceneInstance& first, ModelCollision& a, const SceneInstance& second,
                                ModelCollision& b, bool closestZ, float range = 0, float* nearest = nullptr) {
    return collide(first, a, second, b, {!closestZ, closestZ, closestZ, closestZ ? 8 : 1, range, nearest});
}

} // namespace x3fl::engine3d
