#include "render_material.hpp"

#include "system/ascii.hpp"
#include "system/native_sort.hpp"
#include "system/settings_flags.hpp"

#include <algorithm>
#include <cmath>

namespace x3::engine3d {

namespace RenderFlag = system::RenderFlag;
namespace RenderFlag2 = system::RenderFlag2;

namespace {
using system::equalIgnoreCase;

// The effect table supplies capabilities. Material parameters set the corresponding enable bits.
enum ShaderFlag : unsigned {
    SupportsBump = 0x2,
    SupportsLightMap = 0x8,
    SupportsDetail = 0x20,
    SupportsCull = 0x40,
    SupportsAlphaTest = 0x80,
    CullEnabled = 0x100,
    AlphaTestEnabled = 0x200,
    WrapEnabled = 0x400,
    SupportsBlend = 0x800,
    SupportsDepthTest = 0x1000,
    BlendEnabled = 0x2000,
    DepthTestEnabled = 0x8000,
    DepthWriteEnabled = 0x10000,
    FilterMag = 0x20000,
    FilterMin = 0x40000,
    MaskedColorWrite = 0x80000,
    ForceMaterialDefaults = 0x100000,
};

struct Effect {
    std::string_view name;
    EffectKind kind;
    unsigned flags;
    float specular{};
    float power{};
    float diffuse{};
    float reflection{};
    float blur{};
};

// Linux 0x082a8300, S3D_BindMaterialTexturesAndParameters 0x08174d90 | Windows shader material selection 0x004e1470
constexpr Effect kEffects[]{{"gui2d", EffectKind::Gui, 0x8c1},
                            {"argon", EffectKind::Ship, 0x18df, 3, 5, .4f, 1, 3},
                            {"khaak", EffectKind::Ship, 0x18df, .1f, 6, .5f, .1f, 3},
                            {"split", EffectKind::Ship, 0x18df, 2, 8, .5f, 1, .2f},
                            {"terran", EffectKind::Ship, 0x18df, 2, 6, 1, 1, 3},
                            {"xenon", EffectKind::Ship, 0x18df, 2, 6, .5f, .5f, 3},
                            {"standard_lighting", EffectKind::Standard, 0x18df, 1, 10, 1, 1, 0},
                            {"nebulafog", EffectKind::NebulaFog, 0x801},
                            {"planet_haze", EffectKind::PlanetHaze, 1},
                            {"teladi", EffectKind::Ship, 0x18df, 2, 6, .5f, .5f, 3},
                            {"nebula", EffectKind::Nebula, 0x18c1},
                            {"planet_v", EffectKind::Planet, 0x18cd},
                            {"boron", EffectKind::Boron, 0x18df, 2, 10, .4f, 1, 0},
                            {"paranid", EffectKind::Paranid, 0x18df, 4, 10, .5f, 1, 3},
                            {"effects", EffectKind::Effects, 0x18c1},
                            {"engine", EffectKind::Engine, 0x18c1},
                            {"glass", EffectKind::Glass, 0x18d3, 2, 6, .5f, .5f, 3},
                            {"moon", EffectKind::Moon, 0x18e7, .5f, 1, 1, 0, 3},
                            {"asteroid", EffectKind::Asteroid, 0x18eb, 1, 3, 1, .5f, 3},
                            {"teladi_nodiff", EffectKind::Ship, 0x1018df, 2, 6, .5f, .5f, 2},
                            {"adeffects", EffectKind::Advertising, 0x18df, 3, 5, .4f, 1, 3},
                            {"XT_standard_lighting", EffectKind::XtStandard, 0x18ff, 4, 6, 1, .5f, 3},
                            {"XT_terraformer", EffectKind::XtTerraformer, 0x18ff, 4, 6, 1, .5f, 3},
                            {"XT_standard_lighting_damage", EffectKind::XtDamage, 0x18ff, 4, 6, 1, .5f, 3}};

void setFlag(unsigned& mask, unsigned bit, bool set) {
    if (set) {
        mask |= bit;
    } else {
        mask &= ~bit;
    }
}

void blend(MaterialPass& pass, BlendFactor source, BlendFactor destination) {
    pass.blend = true;
    pass.source = source;
    pass.destination = destination;
}

float& scalar(BoundShaderMaterial& pass, std::string_view name) {
    return pass.uniform(name)->value[0];
}

const InstanceTexture* animation(const SceneInstance& node, Word texture) {
    auto it = std::ranges::find(node.textures, sub(0, texture), &InstanceTexture::definition);
    return it == node.textures.end() ? nullptr : &*it;
}

// Linux 0x0817ca80 | Windows 0x004e1470
FloatMatrix colorCorrection(float brightness, float contrast, float saturation, float hue) {
    auto m = scaleMatrix(brightness, brightness, brightness);
    if (contrast != 1) {
        auto t = product(translationMatrix(-.5f, -.5f, -.5f), scaleMatrix(contrast, contrast, contrast));
        m = product(m, product(t, translationMatrix(.5f, .5f, .5f)));
    }
    if (saturation != 1) {
        constexpr float kWeights[]{.3086f, .6094f, .082f};
        FloatMatrix sat = FloatMatrix::identity();
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) {
                sat.row[i][j] = kWeights[i] * (1 - saturation) + (i == j ? saturation : 0.f);
            }
        }
        m = product(m, sat);
    }
    if (hue != 0) {
        float radians = float(double(hue) * 3.141592653589793 / 180.);
        m = product(m, axisRotationMatrix({.57735026f, .57735026f, .57735026f}, radians));
    }
    return m;
}

