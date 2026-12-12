#include "scene_buffers.hpp"

#include "engine3d/assets/body_store.hpp"
#include "engine3d/scene/texture_animations.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
template <class T> bool inRange(Word i, const T& items) {
    return static_cast<unsigned>(i) < items.size();
}

// B3D_ResolvePartMaterial. Linux 0x0807a3d0 | Windows in B3DB_GetOrCreateSceneBodyBatch 0x004858a0
std::int16_t resolveTexture(const FaceGroup& group, const ModelBody& body, const RenderDefinitions& defs) {
    if (group.material < 0) {
        return std::int16_t(group.material);
    }
    if (!(body.flags & ModelBody::LocalMaterials)) {
        return inRange(group.material, defs.materials) ? defs.materials[group.material].texture : 0;
    }
    if (!inRange(group.material, body.materials)) {
        return 0;
    }
    const auto& mat = body.materials[group.material];
    if (!(mat.flags & MPF_USEFXSHADER)) {
        return mat.texture;
    }
    auto* diffuse = mat.shader ? mat.shader->parameter(ShaderParamId::DiffuseTexture) : nullptr;
    return diffuse ? std::int16_t(diffuse->integer) : 0;
}

// B3DB_FilterSceneBufferBody / B3DB_IsSceneBufferEligible. Linux 0x08062930, 0x08062a90 | Windows 0x00485b70, in 0x00485c10
bool eligible(SceneInstance& node, const SceneInstance& camera, BodyStore& bodies) {
    if (node.bodyId < 0 || !(node.flags & InstanceFlag::Visible)) {
        return false;
    }
    if ((node.flags & InstanceFlag::RollTowardCamera) ||
        ((camera.cameraFlags & CameraFlag::WrapStarfield) && (node.flags & InstanceFlag::StarfieldStreak))) {
        return true;
    }
    if (!(node.flags2 & InstanceFlag2::UseSceneBuffer)) {
        return false;
    }
    auto reject = [&] {
        node.flags2 &= ~InstanceFlag2::UseSceneBuffer;
        return false;
    };
    // ORIGINAL_BEHAVIOR: Body 225 is permanently excluded from explicit batching, regardless of polygon count.
    if (node.bodyId == 225) {
        return reject();
    }
    if (auto* body = bodies.load(node.bodyId)) {
        for (auto& mesh : body->meshes) {
            for (auto& part : mesh.parts) {
                for (auto& group : part.groups) {
                    if (group.faces.size() > 55) {
                        return reject();
                    }
                }
            }
        }
    }
    return true;
}

// S_3DUpdateSceneBuffer. Linux 0x081740a0 | Windows 0x004e0c40
void append(MaterialBatch& material, std::size_t capacity, const SceneInstance& node, const FaceGroup& group,
            const ModelMesh& mesh, const FloatMatrix& transform) {
    if (!material.buffer) {
        material.buffer = system::makeRecord<SceneBatchBuffer, 6, 16>();
        material.buffer->capacity = material.verticesPerInstance * capacity;
#ifdef _WIN32
        material.buffer->vertices.reserve(material.buffer->capacity);
#endif
    }
    const Basis* uv = nullptr;
    if ((material.materialFlags & ModelMaterial::AnimatedTextureTransform) ||
        (node.flags2 & InstanceFlag2::HasTextureTransform)) {
        auto anim = std::ranges::find(node.textures, -Word(material.texture), &InstanceTexture::definition);
        if (anim != node.textures.end()) {
            uv = &anim->uv;
        }
    }
    const auto color = std::uint32_t(node.alphaOverride ? node.alphaOverride : 255) << 24;
    for (const auto& face : group.faces) {
        if (!std::ranges::all_of(face.vertices, [&](auto i) { return inRange(i, mesh.vertices); })) {
            continue;
        }
        for (Word i : face.vertices) {
            auto& v = mesh.vertices[i];
            auto p = toFloat(v.position);
            const auto& m = transform.row;
            auto component = [&](int j) { return p.x * m[0][j] + p.y * m[1][j] + p.z * m[2][j] + m[3][j]; };
            float u = v.uv.u / 65536.f;
#ifdef _WIN32
            float t = v.uv.v / 65536.f;
#else
            // ORIGINAL_BUG: [port] Only the Linux batched V coordinate uses 65537 as its divisor.
            float t = v.uv.v / 65537.f;
#endif
            std::array<float, 2> coords{u, t};
            if (uv) {
                for (int axis = 0; axis < 2; ++axis) {
                    coords[axis] = u * (uv->rows[0][axis] / 65536.f) + t * (uv->rows[1][axis] / 65536.f) +
                                   uv->rows[2][axis] / 65536.f;
                }
            }
            material.buffer->vertices.push_back({{component(0), component(1), component(2)}, coords, color});
        }
    }
}
}

