#include "engine3d/assets/body_store.hpp"
#include "scene_graph.hpp"
#include "texture_animations.hpp"

namespace x3fl::engine3d {

// S3D_PrepareBodyMaterialTextures. Linux 0x081711c0 | Windows 0x004dd920
void SceneGraph::prepareBodyMaterialTextures(const ModelBody& body) {
    auto& defs = bodies_.rendering();
    auto prepare = [&](Word id, Word flags) {
        defs.setTextureFlags(id, flags);
        if (loadOriginalTexture) {
            loadOriginalTexture(static_cast<std::int16_t>(id));
        }
    };
    auto anim = [&](Word id, Word flags) {
        // TC_SetAnimationTextureFlags. Linux 0x080cf400 | Windows in S3D_PrepareBodyMaterialTextures
        const auto* d = textureAnimations ? textureAnimations->find(id) : nullptr;
        if (!d) {
            return;
        }
        auto frame = [&](int texture) {
            if (texture <= 0) {
                return;
            }
            // ORIGINAL_BEHAVIOR: With no owner flags, the first nonzero catalog flags carry over
            // to every later texture in the animation.
            if (!flags && unsigned(texture) < defs.materials.size()) {
                flags = defs.materials[texture].flags;
            }
            prepare(texture, flags);
        };
        frame(d->first);
        frame(d->last);
        for (auto& tile : d->tiles) {
            frame(tile.texture);
        }
        for (auto step : d->steps) {
            frame(step);
        }
        for (auto& item : d->frames) {
            frame(item.texture);
        }
    };
    for (auto& mesh : body.meshes) {
        for (auto& part : mesh.parts) {
            for (auto& group : part.groups) {
                Word id = group.material;
                if (id < 0) {
                    Word flags = 0;
                    if ((body.flags & ModelBody::LocalMaterials) && !body.materials.empty()) {
                        const ModelMaterial* owner = &body.materials.front();
                        for (auto& m : body.materials) {
                            bool used = m.texture == id;
                            if (m.shader) {
                                used = false;
                                for (auto semantic :
                                     {ShaderParamId::DiffuseTexture, ShaderParamId::BumpTexture}) {
                                    auto* p = m.shader->parameter(semantic);
                                    if (p && p->type == ShaderParamType::Integer && p->integer == id) {
                                        used = true;
                                    }
                                }
                            }
                            if (used) {
                                owner = &m;
                                break;
                            }
                        }
                        flags = owner->flags;
                    }
                    anim(sub(0, id), flags);
                } else if (body.flags & ModelBody::LocalMaterials) {
                    if (unsigned(id) >= body.materials.size()) {
                        continue;
                    }
                    const auto& m = body.materials[id];
                    if (m.shader) {
                        for (const auto& p : m.shader->parameters) {
                            if (p.type != ShaderParamType::Integer || !p.integer ||
                                !isMaterialTexture(p.nameId)) {
                                continue;
                            }
                            int texture = p.integer;
                            if (p.nameId <= ShaderParamId::BumpTexture && texture < 0 && id) {
                                texture = id;
                            }
                            prepare(texture, m.flags);
                        }
                    } else {
                        for (auto texture : {m.texture, m.bumpMap, m.environmentMap, m.lightMap}) {
                            if (texture > 0) {
                                prepare(texture, m.flags);
                            }
                        }
                        // ORIGINAL_BUG: A positive MAT6 specular map causes another light-map preload.
                        if (m.specularMap > 0) {
                            prepare(m.lightMap, m.flags);
                        }
                    }
                } else if (unsigned(id) < defs.materials.size()) {
                    auto& m = defs.materials[id];
                    for (auto texture : {m.texture, m.bumpMap, m.lightMap, m.specularMap, m.environmentMap}) {
                        if (texture > 0) {
                            prepare(texture, m.flags);
                        }
                    }
                } else if (loadOriginalTexture) {
                    loadOriginalTexture(static_cast<std::int16_t>(id));
                }
            }
        }
    }
}

} // namespace x3fl::engine3d
