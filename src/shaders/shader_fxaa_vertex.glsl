#version 330 core
#include "include/backend.glsl"

IO_LOCATION(0) out vec2 v_texcoord;

void main()
{
    // Triângulo de tela cheia sem vertex buffer
    vec2 pos = vec2((VERTEX_INDEX == 1) ? 3.0 : -1.0,
                    (VERTEX_INDEX == 2) ? 3.0 : -1.0);
    v_texcoord = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
