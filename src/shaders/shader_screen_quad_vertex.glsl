#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_screen_quad_vertex.glsl - Quad em NDC com UV separado
// (gfx::QuadLayout::Vec2Vec2): glare das luzes e passadas do Sol
// ============================================================================

layout (location = 0) in vec2 aPos;
layout (location = 1) in vec2 aUv;

IO_LOCATION(0) out vec2 v_uv;

void main()
{
    v_uv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
