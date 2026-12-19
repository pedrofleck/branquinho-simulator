#version 450

// ============================================================================
// shader_smoke_vertex.glsl - Vertex Shader para partículas de fumaça (Option A+C)
//
// Billboards instanciados orientados para a câmera a partir dos vetores base
// extraídos diretamente da matriz View, com rotação individual do quad para
// evitar repetição visual e repasse das coordenadas não-rotacionadas para a
// reconstrução da normal esférica no Fragment Shader.
// ============================================================================

layout (location = 0) in vec2 quad_corner;      // (-1,-1) .. (1,1)
layout (location = 1) in vec2 quad_uv;          // (0,0) .. (1,1)

layout (location = 2) in vec4 inst_pos_size;    // xyz = centro no mundo, w = raio
layout (location = 3) in vec4 inst_color_alpha; // rgb = albedo linear, a = opacidade
layout (location = 4) in vec4 inst_meta;        // x = rotação (rad), y = Y do chão, z = idade [0..1], w = seed

#include "include/camera_block.glsl"

layout(location = 0) out vec3 v_world_pos;
layout(location = 1) out vec2 v_uv;
layout(location = 2) out vec2 v_local_xy;
layout(location = 3) out vec4 v_color_alpha;
layout(location = 4) out float v_ground_y;
layout(location = 5) out float v_age;
layout(location = 6) out float v_seed;

layout(location = 7) flat out vec3 v_cam_right;
layout(location = 8) flat out vec3 v_cam_up;
layout(location = 9) flat out vec3 v_cam_forward;

void main()
{
    // Extrai a base ortonormal da câmera no espaço do mundo (matriz View column-major)
    vec3 cam_right   = vec3(view[0][0], view[1][0], view[2][0]);
    vec3 cam_up      = vec3(view[0][1], view[1][1], view[2][1]);
    vec3 cam_forward = -vec3(view[0][2], view[1][2], view[2][2]);

    float angle = inst_meta.x;
    float c = cos(angle);
    float s = sin(angle);
    vec2 rotated_corner = vec2(
        quad_corner.x * c - quad_corner.y * s,
        quad_corner.x * s + quad_corner.y * c
    );

    float radius = inst_pos_size.w;
    vec3 world_pos = inst_pos_size.xyz
                   + (cam_right * rotated_corner.x + cam_up * rotated_corner.y) * radius;

    gl_Position = projection * view * vec4(world_pos, 1.0);

    v_world_pos   = world_pos;
    v_uv          = quad_uv;
    v_local_xy    = rotated_corner;
    v_color_alpha = inst_color_alpha;
    v_ground_y    = inst_meta.y;
    v_age         = inst_meta.z;
    v_seed        = inst_meta.w;

    v_cam_right   = cam_right;
    v_cam_up      = cam_up;
    v_cam_forward = cam_forward;
}
