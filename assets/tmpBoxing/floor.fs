#version 460 core

uniform sampler2D u_AlbedoMap;
uniform sampler2D u_HeightMap;
uniform vec3 u_CameraPos;

in vec3 WorldPos;
out vec4 FragColor;

// Tuning constants for the dedicated sand floor.
const float kFloorTexWorldSize = 6.0;         // meters per texture repeat (UV = WorldPos.xz / size)
const float kFloorParallaxScale = 0.04;       // UV-space POM height scale
const float kFloorMinLayers = 8.0;            // POM layers looking straight down
const float kFloorMaxLayers = 32.0;           // POM layers at grazing angles
const float kFloorNormalStrength = 2.0;       // height-gradient normal strength
const float kFloorShadowBias = 0.0008;        // floor minimum shadow bias to avoid acne
const float kFloorMacroScale = 0.23;          // secondary rotated macro-variation UV scale
const float kFloorMacroStrength = 0.16;       // macro tonal variation to soften 2x2 internal repeat (0 = off)

// ---- [render:shadow] shared block (same convention as assets/tanks/tank.fs) ----
uniform mat4 u_LightSpaceMatrix;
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
    float bias = max(max(u_ShadowBias.y * (1.0 - ndl), u_ShadowBias.x), kFloorShadowBias);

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
        falloff *= falloff;
        sum += albedo * u_DynamicLights[i].colorIntensity.rgb * u_DynamicLights[i].colorIntensity.a * ndl * falloff;
    }
    return sum;
}
// ===== [render:dynamiclight] end =====

// Fixed planar tangent space for UV = WorldPos.xz / kFloorTexWorldSize:
// T = +X, B = +Z, N = +Y.
void ComputeFloorParallax(vec2 baseUV, vec2 uvDdx, vec2 uvDdy, out vec2 outUV, out float outDepth, out vec3 outNormal)
{
    outUV = baseUV;
    outDepth = 0.0;
    outNormal = vec3(0.0, 1.0, 0.0);

    vec3 viewWorld = normalize(u_CameraPos - WorldPos);
    float ndv = viewWorld.y;
    if (ndv > 0.01)
    {
        float numLayers = mix(kFloorMaxLayers, kFloorMinLayers, clamp(ndv, 0.0, 1.0));
        float layerDepth = 1.0 / numLayers;
        vec2 deltaUV = (viewWorld.xz / max(ndv, 0.25)) * kFloorParallaxScale * layerDepth;

        vec2 currentUV = baseUV;
        float currentLayerDepth = 0.0;
        float currentDepthMap = 1.0 - textureGrad(u_HeightMap, currentUV, uvDdx, uvDdy).r;
        float prevDepthMap = currentDepthMap;

        int maxSteps = int(ceil(numLayers));
        for (int i = 0; i < maxSteps; ++i)
        {
            if (currentLayerDepth >= currentDepthMap)
                break;
            prevDepthMap = currentDepthMap;
            currentUV -= deltaUV;
            currentDepthMap = 1.0 - textureGrad(u_HeightMap, currentUV, uvDdx, uvDdy).r;
            currentLayerDepth += layerDepth;
        }

        if (currentLayerDepth > 0.0)
        {
            vec2 prevUV = currentUV + deltaUV;
            float afterDepth = currentDepthMap - currentLayerDepth;
            float beforeDepth = prevDepthMap - (currentLayerDepth - layerDepth);
            float denom = afterDepth - beforeDepth;
            float weight = (abs(denom) > 1e-6) ? clamp(afterDepth / denom, 0.0, 1.0) : 0.0;
            outUV = mix(currentUV, prevUV, weight);
            outDepth = mix(currentLayerDepth, currentLayerDepth - layerDepth, weight);
        }
        else
        {
            outUV = currentUV;
            outDepth = 0.0;
        }
    }

    vec2 texel = 1.0 / vec2(textureSize(u_HeightMap, 0));
    float hL = textureGrad(u_HeightMap, outUV - vec2(texel.x, 0.0), uvDdx, uvDdy).r;
    float hR = textureGrad(u_HeightMap, outUV + vec2(texel.x, 0.0), uvDdx, uvDdy).r;
    float hD = textureGrad(u_HeightMap, outUV - vec2(0.0, texel.y), uvDdx, uvDdy).r;
    float hU = textureGrad(u_HeightMap, outUV + vec2(0.0, texel.y), uvDdx, uvDdy).r;
    float dhdu = (hR - hL) * kFloorNormalStrength;
    float dhdv = (hU - hD) * kFloorNormalStrength;
    outNormal = normalize(vec3(-dhdu, 1.0, -dhdv));
}

void main()
{
    vec2 baseUV = WorldPos.xz / kFloorTexWorldSize;
    vec2 uvDdx = dFdx(baseUV);
    vec2 uvDdy = dFdy(baseUV);

    vec2 sampleUV;
    float parallaxDepth;
    vec3 shadingNormal;
    ComputeFloorParallax(baseUV, uvDdx, uvDdy, sampleUV, parallaxDepth, shadingNormal);

    vec3 albedo = pow(max(textureGrad(u_AlbedoMap, sampleUV, uvDdx, uvDdy).rgb, vec3(0.0)), vec3(2.2));
    if (kFloorMacroStrength > 0.0)
    {
        // Rotated low-mip sample softens the 2x2 internal repeat of the 1024^2 source without ghosting pebbles.
        const mat2 kMacroRot = mat2(0.7986355, 0.6018150, -0.6018150, 0.7986355); // 37 deg
        vec2 macroUV = kMacroRot * (sampleUV * kFloorMacroScale) + vec2(0.37, 0.61);
        vec3 macroSrgb = textureLod(u_AlbedoMap, macroUV, 4.0).rgb;
        float macroLuma = dot(macroSrgb, vec3(0.299, 0.587, 0.114));
        float macroFactor = clamp(mix(1.0, macroLuma / 0.65, kFloorMacroStrength), 0.75, 1.25);
        albedo *= macroFactor;
    }

    vec2 uvOffset = sampleUV - baseUV;
    vec3 displacedWorldPos = vec3(
        WorldPos.x + uvOffset.x * kFloorTexWorldSize,
        WorldPos.y - parallaxDepth * kFloorParallaxScale * kFloorTexWorldSize,
        WorldPos.z + uvOffset.y * kFloorTexWorldSize);

    vec3 geomNormal = vec3(0.0, 1.0, 0.0);
    vec4 lightSpacePos = u_LightSpaceMatrix * vec4(displacedWorldPos, 1.0);
    // Diffuse uses the same sun as the shadow map (ShadowMap::SetLightDirection -> u_ShadowLightDir).
    // Fallback keeps the old constant when a program never received ApplyUniforms().
    vec3 lightDirection = dot(u_ShadowLightDir, u_ShadowLightDir) > 1e-6
        ? normalize(u_ShadowLightDir)
        : normalize(vec3(-0.5, 1.0, 0.7));
    float diffuse = max(dot(shadingNormal, lightDirection), 0.0);
    diffuse *= 1.0 - ComputeShadow(lightSpacePos, geomNormal); // [render:shadow]

    vec3 linearColor = albedo * (0.42 + 0.58 * diffuse);
    linearColor += AccumulateDynamicLights(displacedWorldPos, shadingNormal, albedo); // [render:dynamiclight]
    vec3 shaded = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    FragColor = vec4(shaded, 1.0);
}
