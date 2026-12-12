#include "engine3d/assets/body_store.hpp"
#include "engine3d/assets/render_definitions.hpp"
#include "scene_graph.hpp"
#include "texture_animations.hpp"
#include "types/object_types.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
constexpr types::NameValue kAtlasNames[]{{"ICONTYPE_GUI", 0},
                                         {"ICONTYPE_QMEXTRA", 1},
                                         {"ICONTYPE_GUI2", 2},
                                         {"ICONTYPE_HUD", 3},
                                         {"ICONTYPE_WEAPON", 4}};
constexpr types::NameValue kIconFlags[]{{"NULL", 0}};

Word asFixed(Word v) {
    return static_cast<Word>(static_cast<std::uint32_t>(v) << 16);
}

// Linux 0x080608d0, 0x080609d0 | Windows 0x00483870, 0x004839f0
bool iconUV(const IconAtlas& atlas, Word iconId, Word x, Word y, Word us, Word vs, bool subrect, Basis& out) {
    auto found = std::ranges::find(atlas.icons, iconId, &AtlasIcon::id);
    if (found == atlas.icons.end()) {
        return false;
    }
    auto& icon = *found;
    // TC_InitUVScaleAndTranslation. Linux 0x080cebf0 | Windows inside B3DB_GetIconUV
    out.rows[0][0] = subrect ? mulDiv(us, asFixed(icon.width), asFixed(atlas.width))
                             : fixedDiv(asFixed(icon.width), asFixed(atlas.width));
    out.rows[1][1] = subrect ? mulDiv(vs, asFixed(icon.height), asFixed(atlas.height))
                             : fixedDiv(asFixed(icon.height), asFixed(atlas.height));
    out.rows[2] = {fixedDiv(asFixed(add(icon.x, x)), asFixed(atlas.width)),
                   fixedDiv(asFixed(add(icon.y, y)), asFixed(atlas.height)), kFixedOne, 0};
    return true;
}

void applyAtlasTransform(SceneGraph& graph, SceneInstance& node, Word texture, const Basis& transform) {
    static const TextureAnimations empty;
    const auto& animations = graph.textureAnimations ? *graph.textureAnimations : empty;
    animations.setTextureCoords(node, static_cast<std::int16_t>(texture), transform, graph.jobs.clock);
    node.scale = {transform.rows[0][0], transform.rows[1][1], kFixedOne};
}

// Linux 0x08060af0, 0x08060b70 | Windows 0x00483b80, 0x00483bf0
void applyIcon(SceneGraph& graph, SceneInstance& node, const RenderDefinitions& defs, Word atlasId,
               Word iconId, Word x, Word y, Word uScale, Word vScale, bool subrect) {
    if (static_cast<std::uint32_t>(atlasId) < defs.icons.size()) {
        const auto& atlas = defs.icons[atlasId];
        Basis transform{};
        if (iconUV(atlas, iconId, x, y, uScale, vScale, subrect, transform)) {
            applyAtlasTransform(graph, node, atlas.texture, transform);
        }
    }
    // ORIGINAL_BEHAVIOR: Even an unknown icon changes the two instrument rendering flags.
    node.flags2 |= (InstanceFlag2::UseSceneBuffer | InstanceFlag2::UseAtlasRect);
}
}

// Linux 0x08060480 | Windows 0x00483440
bool RenderDefinitions::readIcons(types::EgoReader* file) {
    if (!file) {
        return false;
    }
    for (auto& atlas : icons) {
        atlas.icons.clear();
    }
    for (;;) {
        Word index = file->namedInteger(kAtlasNames);
        if (file->failed()) {
            return true;
        }
        if (static_cast<std::uint32_t>(index) >= icons.size()) {
            continue;
        }
        auto& atlas = icons[index];
        atlas.texture = textureId(file->string());
        atlas.width = file->integer();
        atlas.height = file->integer();
        Word count = file->integer();
        atlas.icons.clear();
        for (Word i = 0; i < count && !file->failed(); ++i) {
            auto& icon = atlas.icons.emplace_back();
            std::string unknown;
            icon.id = file->namedInteger(types::iconNames(), &unknown);
            if (!unknown.empty()) {
                icon.id = 0;
            }
            icon.flags = file->flags(kIconFlags);
            icon.x = file->integer();
            icon.y = file->integer();
            icon.width = file->integer();
            icon.height = file->integer();
        }
        if (file->failed()) {
            return false;
        }
    }
}

// Linux 0x08060af0 | Windows 0x00483b80
void SceneGraph::setIcon(SceneInstance& node, Word atlas, Word icon) {
    applyIcon(*this, node, bodies_.rendering(), atlas, icon, 0, 0, kFixedOne, kFixedOne, false);
}

// B3D_InstSetAtlasRect. Linux 0x08060c10 | Windows 0x00483c70
void SceneGraph::setAtlasRect(SceneInstance& node, Word id, Word x, Word y, Word width, Word height) {
    const auto& atlases = bodies_.rendering().icons;
    if (static_cast<unsigned>(id) >= atlases.size()) {
        return;
    }
    const auto& atlas = atlases[id];
    Basis transform{};
    transform.rows[0][0] = fixedDiv(asFixed(width), asFixed(atlas.width));
    transform.rows[1][1] = fixedDiv(asFixed(height), asFixed(atlas.height));
    transform.rows[2] = {fixedDiv(asFixed(x), asFixed(atlas.width)),
                         fixedDiv(asFixed(y), asFixed(atlas.height)), kFixedOne, 0};
    applyAtlasTransform(*this, node, atlas.texture, transform);
    node.flags2 |= (InstanceFlag2::UseSceneBuffer | InstanceFlag2::UseAtlasRect);
}

// Linux 0x08060b70 | Windows 0x00483bf0
void SceneGraph::setIconSubrect(SceneInstance& node, Word atlas, Word icon, Word x, Word y, Word u, Word v) {
    applyIcon(*this, node, bodies_.rendering(), atlas, icon, x, y, u, v, true);
}
} // namespace x3fl::engine3d
