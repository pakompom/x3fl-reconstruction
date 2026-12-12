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

#ifdef LitSurface
float3 primaryLighting(Light source, float3 normal, float3 eye, float specular) {
    float3 direction = source.position.xyz;
    float d = saturate(dot(normal, direction));
    float s = saturate(dot(eye, reflect(-direction, normal)));
#ifdef XtSurface
    s = pow(s, specularPower.x) * saturate(3.0 * d);
    return source.diffuse.rgb * (d * diffuseStrength.x + s * specularStrength.x * specular);
#else
    float falloff = smoothstep(0.0, 0.3, d);
#if defined(Boron)
    float intensity = d * 0.4 + pow(s, 10.0) * falloff * 3.0 * specular;
#elif defined(Paranid)
    float intensity = d * 0.5 + pow(s, 10.0) * falloff * 6.0 * specular;
#elif defined(Asteroid)
    float intensity = d + pow(s, 3.0) * falloff * specular;
#else
    float intensity = d * diffuseStrength.x + pow(s, specularPower.x) * falloff * specularStrength.x * specular;
#endif
    return source.diffuse.rgb * intensity;
#endif
}

float4 surface(Interpolants i, bool front) {
    float4 diffuse = SAMPLE(diffuseMap, i.uv.xy);
#ifdef Asteroid
    diffuse = saturate(lerp(diffuse, SAMPLE(detailMap, i.uv.zw), detailBlend.x));
#elif !defined(BaseNormalShipBumpOld)
    diffuse.rgb = mul(diffuse, colorCorrection).rgb;
#endif
#ifdef XtSurface
    float4 occlusion = SAMPLE(occlusionMap, i.uv.zw);
    float4 detail = SAMPLE(detailMap, i.uv.xy * detailTiling.x);
#ifdef XtStandardLighting
    if (decalMap.x != 0.0) {
        float3 a = 2.0 * diffuse.rgb * occlusion.rgb;
        float3 b = 1.0 - 2.0 * (1.0 - diffuse.rgb) * (1.0 - occlusion.rgb);
        float3 overlay = lerp(a, b, saturate(10.0 * (luminance(diffuse.rgb) - 0.45)));
        float opacity = saturate(dot(occlusion.rgb, float3(2, 2, 2)));
        diffuse.rgb = lerp(diffuse.rgb, overlay, opacity);
    }
#elif defined(XtStandardLightingDamage)
    if (decalMap.x != 0.0)
        diffuse.rgb *= occlusion.rgb;
#endif
#endif
#ifdef Bump
    float2 xy = SAMPLE(normalMap, i.uv.xy).wx * 2.0 - 1.0;
#ifdef XtSurface
    float2 detailXY = (detail.xy * 2.0 - 1.0) * normalDetail.x;
#ifdef XtStandardLightingDamage
    detailXY *= max(0.0, 1.0 - occlusion.r * 2.0);
#endif
    xy = xy * bumpStrength.x + detailXY;
#endif
    float z = sqrt(1.0 - saturate(dot(xy, xy)));
    float3 normal = normalize(xy.x * i.tangentV + xy.y * i.tangentU + z * i.normal);
#else
    float3 normal = normalize(i.normal);
#endif
#ifdef TwoSided
    if (front)
        normal = -normal;
#endif

#ifdef SPECULAR
    float specular = SAMPLE(specularMap, i.uv.xy).r;
#else
    float specular = 1.0;
#endif
#ifdef XtSurface
    float highlight = max(detail.a, specular);
#else
    float highlight = specular;
#endif
    float3 lit = primaryLighting(lights[0], normal, i.eye, highlight)
               + primaryLighting(lights[1], normal, i.eye, highlight) + i.lighting.rgb;
#ifdef Asteroid
    return float4(lit * diffuse.rgb, diffuse.a * i.lighting.a);
#else
    float4 light = SAMPLE(lightMap, i.uv.xy);
#if defined(BaseNormalShip) && !defined(Bump)
    float3 reflection = i.reflection;
#else
    float3 reflection = reflect(i.eye, normal);
#endif
    float3 environment = SAMPLE(environmentMap, reflection).rgb * specular * diffuse.rgb;
    float3 result = lit * diffuse.rgb;
    float opacity = lerp(diffuse.a * i.lighting.a, light.a, glow.x);

#if defined(Boron) || defined(Paranid) || defined(XtFresnel)
    float rim = saturate(1.0 - abs(dot(i.eye, reflection)));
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
    opacity = lerp(diffuse.a, light.a, glow.x) * i.lighting.a;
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
#elif defined(ZOnly)
    return 0;
#elif defined(Tag)
    return float4(1, 0, 1, 1);
#elif defined(PlanetHaze)
    float2 uv = float2(i.uv.x, 0.5);
    float3 rgb = SAMPLE(diffuseMap, uv).rgb + SAMPLE(diffuseMap, uv + float2(0.01, 0)).rgb
               + SAMPLE(diffuseMap, uv + float2(0.02, 0)).rgb;
    float4 result = float4(rgb * (i.uv.y / 3.0), 0.1);
#else
    float4 result = SAMPLE(diffuseMap, i.uv.xy);
#ifdef Planet
    result.rgb = mul(result, colorCorrection).rgb * i.color.rgb + SAMPLE(lightMap, i.uv.xy).rgb * i.color.a;
#elif defined(NebulaFog)
    result *= alpha.x;
#elif defined(Particle)
    result.rgb *= i.color.rgb;
    result.a = lerp(i.color.a, result.a, textureAlpha.x);
#elif defined(BloomNormalize)
    float strength = smoothstep(0.87, 1.0, luminance(result.rgb));
    result = float4(result.rgb * result.a, (1.0 - saturate(result.a)) * strength);
#elif defined(BloomFilter)
    const float offset[] = {0.0, 1.485002968, 3.465055258, 5.445218947};
    const float weight[] = {0.118624, 0.225778, 0.185221, 0.129689};
    result *= weight[0];
    [unroll] for (int n = 1; n < 4; ++n) {
        float2 delta = offset[n] * filterStep.xy;
        result += (SAMPLE(diffuseMap, i.uv.xy - delta) + SAMPLE(diffuseMap, i.uv.xy + delta)) * weight[n];
    }
#elif defined(BloomCombine)
    result = float4(result.rgb * 2.0 + result.a * 0.9, 0);
#elif defined(Texenv)
    result.a *= alpha.x;
#elif defined(AdditiveEffect)
    // ONE/ONE ignores source alpha. Fade RGB as in Windows effects.fb and
    // keep the SDL renderer's bloom mask in step with the emitted light.
    result *= alpha.x;
#elif defined(AdEffects)
    result.a = 0.4;
#elif defined(RenderPrimitive)
    result += tint;
#endif
#endif
#if !defined(Tag) && !defined(ZOnly)
#if !defined(ScreenQuad) && !defined(Particle) && !defined(SceneBuffer)
    if (result.a <= alphaReference)
        discard;
#endif
    return result;
#endif
}
