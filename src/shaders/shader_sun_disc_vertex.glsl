#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_sun_disc_vertex.glsl - Disco do Sol no céu (Lighting)
//
// Quad Vec2Vec2 em NDC desenhado no plano distante (z = w), atrás de tudo.
// ============================================================================

layout (location = 0) in vec2 aPos;
layout (location = 1) in vec2 aUv;

IO_LOCATION(0) out vec2 v_uv;

void main()
{
    v_uv = aUv;
    gl_Position = vec4(aPos, 1.0, 1.0);
}
