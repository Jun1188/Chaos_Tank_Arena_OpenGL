#version 460 core

uniform vec3 objectColor;
uniform float objectAlpha;
uniform float redOverlayAlpha;
uniform sampler2D u_BaseMap;
uniform int u_HasBaseMap;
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

// Floor Parallax Occlusion Mapping (enabled only on floor tiles outside the shadow pass)
uniform int u_ParallaxEnabled;
uniform vec3 u_CameraPos;
const float kParallaxHeightScale = 0.035;     // UV-space height scale
const float kParallaxMinLayers = 8.0;         // Layer count looking straight down
const float kParallaxMaxLayers = 24.0;        // Layer count at grazing angles
const float kParallaxNormalStrength = 1.6;    // Height-gradient normal perturbation strength

float SampleParallaxHeight(vec2 uv, vec2 uvDdx, vec2 uvDdy)
{
    vec3 c = textureGrad(u_BaseMap, clamp(uv, vec2(0.0), vec2(1.0)), uvDdx, uvDdy).rgb;
    return dot(c, vec3(0.299, 0.587, 0.114)); // brighter = higher
}

void ComputeFloorParallax(vec3 geomNormal, vec2 uvDdx, vec2 uvDdy, out vec2 outUV, out vec3 outNormal)
{
    outUV = TexCoord;
    outNormal = geomNormal;

    vec3 dp1 = dFdx(WorldPos);
    vec3 dp2 = dFdy(WorldPos);
    float det = uvDdx.x * uvDdy.y - uvDdx.y * uvDdy.x;
    if (abs(det) < 1e-8)
        return;

    vec3 T = (dp1 * uvDdy.y - dp2 * uvDdx.y) / det;
    vec3 B = (dp2 * uvDdx.x - dp1 * uvDdy.x) / det;
    T -= geomNormal * dot(T, geomNormal);
    B -= geomNormal * dot(B, geomNormal);
    float lenT = length(T);
    float lenB = length(B);
    if (lenT < 1e-6 || lenB < 1e-6)
        return;
    T /= lenT;
    B /= lenB;

    vec3 viewWorld = normalize(u_CameraPos - WorldPos);
    float ndv = dot(viewWorld, geomNormal);
    if (ndv <= 0.01)
        return;

    vec3 viewTS = vec3(dot(viewWorld, T), dot(viewWorld, B), ndv);
    float numLayers = mix(kParallaxMaxLayers, kParallaxMinLayers, clamp(viewTS.z, 0.0, 1.0));
    float layerDepth = 1.0 / numLayers;
    vec2 deltaUV = (viewTS.xy / max(viewTS.z, 0.25)) * kParallaxHeightScale * layerDepth;

    vec2 currentUV = TexCoord;
    float currentLayerDepth = 0.0;
    float currentDepthMap = 1.0 - SampleParallaxHeight(currentUV, uvDdx, uvDdy);

    int maxSteps = int(ceil(numLayers));
    for (int i = 0; i < maxSteps; ++i)
    {
        if (currentLayerDepth >= currentDepthMap)
            break;
        currentUV -= deltaUV;
        currentDepthMap = 1.0 - SampleParallaxHeight(currentUV, uvDdx, uvDdy);
        currentLayerDepth += layerDepth;
    }

    if (currentLayerDepth > 0.0)
    {
        vec2 prevUV = currentUV + deltaUV;
        float afterDepth = currentDepthMap - currentLayerDepth;
        float beforeDepth = (1.0 - SampleParallaxHeight(prevUV, uvDdx, uvDdy)) - (currentLayerDepth - layerDepth);
        float denom = afterDepth - beforeDepth;
        float weight = (abs(denom) > 1e-6) ? clamp(afterDepth / denom, 0.0, 1.0) : 0.0;
        outUV = clamp(mix(currentUV, prevUV, weight), vec2(0.0), vec2(1.0));
    }
    else
    {
        outUV = clamp(currentUV, vec2(0.0), vec2(1.0));
    }

    vec2 texel = 1.0 / vec2(textureSize(u_BaseMap, 0));
    float hL = SampleParallaxHeight(outUV - vec2(texel.x, 0.0), uvDdx, uvDdy);
    float hR = SampleParallaxHeight(outUV + vec2(texel.x, 0.0), uvDdx, uvDdy);
    float hD = SampleParallaxHeight(outUV - vec2(0.0, texel.y), uvDdx, uvDdy);
    float hU = SampleParallaxHeight(outUV + vec2(0.0, texel.y), uvDdx, uvDdy);
    float dhdu = (hR - hL) * kParallaxNormalStrength;
    float dhdv = (hU - hD) * kParallaxNormalStrength;
    outNormal = normalize(geomNormal - T * dhdu - B * dhdv);
}

void main()
{
    vec3 geomNormal = normalize(WorldNormal);
    vec2 sampleUV = TexCoord;
    vec3 shadingNormal = geomNormal;
    vec3 texLinear = vec3(1.0);
    if (u_HasBaseMap != 0)
    {
        if (u_ParallaxEnabled != 0)
        {
            vec2 uvDdx = dFdx(TexCoord);
            vec2 uvDdy = dFdy(TexCoord);
            ComputeFloorParallax(geomNormal, uvDdx, uvDdy, sampleUV, shadingNormal);
            texLinear = pow(max(textureGrad(u_BaseMap, sampleUV, uvDdx, uvDdy).rgb, vec3(0.0)), vec3(2.2));
        }
        else
        {
            texLinear = pow(max(texture(u_BaseMap, sampleUV).rgb, vec3(0.0)), vec3(2.2));
        }
    }
    vec3 albedo = objectColor * texLinear;
    vec3 lightDirection = normalize(vec3(-0.5, 1.0, 0.7));
    float diffuse = max(dot(shadingNormal, lightDirection), 0.0);
    diffuse *= 1.0 - ComputeShadow(LightSpacePos, geomNormal); // [render:shadow]
    vec3 linearColor = albedo * (0.42 + 0.58 * diffuse);
    linearColor += AccumulateDynamicLights(WorldPos, shadingNormal, albedo); // [render:dynamiclight]
    vec3 shaded = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
    shaded = mix(shaded, vec3(1.0, 0.12, 0.10), clamp(redOverlayAlpha, 0.0, 1.0));
    FragColor = vec4(shaded, objectAlpha);
}