// SC3D_SubmitInstancesAndSceneBuffers. Linux 0x08077d60 | Windows 0x00497e00
void QueuedMeshParts::recycle() {
    free_.splice(free_.end(), active_);
}

// B3DB_AllocQueuedMeshPart. Linux inlined in I3D_DrawInstanceTree 0x08076aa0 | Windows 0x00494690
void QueuedMeshParts::add(const DrawPart& draw, MeshPart& part) {
    if (free_.empty()) {
        active_.emplace_back();
    } else {
        active_.splice(active_.end(), free_, free_.begin());
    }
    auto& entry = active_.back();
    entry.draw.emplace(draw);
    // ORIGINAL_BEHAVIOR: The queue does not retain a temporary fog-pass bit from the instance tree.
    entry.draw->fogPass = false;
    entry.part = &part;
}

// S3D_DrawInstanceMeshPart. Linux 0x081775f0 | Windows 0x004e7430
void QueuedMeshParts::drawPart(const DrawPart& draw, MeshPart& part, SceneView& view, BodyStore& bodies,
                               SceneRenderDevice& device) {
    if (part.flags & 0x40) {
        if (!bodies.load(draw.node.bodyId)) {
            return;
        }
        part.flags &= ~0x40u;
    }
    if (!(part.flags & 0x10000)) {
        device.draw(view, draw);
    }
}

// B3DB_SortQueuedMeshPartsByDepth / B3DB_DrawQueuedMeshParts. Linux 0x08097150, 0x08097590 | Windows 0x00497ae0, 0x00497ba0
void QueuedMeshParts::submit(SceneView& view, BodyStore& bodies, SceneGraph& graph,
                             SceneRenderDevice& device) {
    const bool nearFirst = view.camera.cameraFlags & CameraFlag::SortNearFirst;
    // ORIGINAL_BEHAVIOR: Equal depths preserve submission order in either sort direction.
    active_.sort([nearFirst](const Entry& a, const Entry& b) {
        return nearFirst ? a.draw->depth < b.draw->depth : a.draw->depth > b.draw->depth;
    });
    SceneInstance* previous = nullptr;
    for (auto& record : active_) {
        const auto& draw = *record.draw;
        if (previous != &draw.node) {
            previous = &draw.node;
            if (graph.textureAnimations) {
                for (auto& t : previous->textures) {
                    if (graph.textureAnimations->update(t, view.clock)) {
                        previous->flags |= 0x2000;
                    }
                }
            }
        }
        // ORIGINAL_BEHAVIOR: Queue records are created with flags zero. Disabling render bit 4 still
        // forces the mesh part's 0x20000 flag, which persists on the shared part after submission.
        if (view.options.renderFlags & 4) {
            record.part->flags &= ~0x20000u;
        } else {
            record.part->flags |= 0x20000u;
        }
        drawPart(draw, *record.part, view, bodies, device);
    }
}

// B3DB_GetOrCreateSceneBodyBatch, B3DB_GetOrCreateMaterialSceneBuffer. Linux 0x08062700, 0x08062670 | Windows 0x004858a0, 0x004857e0
BodyBatch* SceneBuffers::findOrCreate(SceneInstance& node, BodyStore& bodies) {
    auto found = std::ranges::find(batches_, node.bodyId, &BodyBatch::body);
    if (found != batches_.end()) {
        return &*found;
    }
    auto& batch = batches_.emplace_back();
    batch.body = node.bodyId;
    batch.instanceFlags = node.flags;
    batch.instanceFlags2 = node.flags2;
    auto* body = bodies.load(node.bodyId);
    if (!body) {
        return &batch;
    }
    batch.bodyFlags = body->flags;
    const auto& defs = bodies.rendering();
    // ORIGINAL_BEHAVIOR: The budget includes the vertex count of every LOD, even though only one LOD is submitted.
    for (const auto& mesh : body->meshes) {
        for (const auto& part : mesh.parts) {
            for (const auto& group : part.groups) {
                auto texture = resolveTexture(group, *body, defs);
                if (texture <= 0) {
                    batches_.pop_back();
                    return nullptr;
                }
                auto mat = std::ranges::find(batch.materials, texture, &MaterialBatch::texture);
                if (mat == batch.materials.end()) {
                    auto& item = batch.materials.emplace_back();
                    item.texture = texture;
                    mat = std::prev(batch.materials.end());
                    if (body->flags & ModelBody::LocalMaterials) {
                        const auto& source = body->materials[group.material];
                        if (source.shader) {
                            item.effect = source.shader->effect;
                        }
                    }
                }
                // ORIGINAL_BEHAVIOR: Keep the first effect, but let later groups fill zero flags.
                if (!mat->materialFlags) {
                    mat->materialFlags = body->flags & ModelBody::LocalMaterials
                                             ? body->materials[group.material].flags
                                             : defs.materials[group.material].flags;
                }
                mat->verticesPerInstance += group.faces.size() * 3;
                batch.verticesPerInstance += group.faces.size() * 3;
            }
        }
    }
    return &batch;
}

