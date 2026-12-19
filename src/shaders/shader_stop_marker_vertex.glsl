#version 450

// ============================================================================
// shader_stop_marker_vertex.glsl - Marcador da parada (cilindro de luz e anel
// no chão) do PassengerSystem
// ============================================================================

layout (location = 0) in vec3 aPos;
layout (location = 1) in vec2 aUv;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
layout(push_constant) uniform StopMarkerConstants
{
    mat4  u_mvp;
    float u_time;
    float u_alpha;
    int   u_mode;
};

layout(location = 0) out vec2 v_uv;

void main()
{
    v_uv = aUv;
    gl_Position = u_mvp * vec4(aPos, 1.0);
}
