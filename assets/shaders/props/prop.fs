#version 460 core

// [render:props] TexturedModel material (unit 0 diffuse, 1 specular, 2 normal; see render::TextureSlot)
// lit like assets/tanks/tank.fs so props and tanks match: same sun, shadow map and dynamic lights.
uniform sampler2D u_DiffuseMap;
uniform sampler2D u_SpecularMap;
uniform sampler2D u_NormalMap;
uniform bool u_UseNormalMap;
uniform vec3 u_BaseColor;
uniform float u_Shininess;
uniform float u_SpecularStrength;

uniform vec3 u_ViewPos;
uniform vec3 objectTint = vec3(1.0);
uniform float objectAlpha = 1.0;

in vec3 WorldPos;
in vec3 WorldNormal;
in vec2 TexCoord;
in vec4 LightSpacePos;

out vec4 FragColor;

// ---- [render:shadow] shared block (same code in assets/tanks/tank.fs) ----
uniform sampler2D u_ShadowMap;
uniform int u_ShadowEnabled;
uniform int u_ShadowPcfRadius;
uniform vec2 u_ShadowBias;
uniform vec3 u_ShadowLightDir;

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

// ===== [render:dynamiclight] begin (same block as assets/tanks/tank.fs) =====
#define MAX_DYNAMIC_LIGHTS 16
struct DynamicPointLight
{
	vec4 positionRadius;
	vec4 colorIntensity;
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

// Tangent frame from screen-space derivatives (same as assets/shaders/texturedModel.fs).
mat3 CotangentFrame(vec3 N, vec3 p, vec2 uv)
{
	vec3 dp1 = dFdx(p);
	vec3 dp2 = dFdy(p);
	vec2 duv1 = dFdx(uv);
	vec2 duv2 = dFdy(uv);
	vec3 dp2perp = cross(dp2, N);
	vec3 dp1perp = cross(N, dp1);
	vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
	vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
	float invmax = inversesqrt(max(dot(T, T), dot(B, B)));
	return mat3(T * invmax, B * invmax, N);
}

void main()
{
	vec4 diffuseSample = texture(u_DiffuseMap, TexCoord);
	// Meshy base color maps are sRGB: linearize, light, then encode again (as tank.fs does).
	vec3 albedo = pow(max(diffuseSample.rgb, vec3(0.0)), vec3(2.2)) * u_BaseColor * objectTint;

	vec3 N = normalize(WorldNormal);
	if (!gl_FrontFacing)
		N = -N; // Open meshes (cut ramp, thin debris) show their back side.
	if (u_UseNormalMap)
	{
		vec3 tangentNormal = texture(u_NormalMap, TexCoord).xyz * 2.0 - 1.0;
		N = normalize(CotangentFrame(N, WorldPos, TexCoord) * tangentNormal);
	}

	vec3 L = normalize(vec3(-0.5, 1.0, 0.7));
	float diffuse = max(dot(N, L), 0.0);
	diffuse *= 1.0 - ComputeShadow(LightSpacePos, N); // [render:shadow]

	vec3 V = normalize(u_ViewPos - WorldPos);
	vec3 H = normalize(L + V);
	float specMask = texture(u_SpecularMap, TexCoord).r;
	float spec = (diffuse > 0.0) ? pow(max(dot(N, H), 0.0), max(u_Shininess, 1.0)) * diffuse : 0.0;

	vec3 linearColor = albedo * (0.42 + 0.58 * diffuse);
	linearColor += vec3(spec * specMask * u_SpecularStrength * 0.25);
	linearColor += AccumulateDynamicLights(WorldPos, N, albedo); // [render:dynamiclight]
	vec3 shaded = pow(max(linearColor, vec3(0.0)), vec3(1.0 / 2.2));
	FragColor = vec4(shaded, diffuseSample.a * objectAlpha);
}
