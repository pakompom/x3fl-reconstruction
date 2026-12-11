#include "chunk_stream.hpp"
#include "model.hpp"

#include <algorithm>
#include <limits>

namespace x3fl::engine3d {
namespace {
using types::EgoReader;

bool countFits(const ChunkStream& stream, Word count, std::size_t bytesPerItem) {
    return count >= 0 && static_cast<std::size_t>(count) <= stream.remaining().size() / bytesPerItem;
}

Vec3 readVector(EgoReader& in) {
    return {in.fixed(), in.fixed(), in.fixed()};
}

TexCoord readUV(EgoReader& in) {
    return {in.fixed(), in.fixed()};
}

std::int16_t readTexture(EgoReader& in, Word version, RenderDefinitions& defs) {
    return version <= 5 ? in.shortFlags() : static_cast<std::int16_t>(defs.textureId(in.string()));
}

// Linux 0x0807bb90 | Windows 0x0049b320 (MAT3 / MAT5 / MAT6)
bool readBinaryMaterial(EgoReader& in, Word version, ModelBody& body, RenderDefinitions& defs) {
    auto& m = body.materials.emplace_back();
    m.index = in.shortFlags();
    if (version == 6) {
        m.flags = static_cast<std::uint32_t>(in.integer());
        if (m.flags & MPF_USEFXSHADER) {
            if (!readShaderMaterial(in, m.shader.emplace(), defs)) {
                return false;
            }
            resolveMaterialShader(m);
            if (m.flags & MPF_BUMPMAP) {
                body.flags |= ModelBody::HasBumpMap;
            }
            return true;
        }
    }
    m.texture = readTexture(in, version, defs);
    // ORIGINAL_BEHAVIOR: A registered base texture replaces all of the explicit MAT6 flags here.
    if (m.texture >= 0 && static_cast<std::size_t>(m.texture) < defs.materials.size()) {
        m.flags = static_cast<std::uint32_t>(defs.materials[m.texture].flags);
    }
    for (auto& c : m.ambient) {
        c = in.shortFlags();
    }
    for (auto& c : m.diffuse) {
        c = in.shortFlags();
    }
    for (auto& c : m.specular) {
        c = in.shortFlags();
    }
    m.materialId = in.shortFlags();
    m.transparency = in.shortFlags();
    m.selfIllumination = in.shortFlags();
    m.shininess = in.shortFlags();
    m.shineStrength = in.shortFlags();
    if (version <= 5) {
        m.flags |= static_cast<std::uint32_t>(static_cast<Word>(in.shortFlags()));
    }
    m.textureValue = in.shortFlags();
    m.environmentMap = readTexture(in, version, defs);
    m.environmentStrength = in.shortFlags();
    m.bumpMap = readTexture(in, version, defs);
    m.bumpStrength = in.shortFlags();
    m.lightMap = readTexture(in, version, defs);
    m.lightStrength = in.shortFlags();
    if (version == 6) {
        m.specularMap = readTexture(in, version, defs);
        m.specularStrength = in.shortFlags();
        m.detailMap = readTexture(in, version, defs);
        m.detailStrength = in.shortFlags();
        m.flags |= MPF_BESTQUALITY;
    }
    if (version >= 5 ? m.bumpMap != 0
                     : (m.materialId > 0 && static_cast<std::size_t>(m.materialId) < defs.materials.size() &&
                        defs.materials[m.materialId].bumpMap != 0)) {
        body.flags |= ModelBody::HasBumpMap;
    }
    if (m.environmentMap) {
        body.flags |= ModelBody::HasEnvironmentMap;
    }
    updateMaterialTextures(m, defs);
    return !in.failed();
}

// Linux 0x0807bb90 | Windows 0x0049b320 (POIN / WEIG)
bool readVertices(ChunkStream& s, ModelMesh& mesh) {
    auto& in = s.in;
    if (!s.consume("POIN")) {
        return false;
    }
    Word count = in.integer();
    if (!countFits(s, count, 2)) {
        return false;
    }
    mesh.vertices.resize(count);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        auto& v = mesh.vertices[i];
        auto flags = in.shortFlags();
        if (flags & BodyPointFields::Position) {
            v.position = pack(readVector(in));
        }
        if (flags & BodyPointFields::Uv) {
            v.uv = readUV(in);
            if (flags & BodyPointFields::SecondaryUV) {
                if (mesh.secondaryUV.empty()) {
                    mesh.secondaryUV.resize(count);
                }
                mesh.flags |= ModelMesh::HasSecondaryUV;
                mesh.secondaryUV[i] = readUV(in);
            }
        }
        if (flags & BodyPointFields::Normal) {
            v.normal = pack(readVector(in));
        }
        if (flags & BodyPointFields::SmoothingGroup) {
            v.smoothingGroup = static_cast<std::uint32_t>(in.integer());
        }
    }
    if (!s.consume("/POI")) {
        return false;
    }
    if (!s.consume("WEIG")) {
        return true;
    }
    if (in.integer() != count) {
        return false;
    }
    mesh.weights.resize(count);
    for (auto& weights : mesh.weights) {
        Word n = in.shortFlags();
        if (!countFits(s, n, 6)) {
            return false;
        }
        mesh.maxBonesPerVertex = std::max(mesh.maxBonesPerVertex, n);
        for (Word j = 0; j < n; ++j) {
            Word index = in.shortFlags();
            Word weight = in.fixed();
            if (weight && (index < 0 || static_cast<std::size_t>(index) >= mesh.bones.size())) {
                return false;
            }
            weights.push_back({index, weight});
        }
    }
    return s.consume("/WEI");
}

bool remapBones(const ModelMesh& mesh, FaceGroup& group) {
    if (mesh.bones.empty()) {
        return true;
    }
    if (mesh.weights.size() != mesh.vertices.size()) {
        return group.faces.empty();
    }
    group.boneRemap.assign(mesh.bones.size(), -1);
    for (const auto& face : group.faces) {
        for (auto id : face.vertices) {
            for (auto weight : mesh.weights[id]) {
                if (weight.weight) {
                    group.boneRemap[weight.bone] = 0;
                }
            }
        }
    }
    for (auto& entry : group.boneRemap) {
        if (entry >= 0) {
            entry = group.usedBones++;
        }
    }
    return true;
}

// Linux 0x0807bb90 | Windows 0x0049b320 (per-material faces and optional precalculated tangents)
bool readGroup(ChunkStream& s, ModelBody& body, ModelMesh& mesh, MeshPart& part, RenderDefinitions& defs) {
    auto& in = s.in;
    auto& group = part.groups.emplace_back();
    group.material = in.integer();
    if (group.material < 0) {
        part.flags |= MeshPart::HasAnimatedMaterial;
    }
    Word count = in.integer();
    if (!countFits(s, count, 16)) {
        return false;
    }
    group.faces.resize(count);
    for (auto& face : group.faces) {
        for (Word& id : face.vertices) {
            id = in.integer();
            if (id < 0 || static_cast<std::size_t>(id) >= mesh.vertices.size()) {
                return false;
            }
        }
        face.flags = static_cast<std::int16_t>(in.integer());
        for (int i = 0; i < 3; ++i) {
            generateMissingNormal(mesh, face.vertices[i], face.vertices[(i + 1) % 3],
                                  face.vertices[(i + 2) % 3]);
        }
    }
    // ORIGINAL_BEHAVIOR: A negative material ID leaves the part's transparency flag untouched.
    if (group.material >= 0) {
        std::size_t id = static_cast<std::size_t>(group.material);
        std::uint32_t flags = 0;
        if (body.flags & ModelBody::LocalMaterials) {
            if (id < body.materials.size()) {
                flags = body.materials[id].flags;
            }
        } else if (id < defs.materials.size()) {
            flags = static_cast<std::uint32_t>(defs.materials[id].flags);
        }
        group.transparent = (flags & ModelMaterial::TransparentGroupMask) != 0;
        if (!group.transparent) {
            part.flags &= ~MeshPart::AllTransparent;
        }
    }
    if (!remapBones(mesh, group)) {
        return false;
    }
    if (part.flags & MeshPart::PrecomputedTangentsAndBounds) {
        Word frames = in.integer();
        if (!countFits(s, frames, 28)) {
            return false;
        }
        group.tangents.resize(frames);
        for (auto& frame : group.tangents) {
            frame.vertex = in.integer();
            if (frame.vertex < 0 || static_cast<std::size_t>(frame.vertex) >= mesh.vertices.size()) {
                return false;
            }
            frame.tangent = pack(readVector(in));
            frame.bitangent = pack(readVector(in));
        }
    }
    return !in.failed();
}

bool readMesh(ChunkStream& s, ModelBody& body, RenderDefinitions& defs) {
    auto& in = s.in;
    Word size = in.integer();
    bool first = body.meshes.empty();
    Word baseSize = first ? size : body.meshes.front().baseSize;
    auto& mesh = body.meshes.emplace_back();
    mesh.baseSize = baseSize;
    mesh.lodPixelThreshold = first ? 100000 : size;
    mesh.flags = static_cast<std::uint32_t>(in.integer());
    if (s.consume("BONE")) {
        Word n = in.integer();
        if (!countFits(s, n, 1)) {
            return false;
        }
        for (Word i = 0; i < n; ++i) {
            mesh.bones.push_back(in.string());
        }
        body.flags |= ModelBody::HasBones;
        if (!s.consume("/BON")) {
            return false;
        }
    }
    if (!readVertices(s, mesh) || !s.consume("PART")) {
        return false;
    }
    Word n = in.integer();
    if (!countFits(s, n, 6) || n > std::numeric_limits<std::int16_t>::max()) {
        return false;
    }
    mesh.parts.resize(n);
    for (auto& part : mesh.parts) {
        part.flags = static_cast<std::uint32_t>(in.integer()) | MeshPart::AllTransparent;
        Word groups = in.shortFlags();
        if (!countFits(s, groups, 8)) {
            return false;
        }
        for (Word i = 0; i < groups; ++i) {
            if (!readGroup(s, body, mesh, part, defs)) {
                return false;
            }
        }
        if (part.flags & MeshPart::PrecomputedTangentsAndBounds) {
            part.centroid = readVector(in);
            part.maxExtent = in.fixed();
            part.boundsCenter = readVector(in);
            part.halfExtent = readVector(in);
        } else {
            computeCentroid(mesh, part);
            computeBounds(mesh, part);
            part.maxExtent = maxVertexExtent(mesh, part);
        }
    }
    mesh.maxExtent = maxPartExtents(mesh);
    return s.consume("/PAR");
}
}

