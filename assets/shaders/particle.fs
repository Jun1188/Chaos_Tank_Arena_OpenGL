#version 460 core

// Billboard particle. The sprite comes from a texture array generated in C++ (ParticleTextures.cpp),
// one layer per ParticleShape. Comments are ASCII on purpose: some GLSL drivers reject non-ASCII text.

in vec2 v_Uv;          // 0 .. 1
in vec4 v_Color;
flat in float v_Shape; // layer index

uniform sampler2DArray spriteAtlas;

out vec4 FragColor;

void main()
{
    vec4 sprite = texture(spriteAtlas, vec3(v_Uv, v_Shape));
    float a = v_Color.a * sprite.a;
    if (a < 1.0 / 255.0)
        discard; // Fully transparent texel: skip the blend.

    // Sprite rgb is a brightness/shading mask, the particle color is the tint.
    // Additive (fire/sparks) and Alpha (smoke/dust) differ only in glBlendFunc, set by ParticleSystem::Draw.
    FragColor = vec4(v_Color.rgb * sprite.rgb, a);
}
