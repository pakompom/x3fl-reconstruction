#pragma once

#include "../system/native_memory.hpp"
#include "render_definitions.hpp"

#include <memory>
#include <optional>

namespace x3fl::engine3d {

using PackedVector = std::array<std::int16_t, 3>; // Q14 mesh-space coordinate or normal.

struct TexCoord {
    Word u{};
    Word v{};
};

// Optional fields in a BOB1 POIN record.
struct BodyPointFields {
    enum : std::uint16_t { Position = 1, Uv = 2, SecondaryUV = 4, Normal = 8, SmoothingGroup = 16 };
};

struct ModelVertex {
    PackedVector position{};
    PackedVector normal{};
    TexCoord uv{};
    std::uint32_t smoothingGroup{};
};

struct ModelFace {
    std::array<Word, 3> vertices;
    std::int16_t flags{};
};

struct TangentFrame {
    Word vertex{};
    PackedVector tangent{};
    PackedVector bitangent{};
};

struct BoneWeight {
    Word bone{};
    Word weight{};
};

struct FaceGroup {
    Word material{};
    system::NativeVector<ModelFace, 3> faces;
    bool transparent{};
    std::vector<Word> boneRemap;
    Word usedBones{};
    system::NativeVector<TangentFrame, 3> tangents;
};

struct MeshPart {
    enum Flag : std::uint32_t {
        WrapTexture = 0x2,
        ExplicitCentroid = 0x4,
        AllTransparent = 0x20,
        LaserMount = 0x200,
        DockingPosition = 0x1000,
        CockpitPosition = 0x8000,
        HasAnimatedMaterial = 0x40000,
        PrecomputedTangentsAndBounds = 0x10000000,
        TangentFrameMask = 0x30000000,
    };

    std::uint32_t flags{};
    std::vector<FaceGroup> groups;
    Vec3 centroid{};
    Vec3 boundsCenter{};
    Vec3 halfExtent{};
    Word maxExtent{};
};
struct RenderMesh;

struct ModelMesh {
    enum Flag : std::uint32_t {
        HasAnimatedMaterials = 0x1,
        HasWeights = 0x4,
        CollideWithTransparentFaces = 0x10,
        HasSecondaryUV = 0x20,
    };

    std::shared_ptr<RenderMesh> rendering;
    Word renderReferences{};
    Word baseSize{};
    Word lodPixelThreshold{};
    std::uint32_t flags{};
    system::NativeVector<ModelVertex, 3> vertices;
    system::NativeVector<TexCoord, 3> secondaryUV;
    std::vector<MeshPart> parts;
    std::vector<std::string> bones;
    std::vector<std::vector<BoneWeight>> weights;
    Word maxBonesPerVertex{};
    Vec3 maxExtent{};
};

// IDs returned by S3D_ClassifyEffectParameter. The seven material texture IDs are consecutive.
enum class ShaderParamId : Word {
    Unknown = 0,
    DiffuseTexture = 1,
    BumpTexture = 2,
    SpecularTexture = 3,
    LightMapTexture = 4,
    CubeMapTexture = 5,
    DetailTexture = 6,
    OcclusionTexture = 7,
    AlphaTexture = 8,
    DiffuseMapChannel = 9,
    SpecularMapChannel = 10,
    LightMapChannel = 11,
    AlphaMapChannel = 12,
    BumpMapChannel = 13,
    DiffuseMinFilter = 14,
    DiffuseFilter = 15,
    Tex2 = 16,
    CullMode = 17,
    AlphaTestEnable = 18,
    AlphaBlendEnable = 19,
    AmbientLightIntensity = 20,
    MaterialEmissiveColor = 21,
    Wrap = 22,
    Technique = 23,
    AnimationDuration = 24,
    AnimationRotation = 25,
    AnimationStartU = 26,
    AnimationStartV = 27,
    AnimationEndU = 28,
    AnimationEndV = 29,
    AnimationOriginU = 30,
    AnimationOriginV = 31,
    ColorMatrix = 32,
    EffectFile = 33,
    EffectFileN = 34,
    RenderMaterial = 35,
    RenderEnabled = 36,
    LightDirection0 = 37,
    LightColor0 = 38,
    Light = 39,
    Bump = 40,
    Environment = 41,
    Specular = 42,
    DiffuseCompression = 43,
    BumpCompression = 44,
    SpecularCompression = 45,
    LightCompression = 46,
    NoFiltering = 47,
    AutoFree = 48,
};

constexpr bool isMaterialTexture(ShaderParamId id) {
    return id >= ShaderParamId::DiffuseTexture && id <= ShaderParamId::OcclusionTexture;
}

constexpr std::size_t materialTextureSlot(ShaderParamId id) {
    return static_cast<Word>(id) - static_cast<Word>(ShaderParamId::DiffuseTexture);
}

enum class ShaderParamType : std::int16_t {
    Integer,
    Boolean,
    Real,
    Float2,
    Float3,
    Float4,
    Matrix3,
    Matrix4,
    String
};

struct ShaderParameter {
    ShaderParameter(std::string name, Word value);
    ShaderParameter(std::string name, float value);
    ShaderParameter(std::string name, std::array<float, 2> value);
    ShaderParameter(std::string name, std::array<float, 3> value);
    ShaderParameter(std::string name, std::array<float, 4> value);
    ShaderParameter(std::string name, const std::array<Word, 9>& value);
    ShaderParameter(std::string name, const std::array<Word, 16>& value);
    ShaderParameter(std::string name, std::string value, RenderDefinitions& definitions);
    std::string name;
    ShaderParamId nameId{};
    ShaderParamType type{};
    Word integer{};
    std::array<float, 4> values{};
    std::array<Word, 16> matrix{};
    std::string text;
};

struct BoundShaderMaterial;

struct ShaderMaterial {
    std::int16_t technique{};
    std::string effect;
    std::vector<ShaderParameter> parameters;
    const ShaderParameter* parameter(ShaderParamId nameId) const;
    mutable std::shared_ptr<const BoundShaderMaterial> binding;
};

struct ModelMaterial {
    enum Flag : std::uint32_t {
        AnimatedTextureTransform = 0x8000000,
        TransparentGroupMask = MPF_DESTINATIONBLEND | MPF_ALPHABLEND | MPF_MULTIPLY | MPF_SRCCOLOR,
    };

