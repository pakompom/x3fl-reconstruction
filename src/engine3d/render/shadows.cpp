#include "shadows.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {

// TC_MaterialCastsOpaqueShadow. Linux 0x080cd920 | Windows eliminated
bool opaque(const RenderDefinitions& defs, Word material) {
    if (unsigned(material) >= defs.materials.size()) {
        return false;
    }
    const auto& m = defs.materials[material];
    return m.opacity == 255 && !(m.flags & 0x2686);
}

Vec3 localLight(const SceneInstance& instance, const SceneInstance& light) {
    Vec3 direction = light.worldPosition;
    if (light.flags & InstanceFlag::PointLight) {
        direction = direction - instance.worldPosition;
    }
    return transformByRows(direction, instance.worldRotation);
}

Word angleChange(Vec3 from, Vec3 to) {
    Vec3 difference = normalize(from) - normalize(to);
    return dot(difference, difference);
}

Vec3 faceNormal(const ModelMesh& mesh, const ModelFace& face) {
    Vec3 a = unpack(mesh.vertices[face.vertices[0]].position);
    Vec3 b = unpack(mesh.vertices[face.vertices[1]].position);
    Vec3 c = unpack(mesh.vertices[face.vertices[2]].position);
    return cross(c - b, b - a);
}

bool valid(const ModelMesh& mesh, const ModelFace& face) {
    return std::ranges::all_of(face.vertices, [&](Word i) { return unsigned(i) < mesh.vertices.size(); });
}

bool samePoint(const ModelMesh& mesh, Word a, Word b) {
    return a == b || mesh.vertices[a].position == mesh.vertices[b].position;
}

// S3D_ToggleShadowSilhouetteEdge. Linux 0x08178750 | Windows eliminated
void toggleEdge(std::vector<std::array<Word, 2>>& edges, const ModelMesh& mesh, Word from, Word to) {
    for (auto& edge : edges) {
        if (!samePoint(mesh, edge[0], to) || !samePoint(mesh, edge[1], from)) {
            continue;
        }
        edge = edges.back();
        edges.pop_back();
        return;
    }
    edges.push_back({from, to});
}

// S3D_LinkShadowMeshEdge. Linux 0x08177a80 | Windows eliminated
void linkEdge(ShadowMesh& shadow, const ModelMesh& mesh, Word vertex) {
    auto& face = shadow.faces.back();
    Word index = Word(shadow.faces.size() - 1);
    Word next = Word((std::int64_t(vertex) + 1) % 3);
    if (unsigned(next) >= mesh.vertices.size()) {
        return;
    }
    for (Word i = 0; i < index; ++i) {
        auto& other = shadow.faces[i];
        for (Word slot = 0; slot < 3; ++slot) {
            if (other.edges[slot].edgePlusOne || !samePoint(mesh, other.vertices[slot], next) ||
                !samePoint(mesh, other.vertices[(slot + 1) % 3], vertex)) {
                continue;
            }
            // ORIGINAL_DEVIATION: [dead] Linux's unreferenced CreateInstShadow2 path supplies a mesh
            // vertex index as the edge slot. Skip reciprocal writes outside the three-element array.
            other.edges[slot] = {index, vertex + 1};
            if (unsigned(vertex) < 3) {
                face.edges[vertex] = {i, slot + 1};
            }
            return;
        }
    }
}

// S3D_BuildInstanceShadowMesh. Linux 0x08177c20 | Windows eliminated
std::optional<ShadowMesh> buildMesh(const ModelBody& body, Word lod, const RenderDefinitions& defs) {
    if (unsigned(lod) >= body.meshes.size()) {
        return {};
    }
    auto& mesh = body.meshes[lod];
    ShadowMesh shadow;
    for (auto& part : mesh.parts) {
        if (part.flags & MeshPart::AllTransparent) {
            continue;
        }
        for (auto& group : part.groups) {
            Word material = group.material;
            if (body.flags & ModelBody::LocalMaterials) {
                if (unsigned(material) >= body.materials.size()) {
                    continue;
                }
                material = body.materials[material].texture;
            }
            if (!opaque(defs, material)) {
                continue;
            }
            for (auto& f : group.faces) {
                if (!valid(mesh, f)) {
                    continue;
                }
                auto& face = shadow.faces.emplace_back();
                face.vertices = f.vertices;
                face.normal = faceNormal(mesh, f);
                for (Word vertex : f.vertices) {
                    linkEdge(shadow, mesh, vertex);
                }
            }
        }
    }
    if (shadow.faces.empty()) {
        return {};
    }
    return shadow;
}

