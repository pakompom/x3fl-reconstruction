#include "vertices.hpp"

#include "../game/data.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::effects {
using namespace engine3d;

namespace {
bool eligible(const SceneInstance& instance, VertexFilter filter, bool any) {
    if (instance.bodyId <= 0) {
        return false;
    }
    auto match = [&](unsigned bits, unsigned mask) {
        if (filter.exclude) {
            return !(bits & mask);
        }
        return any ? (!mask || (bits & mask)) : ((bits & mask) == mask);
    };
    return match(instance.flags, filter.flags) && match(instance.flags2, filter.flags2) &&
           match(instance.cockpit, filter.special);
}

template <class Visitor> bool visitTree(SceneInstance& node, Visitor& visit) {
    if (!visit(node)) {
        return false;
    }
    for (auto* child : node.children) {
        if (!visitTree(*child, visit)) {
            return false;
        }
    }
    return true;
}

const ModelMesh* meshAt(GameData& data, SceneInstance& instance, int lod) {
    auto* body = data.bodies.load(instance.bodyId);
    if (!body || body->meshes.empty() || lod < 0) {
        return nullptr;
    }
    return &body->meshes[std::min(std::size_t(lod), body->meshes.size() - 1)];
}

Vec3 fromLocal(Vec3 p, const SceneInstance& source, const SceneInstance& destination) {
    if (&source == &destination) {
        return p;
    }
    return transformByRows(transformByColumns(p, source.worldRotation) + source.worldPosition -
                               destination.worldPosition,
                           destination.worldRotation);
}

template <class Visitor>
void walkVertices(GameData& data, SceneInstance& root, VertexFilter filter, Vec3 origin, Visitor visitor) {
    auto visit = [&](SceneInstance& instance) {
        if (!eligible(instance, filter, false)) {
            return true;
        }
        const auto* mesh = meshAt(data, instance, filter.lod);
        if (!mesh) {
            return true;
        }
        Vec3 nodeOrigin = fromLocal(origin, root, instance);
        for (std::size_t i = 0; i < mesh->vertices.size(); ++i) {
            Vec3 p = scale(unpack(mesh->vertices[i].position), instance.size);
            Vec3 d = p - nodeOrigin;
            // ORIGINAL_BEHAVIOR: Coordinates lose precision at the int-to-float conversion, but
            // competing vertices are ranked using double-precision products and sums.
            const double dx = static_cast<float>(d.x);
            const double dy = static_cast<float>(d.y);
            const double dz = static_cast<float>(d.z);
            double square = dx * dx + dy * dy + dz * dz;
            if (!visitor(square, instance, static_cast<int>(i), p)) {
                return false;
            }
        }
        return true;
    };
    visitTree(root, visit);
}
}

// Linux 0x08078f40 | Windows 0x00498ca0
std::optional<InstanceVertex> pickRandomVertex(GameData& data, SceneInstance& root, VertexFilter filter) {
    int weight = 0;
    int totalSize = root.totalSize < 0 ? data.graph.totalSize(root) : root.totalSize;
    std::vector<std::pair<int, SceneInstance*>> choices;
    auto visit = [&](SceneInstance& node) {
        if (eligible(node, filter, true)) {
            weight = add(weight, totalSize ? std::max(1, mulDiv(100, node.size, totalSize)) : 1);
            choices.emplace_back(weight, &node);
        }
        return true;
    };
    visitTree(root, visit);
    if (weight <= 0) {
        return {};
    }
    int draw = data.random.X_LongRandom(weight);
    auto choice = std::ranges::find_if(choices, [&](auto& entry) { return entry.first > draw; });
    if (choice == choices.end()) {
        return {};
    }
    auto& node = *choice->second;
    auto* mesh = meshAt(data, node, filter.lod);
    if (!mesh || mesh->vertices.empty()) {
        return {};
    }
    int i = data.random.X_LongRandom(static_cast<int>(mesh->vertices.size()));
    Vec3 local = scale(unpack(mesh->vertices[i].position), node.size);
    return InstanceVertex{&node, i, 0, fromLocal(local, node, root)};
}

// Linux 0x08079710 | Windows 0x00499250
std::optional<InstanceVertex> nearestVertex(GameData& data, SceneInstance& root, VertexFilter filter,
                                            Vec3 origin) {
    std::optional<InstanceVertex> result;
    double nearest = -1.0;
    walkVertices(data, root, filter, origin, [&](double square, SceneInstance& node, int index, Vec3 local) {
        if (!result || square < nearest) {
            nearest = square;
            result = InstanceVertex{&node, index, 0, local};
        }
        return true;
    });
    if (result) {
        result->position = fromLocal(result->position, *result->node, root);
    }
    return result;
}

// Linux 0x08079280 | Windows 0x00498f50
int B3D_FindDistanceToNearestBodyVertex(GameData& data, SceneInstance& root, VertexFilter filter,
                                        Vec3 origin) {
    auto hit = nearestVertex(data, root, filter, origin);
    // The chosen vertex is measured again after its fixed-point transform back into root space.
    return hit ? distance(origin, hit->position) : -1;
}

// Linux 0x08079a20 | Windows 0x004994c0
std::vector<InstanceVertex> verticesInRange(GameData& data, SceneInstance& root, VertexFilter filter,
                                            Vec3 origin, int minimum, int maximum, std::size_t limit) {
    std::vector<InstanceVertex> result;
    if (!limit) {
        return result;
    }
    // ORIGINAL_BEHAVIOR: Both squared bounds pass through signed 32-bit integer multiplication.
    const float lo = static_cast<float>(wrap(std::int64_t(minimum) * minimum));
    const float hi = static_cast<float>(wrap(std::int64_t(maximum) * maximum));
    walkVertices(data, root, filter, origin, [&](double square, SceneInstance& node, int i, Vec3 local) {
        if (square >= lo && square <= hi) {
            result.push_back({&node, i, truncateToWord(std::sqrt(square)), fromLocal(local, node, root)});
        }
        return result.size() < limit;
    });
    return result;
}
} // namespace x3fl::effects