// S3D_BindMaterialTexturesAndParameters. Linux 0x08174d90 | Windows effect setup in 0x004e1470
void bindShaderParameters(BoundShaderMaterial& pass, const ShaderMaterial& shader) {
    auto effect = std::ranges::find(kEffects, shader.effect, &Effect::name);
    if (effect == std::end(kEffects)) {
        // ORIGINAL_DEVIATION: [port] Linux raises SIGTRAP for an unrecognized effect; Windows loads it
        // by name. The shared renderer draws unknown materials in magenta with the Tag program.
#ifdef X3_D3D9
        for (const auto& param : shader.parameters) {
            if (param.type == ShaderParamType::Integer && param.integer && isMaterialTexture(param.nameId)) {
                pass.texture[materialTextureSlot(param.nameId)] = param.integer;
            }
        }
#endif
        pass.program = ShaderProgram::Tag;
        return;
    }
    pass.flags = effect->flags | ShaderFlag::DepthTestEnabled | ShaderFlag::MaskedColorWrite;
    pass.effect = effect->kind;
    auto defaults = [&] {
        if (effect->specular) {
            scalar(pass, "g_MatSpecularStrength") = effect->specular;
            scalar(pass, "g_MatSpecularPower") = effect->power;
            scalar(pass, "g_MatDiffuseStrength") = effect->diffuse;
            scalar(pass, "g_MatReflectionStrength") = effect->reflection;
        }
    };
    defaults();
    for (const auto& param : shader.parameters) {
        if (auto* u = pass.uniform(param.name)) {
            // ORIGINAL_DEVIATION: [port] Linux aborts on a type mismatch, even for a float2
            // g_TexOffsetScale. Accept mod parameters with enough numeric components for the shader.
            if ((param.type == ShaderParamType::Integer || param.type == ShaderParamType::Boolean) &&
                u->size <= 1) {
                u->value[0] = float(param.integer);
            } else if (param.type >= ShaderParamType::Real && param.type <= ShaderParamType::Float4) {
                const auto components = unsigned(param.type) - unsigned(ShaderParamType::Real) + 1;
                if (components >= u->size) {
                    u->value = param.values;
                }
            }
            continue;
        }
        if (param.type == ShaderParamType::Real) {
            if (!param.values[0]) {
                continue;
            }
            if (equalIgnoreCase(param.name, "g_Brightness")) {
                pass.brightness = param.values[0];
            }
            if (equalIgnoreCase(param.name, "g_Contrast")) {
                pass.contrast = param.values[0];
            }
            if (equalIgnoreCase(param.name, "g_Saturation")) {
                pass.saturation = param.values[0];
            }
            if (equalIgnoreCase(param.name, "g_Hue")) {
                pass.hue = param.values[0];
            }
        }
        if (param.type != ShaderParamType::Integer) {
            continue;
        }
        const auto v = param.integer;
        if (isMaterialTexture(param.nameId)) {
            pass.texture[materialTextureSlot(param.nameId)] = v;
        }
        switch (param.nameId) {
        case ShaderParamId::DiffuseMinFilter:
            setFlag(pass.flags, ShaderFlag::FilterMin, v != 1);
            break;
        case ShaderParamId::DiffuseFilter:
            setFlag(pass.flags, ShaderFlag::FilterMag, v != 1);
            break;
        case ShaderParamId::CullMode:
            setFlag(pass.flags, ShaderFlag::CullEnabled, v != 1);
            break;
        case ShaderParamId::AlphaTestEnable:
            setFlag(pass.flags, ShaderFlag::AlphaTestEnabled, v != 0);
            break;
        case ShaderParamId::AlphaBlendEnable:
            if (v) {
                pass.flags |= ShaderFlag::BlendEnabled;
            }
            break;
        case ShaderParamId::Wrap:
            setFlag(pass.flags, ShaderFlag::WrapEnabled, v != 0);
            break;
        default:
            break;
        }
        if (equalIgnoreCase(param.name, "g_ZEnable")) {
            setFlag(pass.flags, ShaderFlag::DepthTestEnabled, v != 0);
        }
        if (equalIgnoreCase(param.name, "g_ZWriteEnable") && v) {
            pass.flags |= ShaderFlag::DepthWriteEnabled;
        }
        if (equalIgnoreCase(param.name, "g_ColorWriteEnable")) {
            setFlag(pass.flags, ShaderFlag::MaskedColorWrite, v != 15);
        }
        bool src = equalIgnoreCase(param.name, "g_SrcBlend");
        bool dst = equalIgnoreCase(param.name, "g_DestBlend");
        if (src || dst) {
            if (v == 12) {
                pass.source = BlendFactor::SrcAlpha;
                pass.destination = BlendFactor::InvSrcAlpha;
            } else if (v >= 1 && v <= 11) {
                (src ? pass.source : pass.destination) = static_cast<BlendFactor>(v - 1);
            }
        }
    }
    if (pass.flags & ShaderFlag::ForceMaterialDefaults) {
        defaults();
    }
}

