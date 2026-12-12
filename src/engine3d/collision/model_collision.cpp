#include "collision.hpp"
#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/scene_graph.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>

namespace x3fl::engine3d {

// RAPID_BeginModel. Linux 0x0815b670 | Windows 0x00518ec0
CollisionStatus ModelCollision::beginModel() {
    const auto previous = state;
    tree.reset();
    std::vector<CollisionTriangle>().swap(triangles);
    state = State::Building;
    // ORIGINAL_BEHAVIOR: A second begin discards the previous build before reporting failure.
    return previous == State::Building ? CollisionStatus::OutOfSequence : CollisionStatus::Success;
}

// RAPID_AddTri, OBBTC_AddTriangle. Linux 0x0815b750, 0x08157b00 | Windows 0x00518f70
CollisionStatus ModelCollision::addTriangle(CollisionVertices vertices, Word id) {
    if (state == State::Processed) {
        return CollisionStatus::OutOfSequence;
    }
    try {
        if (triangles.size() == triangles.capacity()) {
            const std::size_t capacity = triangles.size() ? 2 * triangles.size() : 1;
            if (capacity > std::numeric_limits<std::uint32_t>::max() / sizeof(CollisionTriangle)) {
                return CollisionStatus::OutOfMemory;
            }
            triangles.reserve(capacity);
        }
        triangles.emplace_back(id, vertices);
    } catch (const std::bad_alloc&) {
        return CollisionStatus::OutOfMemory;
    } catch (const std::length_error&) {
        return CollisionStatus::OutOfMemory;
    }
    return CollisionStatus::Success;
}

// RAPID_EndModel, OBBTC_EndModel. Linux 0x0815b6f0, 0x081579a0 | Windows 0x0051c300
CollisionStatus ModelCollision::endModel() {
    if (triangles.empty()) {
        return CollisionStatus::EmptyModel;
    }
    try {
        buildCollisionTree(*this);
    } catch (const std::bad_alloc&) {
        return CollisionStatus::OutOfMemory;
    } catch (const std::length_error&) {
        return CollisionStatus::OutOfMemory;
    }
    return CollisionStatus::Success;
}

// Linux 0x08078080 | Windows 0x00498040
void SceneGraph::makeCollisionBox(SceneInstance& node, Word requestedLod) {
    auto* body = bodies_.load(node.bodyId);
    if (!body || body->meshes.empty() || node.bodyId < 0 ||
        (node.flags & InstanceFlag::DisableMeshCollision)) {
        return;
    }
    auto& catalog = bodies_.catalog();
    Word definition = catalog.collisionBody(node.bodyId);
    if (definition == -1) {
        return;
    }
    Word requested = definition < 0 ? requestedLod : definition & 255;
    if (requested < 0) {
        return;
    }
    Word lod = std::min(requested, static_cast<Word>(body->meshes.size() - 1));
    body->collisionLod = lod;
    if (!body->collision) {
        const auto& mesh = body->meshes[lod];
        bool includeTransparent = (definition >= 0 && (definition & 0x100)) ||
                                  (mesh.flags & ModelMesh::CollideWithTransparentFaces);
        auto eligible = [&](const MeshPart& part, const FaceGroup& group) {
            return includeTransparent || (!(part.flags & 0xa0) && !group.transparent);
        };
        bool hasSurface = includeTransparent;
        for (auto& part : mesh.parts) {
            for (auto& group : part.groups) {
                if (eligible(part, group) && !group.faces.empty()) {
                    hasSurface = true;
                }
            }
        }
        if (!hasSurface) {
            if (!catalog.setCollisionBody(node.bodyId, -1)) {
                node.flags |= InstanceFlag::DisableMeshCollision;
            }
            return;
        }
        auto& collision = body->collision.emplace();
        collision.beginModel();
        Word triangleId = 0;
        for (auto& part : mesh.parts) {
            for (auto& group : part.groups) {
                if (eligible(part, group)) {
                    for (auto& face : group.faces) {
                        CollisionVertices triangle;
                        for (int k = 0; k < 3; ++k) {
                            const auto& p = mesh.vertices[face.vertices[k]].position;
                            // RAPID uses Y,X,Z coordinates. Division by 16384 is exact in float.
                            triangle[k] = {p[1] / 16384.0f, p[0] / 16384.0f, p[2] / 16384.0f};
                        }
                        collision.addTriangle(triangle, triangleId++);
                    }
                }
            }
        }
        collision.endModel();
    }
    // ORIGINAL_BEHAVIOR: The model is built once per body. Subsequent callers can change its
    // recorded LOD and retain their unclamped requested index without rebuilding the triangles.
    node.flags |= InstanceFlag::CollisionBox;
    node.collisionMesh = requested;
}

// I3D_BuildEightTriangleCollisionModel / I3D_BuildTwoTriangleCollisionModel.
// Linux 0x080784c0, 0x08078750 | Windows 0x00498420, 0x00498660
void buildProjectileCollisionModel(BodyStore& bodies, SceneInstance& instance, Vec3 dimensions, Word offset,
                                   bool eightTriangles) {
    auto* body = bodies.load(instance.bodyId);
    if (!body) {
        return;
    }
    // ORIGINAL_BEHAVIOR: Each body shares the geometry selected by the first instance that requests it.
    if (!body->collision) {
        const float x = static_cast<float>(dimensions.y) / kFixedOne;
        const float y = static_cast<float>(dimensions.x) / kFixedOne;
        const float front = static_cast<float>(dimensions.z) / kFixedOne;
        const float back = -static_cast<float>(offset > 0 ? offset : dimensions.z) / kFixedOne;
        auto& model = body->collision.emplace();
        model.beginModel();
        if (eightTriangles) {
            CollisionVertex vertical{0, y, 0};
            CollisionVertex horizontal{x, 0, 0};
            Word id = 0;
            for (float z : {back, front}) {
                CollisionVertex tip{0, 0, z};
                model.addTriangle({vertical, horizontal, tip}, id++);
                vertical[1] = -vertical[1];
                model.addTriangle({vertical, tip, horizontal}, id++);
                horizontal[0] = -horizontal[0];
                model.addTriangle({vertical, horizontal, tip}, id++);
                vertical[1] = -vertical[1];
                model.addTriangle({vertical, tip, horizontal}, id++);
            }
        } else {
            model.addTriangle({CollisionVertex{0, y, back}, {0, -y, back}, {0, 0, front}}, 0);
            model.addTriangle({CollisionVertex{x, 0, front}, {-x, 0, front}, {0, 0, back}}, 1);
        }
        model.endModel();
    }
    instance.flags |= InstanceFlag::CollisionBox;
}

// I3D_BuildSegmentedCollisionModel. Linux 0x08078910 | Windows not emitted
void buildSegmentedCollisionModel(BodyStore& bodies, SceneInstance& instance, Vec3 dimensions,
                                  Word segmentLength) {
    auto* body = bodies.load(instance.bodyId);
    if (!body) {
        return;
    }
    if (!body->collision) {
        auto& model = body->collision.emplace();
        model.beginModel();
        const float x = static_cast<float>(dimensions.y) / kFixedOne;
        const float y = static_cast<float>(dimensions.x) / kFixedOne;
        const float front = static_cast<float>(dimensions.z) / kFixedOne;
        // ORIGINAL_BUG: The fallback takes three times the fixed-point input as a float.
        // Positive explicit segment lengths are converted to model coordinates first.
        const float step = segmentLength > 0 ? static_cast<float>(segmentLength) / kFixedOne
                                             : static_cast<float>(wrap(3LL * dimensions.z));
        float start = -front;
        float sideX = x;
        float sideY = y;
        Word id = 0;
        for (;;) {
            const float end = std::min(front, start + step);
            if (end != front && !(end > start)) {
                return; // The original would keep adding the same strip.
            }
            CollisionVertex a{sideX, y, start};
            CollisionVertex b{sideX, -y, start};
            CollisionVertex c{-sideX, y, end};
            CollisionVertex d{-sideX, -y, end};
            model.addTriangle({a, b, c}, id++);
            model.addTriangle({b, d, c}, id++);

            CollisionVertex e{x, sideY, start};
            CollisionVertex f{-x, -sideY, start};
            CollisionVertex g{x, -sideY, end};
            CollisionVertex h{-x, sideY, end};
            model.addTriangle({e, f, g}, id++);
            model.addTriangle({f, h, g}, id++);
            if (end == front) {
                break;
            }
            start = end;
            sideX = -sideX;
            sideY = -sideY;
        }
        model.endModel();
    }
    instance.flags |= InstanceFlag::CollisionBox;
}
} // namespace x3fl::engine3d
