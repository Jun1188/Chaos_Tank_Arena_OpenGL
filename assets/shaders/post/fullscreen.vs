#version 460 core

// Fullscreen triangle from gl_VertexID (no vertex buffer). Draw with glDrawArrays(GL_TRIANGLES, 0, 3).
out vec2 v_Uv;

void main()
{
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2); // (0,0) (2,0) (0,2)
    v_Uv = pos;
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0, 1.0);
}
