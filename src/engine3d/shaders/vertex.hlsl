#include "draw.hlsli"

struct Vertex {
#ifdef Overlay
    float2 position : TEXCOORD0;
    float4 color : TEXCOORD1;
    float2 uv : TEXCOORD2;
#elif defined(ScreenQuad)
    float2 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
#elif defined(Batch) || defined(Particle)
    float3 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
#ifdef Particle
    float2 offset : TEXCOORD3;
#endif
#else
    float4 position : TEXCOORD0;
#if !defined(ZOnly) && !defined(Tag) && !defined(PlanetHaze)
    float4 uv : TEXCOORD1;
#endif
#if defined(LitSurface) || defined(Planet) || defined(PlanetHaze) || defined(Moon)
#if defined(PlanetHaze) && !defined(DXIL)
    [[vk::location(2)]]
#endif
    float4 normal : TEXCOORD2;
#endif
#ifdef Bump
    float4 tangentU : TEXCOORD3;
    float4 tangentV : TEXCOORD4;
#endif
#endif
};

float3 localLighting(float3 position, float3 normal) {
    float3 result = 0;
    // The first two slots are reserved for the primary lights.
    for (int i = 2; i < int(lightCount); ++i) {
        float3 delta = lights[i].position.xyz - position;
        float d2 = max(dot(delta, delta), 1e-12);
        float invD = rsqrt(d2);
        float3 terms = float3(1, d2 * invD, d2);
        float attenuation = saturate(rcp(dot(terms, lights[i].attenuation.xyz)));
        result += lights[i].diffuse.rgb * saturate(dot(delta * invD, normal)) * attenuation;
    }
    return result;
}

float visibility(float3 toEye) {
    return alpha.x * saturate(fogBias - fogSlope * length(toEye));
}

Interpolants main(Vertex v) {
    Interpolants o = (Interpolants)0;
#ifdef Overlay
    o.position = float4(v.position * tint.xy + float2(-1, 1), 0, 1);
    o.color = v.color;
    o.uv = v.uv;
#elif defined(ScreenQuad)
    o.position = float4(v.position, 1, 1);
    o.uv.xy = v.uv;
#elif defined(Particle)
    float4 center = mul(float4(v.position, 1), view);
    center.xy += v.offset;
    o.position = mul(center, projection);
    // D3DCOLOR is packed AARRGGBB. UBYTE4_NORM exposes its bytes in BGRA order.
    o.color = v.color.bgra;
    o.uv.xy = v.uv;
#elif defined(Batch)
    o.position = mul(float4(v.position, 1), clipTransform);
    o.uv.xy = v.uv;
    o.fade = v.color.a;
#else
    o.position = mul(v.position, clipTransform);
#if defined(LitSurface) || defined(Planet) || defined(PlanetHaze) || defined(Moon) || defined(AdditiveEffect)
    float3 position = mul(v.position, world).xyz;
    float3 toEye = viewInverse[3].xyz - position;
#ifndef AdditiveEffect
#if defined(Ship) || defined(Asteroid)
    float3 eye = toEye;
#else
    float3 eye = normalize(toEye);
#endif
    float3 normal = mul(float4(v.normal.xyz, 1), worldInverseTranspose).xyz;
#endif
#endif
#if !defined(ZOnly) && !defined(Tag) && !defined(PlanetHaze) && !defined(ZOnlyAlpha)
    o.uv.xy = mul(float4(v.uv.xy, 0, 1), uvTransform).xy;
#endif
#ifdef LitSurface
#if defined(XtSurface) && !defined(Bump)
    // ORIGINAL_DEVIATION: The Windows XT DEFAULT vertex shader passes the raw eye
    // vector but omits UV2 and the Fresnel inputs read by its pixel shader. Supply
    // those missing varyings using the same calculations as BUMPMAP.
    o.eye = toEye;
#else
    o.eye = eye;
#endif
    o.normal = normal;
    o.lighting = float4(localLighting(position, normal) + emissive.rgb, visibility(toEye));
#ifdef Bump
    o.tangentU = mul(float4(v.tangentU.xyz, 1), worldInverseTranspose).xyz;
    o.tangentV = mul(float4(v.tangentV.xyz, 1), worldInverseTranspose).xyz;
#elif !defined(XtSurface) && !defined(Asteroid)
    o.reflection = reflect(-eye, normal);
#endif
#if defined(XtFresnel) || defined(Boron) || defined(Paranid)
    o.mixWeights = abs(reflect(-eye, normal));
#endif
    float facing = saturate(dot(eye, normal));
#ifdef XtSurface
    o.uv.zw = v.uv.zw;
    o.fresnel.x = lerp(minFresnel.x, 1.0, reflectionStrength.x * pow(1.0 - facing, fresnelExponent.x));
#ifdef XtFresnel
    o.fresnel.y = pow(facing, highlightPower.x);
#endif
#elif defined(Boron)
    o.fresnel = float2(2.0 * (0.1 + pow(1.0 - facing, 1.2)), pow(facing, 11.0));
#elif defined(Paranid)
    o.fresnel.x = 0.1 + pow(1.0 - facing, 1.2);
#elif defined(Glass)
    o.fresnel.x = pow(abs(1.0 - abs(dot(eye, normal))), 1.2);
#elif defined(Asteroid)
    o.uv.zw = o.uv.xy * 3.0;
#endif
#elif defined(Planet) || defined(PlanetHaze) || defined(Moon)
    float3 light = lights[0].position.xyz;
    float d = max(dot(light, normal), 0.0);
    float s = max(dot(eye, reflect(-light, normal)), 0.0);
#ifdef PlanetHaze
    o.uv.x = max(1.0 - dot(normal, eye), 0.1);
    o.uv.y = (0.5 * d + 2.0 * pow(s, 6.0) + 0.7) * saturate(4.0 * d);
#else
    float3 lit = localLighting(position, normal);
#ifdef Moon
    o.uv.zw = o.uv.xy * 3.0;
    o.specular = 0.2 * s * saturate(3.0 * d);
    lit += d;
#else
    lit += d * diffuseStrength.x + pow(s, specularPower.x) * saturate(3.0 * d) * specularStrength.x;
#endif
    o.color = saturate(float4(lit, 1.0 - d * 3.0));
#endif
#elif defined(AdditiveEffect)
    o.fade = visibility(toEye);
#elif defined(ZOnlyAlpha)
    o.uv.xy = v.uv.xy;
#endif
#endif
    // The D3D9 projection already produces the [0,w] depth range used by SDL GPU.
    return o;
}
