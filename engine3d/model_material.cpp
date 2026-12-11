#include "model.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
struct ParameterName {
    std::string_view name;
    ShaderParamId id;
};

constexpr ParameterName kParameterNames[]{
    {"t_DiffuseTexture", ShaderParamId::DiffuseTexture},
    {"t_BumpTexture", ShaderParamId::BumpTexture},
    {"t_SpecularTexture", ShaderParamId::SpecularTexture},
    {"t_LightMapTexture", ShaderParamId::LightMapTexture},
    {"t_CubeMapTexture", ShaderParamId::CubeMapTexture},
    {"t_DetailTexture", ShaderParamId::DetailTexture},
    {"t_OcclusionTexture", ShaderParamId::OcclusionTexture},
    {"t_AlphaTexture", ShaderParamId::AlphaTexture},
    {"t_DiffuseTexturemapChannel", ShaderParamId::DiffuseMapChannel},
    {"t_SpecularTexturemapChannel", ShaderParamId::SpecularMapChannel},
    {"t_LightMapTexturemapChannel", ShaderParamId::LightMapChannel},
    {"t_AlphaTexturemapChannel", ShaderParamId::AlphaMapChannel},
    {"t_BumpTexturemapChannel", ShaderParamId::BumpMapChannel},
    {"t_MinFilterTypeDiffuse", ShaderParamId::DiffuseMinFilter},
    {"t_FilterTypeDiffuse", ShaderParamId::DiffuseFilter},
    {"Tex2", ShaderParamId::Tex2},
    {"g_CullMode", ShaderParamId::CullMode},
    {"g_ALPHATESTENABLE", ShaderParamId::AlphaTestEnable},
    {"g_AlphaBlendEnable", ShaderParamId::AlphaBlendEnable},
    {"g_LightAmbientIntensity", ShaderParamId::AmbientLightIntensity},
    {"g_MatEmissiveColor", ShaderParamId::MaterialEmissiveColor},
    {"g_Wrap", ShaderParamId::Wrap},
    {"technique", ShaderParamId::Technique},
    {"TexAnimDuration", ShaderParamId::AnimationDuration},
    {"TexAnimRotation", ShaderParamId::AnimationRotation},
    {"TexAnimStartU", ShaderParamId::AnimationStartU},
    {"TexAnimStartV", ShaderParamId::AnimationStartV},
    {"TexAnimEndU", ShaderParamId::AnimationEndU},
    {"TexAnimEndV", ShaderParamId::AnimationEndV},
    {"TexAnimOriginU", ShaderParamId::AnimationOriginU},
    {"TexAnimOriginV", ShaderParamId::AnimationOriginV},
    {"colormatrix", ShaderParamId::ColorMatrix},
    {"effectfile", ShaderParamId::EffectFile},
    {"effectfilen", ShaderParamId::EffectFileN},
    {"rendermaterial", ShaderParamId::RenderMaterial},
    {"renderEnabled", ShaderParamId::RenderEnabled},
    {"LightDir_Dir0", ShaderParamId::LightDirection0},
    {"LightDir_Color0", ShaderParamId::LightColor0},
    {"LIGHT", ShaderParamId::Light},
    {"BUMP", ShaderParamId::Bump},
    {"ENVI", ShaderParamId::Environment},
    {"SPEC", ShaderParamId::Specular},
    {"diffcompression", ShaderParamId::DiffuseCompression},
    {"bumpcompression", ShaderParamId::BumpCompression},
    {"speccompression", ShaderParamId::SpecularCompression},
    {"lightcompression", ShaderParamId::LightCompression},
    {"nofiltering", ShaderParamId::NoFiltering},
    {"autofree", ShaderParamId::AutoFree},
};
constexpr types::NameValue kParameterTypes[]{
    {"SPTYPE_LONG", 0},    {"SPTYPE_BOOL", 1},    {"SPTYPE_FLOAT", 2},
    {"SPTYPE_FLOAT2", 3},  {"SPTYPE_FLOAT3", 4},  {"SPTYPE_FLOAT4", 5},
    {"SPTYPE_MATRIX3", 6}, {"SPTYPE_MATRIX4", 7}, {"SPTYPE_STRING", 8}};

bool sameParameter(std::string_view a, std::string_view b) {
    auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : int(c); };
    return std::ranges::equal(a, b, [&](char x, char y) { return fold(x) == fold(y); });
}

}

// Linux 0x0816dbe0 | Windows 0x004daf80
ShaderParamId classifyEffectParameter(std::string_view name) {
    for (const auto& e : kParameterNames) {
        if (sameParameter(e.name, name)) {
            return e.id;
        }
    }
    return ShaderParamId::Unknown;
}

// B3D_FindShaderParameter / B3D_ShaderParamMatchesId. Linux 0x08067ab0 / 0x080670d0 | Windows inlined in 0x0049afc0
const ShaderParameter* ShaderMaterial::parameter(ShaderParamId nameId) const {
    auto it =
        std::find_if(parameters.begin(), parameters.end(), [&](const auto& p) { return p.nameId == nameId; });
    return it == parameters.end() ? nullptr : &*it;
}

