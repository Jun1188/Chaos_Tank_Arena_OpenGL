#version 460 core

layout (location = 0) in vec3 a_Pos;
layout (location = 2) in vec3 a_Normal;

uniform mat4 projection;
uniform mat4 view;
uniform mat4 model;

out vec3 WorldNormal;

// [render:shadow] light-space position for shadow lookup
uniform mat4 u_LightSpaceMatrix;
out vec4 LightSpacePos;
out vec3 WorldPos; // [render:dynamiclight]

void main()
{
    gl_Position = projection * view * model * vec4(a_Pos, 1.0);
    WorldNormal = transpose(inverse(mat3(model))) * a_Normal;
    LightSpacePos = u_LightSpaceMatrix * model * vec4(a_Pos, 1.0); // [render:shadow]
    WorldPos = vec3(model * vec4(a_Pos, 1.0)); // [render:dynamiclight]
}
