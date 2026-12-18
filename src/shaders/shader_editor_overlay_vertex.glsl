#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_editor_overlay_vertex.glsl - Linhas e triângulos coloridos do editor
// de terreno (F5): pincel, eixos das ruas e marcadores
// ============================================================================

layout (location = 0) in vec3 a_pos;
layout (location = 1) in vec4 a_col;

#ifdef VULKAN
layout(push_constant) uniform EditorOverlayConstants
{
    mat4 u_view;
    mat4 u_proj;
};
#else
uniform mat4 u_view;
uniform mat4 u_proj;
#endif

IO_LOCATION(0) out vec4 v_col;

void main()
{
    v_col = a_col;
    gl_Position = u_proj * u_view * vec4(a_pos, 1.0);
}
