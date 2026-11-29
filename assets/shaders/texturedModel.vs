#version 460 core

layout (location = 0) in vec3 a_Pos;
layout (location = 2) in vec3 a_Normal;
layout (location = 3) in vec2 a_TexCoord;

uniform mat4 projection;
uniform mat4 view;
uniform mat4 model;

out vec3 WorldPos;
out vec3 WorldNormal;
out vec2 TexCoord;

void main()
{
	vec4 worldPos = model * vec4(a_Pos, 1.0);
	WorldPos = worldPos.xyz;
	WorldNormal = transpose(inverse(mat3(model))) * a_Normal;
	TexCoord = a_TexCoord;
	gl_Position = projection * view * worldPos;
}
