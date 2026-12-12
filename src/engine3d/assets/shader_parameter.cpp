#include "model.hpp"

#include <algorithm>

namespace x3fl::engine3d {
namespace {
// S3D_LowBumpTextureName. Linux 0x0816e1f0 | Windows 0x004dae60
std::string S3D_LowBumpTextureName(std::string name) {
    auto pos = name.rfind("_bump");
    if (pos != name.npos) {
        name.replace(pos, 5, "_low_bump");
    }
    return name;
}

// Linux 0x0816e3a0 | Windows 0x004db4e0
Word S3D_ResolveMaterialTexture(ShaderParamId id, std::string_view name, std::string_view value,
                                RenderDefinitions& definitions) {
    if (id == ShaderParamId::Unknown) {
        id = classifyEffectParameter(name);
        if (id < ShaderParamId::DiffuseTexture || id > ShaderParamId::DetailTexture) {
            return -1;
        }
    } else {
        // ORIGINAL_BEHAVIOR: Classification ignores case, but a known ID requires a lowercase 't'.
        // The ID path also recognizes occlusion. Neither path resolves t_AlphaTexture.
        if (!isMaterialTexture(id) || name.empty() || name.front() != 't') {
            return -1;
        }
    }
    if (id == ShaderParamId::BumpTexture && definitions.lowBumpTextures) {
        return static_cast<std::int16_t>(definitions.textureId(S3D_LowBumpTextureName(std::string(value))));
    }
    return static_cast<std::int16_t>(definitions.textureId(value));
}
}

// B3D_ShaderParamInitInteger / ConvertedInteger. Linux 0x08065ca0 / 0x08065e00 | Windows 0x00488870
ShaderParameter::ShaderParameter(std::string key, Word value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Integer),
      integer(value) {}

// B3D_ShaderParamInitFloat. Linux 0x080660c0 | Windows 0x00488a20
ShaderParameter::ShaderParameter(std::string key, float value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Real),
      values{value} {}

// B3D_ShaderParamInitFloat2. Linux 0x08066220 | Windows 0x00488be0
ShaderParameter::ShaderParameter(std::string key, std::array<float, 2> value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Float2),
      values{value[0], value[1]} {}

// B3D_ShaderParamInitFloat3. Linux 0x08066380 | Windows 0x00488da0
ShaderParameter::ShaderParameter(std::string key, std::array<float, 3> value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Float3),
      values{value[0], value[1], value[2]} {}

// B3D_ShaderParamInitFloat4. Linux 0x080664e0 | Windows 0x00488f60
ShaderParameter::ShaderParameter(std::string key, std::array<float, 4> value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Float4),
      values(value) {}

// B3D_ShaderParamInitMatrix3x3. Linux 0x08066940 | Windows 0x00489120
ShaderParameter::ShaderParameter(std::string key, const std::array<Word, 9>& value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Matrix3) {
    for (unsigned row = 0; row < 3; ++row) {
        std::copy_n(value.begin() + 3 * row, 3, matrix.begin() + 4 * row);
    }
}

// B3D_ShaderParamInitMatrix4x4. Linux 0x08066c00 | Windows 0x004892c0
ShaderParameter::ShaderParameter(std::string key, const std::array<Word, 16>& value)
    : name(std::move(key)), nameId(classifyEffectParameter(name)), type(ShaderParamType::Matrix4),
      matrix(value) {}

// B3D_ShaderParamInitString. Linux 0x08066ef0 | Windows 0x00489460
ShaderParameter::ShaderParameter(std::string key, std::string value, RenderDefinitions& definitions)
    : name(std::move(key)), nameId(classifyEffectParameter(name)) {
    auto id = S3D_ResolveMaterialTexture(nameId, name, value, definitions);
    if (id == -1) {
        type = ShaderParamType::String;
        text = std::move(value);
    } else {
        type = ShaderParamType::Integer;
        integer = id;
    }
}
} // namespace x3fl::engine3d
