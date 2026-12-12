#include "draw.hlsli"

struct Vertex {
#ifdef ScreenQuad
    float2 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
#elif defined(SceneBuffer) || defined(Particle)
    float3 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
#ifdef Particle
    float4 color : TEXCOORD2;
    float2 offset : TEXCOORD3;
#endif
#else
    float4 position : TEXCOORD0;
#if !defined(ZOnly) && !defined(Tag) && !defined(PlanetHaze)
    float4 uv : TEXCOORD1;
#endif
#if defined(LitSurface) || defined(Planet) || defined(PlanetHaze)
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
    float3 result = emissive.rgb;
    // The first two slots are the primary lights evaluated in the fragment stage.
    for (int i = 2; i < int(lightCount); ++i) {
        float3 delta = lights[i].position.xyz - position;
        float d2 = max(dot(delta, delta), 1e-12);
        float invD = rsqrt(d2);
        float3 terms = float3(1, d2 * invD, d2);
        float attenuation = saturate(rcp(dot(terms, lights[i].attenuation.xyz)));
        result += lights[i].diffuse.rgb * saturate(dot(delta * invD, normal)) * attenuation;
    }
    return saturate(result);
}

Interpolants main(Vertex v) {
    Interpolants o = (Interpolants)0;
#ifdef ScreenQuad
    o.position = float4(v.position, 1, 1);
    o.uv.xy = v.uv;
#elif defined(Particle)
    float4 center = mul(float4(v.position, 1), view);
    center.xy += v.offset;
    o.position = mul(center, projection);
    o.color = v.color;
    o.uv.xy = v.uv;
#elif defined(SceneBuffer)
    o.position = mul(float4(v.position, 1), clipTransform);
    o.uv.xy = v.uv;
#else
    o.position = mul(v.position, clipTransform);
#if defined(LitSurface) || defined(Planet) || defined(PlanetHaze)
    float3 position = mul(v.position, world).xyz;
    float3 toEye = viewInverse[3].xyz - position;
    float3 eye = normalize(toEye);
    float3 normal = mul(float4(v.normal.xyz, 1), worldInverseTranspose).xyz;
#endif
#ifdef LitSurface
    o.uv = mul(float4(v.uv.xy, 0, 1), uvTransform);
    o.eye = eye;
    o.normal = normal;
    float opacity = alpha.x * saturate(fogBias - fogSlope * length(toEye));
    o.lighting = float4(localLighting(position, normal), saturate(opacity));
#ifdef Bump
    o.tangentU = mul(float4(v.tangentU.xyz, 1), worldInverseTranspose).xyz;
    o.tangentV = mul(float4(v.tangentV.xyz, 1), worldInverseTranspose).xyz;
#elif defined(BaseNormalShip)
    o.reflection = reflect(eye, normal);
#endif
#if defined(XtFresnel) || defined(Boron) || defined(Paranid)
    o.mixWeights = abs(reflect(-eye, normal));
#endif
    float facing = saturate(dot(eye, normal));
#ifdef XtSurface
    o.uv.zw = v.uv.zw;
    o.fresnel.x = 0.1 + 0.9 * reflectionStrength.x * pow(1.0 - facing, fresnelExponent.x);
#ifdef XtFresnel
    o.fresnel.y = pow(facing, highlightPower.x);
#endif
#elif defined(Boron)
    o.fresnel = float2(2.0 * (0.1 + pow(1.0 - facing, 1.2)), pow(facing, 11.0));
#elif defined(Paranid)
    o.fresnel.x = 0.1 + pow(1.0 - facing, 1.2);
#elif defined(Asteroid)
    o.uv.zw = o.uv.xy * 3.0;
#endif
#elif defined(Planet) || defined(PlanetHaze)
    float3 light = lights[0].position.xyz;
    float d = saturate(dot(light, normal));
    float s = pow(saturate(dot(normalize(eye + light), normal)), 10.0) * smoothstep(0.0, 0.3, d);
    float intensity = saturate(d * diffuseStrength.x + s * specularStrength.x);
#ifdef Planet
    o.uv = mul(v.uv, uvTransform);
    o.color = float4(intensity.xxx, saturate(1.0 - d * 3.0));
#else
    o.uv.x = max(1.0 - dot(normal, eye), 0.1);
    o.uv.y = saturate((intensity + 0.7) * smoothstep(0.0, 0.25, d));
#endif
#elif defined(NebulaFog)
    o.uv = v.uv;
#elif defined(Texenv) || defined(AdEffects) || defined(AdditiveEffect)
    o.position.x += 0.000976562;
    o.uv = mul(float4(v.uv.xy, 0, 1), uvTransform);
#endif
#endif
    // Preserve the GL port's [-w, w] depth range on SDL GPU's [0, w] devices.
    o.position.z = (o.position.z + o.position.w) * 0.5;
    return o;
}
