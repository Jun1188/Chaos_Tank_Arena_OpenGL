#version 460 core

// Shadow receiver for boxing (cube) objects. Same uniforms as uniformColor (model/view/projection/objectColor).
layout (location = 0) in vec3 a_Pos;
layout (location = 2) in vec3 a_Normal;

uniform mat4 projection;
uniform mat4 view;
uniform mat4 model;
uniform mat4 u_LightSpaceMatrix;

out vec3 WorldNormal;
out vec4 LightSpacePos;
out vec3 WorldPos; // [render:dynamiclight]

void main()
{
    vec4 worldPos = model * vec4(a_Pos, 1.0);
    gl_Position = projection * view * worldPos;
    WorldNormal = transpose(inverse(mat3(model))) * a_Normal;
    LightSpacePos = u_LightSpaceMatrix * worldPos;
    WorldPos = worldPos.xyz; // [render:dynamiclight]
}
