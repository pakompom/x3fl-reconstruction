// Shared by VS and PS. The reference programs are the Windows shader/3_0/*.fb effects.
#if defined(XtStandardLighting) || defined(XtTerraformer) || defined(XtStandardLightingDamage)
#define XtSurface
#endif
#if defined(BaseNormalShip) || defined(BaseNormalShipBumpOld)
#define Ship
#endif
#if defined(XtSurface) || defined(Ship) || defined(Boron) || defined(Paranid) || defined(Asteroid) || defined(Glass)
#define LitSurface
#endif
#if defined(SceneBuffer) || defined(SceneBufferAlpha)
#define Batch
#endif
#if defined(BloomNormalize) || defined(BloomFilter) || defined(BloomCombine) || defined(RenderPrimitive)
#define ScreenQuad
#endif

struct Light {
    float4 position;
    float4 diffuse;
    float4 attenuation;
};

// See ShaderUniforms. SDL GPU assigns vertex and fragment constants to different spaces.
#ifdef VERTEX
cbuffer Draw : register(b0, space1) {
#else
cbuffer Draw : register(b0, space3) {
#endif
    row_major float4x4 clipTransform;
    row_major float4x4 world;
    row_major float4x4 worldInverseTranspose;
    row_major float4x4 viewInverse;
    row_major float4x4 view;
    row_major float4x4 projection;
    row_major float4x4 uvTransform;
    row_major float4x4 colorCorrection;
    Light lights[10];

    // Keep the order of BoundShaderMaterial::uniforms. A float4 per slot also
    // keeps array strides identical across HLSL, std140 and Metal.
    float4 glow;
    float4 alpha;
    float4 bumpStrength;
    float4 normalDetail;
    float4 diffuseStrength;
    float4 specularStrength;
    float4 specularPower;
    float4 reflectionStrength;
    float4 occlusionStrength;
    float4 emissive;
    float4 fresnelExponent;
    float4 minFresnel;
    float4 detailBlend;
    float4 detailTiling;
    float4 enableFog;
    float4 colorMixing;
    float4 decalMap;
    float4 color1;
    float4 color2;
    float4 color3;
    float4 lineColor;
    float4 highlightColor;
    float4 linePower;
    float4 highlightPower;
    float4 colorWeight;
    float4 filterStep;
    float4 textureAlpha;

    float fogBias;
    float fogSlope;
    float lightCount;
    float alphaReference;
    float4 tint;
};

struct Interpolants {
    float4 position : SV_Position;
#ifdef Overlay
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
#elif !defined(ZOnly) && !defined(Tag)
    float4 uv : TEXCOORD0;
#endif
#ifdef LitSurface
    float3 eye : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float4 lighting : TEXCOORD3;
#ifdef Bump
    float3 tangentU : TEXCOORD4;
    float3 tangentV : TEXCOORD5;
#elif !defined(XtSurface) && !defined(Asteroid)
    float3 reflection : TEXCOORD4;
#endif
#if defined(XtFresnel) || defined(Boron) || defined(Paranid)
    float3 mixWeights : TEXCOORD6;
#endif
#if defined(XtSurface) || defined(Boron) || defined(Paranid) || defined(Glass)
    float2 fresnel : TEXCOORD7;
#endif
#elif defined(Planet) || defined(Particle) || defined(Moon)
    float4 color : TEXCOORD1;
#ifdef Moon
    float specular : TEXCOORD2;
#endif
#elif defined(Batch) || defined(AdditiveEffect)
    float fade : TEXCOORD1;
#endif
};
