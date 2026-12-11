#include "render_definitions.hpp"

#include <algorithm>
#include <charconv>

namespace x3fl::engine3d {
namespace {
using types::EgoReader;
using types::NameValue;

constexpr NameValue kMaterialFlags[]{{"MPF_NULL", MPF_NULL},
                                     {"MPF_ALPHATEST", MPF_ALPHATEST},
                                     {"MPF_DESTINATIONBLEND", MPF_DESTINATIONBLEND},
                                     {"MPF_ALPHABLEND", MPF_ALPHABLEND},
                                     {"MPF_WIREFRAME", MPF_WIREFRAME},
                                     {"MPF_2SIDED", MPF_2SIDED},
                                     {"MPF_TEXTURE_NOTSWAPABLE", MPF_TEXTURE_NOTSWAPABLE},
                                     {"MPF_MULTIPLY2X", MPF_MULTIPLY2X},
                                     {"MPF_MULTIPLY", MPF_MULTIPLY},
                                     {"MPF_NOFILTERING", MPF_NOFILTERING},
                                     {"MPF_SRCCOLOR", MPF_SRCCOLOR},
                                     {"MPF_ENVMAP", MPF_ENVMAP},
                                     {"MPF_BUMPMAP", MPF_BUMPMAP},
                                     {"MPF_LIGHTMAP", MPF_LIGHTMAP},
                                     {"MPF_BESTQUALITY", MPF_BESTQUALITY},
                                     {"MPF_FONTSCALE", MPF_FONTSCALE},
                                     {"MPF_READABLE", MPF_READABLE},
                                     {"MPF_WRITEABLE", MPF_WRITEABLE},
                                     {"MPF_AUTOFREE", MPF_AUTOFREE},
                                     {"MPF_RADIOSITY", MPF_RADIOSITY},
                                     {"MPF_TEXTUREALPHA", MPF_TEXTUREALPHA},
                                     {"MPF_IMPORTPICTURE", MPF_IMPORTPICTURE},
                                     {"MPF_GENERATED", MPF_GENERATED},
                                     {"MPF_XBOX_NOCOMPRESS", MPF_XBOX_NOCOMPRESS},
                                     {"MPF_USEFXSHADER", MPF_USEFXSHADER},
                                     {"MPF_HAZE", MPF_HAZE}};
constexpr NameValue kRed[]{{"HSPEC_R", 255}, {"MSPEC_R", 76}, {"LSPEC_R", 0},   {"HMETL_R", 200},
                           {"MMETL_R", 138}, {"LMETL_R", 76}, {"HIH_COL", 192}, {"LOW_COL", 64}};
constexpr NameValue kGreen[]{{"HSPEC_R", 255}, {"MSPEC_R", 76},  {"LSPEC_R", 0},   {"HSPEC_G", 255},
                             {"MSPEC_G", 76},  {"LSPEC_G", 0},   {"HMETL_G", 200}, {"MMETL_G", 138},
                             {"LMETL_G", 76},  {"HIH_COL", 192}, {"LOW_COL", 64}};
constexpr NameValue kBlue[]{{"HSPEC_R", 255}, {"MSPEC_R", 76},  {"LSPEC_R", 0},   {"HSPEC_B", 204},
                            {"MSPEC_B", 61},  {"LSPEC_B", 0},   {"HMETL_B", 200}, {"MMETL_B", 138},
                            {"LMETL_B", 76},  {"HIH_COL", 192}, {"LOW_COL", 64}};
constexpr NameValue kAmbient[]{{"HAMB", 64}, {"MAMB", 37}, {"LAMB", 21}, {"AMBC", 32}};
constexpr NameValue kDiffuse[]{{"DIF_COL", 32}};
constexpr NameValue kOpacity[]{{"TRANSP_NONE", 255}};
constexpr NameValue kShine[]{{"LSHINY", 255}, {"MSHINY", 127}, {"HSHINY", 0}};
constexpr NameValue kParticleFlags[]{{"NULL", 0}};
constexpr NameValue kEmitterFlags[]{
    {"PEDF_2D", ParticleEmitter::PEDF_2D}, {"PEDF_TRAIL", ParticleEmitter::PEDF_TRAIL}, {"NULL", 0}};

bool sameTexture(std::string_view a, std::string_view b) {
    auto fold = [](char c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : int(c); };
    return std::ranges::equal(a, b, [&](char left, char right) { return fold(left) == fold(right); });
}
}

// TC_AllocateTextureCache / TC_LoadMaterialDefinitions. Linux 0x080cd960 / 0x080cd440 | Windows 0x00512f60 / 0x00512960
bool RenderDefinitions::readMaterials(EgoReader* file) {
    if (!file) {
        return false;
    }
    const Word count = file->integer();
    if (count < 0 || count > INT16_MAX) {
        return false;
    }
    materials.assign(count, {});
    textures.assign(count, {});
    for (Word i = 0; i < count && !file->failed(); ++i) {
        auto& m = materials[i];
        for (auto& c : m.emissive) {
            c = file->byteFlags();
        }
        m.specular = {file->byteFlags(kRed), file->byteFlags(kGreen), file->byteFlags(kBlue)};
        for (auto& c : m.ambient) {
            c = file->byteFlags(kAmbient);
        }
        for (auto& c : m.diffuse) {
            c = file->byteFlags(kDiffuse);
        }
        m.texture = file->shortInteger();
        m.opacity = file->byteFlags(kOpacity);
        // ORIGINAL_BEHAVIOR: The old usage-count column is still consumed.
        file->shortInteger();
        m.flags = file->flags(kMaterialFlags);
        m.generatedWidth = file->shortInteger();
        m.generatedHeight = file->shortInteger();
        m.lightMap = file->shortInteger();
        m.specularMap = file->shortInteger();
        m.glossyMap = file->shortInteger();
        m.shininess = file->shortFlags(kShine);
        m.shineStrength = file->shortFlags();
        m.selfIllumination = file->shortFlags();
        m.environmentMap = file->shortInteger();
        m.environmentStrength = file->shortFlags();
        m.bumpMap = file->shortInteger();
        m.bumpStrength = file->shortFlags();
        textures[i] = {file->string(), m.flags};
    }
    return !file->failed();
}

// TC_AddTextureRef, TC_ReleaseTextureRef and TC_DecrementTextureRef.
// Linux 0x080ce5f0, 0x080ce630, 0x080ce670 | Windows in S_3DCreatePart 0x004dbea0 and S_3DFreePart 0x004dd6d0
void RenderDefinitions::changeTextureReference(Word id, int delta) {
    const auto index = static_cast<std::int16_t>(id);
    if (unsigned(index) < textures.size()) {
        textures[index].references = add(textures[index].references, delta);
    }
}

// TC_GetTextureName. Linux 0x080cdc80 | Windows inlined in B3D_SaveBodyBin 0x0049c970
std::string_view RenderDefinitions::textureName(std::int16_t id) const {
    if (id <= 0 || static_cast<std::size_t>(id) >= textures.size()) {
        return {};
    }
    if (!textures[id].name.empty()) {
        return textures[id].name;
    }
    if (static_cast<std::size_t>(id) >= materials.size()) {
        return {};
    }
    thread_local std::array<char, 8> number;
    auto* buffer = number.data();
    auto end = std::to_chars(buffer, buffer + number.size() - 1, id).ptr;
    *end = 0;
    return {buffer, static_cast<std::size_t>(end - buffer)};
}

// TC_ResolveTextureID. Linux 0x080cdd20 | Windows 0x00513290
Word RenderDefinitions::textureId(std::string_view name, bool loadOriginal) {
    // ORIGINAL_BEHAVIOR: Any three-character extension is removed, and multiple extensions can be stripped.
    while (name.size() > 4 && name.rfind('.') == name.size() - 4) {
        name.remove_suffix(4);
    }
    if (name.empty() || name == "0" || name == "NULL" || name == "Null" || name == "null") {
        return 0;
    }
    // ORIGINAL_BEHAVIOR: A decimal prefix is sufficient to select a numeric texture ID.
    Word number{};
    if (std::from_chars(name.data(), name.data() + name.size(), number).ec == std::errc{}) {
        return static_cast<std::uint16_t>(number);
    }
    const auto found =
        std::ranges::find_if(textures, [&](const auto& t) { return sameTexture(t.name, name); });
    if (found != textures.end()) {
        return static_cast<Word>(found - textures.begin());
    }
    if (textures.size() >= INT16_MAX) {
        return -1;
    }
    textures.push_back({std::string(name), loadOriginal ? 0x10008000 : 0});
    return static_cast<Word>(textures.size() - 1);
}

// B3D_GetTextureID. Linux 0x0805fd50 | Windows 0x00483020
Word RenderDefinitions::B3D_GetTextureID(std::string_view name, bool loadOriginal) {
    constexpr std::array<std::string_view, 6> kAtlasNames{"effects/menugfx/gui_background",
                                                          "effects/menugfx/gui_master",
                                                          "effects/menugfx/gui_bars",
                                                          "Interface/interface_template_blackpearl_diff",
                                                          "Interface/interface_framework_XT_diff",
                                                          "Interface/interface_icons_XT_diff"};
    // ORIGINAL_BEHAVIOR: Any first B3D lookup registers all six atlases in this order, even a request for a numeric ID.
    if (!interfaceTextureIds_) {
        auto& ids = interfaceTextureIds_.emplace();
        for (std::size_t i = 0; i < ids.size(); ++i) {
            ids[i] = std::int16_t(textureId(kAtlasNames[i]));
        }
    }
    for (std::size_t i = 0; i < kAtlasNames.size(); ++i) {
        if (sameTexture(name, kAtlasNames[i])) {
            return std::uint16_t((*interfaceTextureIds_)[i]);
        }
    }
    return textureId(name, loadOriginal);
}

// B3DB_LoadLightTypeList. Linux 0x080639e0 | Windows 0x00486470
bool RenderDefinitions::readLights(EgoReader* file) {
    for (int i = 0; i < 1000; ++i) {
        lights[i] = {1, std::int16_t(255 * (i / 100) / 9), std::int16_t(255 * (i / 10 % 10) / 9),
                     std::int16_t(255 * (i % 10) / 9)};
    }
    if (!file) {
        return false;
    }
    file->integer(); // file version
    while (!file->failed()) {
        Word id = file->integer();
        if (file->failed()) {
            break;
        }
        // ORIGINAL_DEVIATION: Both builds accept ID 1000 and write past the table. Reject it here.
        if (static_cast<unsigned>(id) >= lights.size()) {
            return false;
        }
        auto& l = lights[id];
        l.type = static_cast<std::int16_t>(file->integer());
        l.red = static_cast<std::int16_t>(file->integer());
        l.green = static_cast<std::int16_t>(file->integer());
        l.blue = static_cast<std::int16_t>(file->integer());
        l.bumpMaps = file->integer();
        l.shadowRange = file->integer();
        l.lensflare = file->integer();
        l.lightRange = file->integer();
    }
    // ORIGINAL_BUG: An invalid numeric field ends loading with a success result.
    return true;
}

// B3DB_LoadParticleDescription. Linux 0x08061410 | Windows 0x00484430
bool RenderDefinitions::readParticles(EgoReader* file) {
    for (auto& p : particles) {
        p.emitters.clear();
    }
    if (!file) {
        return false;
    }
    file->integer();
    while (!file->failed()) {
        Word id = file->integer();
        if (file->failed()) {
            break;
        }
        if (static_cast<unsigned>(id) >= particles.size()) {
            return false;
        }
        auto& p = particles[id];
        const Word count = file->integer();
        p.flags = file->flags(kParticleFlags);
        p.emitters.clear();
        for (Word i = 0; i < count && !file->failed(); ++i) {
            auto& e = p.emitters.emplace_back();
            e.flags = file->flags(kEmitterFlags);
            e.texture = static_cast<std::int16_t>(textureId(file->string()));
            for (auto& uv : e.uv) {
                uv = file->fixed();
            }
            e.density = file->fixed();
            e.variation = file->fixed();
            e.direction = {file->fixed(), file->fixed(), file->fixed()};
            e.minSpeed = file->integer();
            e.maxSpeed = file->integer();
            e.lifetime = file->integer();
            e.minSize = file->integer();
            e.maxSize = file->integer();
            for (;;) {
                if (file->consumeTextMarker("lifetimevariation:")) {
                    e.lifetimeVariation = file->integer();
                } else if (file->consumeTextMarker("spreadx:")) {
                    e.spreadX = file->fixed();
                } else if (file->consumeTextMarker("spready:")) {
                    e.spreadY = file->fixed();
                } else if (file->consumeTextMarker("growduration:")) {
                    e.growDuration = file->integer();
                } else if (file->consumeTextMarker("fadeduration:")) {
                    e.fadeDuration = file->integer();
                } else if (file->consumeTextMarker("rotspeed:")) {
                    e.rotationSpeed = file->fixed();
                } else if (file->consumeTextMarker("randomrotspeed:")) {
                    e.randomRotationSpeed = file->fixed();
                } else {
                    break;
                }
            }
        }
    }
    return true;
}

// B3DB_LoadLensflareDefinitions. Linux 0x08065800 | Windows 0x00488370
void RenderDefinitions::readLensflares(EgoReader* file, ResourceCatalog& catalog) {
    lensflares.clear();
    if (!file) {
        return;
    }
    const Word count = file->integer();
    for (Word i = 0; i < count && !file->failed(); ++i) {
        auto& flare = lensflares.emplace_back();
        const Word elements = file->integer();
        for (Word j = 0; j < elements && !file->failed(); ++j) {
            auto& e = flare.emplace_back();
            e.body = catalog.bodyId(file->string());
            e.position = file->fixed();
            e.minSize = file->integer();
            e.maxSize = file->integer();
            e.rotation = static_cast<std::int16_t>(file->integer());
        }
    }
}

} // namespace x3fl::engine3d