void resolveEffect(MaterialPass& pass, const ShaderMaterial& shader, const SceneInstance& node) {
    // S3D_RenderMaterialPasses binds an effect on the first submission of its material.
    if (!shader.binding) {
        auto binding = std::make_shared<BoundShaderMaterial>();
        bindShaderParameters(*binding, shader);
        shader.binding = std::move(binding);
    }
    static_cast<BoundShaderMaterial&>(pass) = *shader.binding;
    pass.effectName = shader.effect;
    pass.technique = shader.technique;
    if (pass.effect == EffectKind::Missing) {
        return;
    }

    float saturation = pass.saturation;
    float hue = pass.hue;
    if (!(node.flags2 & InstanceFlag2::IgnoreColorModifier)) {
        if (node.colorModifier.y != kFixedOne) {
            saturation = std::clamp(node.colorModifier.y / 65536.f, 0.f, 5.1f);
        }
        if (node.colorModifier.x > 0) {
            hue = std::clamp(float(node.colorModifier.x), 0.f, 360.f);
        }
    }
    if (pass.brightness != 1 || pass.contrast != 1 || saturation != 1 || hue != 0) {
        pass.color = colorCorrection(pass.brightness, pass.contrast, saturation, hue);
    }
}

void shaderState(MaterialPass& pass, const SceneInstance& node, bool bloom) {
    auto has = [&](unsigned mask) { return (pass.flags & mask) == mask; };
    pass.cull = has(ShaderFlag::SupportsCull | ShaderFlag::CullEnabled);
    pass.nearestMin = !has(ShaderFlag::FilterMin);
    pass.nearestMag = !has(ShaderFlag::FilterMag);
    pass.wrap = has(ShaderFlag::WrapEnabled);
    pass.alphaTest = has(ShaderFlag::SupportsAlphaTest | ShaderFlag::AlphaTestEnabled);
    pass.alphaReference = .2f;
    pass.depthTest = pass.depthTest && has(ShaderFlag::SupportsDepthTest | ShaderFlag::DepthTestEnabled);
    pass.depthWrite = pass.depthTest && has(ShaderFlag::DepthWriteEnabled);
    pass.blend =
        has(ShaderFlag::SupportsBlend | ShaderFlag::BlendEnabled) || node.alphaOverride || pass.fogged;
    if (!pass.alphaTest && pass.blend && !has(ShaderFlag::BlendEnabled)) {
        blend(pass, BlendFactor::SrcAlpha, BlendFactor::One);
    }
    if (!pass.cull) {
        pass.features |= ShaderFeature::TwoSided;
    }
    if (scalar(pass, "g_bColor_Mixing") != 0) {
        pass.features |= ShaderFeature::XtFresnel;
    }
    const bool lightMapGlow = bloom && pass.texture[3] > 0 && has(ShaderFlag::SupportsLightMap);
    const bool glow = (!has(ShaderFlag::MaskedColorWrite) || lightMapGlow) && !pass.blend && !pass.alphaTest;
    pass.writeAlpha = glow;
    scalar(pass, "g_EnableGlow") = float(glow);
    if (pass.fogged && !node.alphaOverride && !has(ShaderFlag::BlendEnabled)) {
        blend(pass, BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha);
    }
    if (pass.alphaTest) {
        pass.blend = pass.fogged || node.alphaOverride;
        if (pass.blend) {
            blend(pass, BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha);
        }
    }
    switch (pass.effect) {
    case EffectKind::Gui:
        pass.program = ShaderProgram::Texenv;
        pass.depthTest = pass.depthWrite = false;
        pass.writeAlpha = false;
        blend(pass, BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha);
        break;

    case EffectKind::Ship:
    case EffectKind::Standard:
    case EffectKind::Glass:
        pass.program = ShaderProgram::BaseNormalShip;
        break;
    case EffectKind::NebulaFog:
        pass.program = ShaderProgram::NebulaFog;
        pass.depthTest = pass.depthWrite = pass.cull = pass.alphaTest = false;
        blend(pass, BlendFactor::One, BlendFactor::InvSrcColor);
        break;

    case EffectKind::PlanetHaze:
        pass.program = ShaderProgram::PlanetHaze;
        pass.depthTest = pass.cull = true;
        pass.depthWrite = pass.alphaTest = false;
        blend(pass, BlendFactor::SrcColor, BlendFactor::One);
        break;

    case EffectKind::Nebula:
        pass.program = ShaderProgram::Texenv;
        pass.writeAlpha = false;
        pass.blend = has(ShaderFlag::BlendEnabled);
        if (!pass.blend && node.alphaOverride) {
            blend(pass, BlendFactor::One, BlendFactor::InvSrcColor);
        }
        break;

    case EffectKind::Moon:
    case EffectKind::Planet:
        pass.program = ShaderProgram::Planet;
        pass.depthTest = pass.depthWrite = true;
        pass.writeAlpha = false;
        break;

    case EffectKind::Effects:
        pass.program = ShaderProgram::Texenv;
        pass.writeAlpha = true;
        if (node.flags2 & InstanceFlag2::Bullet) {
            pass.depthTest = true;
            pass.depthWrite = false;
        }
        break;

    case EffectKind::Asteroid:
        pass.program = ShaderProgram::Asteroid;
        // Windows AP S3D_RenderMaterialPasses (0x004c37d3).
        // Opaque asteroids have no light map. Clear the bloom mask even over a bright background.
        if (bloom && !pass.blend && !pass.alphaTest) {
            pass.writeAlpha = true;
            scalar(pass, "g_AlphaValue") = 0;
        }
        break;
    case EffectKind::Paranid:
        pass.program = ShaderProgram::Paranid;
        pass.blend = false;
        break;
    case EffectKind::Boron:
        pass.program = ShaderProgram::Boron;
        break;
    case EffectKind::Engine:
        pass.program = ShaderProgram::Texenv;
        pass.writeAlpha = pass.depthTest = true;
        pass.depthWrite = false;
        break;
    case EffectKind::Advertising:
        pass.program = ShaderProgram::AdEffects;
        pass.writeAlpha = true;
        break;
    case EffectKind::XtStandard:
        pass.program = ShaderProgram::XtStandardLighting;
        break;
    case EffectKind::XtTerraformer:
        pass.program = ShaderProgram::XtTerraformer;
        break;
    case EffectKind::XtDamage:
        pass.program = ShaderProgram::XtStandardLightingDamage;
        break;
    case EffectKind::Missing:
        break;
    }
}
}

