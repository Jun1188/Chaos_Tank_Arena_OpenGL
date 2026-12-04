#version 460 core

// [render:props] Meshy prop meshes loaded by render::TexturedModel (Mesh attribute layout 0/2/3).
layout (location = 0) in vec3 a_Pos;
layout (location = 2) in vec3 a_Normal;
layout (location = 3) in vec2 a_TexCoord;

uniform mat4 projection;
uniform mat4 view;
uniform mat4 model;

// Mesh-space clip plane. Default keeps everything; the ramp uses it to drop the far half of the mesh.
uniform vec4 u_ClipPlane = vec4(0.0, 0.0, 0.0, 1.0);

uniform mat4 u_LightSpaceMatrix; // [render:shadow]

out vec3 WorldPos;
out vec3 WorldNormal;
out vec2 TexCoord;
out vec4 LightSpacePos;

void main()
{
	vec4 worldPos = model * vec4(a_Pos, 1.0);
	WorldPos = worldPos.xyz;
	WorldNormal = transpose(inverse(mat3(model))) * a_Normal;
	TexCoord = a_TexCoord;
	LightSpacePos = u_LightSpaceMatrix * worldPos;
	gl_ClipDistance[0] = dot(u_ClipPlane, vec4(a_Pos, 1.0));
	gl_Position = projection * view * worldPos;
}