// B3DB_RemoveBodyFromSceneBatches. Linux 0x08062f10 | Windows 0x00485fa0
void SceneBuffers::removeBody(Word id) {
    batches_.remove_if([id](const BodyBatch& batch) { return batch.body == id; });
}

// B3DB_ResetSceneBuffers, CountSceneBufferInstance, PrioritizeSceneBuffers. Linux 0x08062a40, 0x08062b20, 0x08062b90 | Windows 0x00485c10, 0x00485c90
void SceneBuffers::prepare(const SceneView& view, BodyStore& bodies, Word renderPass) {
    for (auto& batch : batches_) {
        batch.visible = 0;
        batch.started = false;
        batch.selected = false;
        for (auto& material : batch.materials) {
            if (material.buffer) {
                material.buffer->vertices.clear();
            }
        }
    }
    for (auto* node : view.scene.instances) {
        if (node->renderPass == renderPass && eligible(*node, view.camera, bodies)) {
            if (auto* batch = findOrCreate(*node, bodies)) {
                ++batch->visible;
            }
        }
    }
    for (auto& batch : batches_) {
        batch.priority = batch.visible <= 1 ? 0 : 100 * batch.verticesPerInstance + batch.visible;
    }

    // X_SortLinkedListByKey inserts displaced entries before existing equal keys.
    if (!batches_.empty()) {
        for (auto current = batches_.begin(), next = std::next(current); next != batches_.end();) {
            if (next->priority <= current->priority) {
                current = next++;
                continue;
            }
            auto before =
                std::ranges::find_if(batches_, [&](auto& b) { return b.priority <= next->priority; });
            auto move = next++;
            batches_.splice(before, batches_, move);
        }
    }
    std::size_t vertices = 0;
    for (auto& batch : batches_) {
        if (batch.priority) {
            auto cost = batch.verticesPerInstance * batch.visible;
            if (cost <= 30960 - vertices) {
                batch.selected = true;
                vertices += cost;
            }
        }
    }
}

// B3DB_QueueSceneBufferInstance. Linux 0x08062c20 | Windows 0x00485d00
bool SceneBuffers::queue(SceneInstance& node, const SceneView& view, BodyStore& bodies) {
    if (!eligible(node, view.camera, bodies)) {
        return false;
    }
    auto* batch = findOrCreate(node, bodies);
    // ORIGINAL_BUG: This check precedes the per-pass counter reset and admits one excess instance.
    if (!batch || !batch->selected || batch->queued > batch->capacity) {
        return false;
    }
    if (!batch->started) {
        if (!batch->capacity) {
            batch->capacity = (batch->instanceFlags & InstanceFlag::StarfieldStreak)    ? 512
                              : (batch->instanceFlags & InstanceFlag::RollTowardCamera) ? 256
                                                                                        : 1024;
        }
        batch->queued = 0;
    }
    if (auto* body = bodies.load(node.bodyId); body && inRange(node.bodyPartIndex, body->meshes)) {
        const auto& mesh = body->meshes[node.bodyPartIndex];
        auto transform = (node.flags2 & InstanceFlag2::UseAtlasRect)
                             ? instanceTransformMatrix(view, {node, *body, mesh, 0, 0, false})
                             : instanceWorldMatrix(node, view.scene.systemScale);
        for (const auto& part : mesh.parts) {
            for (const auto& group : part.groups) {
                auto texture = resolveTexture(group, *body, bodies.rendering());
                if (texture <= 0) {
                    return false;
                }
                auto mat = std::ranges::find(batch->materials, texture, &MaterialBatch::texture);
                if (mat == batch->materials.end()) {
                    auto& extra = batch->materials.emplace_back();
                    extra.texture = texture;
                    mat = std::prev(batch->materials.end());
                }
                append(*mat, batch->capacity, node, group, mesh, transform);
            }
        }
    }
    batch->started = true;
    ++batch->queued;
    return true;
}

// B3DB_DrawSceneBuffers. Linux 0x08062df0 | Windows in SC3D_SubmitInstancesAndSceneBuffers 0x00497e00
void SceneBuffers::draw(const SceneView& view, SceneRenderDevice& device) const {
    for (const auto& batch : batches_) {
        if (batch.started) {
            for (const auto& material : batch.materials) {
                if (material.buffer && !material.buffer->vertices.empty()) {
                    device.drawBatch(view, batch, material);
                }
            }
        }
    }
}
} // namespace x3fl::engine3d