BoundShaderMaterial::BoundShaderMaterial()
    : uniforms{{{"g_EnableGlow", 1, {0}},
                {"g_AlphaValue", 1, {1}},
                {"g_BumpMapStrength", 1, {1}},
                {"g_NormalDetailStr", 1, {1}},
                {"g_MatDiffuseStrength", 1, {1}},
                {"g_MatSpecularStrength", 1, {1}},
                {"g_MatSpecularPower", 1, {10}},
                {"g_MatReflectionStrength", 1, {1}},
                {"g_MatOcclStr", 1, {1}},
                {"g_MatEmissiveColor", 3, {}},
                {"g_FresnelExpon", 1, {2}},
                {"g_MatMinFresnel", 1, {.1f}},
                {"p_DetailMapBlendWeight", 1, {0}},
                {"p_TexTiling", 1, {1}},
                {"g_EnableFog", 0, {}},
                {"g_bColor_Mixing", 0, {}},
                {"g_bIsDecalMap", 0, {}},
                {"g_Color_1", 3, {.31f, .30f, .07f}},
                {"g_Color_2", 3, {.30f, .28f, .09f}},
                {"g_Color_3", 3, {.10f, .28f, .30f}},
                {"g_Color_Lines", 3, {.34f, .29f, 0}},
                {"g_Color_Highlight", 3, {.6f, .1f, .1f}},
                {"g_Color_LinesPower", 1, {9}},
                {"g_Color_HighlightPower", 1, {12}},
                {"g_Color_Weighting", 1, {.5}},
                {"g_TexOffsetScale", 2, {}},
                {"g_TextureAlpha", 1, {1}}}} {}

MaterialUniform* BoundShaderMaterial::uniform(std::string_view name) {
    auto it = std::ranges::find_if(uniforms, [&](const auto& u) { return equalIgnoreCase(u.name, name); });
    return it == uniforms.end() ? nullptr : &*it;
}

// Linux 0x08174d90 | Windows 0x004d9ad0, 0x004e1470
FloatMatrix textureMatrix(const Basis& b) {
#ifdef X3_D3D9
    // D3D effects multiply float3(u,v,1) by the upper 3x3 block.
    constexpr int kOffsetRow = 2;
    FloatMatrix m{};
#else
    constexpr int kOffsetRow = 3;
    FloatMatrix m = FloatMatrix::identity();
#endif
    for (int j = 0; j < 3; ++j) {
        m.row[0][j] = b.rows[0][j] / 65536.f;
        m.row[1][j] = b.rows[1][j] / 65536.f;
        m.row[kOffsetRow][j] = b.rows[2][j] / 65536.f;
    }
    return m;
}

