#pragma once

#include "engine3d/assets/model.hpp"
#include "system/record_allocator.hpp"

#include <span>

namespace x3fl::engine3d {

struct Float3 {
    float x{};
    float y{};
    float z{};
    bool operator==(const Float3&) const = default;
};

Float3 operator+(Float3 a, Float3 b);
Float3 operator*(Float3 a, float scale);

constexpr Float3 operator-(Float3 a, Float3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

constexpr float dot(Float3 a, Float3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

constexpr Float3 cross(Float3 a, Float3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Float3 normalized(Float3 v);
Float3 toFloat(PackedVector v);

struct RenderGroup {
#ifndef _WIN32
    // Account for the retail S3DGeometryBuffer and its staging layout.
    system::RecordCharge<6, 44> geometry{true};
#endif
    Word material{};
    std::uint32_t vertexCount{};
    bool usesTangents{};
    bool largeIndices{};
    std::vector<std::uint8_t> vertexData;
    std::vector<std::uint8_t> indexData;
    std::vector<Word> boneRemap;

    std::size_t stride() const {
#ifdef X3FL_D3D9
        return usesTangents ? 64 : 40; // Full precision input for D3DXCleanMesh and CloneMesh.
#else
        return usesTangents ? 48 : 32;
#endif
    }

    std::size_t indices() const {
        return indexData.size() / (largeIndices ? 4 : 2);
    }
};

struct RenderPart {
    system::RecordCharge<6, 24> record{true};
#ifdef _WIN32
    using Groups = std::vector<RenderGroup, system::RecordAllocator<RenderGroup, 6, 424>>;
#else
    using Groups = std::vector<RenderGroup, system::RecordAllocator<RenderGroup, 6, 420>>;
#endif
    Groups groups;
};

struct RenderMesh {
#ifdef _WIN32
    system::RecordCharge<6, 76> record{true};
#else
    system::RecordCharge<6, 80> record{true};
#endif
    std::vector<RenderPart> parts;
    RenderDefinitions* definitions{};
    std::vector<Word> referencedTextures;
    ~RenderMesh();
};

std::uint16_t packHalfFloat(float value);
bool prepareBodyGeometry(ModelBody& body, RenderDefinitions* definitions = nullptr);
void releaseBodyGeometry(ModelBody& body);

} // namespace x3fl::engine3d
