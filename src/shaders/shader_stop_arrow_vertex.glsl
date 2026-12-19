#version 450

// ============================================================================
// shader_stop_arrow_vertex.glsl - Seta 3D da próxima parada no HUD
// (PassengerSystem), em espaço de visão próprio
// ============================================================================

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
layout(push_constant) uniform StopArrowConstants
{
    mat4 u_model;
    mat4 u_proj;
    vec3 u_color;
};

layout(location = 0) out vec3 v_normal_view;
layout(location = 1) out vec3 v_pos_view;

void main()
{
    vec4 pv = u_model * vec4(aPos, 1.0);
    v_pos_view = pv.xyz;
    v_normal_view = normalize(mat3(u_model) * aNormal);
    gl_Position = u_proj * pv;
}
