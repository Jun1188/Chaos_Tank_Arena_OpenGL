#version 460 core

// Separable Gaussian blur (sigma = 1.8, weights from practice 18 gaussianBlur.fs).
uniform sampler2D screenTexture;
uniform bool blurHorizontal;
uniform float blurRadius;

in vec2 TexCoord;
out vec4 FragColor;

const float weights[8] = float[](
	0.1974,
	0.1747,
	0.1210,
	0.0656,
	0.0278,
	0.0092,
	0.0024,
	0.0005
);

void main()
{
	vec2 texelSize = 1.0 / vec2(textureSize(screenTexture, 0));
	vec2 stepDir = (blurHorizontal ? vec2(texelSize.x, 0.0) : vec2(0.0, texelSize.y)) * blurRadius;

	vec3 result = texture(screenTexture, TexCoord).rgb * weights[0];
	for (int i = 1; i < 8; ++i)
	{
		vec2 offset = stepDir * float(i);
		result += texture(screenTexture, TexCoord + offset).rgb * weights[i];
		result += texture(screenTexture, TexCoord - offset).rgb * weights[i];
	}
	FragColor = vec4(result, 1.0);
}
