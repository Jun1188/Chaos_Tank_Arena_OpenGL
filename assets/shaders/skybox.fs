#version 460 core
out vec4 FragColor;

in vec3 v_TexDir;

uniform samplerCube skybox;
uniform float intensity;

void main()
{
    FragColor = vec4(texture(skybox, v_TexDir).rgb * intensity, 1.0);
}
