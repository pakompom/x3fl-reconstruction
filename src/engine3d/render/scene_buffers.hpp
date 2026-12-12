#pragma once

#include "renderer.hpp"

#include <list>

namespace x3fl::engine3d {

struct SceneBatchVertex {
    Float3 position;
    std::array<float, 2> uv;
    std::uint32_t color;
};

static_assert(sizeof(SceneBatchVertex) == 24);

struct SceneBatchBuffer {
    std::size_t capacity{};
#ifdef _WIN32
    system::NativeVector<SceneBatchVertex, 6> vertices;
#else
    std::vector<SceneBatchVertex> vertices;
#endif
};

struct SceneParticles {
    static constexpr std::size_t kCapacity = effects::ParticleBuffer::kPoolLimit * 6;
    effects::ParticleBuffer geometry;
#ifndef _WIN32
    // The GL port retains a full CPU staging area next to the dynamic device buffer.
    system::RecordCharge<6, kCapacity * sizeof(effects::ParticleVertex)> staging{true};
#endif
};

struct MaterialBatch {
    std::int16_t texture{};
    std::uint32_t materialFlags{};
    std::string effect;
    std::size_t verticesPerInstance{};
    std::shared_ptr<SceneBatchBuffer> buffer;
};

struct BodyBatch {
    Word body{};
    std::uint32_t instanceFlags{};
    std::uint32_t instanceFlags2{};
    std::uint32_t bodyFlags{};
    std::size_t capacity{};
    std::size_t visible{};
    std::size_t queued{};
    std::size_t verticesPerInstance{};
    std::size_t priority{};
    bool selected{};
    bool started{};
    std::vector<MaterialBatch> materials;
};

class QueuedMeshParts {
public:
    void recycle();
    void add(const DrawPart& draw, MeshPart& part);
    void submit(SceneView&, BodyStore&, SceneGraph&, SceneRenderDevice&);
    static void drawPart(const DrawPart&, MeshPart&, SceneView&, BodyStore&, SceneRenderDevice&);

private:
    struct Entry {
        std::optional<DrawPart> draw;
        MeshPart* part{};
    };

    using List = std::list<Entry, system::RecordAllocator<Entry, 2, 28>>;
    List active_;
    List free_;
};

class SceneBuffers {
public:
    void removeBody(Word id);
    void prepare(const SceneView&, BodyStore&, Word renderPass);
    bool queue(SceneInstance&, const SceneView&, BodyStore&);
    void draw(const SceneView&, SceneRenderDevice&) const;

private:
    BodyBatch* findOrCreate(SceneInstance&, BodyStore&);
    std::list<BodyBatch> batches_;
};

} // namespace x3fl::engine3d
