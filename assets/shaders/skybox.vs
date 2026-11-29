#version 460 core
layout (location = 0) in vec3 a_Pos;

out vec3 v_TexDir;

uniform mat4 projection;
uniform mat4 view; // rotation-only view (translation removed on CPU side)

void main()
{
    v_TexDir = a_Pos;
    vec4 clipPos = projection * view * vec4(a_Pos, 1.0);
    // depth trick: z = w so depth is always 1.0 (far plane) after perspective divide
    gl_Position = clipPos.xyww;
}
