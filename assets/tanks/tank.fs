#version 460 core

uniform vec3 objectColor;
uniform float objectAlpha;
uniform float redOverlayAlpha;
uniform sampler2D u_BaseMap;
uniform int u_HasBaseMap;
uniform int u_RecolorMode; // 0: multiply tint, 1: luminance * objectColor (sRGB)
in vec3 WorldNormal;
in vec2 TexCoord;
out vec4 FragColor;

// ---- [render:shadow] shared block (same code in assets/shaders/shadow/shadowReceiverBox.fs) ----
in vec4 LightSpacePos;
uniform sampler2D u_ShadowMap;
uniform int u_ShadowEnabled;
uniform int u_ShadowPcfRadius;
uniform vec2 u_ShadowBias;      // x: min bias, y: max bias at grazing angles
uniform vec3 u_ShadowLightDir;  // surface -> light

// 0 = lit, 1 = fully shadowed
float ComputeShadow(vec4 lightSpacePos, vec3 normal)
{
    if (u_ShadowEnabled == 0)
        return 0.0;

    vec3 p = lightSpacePos.xyz / lightSpacePos.w * 0.5 + 0.5;
    if (p.z > 1.0 || p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0)
        return 0.0;

    float ndl = max(dot(normalize(normal), normalize(u_ShadowLightDir)), 0.0);
    float bias = max(u_ShadowBias.y * (1.0 - ndl), u_ShadowBias.x);

    vec2 texel = 1.0 / vec2(textureSize(u_ShadowMap, 0));
    float shadow = 0.0;
    int count = 0;
    for (int x = -u_ShadowPcfRadius; x <= u_ShadowPcfRadius; ++x)
    {
        for (int y = -u_ShadowPcfRadius; y <= u_ShadowPcfRadius; ++y)
        {
            float closest = texture(u_ShadowMap, p.xy + vec2(x, y) * texel).r;
            shadow += (p.z - bias > closest) ? 1.0 : 0.0;
            ++count;
        }
    }
    return shadow / float(count);
}
// ---- [render:shadow] end ----
in vec3 WorldPos; // [render:dynamiclight]

// ===== [render:dynamiclight] begin =====
#define MAX_DYNAMIC_LIGHTS 16
struct DynamicPointLight
{
    vec4 positionRadius;   // xyz = position, w = radius
    vec4 colorIntensity;   // rgb = color, a = intensity
};
layout(std140, binding = 3) uniform DynamicLightBlock
{
    ivec4 u_DynamicLightCount;
    DynamicPointLight u_DynamicLights[MAX_DYNAMIC_LIGHTS];
};
vec3 AccumulateDynamicLights(vec3 worldPos, vec3 normal, vec3 albedo)
{
    vec3 sum = vec3(0.0);
    int count = min(u_DynamicLightCount.x, MAX_DYNAMIC_LIGHTS);
    for (int i = 0; i < count; ++i)
    {
        vec3 toLight = u_DynamicLights[i].positionRadius.xyz - worldPos;
        float radius = u_DynamicLights[i].positionRadius.w;
        float dist = length(toLight);
        if (dist >= radius)
            continue;
        float ndl = max(dot(normal, toLight / max(dist, 1e-4)), 0.0);
        float x = dist / radius;
        float falloff = clamp(1.0 - x * x, 0.0, 1.0);
        falloff *= falloff;   // Smoothly reaches 0 at the radius.
        sum += albedo * u_DynamicLights[i].colorIntensity.rgb * u_DynamicLights[i].colorIntensity.a * ndl * falloff;
    }
    return sum;
}
// ===== [render:dynamiclight] end =====

void main()
{
    vec3 normal = normalize(WorldNormal);
    vec3 albedo;
    if (u_RecolorMode != 0)
    {
        float luma = (u_HasBaseMap != 0)
            ? dot(texture(u_BaseMap, TexCoord).rgb, vec3(0.299, 0.587, 0.114))
            : 1.0;
        albedo = pow(max(objectColor * luma, vec3(0.0)), vec3(2.2));
    }
    else
    {
        vec3 texLinear = (u_HasBaseMap != 0)
            ? pow(max(texture(u_BaseMap, TexCoord).rgb, vec3(0.0)), vec3(2.2))
            : vec3(1.0);
        albedo = objectColor * texLinear;
    }
    vec3 lightDirection = normalize(vec3(-0.5, 1.0, 0.7));
    float diffuse = max(dot(normal, lightDirection), 0.0);
    diffuse *= 1.0 - ComputeShadow(LightSpacePos, WorldNormal); // [render:shadow]
    vec3 linearColor = albedo * (0.42 + 0.58 * diffuse);
    linearColor += AccumulateDynamicLights(WorldPos, normal, albedo); // [render:dynamiclight]
    vec3 shaded = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    shaded = mix(shaded, vec3(1.0, 0.12, 0.10), clamp(redOverlayAlpha, 0.0, 1.0));
    FragColor = vec4(shaded, objectAlpha);
}
