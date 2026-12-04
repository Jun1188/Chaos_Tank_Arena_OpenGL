#version 460 core

// Procedural scorch mark: ragged soot blot with radial streaks and short-lived glowing embers.
uniform float u_Seed;  // per decal random value
uniform float u_Alpha; // soot opacity (fade in/out already applied)
uniform float u_Ember; // ember brightness, 0 when cooled down

in vec2 v_Local; // -1 .. 1 across the quad
out vec4 FragColor;

float Hash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float Noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(Hash(i), Hash(i + vec2(1.0, 0.0)), u.x),
               mix(Hash(i + vec2(0.0, 1.0)), Hash(i + vec2(1.0, 1.0)), u.x), u.y);
}

float Fbm(vec2 p)
{
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i)
    {
        v += a * Noise(p);
        p = p * 2.03 + 7.1;
        a *= 0.5;
    }
    return v;
}

void main()
{
    vec2 p = v_Local;
    float r = length(p);
    if (r > 1.0)
        discard;

    vec2 seedOffset = vec2(u_Seed * 1.37, u_Seed * 2.11);
    float blot = Fbm(p * 2.6 + seedOffset);

    // Radial streaks: noise sampled along the angle, stretched outward like blast rays.
    vec2 dir = p / max(r, 1e-4);
    float rays = Fbm(dir * 3.2 + seedOffset * 0.7);

    float edge = 0.42 + 0.30 * blot + 0.40 * (rays - 0.45);
    float mask = 1.0 - smoothstep(edge - 0.22, edge, r);
    float core = 1.0 - smoothstep(0.0, 0.55, r);

    // Darker toward the center, slightly brown on the rim.
    vec3 rim = vec3(0.10, 0.08, 0.06);
    vec3 center = vec3(0.012, 0.010, 0.009);
    vec3 soot = mix(rim, center, clamp(core * 0.9 + blot * 0.35, 0.0, 1.0));
    float alpha = mask * (0.45 + 0.55 * core) * (0.75 + 0.25 * blot) * u_Alpha;

    // Embers: bright specks near the middle that cool down over time.
    float speckNoise = Fbm(p * 9.0 + seedOffset * 3.0);
    float specks = smoothstep(0.58, 0.72, speckNoise) * (1.0 - smoothstep(0.05, 0.7, r)) * mask;
    vec3 ember = vec3(1.0, 0.32, 0.06) * specks * u_Ember;

    float a = clamp(max(alpha, specks * min(u_Ember, 1.0)), 0.0, 1.0);
    if (a < 0.003)
        discard;
    FragColor = vec4(soot * (1.0 - min(specks * u_Ember, 1.0)) + ember, a);
}
