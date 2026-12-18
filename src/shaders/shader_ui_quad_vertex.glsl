#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_ui_quad_vertex.glsl - Quad 2D de UI em NDC (gfx::QuadLayout::Vec4)
//
// Vertex shader comum de menus, splash, texto e ícones do HUD: o atributo 0
// traz (x, y) em NDC e (u, v) do quad.
// ============================================================================

layout (location = 0) in vec4 aPosUV; // xy = posição NDC, zw = UV

IO_LOCATION(0) out vec2 v_uv;

void main()
{
    gl_Position = vec4(aPosUV.xy, 0.0, 1.0);
    v_uv = aPosUV.zw;
}