// B3D_SelectLightsForInstance. Linux 0x080765a0 | Windows 0x004969e0
SelectedLights selectLightNodes(SceneInstance& node, std::span<SceneInstance* const> lights,
                                std::size_t slots) {
    SelectedLights selected;
    slots = std::min(slots, selected.slots.size());
    if (!slots || node.scaledSize <= 1 || SceneGraph::totalSize(node) <= 1) {
        return selected;
    }
    Word threshold = 15;
    for (auto* light : lights) {
        Vec3 delta = node.worldPosition - light->worldPosition;
        auto absolute = [](Word v) { return v < 0 ? sub(0, v) : v; };
        Word distance = std::max({absolute(delta.x), absolute(delta.y), absolute(delta.z)});
        const auto c = light->lightColor;
        Word intensity =
            truncateToWord(.299 * std::int16_t(c.x) + .587 * std::int16_t(c.y) + .114 * std::int16_t(c.z));
        if (light->flags & InstanceFlag::DirectionalLight) {
            intensity = add(intensity, 768);
        } else {
            if (!(light->flags & (InstanceFlag::SpotLight | InstanceFlag::PointLight))) {
                continue;
            }
            Word edge = std::max(0, sub(distance, node.size));
            if (edge >= light->lightRange) {
                continue;
            }
            intensity = sub(intensity, mulDiv(intensity, edge, wrap(2LL * light->lightRange)));
        }
        if ((light->flags & InstanceFlag::SpotLight) && intensity > 0 && distance > wrap(16LL * node.size)) {
            // ORIGINAL_BEHAVIOR: Spot attenuation dots the unnormalized world displacement.
            auto& f = light->rotation.rows[2];
            intensity = fixedMul(intensity, dot(delta, Vec3{f[0], f[1], f[2]}));
        }
        if (intensity <= threshold) {
            continue;
        }
        if (selected.count < slots) {
            selected.slots[selected.count++] = {light, intensity};
        } else {
            auto weakest = std::ranges::min_element(std::span(selected.slots).first(slots), {},
                                                    &SelectedLights::Slot::intensity);
            if (intensity > weakest->intensity) {
                *weakest = {light, intensity};
            } else {
                threshold = weakest->intensity;
            }
        }
    }
    // B3D_CompareLightIntensityDescending. Linux 0x08076570 | Windows 0x004969b0
    if (selected.count > 1) {
        auto ranked = std::span(selected.slots).first(selected.count);
        auto compare = [](const auto& a, const auto& b) {
            return int(a.intensity < b.intensity) - int(a.intensity > b.intensity);
        };
        decltype(selected.slots) work;
        system::nativeSort(ranked, compare, std::span(work).first(selected.count));
    }
    return selected;
}

// B3D_SelectLightsForInstance / S3D_AssignSelectedLightSlots. Linux 0x080765a0, 0x08171da0 | Windows 0x004969e0, 0x004dea80
void selectInstanceLights(SceneView& view, SceneInstance& node) {
    view.selectedLights = selectLightNodes(node, view.lights, view.lightSlots);
    for (std::size_t slot = 0; slot < view.selectedLights->count; ++slot) {
        auto* source = view.selectedLights->slots[slot].node;
        if (source->deviceLight) {
            source->deviceLight->assignedSlot = Word(slot);
        }
    }
}

// Linux 0x081760a0 | Windows within 0x004e1470
DrawLighting selectLights(const DrawPart& draw, const SceneView& view, std::size_t slots) {
    auto& node = draw.node;
    DrawLighting out;
    // ORIGINAL_BUG: The transparent queue inherits the last traversal's selected lights.
    out.selected = view.selectedLights
                       ? *view.selectedLights
                       : selectLightNodes(node, view.lights, std::min(slots, view.lightSlots));
    for (const auto& slot : std::span(out.selected.slots).first(out.selected.count)) {
        auto* source = slot.node;
        if (!source->deviceLight) {
            continue;
        }
        const auto& handle = *source->deviceLight;
        const bool directional = (source->flags & InstanceFlag::DirectionalLight) != 0;
        const bool primary = out.primaryCount < 2 && (directional || source->lightRange > 2450000);
        const Vec3 delta = source->worldPosition - node.worldPosition;
        if (!primary && !directional && sub(sub(length(delta), node.size), source->lightRange) > 0) {
            continue;
        }
        if (!primary && out.count == 10) {
            continue;
        }
        auto& target = out.sources[primary ? out.primaryCount : out.count++];
        if (primary) {
            out.primary[out.primaryCount++] = source;
#ifdef X3_D3D9
            const auto unit = normalize(delta);
            target.position = {unit.x / 65536.f, unit.y / 65536.f, unit.z / 65536.f, 0};
#else
            // ORIGINAL_BUG: [port] Linux divides by zero for coincident light positions;
            // Windows uses the fixed-point normalization helper before uploading the direction.
            const Float3 v{float(delta.x), float(delta.y), float(delta.z)};
            const float length = std::sqrt(dot(v, v));
            target.position = {v.x / length, v.y / length, v.z / length, 0};
#endif
        } else {
            target.position = {handle.position[0], handle.position[1], handle.position[2], 0};
            if (directional) {
                target.attenuation.x = 1;
            } else {
                const auto& a = handle.attenuation;
                target.attenuation = {std::max(0.f, a[0]), std::max(0.f, a[1]), std::max(0.f, a[2])};
            }
        }
        target.diffuse = handle.diffuse;
        target.diffuse[3] = 0;
    }
    return out;
}