// S3D_ClassifyShadowFacing. Linux 0x08178070 | Windows eliminated
void classify(ShadowMesh& shadow, Vec3 direction) {
    shadow.facingFaces = 0;
    for (auto& f : shadow.faces) {
        if (dot(f.normal, direction) < 0) {
            continue;
        }
        // ORIGINAL_BUG: [dead] In Linux's unreferenced CreateInstShadow2 path, back faces retain
        // bit zero from all preceding light directions (flags &= 1).
        f.facing = true;
        ++shadow.facingFaces;
    }
    // ORIGINAL_DEVIATION: [dead] Linux's unreferenced CreateInstShadow2 path uses an uninitialized
    // edge accumulator. Start it at zero here.
    shadow.silhouetteEdges = 0;
    for (auto& f : shadow.faces) {
        if (f.facing) {
            for (auto edge : f.edges) {
                if (!edge.edgePlusOne || !shadow.faces[edge.face].facing) {
                    ++shadow.silhouetteEdges;
                }
            }
        }
    }
}

} // namespace

// CreateInstShadow. Linux 0x08178870 | Windows eliminated
bool createInstanceShadow(std::optional<ShadowVolume>& cache, BodyStore& bodies,
                          const SceneInstance& instance, const SceneInstance& light, Word& rebuilt) {
    Word lod = bodies.catalog().shadowBody(instance.bodyId);
    if (instance.bodyId < 1 || instance.bodyId > 65534 || lod < 0) {
        return false;
    }
    if (!(instance.flags & InstanceFlag::Visible)) {
        cache.reset();
        return false;
    }
    Vec3 direction = localLight(instance, light);
    if (cache) {
        Word delta = angleChange(cache->lightDirection, direction);
        if (delta <= 2) {
            return true;
        }
        if (delta <= 654 || rebuilt > 2) {
            bodies.load(instance.bodyId);
            return true;
        }
        cache.reset();
    }
    ++rebuilt;
    auto* body = bodies.load(instance.bodyId);
    if (!body || unsigned(lod) >= body->meshes.size()) {
        return false;
    }
    const auto& mesh = body->meshes[lod];
    ShadowVolume volume{direction, light.shadowRange, {}, {}};
    bool anyFaces = false;
    for (auto& part : mesh.parts) {
        if (part.flags & MeshPart::AllTransparent) {
            continue;
        }
        for (auto& group : part.groups) {
            anyFaces |= !group.faces.empty();
            // ORIGINAL_BUG: [dead] Linux's CreateInstShadow indexes global materials even for MAT6.
            // Its sole caller, SC3D_DrawInstanceShadows, has no code or data xrefs.
            if (!opaque(bodies.rendering(), group.material)) {
                continue;
            }
            for (auto& face : group.faces) {
                if (!valid(mesh, face) || dot(faceNormal(mesh, face), direction) < 0) {
                    continue;
                }
                volume.caps.push_back(face.vertices);
                for (unsigned i = 0; i < 3; ++i) {
                    toggleEdge(volume.silhouette, mesh, face.vertices[i], face.vertices[(i + 1) % 3]);
                }
            }
        }
    }
    if (!anyFaces) {
        return false;
    }
    cache = std::move(volume);
    return true;
}

// CreateInstShadow2. Linux 0x081781b0 | Windows eliminated
bool createInstanceShadow2(std::optional<ShadowMesh>& cache, BodyStore& bodies, const SceneInstance& instance,
                           const SceneInstance& light, Word& rebuilt) {
    Word lod = bodies.catalog().shadowBody(instance.bodyId);
    if (instance.bodyId < 1 || instance.bodyId > 65534 || lod < 0) {
        return false;
    }
    if (!(instance.flags & InstanceFlag::Visible)) {
        cache.reset();
        return false;
    }
    Vec3 direction = localLight(instance, light);
    auto* body = bodies.load(instance.bodyId);
    if (cache) {
        if (angleChange(cache->lightDirection, direction) <= 654 || rebuilt > 2) {
            return true;
        }
    } else {
        if (!body) {
            return false;
        }
        cache = buildMesh(*body, lod, bodies.rendering());
        if (!cache) {
            return false;
        }
        cache->lightRange = light.shadowRange;
        cache->lightDirection = direction;
    }
    classify(*cache, direction);
    ++rebuilt;
    // ORIGINAL_BEHAVIOR: [dead] Linux's unreferenced CreateInstShadow2 returns zero for a newly
    // built or reclassified mesh. Only reuse returns one.
    return false;
}

} // namespace x3fl::engine3d
