#version 460 core

// Billboard particle (instanced). Comments are ASCII on purpose: some GLSL drivers reject non-ASCII text.

// shared unit quad corner
layout (location = 0) in vec2 a_Corner;   // -0.5 .. 0.5

// per-instance (one particle)
layout (location = 1) in vec4 i_PosSize;  // xyz = world position, w = size
layout (location = 2) in vec4 i_Color;
layout (location = 3) in vec2 i_RotShape; // x = rotation (rad), y = shape id = sprite layer

uniform mat4 view;
uniform mat4 projection;

out vec2 v_Uv;
out vec4 v_Color;
flat out float v_Shape;

void main()
{
    // rows 0/1 of the view matrix = camera right/up in world space
    vec3 camRight = vec3(view[0][0], view[1][0], view[2][0]);
    vec3 camUp    = vec3(view[0][1], view[1][1], view[2][1]);

    float c = cos(i_RotShape.x);
    float s = sin(i_RotShape.x);
    vec2 corner = vec2(c * a_Corner.x - s * a_Corner.y, s * a_Corner.x + c * a_Corner.y) * i_PosSize.w;

    vec3 worldPos = i_PosSize.xyz + camRight * corner.x + camUp * corner.y;
    gl_Position = projection * view * vec4(worldPos, 1.0);

    v_Uv = a_Corner + 0.5; // 0 .. 1, texture space of the sprite layer
    v_Color = i_Color;
    v_Shape = i_RotShape.y;
}