    std::int16_t index{};
    std::int16_t texture{};
    std::array<std::int16_t, 3> ambient{};
    std::array<std::int16_t, 3> diffuse{};
    std::array<std::int16_t, 3> specular{};
    std::int16_t materialId{};
    std::int16_t transparency{};
    std::int16_t selfIllumination{};
    std::int16_t shininess{};
    std::int16_t shineStrength{};
    std::uint32_t flags{};
    std::int16_t textureValue{};
    std::int16_t environmentMap{};
    std::int16_t environmentStrength{};
    std::int16_t bumpMap{};
    std::int16_t bumpStrength{};
    std::int16_t lightMap{};
    std::int16_t lightStrength{};
    std::int16_t specularMap{};
    std::int16_t specularStrength{};
    std::int16_t detailMap{};
    std::int16_t detailStrength{};
    std::optional<ShaderMaterial> shader;
    TexCoord animationStart{};
    TexCoord animationEnd{};
    TexCoord animationOrigin{};
    Word animationDuration{};
    Word animationRotation{};
};

using CollisionVertex = std::array<float, 3>;
using CollisionVertices = std::array<CollisionVertex, 3>;

struct CollisionTriangle {
    Word id{};
    CollisionVertices vertices{};
};
struct CollisionTree;
enum class CollisionStatus {
    Success = 0,
    OutOfMemory = 1,
    UnprocessedModel = 3,
    OutOfSequence = 4,
    EmptyModel = 5
};

struct ModelCollision {
    enum class State { Empty = 0, Building = 1, Processed = 3 };
    std::vector<CollisionTriangle> triangles;
    std::shared_ptr<CollisionTree> tree;
    State state{State::Empty};

    CollisionStatus beginModel();
    CollisionStatus addTriangle(CollisionVertices vertices, Word id);
    CollisionStatus endModel();
};

struct ModelBody {
    enum Flag : std::uint32_t {
        HasAnimatedMaterials = 0x1,
        HasEnvironmentMap = 0x2,
        HasBumpMap = 0x4,
        HasBones = 0x8,
        LocalMaterials = 0x10,
        RetainRenderGeometry = 0x20,
        Dummy = 0x40,
    };

    Word id{};
    Word unusedSince{};
    std::string name;
    bool hasName{};
    std::uint32_t flags{};
    std::optional<ModelCollision> collision;
    Word collisionLod{};
    std::vector<ModelMaterial> materials;
    std::vector<ModelMesh> meshes;
    std::int16_t sound{};
    std::int16_t soundVolumeMin{};
    std::int16_t soundVolumeMax{};
    Word soundRangeMin{};
    Word soundRangeMax{};
    std::uint32_t soundFlags{};
    Word outerCone{};
    Word innerCone{};
    Vec3 soundDirection{};
};

Vec3 unpack(PackedVector value);
PackedVector pack(Vec3 value);
Vec3 normalizeFixedComponents(Vec3 value);
void generateMissingNormal(ModelMesh& mesh, Word a, Word b, Word c);
void computeCentroid(const ModelMesh& mesh, MeshPart& part);
void computeBounds(const ModelMesh& mesh, MeshPart& part);
Word maxVertexExtent(const ModelMesh& mesh, const MeshPart& part);
Vec3 maxPartExtents(const ModelMesh& mesh);

ShaderParamId classifyEffectParameter(std::string_view name);
bool readShaderMaterial(types::EgoReader& in, ShaderMaterial& shader, RenderDefinitions& definitions);
void resolveMaterialShader(ModelMaterial& material);
void updateMaterialTextures(ModelMaterial& material, RenderDefinitions& definitions);
std::optional<ModelBody> readBinaryBody(std::span<const std::uint8_t> bytes, Word id, bool dummy,
                                        RenderDefinitions& rendering, Diagnostic report = nullptr);
struct BodyLoadWorkspace;
std::optional<ModelBody> readTextBody(std::span<const std::uint8_t> bytes, Word id, bool dummy,
                                      RenderDefinitions& rendering, Diagnostic report = nullptr,
                                      BodyLoadWorkspace* workspace = nullptr, std::string_view filename = {});

} // namespace x3fl::engine3d
