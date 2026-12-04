#version 460 core

// Round vignette. Distance is aspect corrected: 1.0 = top/bottom edge, aspect = left/right edge.
uniform float amount;   // 0..1 darkness at the edge
uniform float radius;   // distance where darkening starts
uniform float softness; // width of the falloff band
uniform float aspect;   // width / height
uniform vec3 tint;

in vec2 v_Uv;
out vec4 FragColor;

void main()
{
    vec2 p = (v_Uv - 0.5) * 2.0;
    p.x *= aspect;
    float d = length(p);
    float m = smoothstep(radius, radius + softness, d);
    m = m * m * (3.0 - 2.0 * m); // extra ease for a smoother lens look
    FragColor = vec4(tint, m * amount);
}
