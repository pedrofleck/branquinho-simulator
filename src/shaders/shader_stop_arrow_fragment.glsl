#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_stop_arrow_fragment.glsl - Seta da próxima parada (difuso + rim light)
// ============================================================================

IO_LOCATION(0) in vec3 v_normal_view;
IO_LOCATION(1) in vec3 v_pos_view;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
#ifdef VULKAN
layout(push_constant) uniform StopArrowConstants
{
    mat4 u_model;
    mat4 u_proj;
    vec3 u_color;
};
#else
uniform vec3 u_color;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    vec3 n = normalize(v_normal_view);
    vec3 l = normalize(vec3(0.35, 0.85, 0.45));
    vec3 v = normalize(-v_pos_view);
    float diff = max(dot(n, l), 0.0);
    float rim  = pow(1.0 - max(dot(n, v), 0.0), 2.0);
    vec3 rim_col = mix(u_color, vec3(1.0), 0.45);
    vec3 lit_col = u_color * (0.45 + 0.65 * diff) + rim_col * (0.35 * rim);
    FragColor = vec4(lit_col, 0.66);
}
