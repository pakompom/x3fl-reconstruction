#include "draw.hlsli"

// The shader build packs the material's active texture slots into space2.
#define TEXTURE(name, kind, index) \
    kind name : register(t##index, space2); \
    SamplerState name##Sampler : register(s##index, space2)
#define DECLARE(name, kind, index) TEXTURE(name, kind, index)
#define SAMPLE(name, uv) name.Sample(name##Sampler, uv)
#ifdef DIFFUSE
DECLARE(diffuseMap, Texture2D, DIFFUSE);
#endif
#ifdef NORMAL
DECLARE(normalMap, Texture2D, NORMAL);
#endif
#ifdef SPECULAR
DECLARE(specularMap, Texture2D, SPECULAR);
#endif
#ifdef LIGHT
DECLARE(lightMap, Texture2D, LIGHT);
#endif
#ifdef ENVIRONMENT
DECLARE(environmentMap, TextureCube, ENVIRONMENT);
#endif
#ifdef DETAIL
DECLARE(detailMap, Texture2D, DETAIL);
#endif
#ifdef OCCLUSION
DECLARE(occlusionMap, Texture2D, OCCLUSION);
#endif

float luminance(float3 rgb) {
    return dot(rgb, float3(0.299, 0.587, 0.114));
}

float3 corrected(float3 rgb) {
    return mul(float4(rgb, 1), colorCorrection).rgb;
}

#ifdef LitSurface
float3 overlay(float3 base, float3 tintColor) {
    float3 a = 2.0 * base * tintColor;
    float3 b = 1.0 - 2.0 * (1.0 - base) * (1.0 - tintColor);
    return lerp(a, b, saturate(10.0 * (luminance(base) - 0.45)));
}

float3 primaryLighting(Light source, float3 normal, float3 eye, float specular) {
    float3 direction = source.position.xyz;
    float d = saturate(dot(normal, direction));
    float s = saturate(dot(eye, reflect(-direction, normal)));
    float falloff = saturate(3.0 * d);
#if defined(Boron)
    float intensity = d * 0.4 + pow(s, 10.0) * falloff * 3.0 * specular;
#elif defined(Paranid)
    float intensity = d * 0.5 + pow(s, 10.0) * falloff * 6.0 * specular;
#elif defined(Glass)
    float intensity = d * 0.5 + pow(s, 6.0) * falloff * 3.0 * specular;
#elif defined(Asteroid)
    float intensity = d + pow(s, 3.0) * falloff * specular;
#else
    float intensity = d * diffuseStrength.x + pow(s, specularPower.x) * falloff * specularStrength.x * specular;
#endif
    return source.diffuse.rgb * intensity;
}

float4 surface(Interpolants i, bool front) {
    float4 diffuse = SAMPLE(diffuseMap, i.uv.xy);
#ifdef Asteroid
    diffuse.rgb = lerp(diffuse.rgb, SAMPLE(detailMap, i.uv.zw).rgb, detailBlend.x);
#elif defined(Ship) || defined(XtStandardLighting) || defined(XtTerraformer)
    // FL overlays g_MatQualityColor before color correction. The TC/AP tint is neutral.
    diffuse.rgb = corrected(overlay(diffuse.rgb, tint.rgb));
#elif defined(Paranid) || defined(XtStandardLightingDamage)
    diffuse.rgb = corrected(diffuse.rgb);
#endif
#ifdef XtSurface
    float4 occlusion = SAMPLE(occlusionMap, i.uv.zw);
#if defined(XtStandardLighting) || (defined(XtStandardLightingDamage) && !defined(Bump))
    if (decalMap.x != 0.0) {
        float opacity = saturate(dot(occlusion.rgb, float3(2, 2, 2)));
        diffuse.rgb = lerp(diffuse.rgb, overlay(diffuse.rgb, occlusion.rgb), opacity);
    }
#elif defined(XtStandardLightingDamage)
    if (decalMap.x != 0.0)
        diffuse.rgb *= occlusion.rgb;
#endif
#endif
#ifdef Bump
    // standard_lighting.fb BUMPMAP_LOW reads RGB. BUMPMAP uses DXT5 alpha and green.
    float4 bump = SAMPLE(normalMap, i.uv.xy) * 2.0 - 1.0;
#ifdef BaseNormalShipBumpOld
    float3 n = bump.xyz;
#else
    float2 xy = bump.wy;
#ifdef XtSurface
    float4 detail = SAMPLE(detailMap, i.uv.xy * detailTiling.x);
    float2 detailXY = (detail.xy * 2.0 - 1.0) * normalDetail.x;
#ifdef XtStandardLightingDamage
    detailXY *= max(0.0, 1.0 - occlusion.r * 2.0);
#endif
    xy = xy * bumpStrength.x + detailXY;
#endif
    // D3D9 rsq takes the absolute value, including detail normals outside the unit circle.
    float3 n = float3(xy, sqrt(abs(1.0 - dot(xy, xy))));
#endif
    float3 normal = normalize(n.x * i.tangentV + n.y * i.tangentU + n.z * i.normal);
#ifdef XtStandardLightingDamage
    normal *= occlusion.b;
#endif
#else
    float3 normal = normalize(i.normal);
#endif
#ifdef TwoSided
    if (front)
        normal = -normal;
#endif

    float specular = SAMPLE(specularMap, i.uv.xy).r;
#if defined(XtSurface) && defined(Bump)
    float highlight = max(detail.a, specular);
#else
    float highlight = specular;
#endif
    float3 eye = normalize(i.eye);
    float3 lit = primaryLighting(lights[0], normal, eye, highlight) + saturate(i.lighting.rgb);
#ifndef Paranid
    lit += primaryLighting(lights[1], normal, eye, highlight);
#endif
#ifdef Asteroid
    return float4(lit * diffuse.rgb, diffuse.a * i.lighting.a);
#elif defined(Glass)
    float3 environment = SAMPLE(environmentMap, i.reflection).rgb;
    return float4(lit * diffuse.rgb + 0.5 * specular * i.fresnel.x * environment, diffuse.a * i.lighting.a);
#else
    float4 light = SAMPLE(lightMap, i.uv.xy);
#if !defined(XtSurface) && !defined(Bump)
    float3 reflection = i.reflection;
#else
    float3 reflection = reflect(-eye, normal);
#endif
    float3 environment = SAMPLE(environmentMap, reflection).rgb * specular * diffuse.rgb;
    float3 result = lit * diffuse.rgb;
    float opacity = lerp(diffuse.a, light.a, glow.x) * i.lighting.a;

#if defined(Boron) || defined(Paranid) || defined(XtFresnel)
    float rim = saturate(1.0 - abs(dot(eye, reflection)));
    float3 w = i.mixWeights;
#endif
#ifdef Boron
    float3 shade = w.r * float3(38, 111, 117) + w.g * float3(190, 103, 25) + w.b * float3(136, 141, 117);
    shade += float3(81, 253, 240) * i.fresnel.y + float3(151, 187, 74) * pow(rim, 5.0);
    result *= 0.5 + 0.5 * shade / 255.0;
    result += float3(112, 164, 183) / 255.0 * i.fresnel.x * environment;
#elif defined(Paranid)
    float3 shade = w.r * float3(137, 151, 177) + w.g * float3(73, 97, 103) + w.b * float3(110, 59, 25);
    shade += float3(104, 128, 164) * pow(rim, 9.0);
    result *= 0.5 + 0.5 * shade / 255.0;
    result += i.fresnel.x * environment;
#elif defined(XtSurface)
#ifdef XtFresnel
    float3 shade = w.r * color1.rgb + w.g * color2.rgb + w.b * color3.rgb;
    shade += highlightColor.rgb * i.fresnel.y + lineColor.rgb * pow(rim, linePower.x);
    result *= 1.0 + colorWeight.x * (shade - 1.0);
#endif
    result += i.fresnel.x * reflectionStrength.x * environment;
    result *= pow(occlusion.a, occlusionStrength.x);
#ifdef XtTerraformer
    result += occlusion.rgb;
#endif
#else
    result += reflectionStrength.x * environment;
#endif
    return float4(result + light.rgb, opacity);
#endif
}
#endif

float4 main(Interpolants i
#ifdef TwoSided
    , bool front : SV_IsFrontFace
#endif
) : SV_Target0 {
#ifdef LitSurface
#ifdef TwoSided
    float4 result = surface(i, front);
#else
    float4 result = surface(i, false);
#endif
#elif defined(Overlay)
    if (i.uv.x >= 0)
        return float4(diffuseMap.SampleLevel(diffuseMapSampler, i.uv, 0).rgb, 1);
    return i.color;
#elif defined(ZOnly)
    return 0;
#elif defined(Tag)
    return float4(1, 0, 1, 1);
#elif defined(PlanetHaze)
    float2 uv = float2(i.uv.x, 0.5);
    float3 rgb = SAMPLE(diffuseMap, uv).rgb + SAMPLE(diffuseMap, uv + float2(0.01, 0)).rgb
               + SAMPLE(diffuseMap, uv + float2(0.02, 0)).rgb;
    float4 result = float4(rgb * (i.uv.y / 3.0), 0.05);
#else
    float4 result = SAMPLE(diffuseMap, i.uv.xy);
#ifdef Planet
    result.rgb = corrected(result.rgb) * i.color.rgb + SAMPLE(lightMap, i.uv.xy).rgb * i.color.a;
    result.a *= alpha.x;
#elif defined(Moon)
    float3 lit = i.color.rgb + i.specular * SAMPLE(specularMap, i.uv.xy).r;
    result.rgb = lerp(result.rgb, SAMPLE(detailMap, i.uv.zw).rgb, detailBlend.x);
    result.rgb = lit * result.rgb + SAMPLE(lightMap, i.uv.xy).rgb * i.color.a;
    result.a *= alpha.x;
#elif defined(NebulaFog)
    result.rgb *= alpha.x;
#elif defined(SceneBuffer)
    result.rgb *= i.fade;
#elif defined(SceneBufferAlpha)
    result.a *= i.fade;
#elif defined(Particle)
    result.rgb *= i.color.rgb;
    result.a = lerp(i.color.a, result.a, textureAlpha.x);
#elif defined(BloomNormalize)
    float strength = smoothstep(0.87, 1.0, luminance(result.rgb));
    result = float4(result.rgb * result.a, (1.0 - saturate(result.a)) * strength);
#elif defined(BloomFilter)
    // Pair adjacent taps of bloom.fb's 25-tap Gaussian using linear interpolation.
    const float offset[] = {0.0, 1.485004498, 3.465057055, 5.445220765,
                            7.425557483, 9.406126897, 11.386985824};
    const float weight[] = {0.096935921, 0.184499595, 0.151357613, 0.105978386,
                            0.063332929, 0.032302343, 0.014061174};
    result *= weight[0];
    [unroll] for (int n = 1; n < 7; ++n) {
        float2 delta = offset[n] * filterStep.xy;
        result += (SAMPLE(diffuseMap, i.uv.xy - delta) + SAMPLE(diffuseMap, i.uv.xy + delta)) * weight[n];
    }
#elif defined(BloomCombine)
    result = float4(result.rgb * 2.0 + result.a * 0.9, 0);
#elif defined(Texenv)
    result.a *= alpha.x;
#elif defined(AdditiveEffect)
    // effects.fb and engine.fb fade RGB and preserve the sampled alpha.
    result.rgb = corrected(result.rgb) * i.fade;
#elif defined(AdEffects)
    result.rgb = corrected(result.rgb);
    result.a = 0.4;
#elif defined(RenderPrimitive)
    result += tint;
#endif
#endif
#if !defined(Tag) && !defined(ZOnly) && !defined(Overlay)
#if !defined(ScreenQuad) && !defined(Particle) && !defined(Batch)
    if (result.a < alphaReference)
        discard;
#endif
    return result;
#endif
}