// Linux 0x0817ca80 | Windows 0x004e1470
MaterialPass materialPass(const DrawPart& draw, const RenderGroup& group, const SceneView& view,
                          const DrawLighting& lights, bool bloomAvailable) {
    const auto& node = draw.node;
    MaterialPass pass;
#ifdef X3_D3D9
    pass.uv.row[3][3] = 0;
#endif
    pass.depthTest = !(node.flags2 & InstanceFlag2::DisableDepthTest) && (view.camera.cameraFlags & 0x800004);
    const ModelMaterial* m = nullptr;
    Word id = group.material;
    const auto& materials = draw.body.materials;
    const auto* animated = id < 0 ? animation(node, id) : nullptr;
    if (id < 0) {
        // ORIGINAL_BEHAVIOR: A missing animated diffuse ends the whole mesh part, including later groups.
        if (!animated || std::int16_t(animated->activeTexture) < 0) {
            pass.result = MaterialResult::EndPart;
            return pass;
        }
        if (!materials.empty() && (materials.front().flags & MPF_USEFXSHADER)) {
            m = &materials.front();
            for (const auto& entry : materials) {
                auto* diffuse =
                    entry.shader ? entry.shader->parameter(ShaderParamId::DiffuseTexture) : nullptr;
                if (diffuse && diffuse->type == ShaderParamType::Integer && diffuse->integer == id) {
                    m = &entry;
                    break;
                }
            }
            auto* bump = m->shader ? m->shader->parameter(ShaderParamId::BumpTexture) : nullptr;
            if (bump && bump->integer < 0) {
                auto* normal = animation(node, bump->integer);
                if (!normal || std::int16_t(normal->activeTexture) < 0) {
#ifdef X3_D3D9
                    pass.result = MaterialResult::EndPart;
#else
                    pass.result = MaterialResult::SkipGroup;
#endif
                    return pass;
                }
            }
        }
    } else if ((draw.body.flags & ModelBody::LocalMaterials) && std::size_t(id) < materials.size()) {
        m = &materials[id];
    }
    const Word distance = length(node.worldPosition - view.camera.position);
    if ((view.camera.cameraFlags & CameraFlag::Fog) && !(node.flags & InstanceFlag::IgnoreFog)) {
        Word end = view.camera.fogEnd;
        if (view.options.viewDistance >= 2) {
            end = std::max(end, view.options.viewDistance == 2 ? 100000000 : 500000000);
        }
        if (sub(end, distance) <= sub(end, view.camera.fogStart)) {
            pass.fogged = true;
            float far = float(end) * view.scene.systemScale;
            float near = float(view.camera.fogStart) * view.scene.systemScale;
            if (far != near) {
                pass.fogSlope = 1 / (far - near);
                pass.fogBias = far / (far - near);
            }
        }
    }
    pass.original = m;
    if (m && m->shader) {
        resolveEffect(pass, *m->shader, node);
        shaderState(pass, node, bloomAvailable && (view.options.renderFlags2 & RenderFlag2::GlowFilter));
        if (view.camera.cameraFlags & 0x200000) {
            scalar(pass, "g_EnableGlow") = 0;
            if (pass.effect != EffectKind::Effects && pass.effect != EffectKind::Engine &&
                pass.effect != EffectKind::Advertising) {
                pass.writeAlpha = false;
            }
        }
    } else {
        pass.depthWrite = true;
        unsigned flags = 0;
        const Word classicId = animated ? animated->activeTexture : id;
        if (m) {
            flags = m->flags;
            pass.texture = {m->texture, m->bumpMap, m->specularMap, m->lightMap, m->environmentMap, 0, 0};
            scalar(pass, "g_MatDiffuseStrength") = m->textureValue / 100.f;
            scalar(pass, "g_MatReflectionStrength") = m->environmentStrength;
            auto* u = pass.uniform("g_MatEmissiveColor");
            for (int i = 0; i < 3; ++i) {
                u->value[i] = m->selfIllumination * m->diffuse[i] / 25500.f;
            }
        } else if (static_cast<unsigned>(classicId) < view.definitions.materials.size()) {
            const auto& global = view.definitions.materials[classicId];
            pass.catalogMaterial = &global;
            flags = global.flags;
            // ORIGINAL_BUG: The fixed global material path preloads the specular map and leaves its sampler empty.
            pass.texture = {global.texture, global.bumpMap, 0, global.lightMap, global.environmentMap, 0, 0};
            scalar(pass, "g_MatDiffuseStrength") =
                (global.diffuse[0] + global.diffuse[1] + global.diffuse[2]) / 765.f;
            scalar(pass, "g_MatReflectionStrength") = global.environmentStrength;
            auto* u = pass.uniform("g_MatEmissiveColor");
            for (int i = 0; i < 3; ++i) {
                u->value[i] = global.selfIllumination ? global.selfIllumination * global.diffuse[i] / 25500.f
                                                      : global.emissive[i] / 255.f;
            }
        } else {
            pass.texture[0] = classicId;
        }
        if (pass.texture[1] && pass.texture[4]) {
            // With a primary light and both legacy maps, the environment map supplies diffuse color.
            if (lights.primaryCount) {
                auto alternate = pass.texture[4];
                if (!m && unsigned(alternate) < view.definitions.materials.size()) {
                    alternate = view.definitions.materials[alternate].texture;
                }
                pass.texture[0] = alternate;
            }
            pass.texture[4] = 0;
        }
        pass.classicFlags = flags;
        scalar(pass, "g_MatSpecularPower") = 1;
        if (flags & MPF_DESTINATIONBLEND) {
            blend(pass, BlendFactor::One, BlendFactor::One);
        }
        if (flags & MPF_ALPHABLEND) {
            blend(pass, BlendFactor::SrcAlpha, BlendFactor::InvSrcAlpha);
        }
        if (flags & MPF_MULTIPLY) {
            blend(pass, BlendFactor::DstColor, BlendFactor::Zero);
        }
        if (flags & MPF_MULTIPLY2X) {
            blend(pass, BlendFactor::DstColor, BlendFactor::SrcColor);
        }
        if (flags & MPF_SRCCOLOR) {
            blend(pass, BlendFactor::SrcColor, BlendFactor::InvSrcColor);
        }
        if (pass.blend) {
            pass.depthWrite = false;
        }
        if (flags & MPF_ALPHATEST) {
            pass.depthWrite = true;
            pass.alphaTest = true;
            pass.blend = false;
        }
        pass.cull = !(flags & MPF_2SIDED);
        pass.nearestMag = pass.nearestMin = flags & MPF_NOFILTERING;
        pass.program = pass.texture[1] && !(node.flags2 & InstanceFlag2::DisableBumpMapping)
                           ? ShaderProgram::BaseNormalShipBumpOld
                           : ShaderProgram::BaseNormalShip;
    }
    if (m && m->shader &&
        ((m->flags & ModelMaterial::AnimatedTextureTransform) ||
         (node.flags2 & InstanceFlag2::HasTextureTransform))) {
        // A static HUD animation selects a UV transform by the shader's diffuse texture ID.
        // Its cached frame belongs to animation zero and can be unrelated to this material.
        if (auto* t = animation(node, pass.texture[0])) {
            pass.uv = textureMatrix(t->uv);
        }
    }
    if (id < 0) {
        if (m && m->shader) {
            pass.texture[0] = animated->activeTexture;
        }
        pass.uv = textureMatrix(animated->uv);
    }
    for (std::size_t i = 0; i < pass.texture.size(); ++i) {
        if (pass.texture[i] < 0) {
            if (auto* t = animation(node, pass.texture[i])) {
                pass.texture[i] = t->activeTexture;
                if (!i) {
                    pass.uv = textureMatrix(t->uv);
                }
            }
        }
    }
#ifdef X3_D3D9
    if (m && m->shader) {
        for (const auto& param : m->shader->parameters) {
            if (param.type == ShaderParamType::Integer && param.integer && isMaterialTexture(param.nameId)) {
                view.definitions.setTextureFlags(pass.texture[materialTextureSlot(param.nameId)], m->flags);
            }
        }
    }
#endif
    if (node.skin > 0 && pass.texture[0] >= 0) {
        auto& diffuse = pass.texture[0];
        auto replacement = view.definitions.remapSkinTexture(node.skin, diffuse);
        if (replacement != diffuse) {
            // ORIGINAL_BEHAVIOR: A skinned draw copies flags into the shared replacement texture.
            if (unsigned(diffuse) < view.definitions.textures.size()) {
                view.definitions.setTextureFlags(replacement, view.definitions.textures[diffuse].flags);
            }
            diffuse = replacement;
        }
    }
    if (m && m->shader && pass.texture[1] > 0 && (pass.flags & ShaderFlag::SupportsBump) &&
        group.usesTangents && !(node.flags2 & InstanceFlag2::DisableBumpMapping)) {
        pass.features |= ShaderFeature::Bump;
    }
    bool hasDetail = pass.texture[5] > 0;
#ifndef X3_D3D9
    hasDetail = hasDetail && (pass.flags & ShaderFlag::SupportsDetail);
#endif
    if (hasDetail) {
        const float halfAngle = (float(view.camera.focus / 2) / 65536.f) * 6.2831855f;
        const float weight =
            float(((float(node.size) * 0.5f) / float(distance)) / std::tan(double(halfAngle)));
        scalar(pass, "p_DetailMapBlendWeight") = std::min(weight, .9f);
    }
    if (node.alphaOverride) {
        scalar(pass, "g_AlphaValue") = node.alphaOverride / 255.f;
        pass.blend = true;
        pass.depthWrite = false;
    }
#ifndef X3_D3D9
    if (pass.effect == EffectKind::Effects && pass.blend && pass.source == BlendFactor::One &&
        pass.destination == BlendFactor::One && animated && (node.flags & InstanceFlag::UseCameraRotation) &&
        !(node.flags2 & (InstanceFlag2::ScreenSpace | InstanceFlag2::Bullet)) && !view.lensflare) {
        pass.program = ShaderProgram::AdditiveEffect;
    }
#endif
    if (draw.fogPass || (node.flags2 & InstanceFlag2::FogPass)) {
        pass.program = ShaderProgram::ZOnly;
        pass.writeAlpha = false;
        pass.writeColor = false;
        pass.alphaTest = false;
        pass.depthWrite = true;
        pass.depthTest = true;
    }
    pass.wrap |= bool(draw.mesh.parts[draw.part].flags & MeshPart::WrapTexture);
    return pass;
}

