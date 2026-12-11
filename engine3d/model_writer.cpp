#include "../types/ego_writer.hpp"
#include "body_store.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>

namespace x3fl::engine3d {
namespace {
using types::EgoWriter;

// Material section of B3D_SaveBodyBin. Linux 0x0807da10 | Windows 0x0049c970
void writeMaterials(EgoWriter& out, const ModelBody& body, const RenderDefinitions& definitions) {
    const bool mat6 = body.flags & ModelBody::LocalMaterials;
    out.binaryMarker(mat6 ? "MAT6" : "MAT3");
    out.integer(static_cast<std::uint32_t>(body.materials.size()));
    auto texture = [&](std::int16_t id) {
        if (mat6) {
            out.string(definitions.textureName(id));
        } else {
            out.shortFlags(id);
        }
    };
    for (const auto& m : body.materials) {
        // ORIGINAL_BUG: Both material slots on disk receive materialId. The first nominally holds the material index.
        out.shortFlags(m.materialId);
        if (mat6) {
            out.integer(static_cast<std::int32_t>(m.flags));
            // ORIGINAL_BUG: The converter skips the whole shader record, including the effect and its parameters.
            if ((m.flags & MPF_USEFXSHADER) && m.shader) {
                continue;
            }
        }
        texture(m.texture);
        for (const auto& rgb : {m.ambient, m.diffuse, m.specular}) {
            for (auto c : rgb) {
                out.shortFlags(c);
            }
        }
        out.shortFlags(m.materialId);
        out.shortFlags(m.transparency);
        out.shortFlags(m.selfIllumination);
        out.shortFlags(m.shininess);
        out.shortFlags(m.shineStrength);
        if (!mat6) {
            out.shortFlags(static_cast<std::uint16_t>(m.flags));
        }
        out.shortFlags(m.textureValue);
        texture(m.environmentMap);
        out.shortFlags(m.environmentStrength);
        texture(m.bumpMap);
        out.shortFlags(m.bumpStrength);
        texture(m.lightMap);
        out.shortFlags(m.lightStrength);
        if (mat6) {
            texture(m.specularMap);
            out.shortFlags(m.specularStrength);
            texture(m.detailMap);
            out.shortFlags(m.detailStrength);
        }
    }
    out.binaryMarker("/MAT");
}

// Mesh section of B3D_SaveBodyBin. Linux 0x0807da10 | Windows 0x0049c970
void writeMesh(EgoWriter& out, const ModelMesh& mesh, bool first) {
    out.integer(first ? mesh.baseSize : mesh.lodPixelThreshold);
    out.dwordFlags(mesh.flags);
    if (!mesh.bones.empty()) {
        out.binaryMarker("BONE");
        out.integer(static_cast<std::uint32_t>(mesh.bones.size()));
        for (auto& name : mesh.bones) {
            out.string(name);
        }
        out.binaryMarker("/BON");
    }
    out.binaryMarker("POIN");
    out.integer(static_cast<std::uint32_t>(mesh.vertices.size()));
    for (auto& vertex : mesh.vertices) {
        // ORIGINAL_BEHAVIOR: The exported vertex mask always includes one UV pair. A second set is discarded.
        out.shortFlags(BodyPointFields::Position | BodyPointFields::Uv | BodyPointFields::Normal |
                       BodyPointFields::SmoothingGroup);
        for (auto axis : vertex.position) {
            out.fixed(4 * int(axis));
        }
        out.fixed(vertex.uv.u);
        out.fixed(vertex.uv.v);
        for (auto axis : vertex.normal) {
            out.fixed(4 * int(axis));
        }
        out.integer(vertex.smoothingGroup);
    }
    out.binaryMarker("/POI");
    if (!mesh.bones.empty()) {
        out.binaryMarker("WEIG");
        out.integer(static_cast<std::uint32_t>(mesh.vertices.size()));
        for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
            if (i >= mesh.weights.size()) {
                out.shortFlags(0);
                continue;
            }
            const auto& weights = mesh.weights[i];
            out.shortFlags(static_cast<std::uint16_t>(weights.size()));
            for (auto w : weights) {
                out.shortFlags(static_cast<std::uint16_t>(w.bone));
                out.fixed(w.weight);
            }
        }
        out.binaryMarker("/WEI");
    }
    out.binaryMarker("PART");
    out.integer(static_cast<std::uint32_t>(mesh.parts.size()));
    for (auto& part : mesh.parts) {
        // The reader rebuilds the omitted tangents, bounds and centers after seeing the cleared bit.
        out.integer(part.flags & ~MeshPart::PrecomputedTangentsAndBounds);
        out.shortFlags(static_cast<std::uint16_t>(part.groups.size()));
        for (auto& group : part.groups) {
            out.integer(group.material);
            out.integer(static_cast<std::uint32_t>(group.faces.size()));
            for (auto& face : group.faces) {
                for (auto v : face.vertices) {
                    out.integer(v);
                }
                out.integer(static_cast<std::uint16_t>(face.flags));
            }
        }
    }
    out.binaryMarker("/PAR");
}
}

// B3D_SaveBodyBin. Linux 0x0807da10 | Windows 0x0049c970
bool BodyStore::B3D_SaveBodyBin(const ModelBody& body) const {
    auto name = catalog_.bodyFilename(body.id, true);
    if (name.empty()) {
        char digits[24];
        std::snprintf(digits, sizeof digits, "%05d", body.id);
        name = digits;
    }
    auto path = assets_.resolvePath("vc\\" + name + ".bob");
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        if (report) {
            report(("B3D_SaveBodyBin: Unable to open file " + path.string() + " for writing").c_str());
        }
        return false;
    }
    EgoWriter out(file, true);
    out.binaryMarker("BOB1");
    if (body.hasName || !body.name.empty()) {
        out.binaryMarker("NAME");
        out.string(body.name);
        out.binaryMarker("/NAM");
    }
    out.binaryMarker("VERS");
    out.integer(1);
    out.binaryMarker("/VER");
    writeMaterials(out, body, definitions_);
    out.binaryMarker("BODY");
    out.shortInteger(static_cast<std::int16_t>(body.meshes.size()));
    for (std::size_t i = 0; i < body.meshes.size(); ++i) {
        writeMesh(out, body.meshes[i], i == 0);
    }
    out.binaryMarker("/BOD");
    out.binaryMarker("/BOB");
    // ORIGINAL_BUG: After a successful open, body conversion returns success even for a short write.
    return true;
}

// B3DB_ConvertAllBodiesToBinary. Linux 0x080823a0 | Windows 0x004a2410
void BodyStore::B3DB_ConvertAllBodiesToBinary() {
    for (auto& name : assets_.directoryEntries("v/*")) {
        if (name.size() <= 4) {
            continue;
        }
        auto suffix = std::string_view(name).substr(name.size() - 4);
        if (suffix[0] != '.' || (suffix[1] | 32) != 'p' || (suffix[2] | 32) != 'b' ||
            (suffix[3] | 32) != 'd') {
            continue;
        }
        // ORIGINAL_BEHAVIOR: This scans the loose v directory, then opens the normal body ID in objects.
        load(static_cast<Word>(
            std::clamp<long>(std::strtol(name.c_str(), nullptr, 10), INT32_MIN, INT32_MAX)));
    }
}
} // namespace x3fl::engine3d
