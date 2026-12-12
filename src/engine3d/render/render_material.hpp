#pragma once

#include "renderer.hpp"
#include "shaders.hpp"
#include "video/bitmap.hpp"

namespace x3::engine3d {

struct RenderTexture {
    video::BitmapRef bitmap;
    std::uint64_t revision{};
    bool resolved{}; // A native cache slot may deliberately have no device texture.
};

using TextureOverride = std::function<RenderTexture(Word)>;

enum class BlendFactor {
    Zero,
    One,
    SrcColor,
    InvSrcColor,
    SrcAlpha,
    InvSrcAlpha,
    DstAlpha,
    InvDstAlpha,
    DstColor,
    InvDstColor,
    SrcAlphaSaturate
};
enum class EffectKind {
    Missing,
    Gui,
    Ship,
    NebulaFog,
    PlanetHaze,
    Nebula,
    Planet,
    Moon,
    Effects,
    Asteroid,
    Standard,
    Paranid,
    Boron,
    Glass,
    Engine,
    Advertising,
    XtStandard,
    XtTerraformer,
    XtDamage
};

struct MaterialUniform {
    const char* name;
    unsigned size;
    std::array<float, 4> value{};
};

struct ShaderLight {
    std::array<float, 4> position{0, 0, 1, 0};
    std::array<float, 4> diffuse{};
    Float3 attenuation{};
    float padding{}; // The GPU light array has a 48-byte stride.
};

struct DrawLighting {
    std::array<ShaderLight, 10> sources;
    std::array<SceneInstance*, 2> primary{};
    SelectedLights selected;
    int count{2};
    int primaryCount{};
};
enum class MaterialResult { Draw, EndPart };

// S3D_RenderMaterialPasses, Windows FL 0x004e1470.
constexpr Float4 materialQualityColor(unsigned quality) {
    constexpr Float4 colors[]{{.5f, .5f, .5f, 1},       {.690f, .550f, .340f, 1}, {.955f, .637f, .538f, 1},
                              {.972f, .960f, .915f, 1}, {1, .766f, .336f, 1},     {1, .766f, .496f, 1}};
    return colors[quality < std::size(colors) ? quality : 0];
}

struct MaterialState {
    // Defaults in the Windows 3_0 effects, before the material parameter block.
    BlendFactor source{BlendFactor::One};
    BlendFactor destination{BlendFactor::Zero};
    bool blend{};
    bool depthTest{true};
    bool depthWrite{true};
    bool cull{true};
    bool alphaTest{};
};

struct BoundShaderMaterial : MaterialState {
    EffectKind effect{};
    ShaderProgram program{ShaderProgram::BaseNormalShip};
    std::array<Word, 7> texture{};
    std::array<MaterialUniform, 27> uniforms;
    bool wrap{true};
    bool anisotropic{};
    float brightness{1};
    float contrast{1};
    float saturation{1};
    float hue{};

    BoundShaderMaterial();
    MaterialUniform* uniform(std::string_view name);
    const MaterialUniform* uniform(std::string_view name) const;
};

struct MaterialPass : BoundShaderMaterial {
    MaterialResult result{MaterialResult::Draw};
    const ModelMaterial* original{};
    const Material* catalogMaterial{};
    unsigned features{};
    std::string_view effectName;
    FloatMatrix uv = FloatMatrix::identity();
    FloatMatrix color = FloatMatrix::identity();
    std::uint32_t classicFlags{};
    bool writeColor{true};
    bool writeAlpha{};
    bool clearAlpha{};
    bool nearestMin{};
    bool nearestMag{};
    bool fogged{};
    float fogBias{1};
    float fogSlope{};
    float alphaReference{};
};

MaterialState classicState(unsigned flags);
SelectedLights selectLightNodes(SceneInstance&, std::span<SceneInstance* const>, std::size_t slots = 8);
void selectInstanceLights(SceneView& view, SceneInstance& node);
DrawLighting selectLights(const DrawPart&, const SceneView&, std::size_t slots = 8);
MaterialPass materialPass(const DrawPart&, const RenderGroup&, const SceneView&, const DrawLighting&,
                          bool bloomAvailable);
video::BitmapRef loadMaterialTexture(video::TextureLoader&, const RenderDefinitions&, Word texture,
                                     Word interfaceScale = 1, std::uint32_t renderFlags = 0x100);
const video::BitmapRef& defaultMaterialTexture(const video::TextureLoader&, unsigned unit);
FloatMatrix textureMatrix(const Basis& transform);

} // namespace x3::engine3d
