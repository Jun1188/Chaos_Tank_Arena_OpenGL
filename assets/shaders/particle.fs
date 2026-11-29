#version 460 core

in vec2 v_Uv;
in vec4 v_Color;
flat in float v_Shape;

out vec4 FragColor;

void main()
{
    float d = length(v_Uv);
    if (d > 1.0)
        discard;

    // Procedural shape, no texture. To use a texture atlas later, sample it here.
    float a;
    if (v_Shape < 0.5)
        a = pow(1.0 - d, 2.0);              // Glow: bright center (fire, sparks)
    else
        a = 1.0 - smoothstep(0.35, 1.0, d); // Puff: soft disc (smoke, dust)

    FragColor = vec4(v_Color.rgb, v_Color.a * a);
}
