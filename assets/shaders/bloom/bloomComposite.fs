#version 460 core

// HDR scene + bloom composite, then tone map (based on practice 18 HDRBlurCompositeShader.fs).
uniform sampler2D hdrTexture;
uniform sampler2D bloomTexture;

uniform float bloomStrength;
uniform float exposure;
uniform int toneMapMode;   // 0 = none, 1 = exposure, 2 = ACES approx
uniform bool gammaCorrect;
uniform int debugView;     // 0 = final, 1 = bloom only

in vec2 TexCoord;
out vec4 FragColor;

vec3 AcesApprox(vec3 x)
{
	// Krzysztof Narkowicz ACES approximation.
	const float a = 2.51;
	const float b = 0.03;
	const float c = 2.43;
	const float d = 0.59;
	const float e = 0.14;
	return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main()
{
	vec3 hdrColor = texture(hdrTexture, TexCoord).rgb;
	vec3 bloomColor = texture(bloomTexture, TexCoord).rgb;

	vec3 color;
	if (debugView == 1)
		color = bloomColor; // Show the blurred bloom texture only.
	else
		color = hdrColor + bloomColor * bloomStrength;

	if (toneMapMode == 1)
		color = vec3(1.0) - exp(-color * exposure);
	else if (toneMapMode == 2)
		color = AcesApprox(color * exposure * 0.6);
	else
		color = clamp(color, 0.0, 1.0);

	if (gammaCorrect)
		color = pow(color, vec3(1.0 / 2.2));

	FragColor = vec4(color, 1.0);
}
