#include "render_mesh.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace x3fl::engine3d {

Float3 operator+(Float3 a, Float3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Float3 operator*(Float3 a, float k) {
    return {a.x * k, a.y * k, a.z * k};
}

Float3 normalized(Float3 a) {
    // ORIGINAL_BEHAVIOR: A degenerate tangent retains the sign of each zero in the packed stream.
    if (a == Float3{}) {
        return a;
    }
    float length = std::sqrt(dot(a, a));
    return {a.x / length, a.y / length, a.z / length};
}

Float3 toFloat(PackedVector a) {
    return {a[0] / 16384.0f, a[1] / 16384.0f, a[2] / 16384.0f};
}

// Linux 0x08170eb0 | Windows 0x004dd560 uses D3DX compact vertex conversion
std::uint16_t packHalfFloat(float value) {
    auto bits = std::bit_cast<std::uint32_t>(value);
    auto exponent = static_cast<int>((bits >> 23) & 255);
    // ORIGINAL_BEHAVIOR: [port] Linux truncates the mantissa even below the half-normal range and wraps
    // large biased exponents modulo 32. Windows uses D3DX compact vertex conversion instead.
    return static_cast<std::uint16_t>(((bits >> 16) & 0x8000) |
                                      ((exponent > 112 ? (exponent - 112) & 31 : 0) << 10) |
                                      ((bits >> 13) & 1023));
}

namespace {
void put(std::span<float> storage, std::size_t offset, Float3 v) {
    storage[offset] = v.x;
    storage[offset + 1] = v.y;
    storage[offset + 2] = v.z;
}

Float3 get(std::span<const float> v, std::size_t offset) {
    return {v[offset], v[offset + 1], v[offset + 2]};
}

template <class T> void write(std::uint8_t*& destination, T data) {
    std::memcpy(destination, &data, sizeof(T));
    destination += sizeof(T);
}

void generateTangents(const ModelMesh& mesh, const FaceGroup& group, std::span<const Word> remap,
                      std::span<float> stream, std::size_t vertexCount) {
    // Linux inlined in 0x0816f200 | Windows 0x004dc480
    for (const auto& f : group.faces) {
        for (unsigned corner = 0; corner < 3; ++corner) {
            const auto& a = mesh.vertices[f.vertices[corner]];
            const auto& b = mesh.vertices[f.vertices[(corner + 1) % 3]];
            const auto& c = mesh.vertices[f.vertices[(corner + 2) % 3]];
            // ORIGINAL_BUG: Corners one and two write each other's destination vertices.
            auto mapped = remap[f.vertices[corner ? 3 - corner : 0]];
            if (mapped < 0 || static_cast<std::size_t>(mapped) >= vertexCount) {
                continue;
            }
#ifdef _WIN32
            const std::size_t tangent = 10 * vertexCount + 3 * mapped;
            const std::size_t bitangent = 13 * vertexCount + 3 * mapped;
#else
            // ORIGINAL_BUG: [port] The Linux fallback still locates the tangent streams using the old
            // two-float UV stride. Writes overlap the normal array when secondary UVs are present
            // in the four-float GPU input layout. Both scratch layouts reserve four UV floats;
            // Windows uses that four-float stride when locating the tangent streams.
            const std::size_t tangent = 8 * vertexCount + 3 * mapped;
            const std::size_t bitangent = 11 * vertexCount + 3 * mapped;
#endif
            if (get(stream, tangent) != Float3{} && get(stream, bitangent) != Float3{}) {
                continue;
            }
            float du1 = sub(b.uv.u, a.uv.u) / 65536.f;
            float du2 = sub(c.uv.u, a.uv.u) / 65536.f;
            float dv1 = sub(b.uv.v, a.uv.v) / 65536.f;
            float dv2 = sub(c.uv.v, a.uv.v) / 65536.f;
            float determinant = du2 * dv1 - du1 * dv2;
            if (!determinant) {
                put(stream, tangent, {});
                put(stream, bitangent, {});
                continue;
            }
            auto ab = toFloat(b.position) - toFloat(a.position);
            auto ac = toFloat(c.position) - toFloat(a.position);
            auto n = toFloat(a.normal);
            auto perpendicular = [&](Float3 v) { return normalized(v - n * dot(n, v)); };
            float sign = determinant > 0 ? 1.f : -1.f;
            put(stream, tangent, perpendicular((ab * du2 - ac * du1) * sign));
            put(stream, bitangent, perpendicular((ab * dv2 - ac * dv1) * -sign));
        }
    }
}

// Linux 0x0816f200 | Windows 0x004dbea0, 0x004dcc30
RenderGroup prepareGroup(ModelMesh& mesh, MeshPart& part, FaceGroup& group, bool bump, std::span<Word> remap,
                         std::vector<Word>& used, std::uint32_t& flags) {
    RenderGroup out;
    out.material = group.material;
    out.usesTangents = bump;
    out.boneRemap = group.boneRemap;
    used.clear();
    bool indexedFrames = (part.flags & MeshPart::PrecomputedTangentsAndBounds) && !group.tangents.empty();
    if (indexedFrames) {
        for (const auto& t : group.tangents) {
            // Repeated frames leave a hole in the output and use the last mapping.
            if (remap[t.vertex] < 0) {
                used.push_back(t.vertex);
            }
            remap[t.vertex] = static_cast<Word>(out.vertexCount++);
        }
    } else {
        for (auto& f : group.faces) {
            for (auto v : f.vertices) {
                if (remap[v] < 0) {
                    used.push_back(v);
                    remap[v] = static_cast<Word>(out.vertexCount++);
                }
            }
            f.flags |= 0x100;
        }
    }
    auto count = std::size_t(out.vertexCount);
    out.largeIndices = count > 65535;
#ifdef _WIN32
    std::vector<float> source(count * (bump ? 16 : 10));
#else
    system::NativeVector<float, 6> source(count * (bump ? 16 : 10));
#endif
    for (std::size_t i : used) {
        auto to = remap[i];
        const auto& v = mesh.vertices[i];
        put(source, 3 * to, toFloat(v.position));
        auto j = 3 * count + 4 * to;
        auto u = v.uv.u / 65536.0f;
        auto w = v.uv.v / 65536.0f;
        source[j] = u;
        source[j + 1] = w;
        if ((mesh.flags & ModelMesh::HasSecondaryUV) && i < mesh.secondaryUV.size()) {
            source[j + 2] = mesh.secondaryUV[i].u / 65536.0f;
            source[j + 3] = mesh.secondaryUV[i].v / 65536.0f;
        }
        auto n = toFloat(v.normal);
#ifdef _WIN32
        if (u > 1 || w > 1 || u < 0 || w < 0) {
            flags |= 0x400;
        }
#else
        // ORIGINAL_BEHAVIOR: [port] Linux tolerates UVs in [-0.11,1.11] and replaces zero normals;
        // Windows checks [0,1] and keeps zero normals.
        if (u > 1.11 || w > 1.11 || u < -.11 || w < -.11) {
            flags |= 0x400;
        }
        if (n == Float3{}) {
            n.z = 1.f;
        }
#endif
        put(source, 7 * count + 3 * to, normalized(n));
        if (!bump) {
            continue;
        }
        if (!(part.flags & MeshPart::TangentFrameMask)) {
            flags |= 0x800;
            continue;
        }
        if (static_cast<std::size_t>(to) < group.tangents.size()) {
            const auto& frame = group.tangents[to];
            auto t = normalized(toFloat(frame.tangent));
            auto bt = normalized(toFloat(frame.bitangent));
            put(source, 10 * count + 3 * to, t);
            put(source, 13 * count + 3 * to, bt);
            if ((part.flags & MeshPart::PrecomputedTangentsAndBounds) && (t == Float3{} || bt == Float3{})) {
                flags |= 0x800;
            }
        }
    }
    if (flags & 0x400) {
        part.flags |= MeshPart::WrapTexture;
    }
    if (bump && (flags & 0x800)
#ifdef _WIN32
        && !group.tangents.empty()
#endif
    )
        generateTangents(mesh, group, remap, source, count);

    out.vertexData.resize(out.stride() * count);
    auto* vertex = out.vertexData.data();
    for (std::size_t i = 0; i < count; ++i) {
        auto p = get(source, 3 * i);
        write(vertex, p.x);
        write(vertex, p.y);
        write(vertex, p.z);
#ifdef X3FL_D3D9
        for (std::size_t j = 0; j < 4; ++j) {
            write(vertex, source[3 * count + 4 * i + j]);
        }
        for (int a = 0; a < (bump ? 3 : 1); ++a) {
            write(vertex, get(source, (7 + 3 * a) * count + 3 * i));
        }
#else
        write(vertex, 1.0f);
        for (std::size_t j = 0; j < 4; ++j) {
            write(vertex, packHalfFloat(source[3 * count + 4 * i + j]));
        }
        for (int a = 0; a < (bump ? 3 : 1); ++a) {
            auto v = get(source, (7 + 3 * a) * count + 3 * i);
            write(vertex, packHalfFloat(v.x));
            write(vertex, packHalfFloat(v.y));
            write(vertex, packHalfFloat(v.z));
            write(vertex, std::uint16_t(0x3c00));
        }
#endif
    }
    out.indexData.resize(3 * group.faces.size() * (out.largeIndices ? 4 : 2));
    auto* index = out.indexData.data();
    for (auto& f : group.faces) {
        for (auto input : f.vertices) {
            auto output = std::max(0, remap[input]);
            if (out.largeIndices) {
                write(index, static_cast<std::uint32_t>(output));
            } else {
                write(index, static_cast<std::uint16_t>(output));
            }
        }
    }
    // Only reset entries touched by this group. A mesh can have hundreds of small groups.
    for (auto v : used) {
        remap[v] = -1;
    }
    return out;
}
}

// Linux 0x08171610 | Windows 0x004de3b0
bool prepareBodyGeometry(ModelBody& body, RenderDefinitions* definitions) {
    for (auto& mesh : body.meshes) {
        if (mesh.rendering) {
            ++mesh.renderReferences;
            continue;
        }
        auto out = std::make_shared<RenderMesh>();
        out->definitions = definitions;
        out->parts.reserve(mesh.parts.size());
        std::vector<Word> used;
        for (auto& part : mesh.parts) {
            if (part.groups.empty()) {
                return false;
            }
            auto& target = out->parts.emplace_back();
            target.groups.reserve(part.groups.size());
            system::NativeVector<Word, 0> remap(mesh.vertices.size(), -1);
            std::uint32_t flags = (body.flags & ModelBody::HasBumpMap) ? 2 : 0;
            for (auto& group : part.groups) {
                target.groups.push_back(
                    prepareGroup(mesh, part, group, body.flags & ModelBody::HasBumpMap, remap, used, flags));
                Word texture = group.material;
                if (texture < 0 || !definitions) {
                    continue;
                }
                if (body.flags & ModelBody::LocalMaterials) {
                    if (unsigned(texture) >= body.materials.size()) {
                        continue;
                    }
                    texture = body.materials[texture].texture;
                }
                if (texture >= 0) {
                    out->referencedTextures.push_back(texture);
                    definitions->changeTextureReference(texture, 1);
                }
            }
        }
        mesh.rendering = std::move(out);
        mesh.renderReferences = 1;
    }
    return true;
}

// S_3DFreePart. Linux 0x08170fb0 | Windows 0x004dd6d0
RenderMesh::~RenderMesh() {
    if (definitions) {
        for (auto id : referencedTextures) {
            definitions->changeTextureReference(id, -1);
        }
    }
}

// Linux 0x081717c0, 0x081718c0 | Windows within S_3DFreePart
void releaseBodyGeometry(ModelBody& body) {
    for (auto& mesh : body.meshes) {
        if (mesh.rendering && --mesh.renderReferences == 0 &&
            !(body.flags & ModelBody::RetainRenderGeometry)) {
            mesh.rendering.reset();
        }
    }
}
} // namespace x3fl::engine3d
