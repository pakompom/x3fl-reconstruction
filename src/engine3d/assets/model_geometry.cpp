#include "model.hpp"

#include <algorithm>
#include <cmath>

namespace x3fl::engine3d {
namespace {
// Linux 0x081850b0 | Windows 0x00482740 (X_SquareRootQ16)
Word fixedRoot(std::uint32_t value, std::uint32_t accumulator) {
    auto digit = [&](std::uint32_t bit) {
        if (value >= bit && value - bit >= accumulator) {
            value -= bit + accumulator;
            accumulator = (accumulator >> 1) | bit;
        } else {
            accumulator >>= 1;
        }
    };
    for (std::uint32_t bit = 1u << 30; bit; bit >>= 2) {
        digit(bit);
    }
    value <<= 16;
    accumulator <<= 16;
    for (std::uint32_t bit = 1u << 14; bit; bit >>= 2) {
        digit(bit);
    }
    return static_cast<Word>(accumulator);
}

template <typename F> void eachCorner(const ModelMesh& mesh, const MeshPart& part, F fn) {
    for (const auto& group : part.groups) {
        for (const auto& face : group.faces) {
            for (Word id : face.vertices) {
                fn(unpack(mesh.vertices[id].position));
            }
        }
    }
}
}

Vec3 unpack(PackedVector v) {
    return {4 * v[0], 4 * v[1], 4 * v[2]};
}

PackedVector pack(Vec3 v) {
    return {static_cast<std::int16_t>(v.x >> 2), static_cast<std::int16_t>(v.y >> 2),
            static_cast<std::int16_t>(v.z >> 2)};
}

// Linux inlined in 0x0807b090 | Windows 0x00482860 (X_NormalizeVectorComponentsFixed)
Vec3 normalizeFixedComponents(Vec3 v) {
    if (!(v.x || v.y || v.z)) {
        return {};
    }
    while (maxAbs(v) >= 0x600000) {
        v = {v.x / 4, v.y / 4, v.z / 4};
    }
    while (maxAbs(v) < 0x180000) {
        v = {wrap(4LL * v.x), wrap(4LL * v.y), wrap(4LL * v.z)};
    }
    auto z2 = fixedMul(v.z, v.z);
    auto sum = static_cast<std::uint32_t>(add(add(fixedMul(v.x, v.x), fixedMul(v.y, v.y)), z2));
#ifdef _WIN32
    Word divisor = fixedRoot(sum, 0);
#else
    // ORIGINAL_BUG: [port] The Linux assembly reads EAX before initializing its root accumulator.
    // At this inlined call site EAX contains the squared Z component; Windows starts from zero.
    Word divisor = fixedRoot(sum, static_cast<std::uint32_t>(z2));
#endif
    return {fixedDiv(v.x, divisor), fixedDiv(v.y, divisor), fixedDiv(v.z, divisor)};
}

// Linux 0x0807b090 | Windows 0x0049abb0
void generateMissingNormal(ModelMesh& mesh, Word a, Word b, Word c) {
    auto& vertex = mesh.vertices[a];
    if (vertex.normal != PackedVector{}) {
        return;
    }
    Vec3 p = unpack(vertex.position);
    Vec3 e1 = unpack(mesh.vertices[b].position) - p;
    Vec3 e2 = unpack(mesh.vertices[c].position) - p;
    Vec3 n = normalizeFixedComponents(cross(e1, e2));
    if (vertex.smoothingGroup) {
        Word divisor = fixedMul(length(e1), length(e2));
        Word ratio = divisor ? fixedDiv(dot(e1, e2), divisor) : 0;
        Word angle = acosFromTable(ratio);
        n = scale(n, angle);
    }
    // ORIGINAL_BEHAVIOR: Subsequent triangles skip this vertex once its packed normal is nonzero.
    vertex.normal = pack(n);
}

// Linux 0x0807aee0 | Windows 0x0049a8c0
void computeCentroid(const ModelMesh& mesh, MeshPart& part) {
    Word corners = 0;
    Word weight = kFixedOne;
    for (const auto& g : part.groups) {
        corners = add(corners, wrap(3LL * static_cast<Word>(g.faces.size())));
    }
    while (corners > 16384) {
        corners >>= 1;
        weight /= 2;
    }
    part.centroid = {};
    eachCorner(mesh, part, [&](Vec3 p) { part.centroid = part.centroid + scale(p, weight); });
    if (corners) {
        part.centroid = scaleRatio(part.centroid, 1, corners);
    }
}

// Linux 0x08078d40 | Windows 0x00498b40
void computeBounds(const ModelMesh& mesh, MeshPart& part) {
    Vec3 lo{kFixedOne, kFixedOne, kFixedOne};
    Vec3 hi{-kFixedOne, -kFixedOne, -kFixedOne};
    eachCorner(mesh, part, [&](Vec3 p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    });
    auto half = [](Vec3 p) { return Vec3{p.x >> 1, p.y >> 1, p.z >> 1}; };
    part.boundsCenter = half(hi + lo);
    // ORIGINAL_BEHAVIOR: Empty parts retain negative half-extents from the initial min/max pair.
    part.halfExtent = half(hi - lo);
}

// Linux 0x0807adb0 | Windows 0x0049a700
Word maxVertexExtent(const ModelMesh& mesh, const MeshPart& part) {
    Word extent = 0;
    eachCorner(mesh, part, [&](Vec3 p) { extent = std::max(extent, maxAbs(p - part.centroid)); });
    return extent;
}

// Linux 0x08078c80 | Windows 0x00498a80
Vec3 maxPartExtents(const ModelMesh& mesh) {
    Vec3 result{};
    for (const auto& part : mesh.parts) {
        auto c = part.boundsCenter;
        auto e = part.halfExtent + Vec3{wrappingAbs(c.x), wrappingAbs(c.y), wrappingAbs(c.z)};
        result = {std::max(result.x, e.x), std::max(result.y, e.y), std::max(result.z, e.z)};
    }
    return result;
}

} // namespace x3fl::engine3d
