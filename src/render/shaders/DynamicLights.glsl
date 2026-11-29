// Dynamic point light shader snippet (pairs with render::DynamicLightPool).
// GLSL has no #include: copy the [DynamicLight] begin..end block into each lit fragment shader.
// Usage: linearColor += AccumulateDynamicLights(WorldPos, normalize(WorldNormal), albedo);
// The vertex shader must pass WorldPos as vec3(model * vec4(a_Pos, 1.0)).

// ===== [DynamicLight] begin =====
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
// ===== [DynamicLight] end =====
