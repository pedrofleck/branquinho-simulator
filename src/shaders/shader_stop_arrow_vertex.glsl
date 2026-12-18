#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_stop_arrow_vertex.glsl - Seta 3D da próxima parada no HUD
// (PassengerSystem), em espaço de visão próprio
// ============================================================================

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
#ifdef VULKAN
layout(push_constant) uniform StopArrowConstants
{
    mat4 u_model;
    mat4 u_proj;
    vec3 u_color;
};
#else
uniform mat4 u_model;
uniform mat4 u_proj;
#endif

IO_LOCATION(0) out vec3 v_normal_view;
IO_LOCATION(1) out vec3 v_pos_view;

void main()
{
    vec4 pv = u_model * vec4(aPos, 1.0);
    v_pos_view = pv.xyz;
    v_normal_view = normalize(mat3(u_model) * aNormal);
    gl_Position = u_proj * pv;
}
