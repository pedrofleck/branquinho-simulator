#version 330 core
#include "include/backend.glsl"

layout (location = 0) in vec3 aPos;

// Câmera do céu, pesos das camadas e estrelas (preenchido por Skybox::Draw)
#include "include/sky_block.glsl"

IO_LOCATION(0) out vec3 v_dir;

void main()
{
    v_dir = aPos;
    vec4 pos = u_projection * u_view_rot * vec4(aPos, 1.0);
    gl_Position = pos.xyww;
}
