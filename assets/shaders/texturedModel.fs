#version 460 core

// Multi-texture material: unit 0 diffuse, 1 specular, 2 normal (render::TextureSlot).
// Meshes without a map get 1x1 defaults (white / flat normal) from render::DefaultTextures.
uniform sampler2D u_DiffuseMap;
uniform sampler2D u_SpecularMap;
uniform sampler2D u_NormalMap;
uniform bool u_UseNormalMap;

uniform vec3 u_BaseColor;
uniform float u_Shininess;
uniform float u_SpecularStrength;

// Simple directional light. Defaults let the model show up before the light pool is connected.
uniform vec3 u_LightDir = vec3(-0.5, 1.0, 0.7);	// direction toward the light
uniform vec3 u_LightColor = vec3(1.0);
uniform vec3 u_AmbientColor = vec3(0.35);
uniform vec3 u_ViewPos;
uniform vec3 objectTint = vec3(1.0);
uniform float objectAlpha = 1.0;

in vec3 WorldPos;
in vec3 WorldNormal;
in vec2 TexCoord;

out vec4 FragColor;

// Tangent frame from screen-space derivatives, so meshes need no tangent attribute.
// Reference: Christian Schuler, "Normal Mapping Without Precomputed Tangents".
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
	vec3 albedo = diffuseSample.rgb * u_BaseColor * objectTint;
	float specularMask = texture(u_SpecularMap, TexCoord).r;

	vec3 N = normalize(WorldNormal);
	if (u_UseNormalMap)
	{
		vec3 tangentNormal = texture(u_NormalMap, TexCoord).xyz * 2.0 - 1.0;
		N = normalize(CotangentFrame(N, WorldPos, TexCoord) * tangentNormal);
	}

	vec3 L = normalize(u_LightDir);
	vec3 V = normalize(u_ViewPos - WorldPos);
	vec3 H = normalize(L + V);

	float diff = max(dot(N, L), 0.0);
	float spec = (diff > 0.0) ? pow(max(dot(N, H), 0.0), max(u_Shininess, 1.0)) : 0.0;

	vec3 color = albedo * (u_AmbientColor + u_LightColor * diff)
		+ u_LightColor * spec * specularMask * u_SpecularStrength;

	FragColor = vec4(color, diffuseSample.a * objectAlpha);
}
