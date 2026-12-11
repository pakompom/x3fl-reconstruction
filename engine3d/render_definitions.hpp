#pragma once

#include "../types/ego_reader.hpp"
#include "resource_catalog.hpp"

#include <optional>

namespace x3fl::engine3d {

using Rgb = std::array<std::uint8_t, 3>;

// The flag names also appear verbatim in types/Materials.
enum MaterialFlag : std::uint32_t {
    MPF_NULL = 0x0,
    MPF_ALPHATEST = 0x1,
    MPF_DESTINATIONBLEND = 0x2,
    MPF_ALPHABLEND = 0x4,
    MPF_WIREFRAME = 0x8,
    MPF_2SIDED = 0x10,
    MPF_TEXTURE_NOTSWAPABLE = 0x20,
    MPF_MULTIPLY2X = 0x40,
    MPF_MULTIPLY = 0x80,
    MPF_NOFILTERING = 0x100,
    MPF_SRCCOLOR = 0x400,
    MPF_ENVMAP = 0x1000,
    MPF_BUMPMAP = 0x2000,
    MPF_LIGHTMAP = 0x4000,
    MPF_BESTQUALITY = 0x8000,
    MPF_FONTSCALE = 0x10000,
    MPF_READABLE = 0x20000,
    MPF_WRITEABLE = 0x40000,
    MPF_AUTOFREE = 0x80000,
    MPF_RADIOSITY = 0x100000,
    MPF_TEXTUREALPHA = 0x200000,
    MPF_IMPORTPICTURE = 0x400000,
    MPF_GENERATED = 0x800000,
    MPF_XBOX_NOCOMPRESS = 0x1000000,
    MPF_USEFXSHADER = 0x2000000,
    MPF_HAZE = 0x4000000,
};

constexpr auto kMaterialBlendMask =
    MPF_ALPHATEST | MPF_DESTINATIONBLEND | MPF_ALPHABLEND | MPF_MULTIPLY2X | MPF_MULTIPLY | MPF_SRCCOLOR;

struct Material {
    Rgb emissive{};
    Rgb specular{};
    Rgb ambient{};
    Rgb diffuse{};
    std::int16_t texture{};
    std::uint8_t opacity{};
    Word flags{};
    std::int16_t generatedWidth{};
    std::int16_t generatedHeight{};
    std::int16_t lightMap{};
    std::int16_t specularMap{};
    std::int16_t glossyMap{};
    std::int16_t shininess{};
    std::int16_t shineStrength{};
    std::int16_t selfIllumination{};
    std::int16_t environmentMap{};
    std::int16_t environmentStrength{};
    std::int16_t bumpMap{};
    std::int16_t bumpStrength{};
};

struct TextureEntry {
    static constexpr Word Persistent = 1u << 29;

    std::string name;
    mutable Word flags{};
    Word references{};
};

struct Skin {
    Word id{};
    std::string name;
    std::vector<std::pair<Word, Word>> remap;
};

struct LightType {
    std::int16_t type{};
    std::int16_t red{};
    std::int16_t green{};
    std::int16_t blue{};
    Word bumpMaps{};
    Word shadowRange{};
    Word lensflare{};
    Word lightRange{};
};

struct ParticleEmitter {
    enum Flag : Word { PEDF_2D = 1, PEDF_TRAIL = 2 };

    Word flags{};
    Word texture{};
    std::array<Word, 4> uv{};
    Word density{};
    Word variation{};
    Vec3 direction{};
    Word minSpeed{};
    Word maxSpeed{};
    Word lifetime{};
    Word minSize{};
    Word maxSize{};
    Word lifetimeVariation{};
    Word spreadX{};
    Word spreadY{};
    Word growDuration{};
    Word fadeDuration{};
    Word rotationSpeed{};
    Word randomRotationSpeed{};
};

struct ParticleType {
    Word flags{};
    std::vector<ParticleEmitter> emitters;
};

struct FlareElement {
    Word body{};
    Word position{};
    Word minSize{};
    Word maxSize{};
    std::int16_t rotation{};
};

struct AtlasIcon {
    Word id{};
    Word flags{};
    Word x{};
    Word y{};
    Word width{};
    Word height{};
};

struct IconAtlas {
    Word texture{};
    Word width{};
    Word height{};
    std::vector<AtlasIcon> icons;
};

class RenderDefinitions {
public:
    bool lowBumpTextures{}; // render_flags2 & 0x400
    std::vector<Material> materials;
    std::vector<TextureEntry> textures;
    void changeTextureReference(Word id, int delta);
    std::vector<Skin> skins;
    bool readSkins(types::EgoReader* file);
    const Skin* findSkin(int id) const;
    Word remapSkinTexture(Word skinId, Word texture) const;
    void setTextureFlags(Word id, Word flags) const;
    // ORIGINAL_DEVIATION: Retail accepts light index 1000 after initializing 0..999.
    // Reserve and zero-initialize an extra slot so that accepted index is safe.
    std::array<LightType, 1001> lights{};
    std::array<ParticleType, 100> particles;
    std::vector<std::vector<FlareElement>> lensflares;

    std::array<IconAtlas, 10> icons;
    bool readIcons(types::EgoReader* file);
    Word textureId(std::string_view name, bool loadOriginal = false);
    Word B3D_GetTextureID(std::string_view name, bool loadOriginal = false);
    std::string_view textureName(std::int16_t id) const;
    bool readMaterials(types::EgoReader* file);
    void writeXboxTextureResourceFiles() const;
    bool readLights(types::EgoReader* file);
    bool readParticles(types::EgoReader* file);
    void readLensflares(types::EgoReader* file, ResourceCatalog& catalog);

private:
    std::optional<std::array<std::int16_t, 6>> interfaceTextureIds_;
};

} // namespace x3fl::engine3d
