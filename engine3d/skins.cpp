#include "render_definitions.hpp"

#include <algorithm>

namespace x3fl::engine3d {

// B3DB_LoadSkins. Linux 0x08060d90 | Windows 0x00483e30
bool RenderDefinitions::readSkins(types::EgoReader* file) {
    skins.clear();
    if (!file) {
        return false;
    }
    const int count = file->integer();
    for (int i = 0; i < count && !file->failed(); ++i) {
        auto& skin = skins.emplace_back();
        skin.id = file->integer();
        skin.name = file->string();
        int pairs = file->integer();
        for (int j = 0; j < pairs && !file->failed(); ++j) {
            auto source = static_cast<std::int16_t>(textureId(file->string()));
            auto replacement = static_cast<std::int16_t>(textureId(file->string()));
            skin.remap.emplace_back(source, replacement);
        }
    }
    return !file->failed();
}

// B3DB_FindSkin / B3DB_GetSkinTextureName. Linux 0x080612f0, 0x08061330 | Windows lookup in 0x004e1470
const Skin* RenderDefinitions::findSkin(int id) const {
    auto found = std::ranges::find(skins, id, &Skin::id);
    return found == skins.end() ? nullptr : &*found;
}

// B3DB_RemapSkinTexture. Linux 0x08061380 | Windows inline in 0x004e1470
Word RenderDefinitions::remapSkinTexture(Word skinId, Word texture) const {
    if (const auto* skin = findSkin(skinId)) {
        for (auto [source, replacement] : skin->remap) {
            if (source == texture) {
                return replacement;
            }
        }
    }
    return texture;
}

// TC_SetTextureFlags. Linux 0x080ce050 | Windows 0x00513520
void RenderDefinitions::setTextureFlags(Word id, Word flags) const {
    if (!flags || unsigned(id) >= textures.size()) {
        return;
    }
    auto& stored = textures[id].flags;
    stored = flags | (stored & TextureEntry::Persistent);
    if (unsigned(id) < materials.size()) {
        constexpr auto kInheritedMaterialFlags = MPF_WIREFRAME | MPF_2SIDED | MPF_NOFILTERING |
                                                 MPF_FONTSCALE | MPF_READABLE | MPF_WRITEABLE |
                                                 MPF_TEXTUREALPHA | MPF_GENERATED;
        stored |= materials[id].flags & kInheritedMaterialFlags;
    }
}
} // namespace x3fl::engine3d
