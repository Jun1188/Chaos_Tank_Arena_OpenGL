#version 460 core

// Keeps only bright parts of the HDR scene. Downsamples with a 4-tap average for 1/4 res.
uniform sampler2D sceneTexture;
uniform float threshold;
uniform float softKnee;

in vec2 TexCoord;
out vec4 FragColor;

void main()
{
	vec2 texel = 1.0 / vec2(textureSize(sceneTexture, 0));
	vec3 color = texture(sceneTexture, TexCoord + texel * vec2(-1.0, -1.0)).rgb
	           + texture(sceneTexture, TexCoord + texel * vec2( 1.0, -1.0)).rgb
	           + texture(sceneTexture, TexCoord + texel * vec2(-1.0,  1.0)).rgb
	           + texture(sceneTexture, TexCoord + texel * vec2( 1.0,  1.0)).rgb;
	color *= 0.25;

	float brightness = dot(color, vec3(0.2126, 0.7152, 0.0722));

	// Soft knee: quadratic blend over threshold +/- knee to avoid a hard edge.
	float knee = max(threshold * softKnee, 1e-4);
	float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
	soft = soft * soft / (4.0 * knee);
	float contribution = max(soft, brightness - threshold) / max(brightness, 1e-4);

	FragColor = vec4(color * contribution, 1.0);
}
