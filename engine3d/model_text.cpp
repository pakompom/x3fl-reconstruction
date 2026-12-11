#include "../client/client_state.hpp"
#include "../video/pixel_format.hpp"
#include "body_workspace.hpp"
#include "model.hpp"

#include <algorithm>
#include <map>
#include <tuple>

namespace x3fl::engine3d {
namespace {
using types::EgoReader;
using Colors = std::array<std::int16_t, 3>;

// Linux 0x080d12c0 | Windows 0x00515730
Word TC_GetHSVColorDistance(Colors a, Rgb b) {
    auto expand = [](Word c) { return static_cast<Word>(static_cast<unsigned>(c) << 8) | c; };
    auto x = video::X_RGBToHSVFixed({expand(a[0]), expand(a[1]), expand(a[2])});
    auto y = video::X_RGBToHSVFixed({expand(b[0]), expand(b[1]), expand(b[2])});
    return std::abs(x.saturation - y.saturation) + std::abs(x.hue - y.hue) / 180 +
           2 * std::abs(x.value - y.value);
}

// Linux 0x080d1390 | Windows 0x00515800
std::int16_t TC_FindMaterialByTextureMaps(ModelMaterial& model, const RenderDefinitions& defs) {
    int opacity = 255 * (100 - model.transparency) / 100;
    if (255 * (100 - model.transparency) <= 25499) {
        model.flags |= MPF_ALPHABLEND;
    }
    double best = 2147483647.0;
    std::int16_t selected = 0;
    for (std::size_t i = 0; i < defs.materials.size(); ++i) {
        auto& m = defs.materials[i];
        if (m.texture != model.texture) {
            continue;
        }
        double ambient = TC_GetHSVColorDistance(model.ambient, m.ambient) / 327680.0;
        double score = std::abs(m.opacity - opacity) / 255.0 * 5.0 +
                       TC_GetHSVColorDistance(model.diffuse, m.diffuse) / 327680.0 * 3.0 + ambient + ambient +
                       TC_GetHSVColorDistance(model.specular, m.specular) / 327680.0;
        if (score < best) {
            best = score;
            selected = static_cast<std::int16_t>(i);
        }
    }
    return selected;
}

Word materialVersion(EgoReader& in) {
    for (const auto& p : std::initializer_list<std::pair<std::string_view, int>>{
             {"MATERIAL:", 1}, {"MATERIAL2:", 2}, {"MATERIAL3:", 3}, {"MATERIAL5:", 5}, {"MATERIAL6:", 6}}) {
        if (in.consumeTextMarker(p.first)) {
            return p.second;
        }
    }
    return 0;
}

// Linux 0x0807ee20 | Windows 0x0049e000 (MATERIAL through MATERIAL6)
bool textMaterial(EgoReader& in, Word version, ModelBody& body, RenderDefinitions& defs) {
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
    auto texture = [&]() {
        return version <= 5 ? in.shortFlags() : static_cast<std::int16_t>(defs.textureId(in.string()));
    };
    m.texture = texture();
    if (m.texture >= 0 && static_cast<std::size_t>(m.texture) < defs.materials.size()) {
        m.flags = defs.materials[m.texture].flags;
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
    if (version > 1) {
        m.transparency = in.shortFlags();
        m.selfIllumination = in.shortFlags();
        m.shininess = in.shortFlags();
        m.shineStrength = in.shortFlags();
        if (in.shortFlags()) {
            m.flags |= MPF_DESTINATIONBLEND;
        }
        if (version > 2) {
            if (in.shortFlags()) {
                m.flags |= MPF_2SIDED;
            }
            if (in.shortFlags()) {
                m.flags |= MPF_WIREFRAME;
            }
            m.textureValue = in.shortFlags();
            m.environmentMap = texture();
            m.environmentStrength = in.shortFlags();
            m.bumpMap = texture();
            m.bumpStrength = in.shortFlags();
            if (version >= 5) {
                m.lightMap = texture();
                m.lightStrength = in.shortFlags();
            }
            if (version == 6) {
                m.specularMap = texture();
                m.specularStrength = in.shortFlags();
                m.detailMap = texture();
                m.detailStrength = in.shortFlags();
                m.flags |= MPF_BESTQUALITY;
            }
        }
    }
    if (m.bumpMap) {
        body.flags |= ModelBody::HasBumpMap;
    } else if (m.environmentMap) {
        body.flags |= ModelBody::HasEnvironmentMap;
    }
    if (version >= 5) {
        m.materialId = -1;
    } else {
        m.materialId = TC_FindMaterialByTextureMaps(m, defs);
        if (static_cast<std::size_t>(m.materialId) < defs.materials.size() &&
            defs.materials[m.materialId].bumpMap) {
            body.flags |= ModelBody::HasBumpMap;
        }
    }
    updateMaterialTextures(m, defs);
    return !in.failed();
}

// Vertices are shared across parts in a LOD, with the original first-insertion preference.
struct MeshBuilder {
    ModelMesh& mesh;
    BodyLoadWorkspace& work;
    std::vector<system::NativeVector<ModelFace, 3>>& groupFaces;
    std::map<std::tuple<Word, Word, Word, Word>, std::vector<Word>> byPosition;
    bool hasSecondary{};

    // Linux 0x0807a490 | Windows 0x00499dd0 (B3D_AddPolyToBody)
    Word addVertex(const BodyLoadPolygon& poly, std::size_t i, std::uint32_t partFlags) {
        auto uv = poly.uv[i];
        auto uv2 = poly.uv2[i];
        if (partFlags & MeshPart::WrapTexture) {
            uv.u = static_cast<std::uint16_t>(uv.u);
            uv.v = static_cast<std::uint16_t>(uv.v);
        }
        auto p = work.points[poly.point[i]].position;
        auto& candidates = byPosition[{p.x, p.y, p.z, poly.smoothing}];
        if (poly.smoothing) {
            auto near = [](Word a, Word b) { return std::abs(std::int64_t(a) - b) <= 1; };
            for (Word index : candidates) {
                auto& v = work.output[index];
                if (near(v.uv.u, uv.u) && near(v.uv.v, uv.v) && near(v.uv2.u, uv2.u) &&
                    near(v.uv2.v, uv2.v)) {
                    return index;
                }
            }
        }
        Word index = static_cast<Word>(work.output.size());
        if (poly.smoothing) {
            candidates.push_back(index);
        }
        auto& v = work.output.append();
        v.p = p;
        v.uv = uv;
        v.uv2 = uv2;
        v.normal = {};
        v.smoothing = poly.smoothing;
        if (!work.pointWeights.empty()) {
            work.vertexWeights.append() = work.pointWeights[poly.point[i]];
        }
        return index;
    }

    bool addPolygon(const BodyLoadPolygon& poly, MeshPart& part) {
        auto group = std::find_if(part.groups.begin(), part.groups.end(),
                                  [&](auto& g) { return g.material == poly.material; });
        if (group == part.groups.end()) {
            part.groups.emplace_back().material = poly.material;
            group = part.groups.end() - 1;
        }
        auto index = std::size_t(group - part.groups.begin());
        if (groupFaces.size() <= index) {
            groupFaces.resize(index + 1);
        }
        auto& faces = groupFaces[index];
        // ORIGINAL_BEHAVIOR: Each material slot gets the entire 200,000-face scratch buffer
        // on first use, including slots created for lines and points.
        if (!faces.capacity()) {
            faces.reserve(200000);
        }
        if (faces.size() + std::max(0, poly.count - 2) > 200000) {
            return false;
        }
        std::array<Word, 4> vertices{};
        for (Word i = 0; i < poly.count; ++i) {
            vertices[i] = addVertex(poly, i, part.flags);
        }
        for (Word i = 2; i < poly.count; ++i) {
            auto& face = faces.emplace_back(ModelFace{{vertices[0], vertices[i - 1], vertices[i]},
                                                      static_cast<std::int16_t>(poly.flags)});
            const auto& f = face.vertices;
            auto e1 = work.output[f[1]].p - work.output[f[0]].p;
            auto e2 = work.output[f[2]].p - work.output[f[0]].p;
            auto normal = normalizeFixedComponents(cross(e1, e2));
            for (int j = 0; j < 3; ++j) {
                auto& v = work.output[f[j]];
                if (!poly.smoothing) {
                    v.normal = normal;
                } else {
                    auto first = work.output[f[(j + 1) % 3]].p - v.p;
                    auto second = work.output[f[(j + 2) % 3]].p - v.p;
                    Word divisor = fixedMul(length(first), length(second));
                    auto weight = acosFromTable(divisor ? fixedDiv(dot(first, second), divisor) : 0);
                    v.normal = v.normal + scale(normal, weight);
                }
            }
        }
        return true;
    }

    void finish() {
        mesh.vertices.reserve(work.output.size());
        if (hasSecondary) {
            mesh.secondaryUV.reserve(work.output.size());
        }
        for (std::size_t i = 0; i < work.output.size(); ++i) {
            auto& v = work.output[i];
            mesh.vertices.push_back({pack(v.p), pack(normalizeFixedComponents(v.normal)), v.uv,
                                     static_cast<std::uint32_t>(v.smoothing)});
            if (hasSecondary) {
                mesh.secondaryUV.push_back(v.uv2);
            }
            if (!work.vertexWeights.empty()) {
                auto& weights = work.vertexWeights[i];
                mesh.weights.emplace_back(weights.weights.begin(), weights.weights.begin() + weights.count);
            }
        }
        for (auto& part : mesh.parts) {
            computeBounds(mesh, part);
        }
        mesh.maxExtent = maxPartExtents(mesh);
    }
};

std::uint32_t materialFlags(Word index, const ModelBody& body, const RenderDefinitions& defs) {
    if (index < 0) {
        return 0;
    }
    if (body.flags & ModelBody::LocalMaterials) {
        return static_cast<std::size_t>(index) < body.materials.size() ? body.materials[index].flags : 0;
    }
    return static_cast<std::size_t>(index) < defs.materials.size() ? defs.materials[index].flags : 0;
}

bool readPart(EgoReader& in, Word material, MeshBuilder& builder, ModelBody& body, RenderDefinitions& defs) {
    MeshPart& part = builder.mesh.parts.emplace_back();
    auto& polys = builder.work.polygons;
    polys.clearCount();
    for (auto& faces : builder.groupFaces) {
        faces.clear();
    }
    bool allTransparent = true;
    bool negative = false;
    while (material != -99 && !in.failed()) {
        if (polys.size() >= 199999) {
            return false;
        }
        auto& poly = polys.append();
        poly.count = 0;
        poly.smoothing = 0;
        if (material >= 0 && !(body.flags & ModelBody::LocalMaterials) && !body.materials.empty()) {
            auto it = std::find_if(body.materials.begin(), body.materials.end(),
                                   [&](auto& m) { return m.index == material; });
            if (it == body.materials.end()) {
                return false;
            }
            material = it->materialId;
        }
        if (material < 0) {
            negative = true;
        } else if (!(materialFlags(material, body, defs) & ModelMaterial::TransparentGroupMask)) {
            allTransparent = false;
        }
        poly.material = material;
        Word point;
        while ((point = in.integer()) >= 0 && !in.failed()) {
            if (static_cast<std::size_t>(point) >= builder.work.points.size() || poly.count == 4) {
                return false;
            }
            poly.point[poly.count++] = point;
        }
        auto mask = static_cast<std::uint32_t>(sub(0, point));
        poly.flags = static_cast<Word>(mask & ~1u);
        if (poly.count > 2) {
            if (mask & 0x10) {
                poly.smoothing = in.integer();
            }
            // ORIGINAL_BUG: Absent primary UVs retain their previous values when another part
            // reuses this polygon slot from the same LOD.
            if (mask & 8) {
                for (Word i = 0; i < poly.count; ++i) {
                    poly.uv[i] = {in.fixed(), in.fixed()};
                }
            }
            if (mask & 0x80) {
                for (Word i = 0; i < poly.count; ++i) {
                    poly.uv2[i] = {in.fixed(), in.fixed()};
                }
                builder.hasSecondary = true;
            } else {
                std::copy_n(poly.uv.begin(), poly.count, poly.uv2.begin());
            }
        }
        material = in.integer();
    }
    part.flags = in.dwordFlags();
    if (negative) {
        part.flags |= MeshPart::HasAnimatedMaterial;
    }
    if (allTransparent) {
        part.flags |= MeshPart::AllTransparent;
    }
    if (part.flags & MeshPart::HasAnimatedMaterial) {
        builder.mesh.flags |= ModelMesh::HasAnimatedMaterials;
    }
    for (auto& poly : polys) {
        if (!builder.addPolygon(poly, part)) {
            return false;
        }
    }
    for (std::size_t i = 0; i < part.groups.size(); ++i) {
        part.groups[i].faces.assign(builder.groupFaces[i].begin(), builder.groupFaces[i].end());
    }
    Word count = 0;
    for (auto& group : part.groups) {
        group.transparent =
            (materialFlags(group.material, body, defs) & ModelMaterial::TransparentGroupMask) != 0;
        for (auto& face : group.faces) {
            for (auto id : face.vertices) {
                part.centroid = part.centroid + builder.work.output[id].p;
                ++count;
            }
        }
    }
    if (count) {
        part.centroid = {part.centroid.x / count, part.centroid.y / count, part.centroid.z / count};
    }
    if (part.flags & MeshPart::ExplicitCentroid) {
        Word center = in.integer();
        if (center < 0 || static_cast<std::size_t>(center) >= builder.work.points.size()) {
            return false;
        }
        part.centroid = builder.work.points[center].position;
    }
    for (auto& group : part.groups) {
        for (auto& face : group.faces) {
            for (auto id : face.vertices) {
                auto delta = builder.work.output[id].p - part.centroid;
                part.maxExtent =
                    std::max({part.maxExtent, std::abs(delta.x), std::abs(delta.y), std::abs(delta.z)});
            }
        }
    }
    return !in.failed();
}
}

// Linux 0x0807ee20 | Windows 0x0049e000
std::optional<ModelBody> readTextBody(std::span<const std::uint8_t> bytes, Word id, bool dummy,
                                      RenderDefinitions& defs, Diagnostic report,
                                      BodyLoadWorkspace* workspace, std::string_view filename) {
    BodyLoadWorkspace fallback;
    auto& work = workspace ? *workspace : fallback;
    std::vector<system::NativeVector<ModelFace, 3>> groupFaces;
    EgoReader in(bytes);
    auto invalid = [&](const char* section) {
        if (report) {
            auto message = std::string("B3D_LoadBody2: invalid ") + section + " data";
            report(message.c_str());
        }
        client::P_Leave(40, std::string(filename));
    };
    ModelBody body;
    body.id = id;
    if (dummy) {
        body.flags |= ModelBody::Dummy;
    }
    if (in.consumeTextMarker("NAME:")) {
        body.name = in.string();
        body.hasName = true;
        if (in.failed()) {
            invalid("Name");
        }
    }
    if (in.consumeTextMarker("SOUND:")) {
        body.sound = in.shortFlags();
        body.soundFlags = in.dwordFlags();
        body.outerCone = in.integer();
        body.innerCone = in.integer();
        body.soundDirection = {in.fixed(), in.fixed(), in.fixed()};
        body.soundVolumeMin = in.shortFlags();
        body.soundVolumeMax = in.shortFlags();
        body.soundRangeMin = in.integer();
        body.soundRangeMax = in.integer();
        if (in.failed()) {
            invalid("Sound1");
        }
    }
    Word version = materialVersion(in);
    if (version >= 5) {
        body.flags |= ModelBody::LocalMaterials;
    }
    for (Word v = version; v && v == version;) {
        if (body.materials.size() >= 99 || !textMaterial(in, v, body, defs)) {
            invalid("Material");
        }
        v = materialVersion(in);
    }
    while (!in.failed()) {
        Word size = in.integer();
        if (in.failed()) {
            break;
        }
        if (body.meshes.size() >= 100) {
            return {};
        }
        bool first = body.meshes.empty();
        Word base = first ? size : body.meshes[0].baseSize;
        auto& mesh = body.meshes.emplace_back();
        mesh.baseSize = base;
        // ORIGINAL_BEHAVIOR: The top BOD LOD threshold is 10,000. The binary reader uses 100,000.
        mesh.lodPixelThreshold = first ? 10000 : size;
        work.discard();
        work.points.start();

        struct ReleaseLod {
            BodyLoadWorkspace& work;

            ~ReleaseLod() {
                work.discard();
            }
        } release{work};

        MeshBuilder builder{mesh, work, groupFaces, {}, false};
        if (in.consumeTextMarker("BONES:")) {
            Word n = in.integer();
            for (Word i = 0; i < n && !in.failed(); ++i) {
                mesh.bones.push_back(in.string());
            }
            if (in.failed()) {
                invalid("Bones");
            }
        }
        in.consumeTextMarker("POINTS:");
        Word extent = 0;
        while (!in.failed()) {
            Vec3 p{in.integer(), in.integer(), in.integer()};
            if (p.x == -1 && p.y == -1 && p.z == -1) {
                break;
            }
            auto magnitude = [](Word v) { return v < 0 ? sub(0, v) : v; };
            extent = std::max({extent, magnitude(p.x), magnitude(p.y), magnitude(p.z)});
            work.points.append().position = p;
        }
        work.points.resizeCapacity(work.points.size());
        if (!extent) {
            if (report) {
                report("B3D_LoadBody2: all point extents are zero");
            }
            return {};
        }
        // ORIGINAL_BEHAVIOR: Zero extents reject just this body. A parse error after any nonzero
        // point exits the game. Several shipped dock props take the latter path.
        if (in.failed()) {
            invalid("Points");
        }
        for (auto& point : work.points) {
            auto& p = point.position;
            p = {fixedDiv(p.x, extent), fixedDiv(p.y, extent), fixedDiv(p.z, extent)};
        }
        if (in.consumeTextMarker("WEIGHTS:")) {
            work.pointWeights.allocateRows(work.points.size());
            for (auto& weights : work.pointWeights) {
                for (Word bone = in.integer(); bone != -1 && !in.failed(); bone = in.integer()) {
                    BoneWeight w{bone, in.fixed()};
                    // ORIGINAL_BEHAVIOR: A tenth and subsequent influence overwrite the spare slot,
                    // but only the first nine survive in the per-vertex count.
                    weights.weights[weights.count] = w;
                    if (weights.count < 9) {
                        ++weights.count;
                    }
                }
                mesh.maxBonesPerVertex = std::max(mesh.maxBonesPerVertex, weights.count);
            }
            if (in.failed()) {
                invalid("Weights");
            }
            mesh.flags |= ModelMesh::HasWeights;
            body.flags |= ModelBody::HasBones;
        }
        work.output.start();
        if (!work.pointWeights.empty()) {
            work.vertexWeights.start();
        }
        work.polygons.start();
        in.consumeTextMarker("PARTS:");
        for (Word material = in.integer(); material != -99 && !in.failed(); material = in.integer()) {
            if (mesh.parts.size() >= 199 || !readPart(in, material, builder, body, defs)) {
                invalid("Parts");
            }
        }
        if (in.failed()) {
            invalid("Parts");
        }
        if (mesh.flags & ModelMesh::HasAnimatedMaterials) {
            body.flags |= ModelBody::HasAnimatedMaterials;
        }
        mesh.flags |= in.dwordFlags();
        if (builder.hasSecondary) {
            mesh.flags |= ModelMesh::HasSecondaryUV;
        }
        // ORIGINAL_BUG: An error in the final flags word still commits this LOD and ends the body.
        builder.finish();
    }
    return body;
}

} // namespace x3fl::engine3d
