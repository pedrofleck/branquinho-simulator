#version 450

// ============================================================================
// shader_tree_impostor_bake_vertex.glsl - Bake do atlas de impostores das
// árvores (uma vista ortográfica por camada do array, na carga do jogo)
// ============================================================================

layout (location = 0) in vec4 aPos;
layout (location = 2) in vec2 aUv;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
layout(push_constant) uniform ImpostorBakeConstants
{
    mat4  u_mvp;
    vec3  u_kd;
    float u_y_min;
    float u_y_max;
    int   use_tex;
};

layout(location = 0) out vec2  v_uv;
layout(location = 1) out float v_h_norm;

void main()
{
    gl_Position = u_mvp * aPos;
    v_uv        = aUv;
    v_h_norm    = clamp((aPos.y - u_y_min) / max(u_y_max - u_y_min, 0.1), 0.0, 1.0);
}