// Linux 0x0807bb90 | Windows 0x0049b320
std::optional<ModelBody> readBinaryBody(std::span<const std::uint8_t> bytes, Word id, bool dummy,
                                        RenderDefinitions& defs, Diagnostic report) {
    ChunkStream s(bytes, true);
    ModelBody body;
    body.id = id;
    if (dummy) {
        body.flags |= ModelBody::Dummy;
    }
    if (!s.consume("BOB1")) {
        return {};
    }
    while (!s.in.failed()) {
        if (s.consume("/BOB")) {
            return body;
        }
        if (s.consume("INFO")) {
            (void)s.in.string();
            if (s.consume("/INF")) {
                continue;
            }
        } else if (s.consume("NAME")) {
            body.name = s.in.string();
            body.hasName = true;
            if (s.consume("/NAM")) {
                continue;
            }
        } else if (s.consume("VERS")) {
            (void)s.in.integer();
            if (s.consume("/VER")) {
                continue;
            }
        } else if (s.consume("SND1")) {
            // ORIGINAL_BEHAVIOR: The binary sound chunk consumes a DWORD but never installs a sound ID.
            (void)s.in.integer();
            if (s.consume("/SND")) {
                continue;
            }
        } else if (s.consume("BODY")) {
            Word meshes = s.in.shortInteger();
            if (!countFits(s, meshes, 8)) {
                break;
            }
            body.meshes.clear();
            for (Word i = 0; i < meshes; ++i) {
                if (!readMesh(s, body, defs)) {
                    if (report) {
                        report("B3D_LoadBodyBin: invalid mesh");
                    }
                    return {};
                }
            }
            if (s.consume("/BOD")) {
                continue;
            }
        } else {
            Word version = s.consume("MAT6") ? 6 : s.consume("MAT5") ? 5 : s.consume("MAT3") ? 3 : 0;
            if (!version) {
                // ORIGINAL_BEHAVIOR: MAT1 and MAT2 consume only the opening token.
                if (s.consume("MAT1") || s.consume("MAT2")) {
                    continue;
                }
                break;
            }
            Word count = s.in.integer();
            if (!countFits(s, count, 2)) {
                break;
            }
            body.materials.clear();
            for (Word i = 0; i < count; ++i) {
                if (!readBinaryMaterial(s.in, version, body, defs)) {
                    if (report) {
                        report("B3D_LoadBodyBin: invalid material");
                    }
                    return {};
                }
            }
            if (count && version >= 5) {
                body.flags |= ModelBody::LocalMaterials;
            }
            if (s.consume("/MAT")) {
                continue;
            }
        }
        break;
    }
    if (report) {
        report("B3D_LoadBodyBin: invalid body chunk");
    }
    return {};
}

} // namespace x3fl::engine3d