// TC_LoadOriginalTexture. Linux 0x080cd040 | Windows 0x00512650
video::BitmapRef loadMaterialTexture(video::TextureLoader& loader, const RenderDefinitions& definitions,
                                     Word id, Word interfaceScale, std::uint32_t renderFlags) {
    if (!(renderFlags & 0x100) || static_cast<unsigned>(id) >= definitions.textures.size()) {
        return {};
    }
    const auto& t = definitions.textures[id];
    const unsigned flags = t.flags;
    unsigned bitmapFlags = flags & (MPF_READABLE | MPF_WRITEABLE | MPF_NOFILTERING) ? 0x402c
                           : (renderFlags & RenderFlag::Mipmapping)                 ? 0x4000c02c
                                                                                    : 0x4000402c;
    if (flags & MPF_BESTQUALITY) {
        bitmapFlags &= ~0x40000000u;
    }
    bitmapFlags |= 0x04000000u;
    const bool alpha = unsigned(id) < definitions.materials.size() &&
                       definitions.materials[id].opacity != 255 &&
                       !(renderFlags & RenderFlag::DisableTextureAlpha);
    const int depth = alpha ? loader.rgbaDepth : loader.rgbDepth;
    const Word fontScale = flags & MPF_FONTSCALE ? std::max(interfaceScale, 1) : 1;
    if (flags & MPF_GENERATED) {
        if (static_cast<unsigned>(id) >= definitions.materials.size()) {
            return {};
        }
        const auto& material = definitions.materials[id];
        int width = static_cast<std::int16_t>(std::int64_t(material.generatedWidth) * fontScale);
        int height = static_cast<std::int16_t>(std::int64_t(material.generatedHeight) * fontScale);
        if (width <= 0 || height <= 0) {
            return {};
        }
        const bool textureAlpha = flags & MPF_TEXTUREALPHA;
#ifdef X3_D3D9
        // S_CreateSurface uses the adapter-selected texture format, then S_InitSurfaceFormat replaces the requested depth.
        const bool useAlpha = textureAlpha && !(renderFlags & RenderFlag::DisableTextureAlpha);
        auto bitmap = video::X_GenerateEBM(width, height, useAlpha ? loader.rgbaDepth : loader.rgbDepth,
                                           bitmapFlags | (textureAlpha ? 0x20000000 : 0));
        if (bitmap) {
            bitmap->opaqueTexture = !useAlpha;
            bitmap->deviceFormat = useAlpha ? loader.rgbaFormat : loader.rgbFormat;
        }
        return bitmap;
#else
        return video::X_GenerateEBM(width, height, depth, bitmapFlags | (textureAlpha ? 0x20000000 : 0));
#endif
    }
    const Word resolved = fontScale > 1 ? add(id, 10000) : id;
    std::string name;
    if (flags & MPF_IMPORTPICTURE) {
        if (loader.playerLogoPath.empty()) {
            return {};
        }
        name = loader.playerLogoPath;
    } else if (t.name.empty()) {
        name = "tex/true/" + std::to_string(resolved);
    } else {
        name = (t.flags & 0x10000000) ? "" : "textures/";
        name += t.name;
        // ORIGINAL_BEHAVIOR: The adjusted ID controls the suffix, including IDs already above 9999.
        if (resolved > 9999) {
            name += "_l";
        }
    }
    return loader.X_OpenTexture(name, bitmapFlags | (depth <= 16   ? 0x100100u
                                                     : depth <= 24 ? 0x80200u
                                                                   : 0x82000u));
}
} // namespace x3::engine3d