namespace {
template <std::size_t count> std::array<float, count> readVector(types::EgoReader& file) {
    std::array<float, count> value;
    for (auto& component : value) {
        component = file.floating();
    }
    return value;
}

template <std::size_t count> std::array<Word, count> readMatrix(types::EgoReader& file) {
    std::array<Word, count> value;
    // ORIGINAL_BUG: The file holds floats but both executables truncate them directly
    // to integer matrix elements. The effect binder uses those words as 16.16 values.
    for (auto& component : value) {
        component = truncateToWord(file.floating());
    }
    return value;
}
}

// B3DB_ReadShaderMaterial. Linux 0x080670e0 | Windows 0x00489680
bool readShaderMaterial(types::EgoReader& in, ShaderMaterial& shader, RenderDefinitions& definitions) {
    shader.binding.reset();
    shader.technique = in.shortFlags();
    shader.effect = in.string();
    // ORIGINAL_DEVIATION: The retail suffix check can read before a name shorter than three bytes.
    // Check the length first.
    if (shader.effect.size() >= 3 &&
        sameParameter(std::string_view(shader.effect).substr(shader.effect.size() - 3), ".fx")) {
        shader.effect.resize(shader.effect.size() - 3);
    }
    auto count = in.shortFlags();
    for (int i = 0; i < count && !in.failed(); ++i) {
        auto name = in.string();
        switch (static_cast<ShaderParamType>(in.shortFlags(kParameterTypes))) {
        case ShaderParamType::Integer:
        case ShaderParamType::Boolean:
            // ORIGINAL_BEHAVIOR: The file's Boolean type selects the integer constructor.
            shader.parameters.emplace_back(std::move(name), in.integer());
            break;
        case ShaderParamType::Real:
            shader.parameters.emplace_back(std::move(name), in.floating());
            break;
        case ShaderParamType::Float2:
            shader.parameters.emplace_back(std::move(name), readVector<2>(in));
            break;
        case ShaderParamType::Float3:
            shader.parameters.emplace_back(std::move(name), readVector<3>(in));
            break;
        case ShaderParamType::Float4:
            shader.parameters.emplace_back(std::move(name), readVector<4>(in));
            break;
        case ShaderParamType::Matrix3:
            shader.parameters.emplace_back(std::move(name), readMatrix<9>(in));
            break;
        case ShaderParamType::Matrix4:
            shader.parameters.emplace_back(std::move(name), readMatrix<16>(in));
            break;
        case ShaderParamType::String:
            shader.parameters.emplace_back(std::move(name), in.string(), definitions);
            break;
        default:
            in.setError();
            break;
        }
    }
    return !in.failed();
}

// Linux 0x0807b780 | Windows 0x0049afc0
void resolveMaterialShader(ModelMaterial& m) {
    if (!m.shader) {
        return;
    }
    auto scalar = [&](ShaderParamId id, float defaultValue) {
        auto p = m.shader->parameter(id);
        return p && p->type == ShaderParamType::Real ? p->values[0] : defaultValue;
    };
    auto enabled = [&](ShaderParamId id) {
        auto p = m.shader->parameter(id);
        return p && p->type == ShaderParamType::Integer && p->integer;
    };
    float duration = scalar(ShaderParamId::AnimationDuration, 0);
    float rotation = scalar(ShaderParamId::AnimationRotation, 0);
    if (duration != 0 || rotation != 0) {
        m.flags |= ModelMaterial::AnimatedTextureTransform;
        m.animationStart = {truncateToWord(scalar(ShaderParamId::AnimationStartU, 0) * kFixedOne),
                            truncateToWord(scalar(ShaderParamId::AnimationStartV, 0) * kFixedOne)};
        // ORIGINAL_BEHAVIOR: Missing EndU defaults to 1.0; missing EndV defaults to zero.
        m.animationEnd = {truncateToWord(scalar(ShaderParamId::AnimationEndU, 1) * kFixedOne),
                          truncateToWord(scalar(ShaderParamId::AnimationEndV, 0) * kFixedOne)};
        m.animationOrigin = {truncateToWord(scalar(ShaderParamId::AnimationOriginU, 0.5f) * kFixedOne),
                             truncateToWord(scalar(ShaderParamId::AnimationOriginV, 0.5f) * kFixedOne)};
        m.animationDuration = truncateToWord(duration * 1000.0f);
        m.animationRotation = truncateToWord(rotation * 1000.0f);
    }
    if (enabled(ShaderParamId::BumpTexture)) {
        m.flags |= MPF_BUMPMAP;
    }
    if (enabled(ShaderParamId::AlphaBlendEnable)) {
        m.flags |= enabled(ShaderParamId::AlphaTestEnable) ? MPF_ALPHATEST : MPF_DESTINATIONBLEND;
    }
}

// Linux 0x08067b20, 0x080ce050 | Windows inlined in 0x0049b320, 0x00513520
void updateMaterialTextures(ModelMaterial& m, RenderDefinitions& definitions) {
    for (int id : {m.texture, m.bumpMap, m.environmentMap, m.specularMap, m.lightMap, m.detailMap}) {
        definitions.setTextureFlags(id, static_cast<Word>(m.flags));
    }
}

} // namespace x3fl::engine3d
