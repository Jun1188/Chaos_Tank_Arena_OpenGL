﻿#version 460 core

layout (location = 0) in vec3 a_Pos;

uniform mat4 projection;
uniform mat4 view;
uniform mat4 model;

out vec3 WorldPos;

void main()
{
    vec4 worldPos = model * vec4(a_Pos, 1.0);
    WorldPos = worldPos.xyz;
    gl_Position = projection * view * worldPos;
}
