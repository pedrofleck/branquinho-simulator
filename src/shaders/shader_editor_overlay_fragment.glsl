#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_editor_overlay_fragment.glsl - Cor por vértice do overlay do editor
// ============================================================================

IO_LOCATION(0) in vec4 v_col;

layout(location = 0) out vec4 FragColor;

void main()
{
    FragColor = v_col;
}
