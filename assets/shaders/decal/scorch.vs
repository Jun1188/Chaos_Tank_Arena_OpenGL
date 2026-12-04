#version 460 core

// Scorch decal quad lying on a surface. Comments are ASCII on purpose (driver portability).
layout (location = 0) in vec2 a_Corner; // -1 .. 1

uniform mat4 view;
uniform mat4 projection;
uniform vec3 u_Center;
uniform vec3 u_Tangent;   // already scaled by the radius
uniform vec3 u_Bitangent; // already scaled by the radius

out vec2 v_Local;

void main()
{
    vec3 worldPos = u_Center + u_Tangent * a_Corner.x + u_Bitangent * a_Corner.y;
    gl_Position = projection * view * vec4(worldPos, 1.0);
    v_Local = a_Corner;
}
