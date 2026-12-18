#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_water_vertex.glsl - Vertex Shader da superfície de água
//
// Aplica ondulação suave multi-direcional e micro-elevação dos ripples
// reativos sobre a malha subdividida da Lagoa do Vale, amortecendo o
// deslocamento vertical junto às margens (in_water_meta.y = distância à borda).
// ============================================================================

layout (location = 0) in vec3 in_position;
layout (location = 1) in vec3 in_normal;
layout (location = 2) in vec2 in_uv;
layout (location = 3) in vec2 in_water_meta; // x = peso de água [0..1], y = distância à margem (m)

// Matriz Model da malha da água (push constant no Vulkan)
#ifdef VULKAN
layout(push_constant) uniform WaterConstants
{
    mat4 model;
};
#else
uniform mat4 model;
#endif
#include "include/camera_block.glsl"

// Tempo, ondas e ripples (mesmo bloco do fragment shader da água)
#include "include/water_block.glsl"

IO_LOCATION(0) out vec4 v_WorldPos;
IO_LOCATION(1) out vec3 v_BaseNormal;
IO_LOCATION(2) out vec4 v_ClipPos;
IO_LOCATION(3) out vec2 v_TerrainUV;
IO_LOCATION(4) out float v_WaterMask;
IO_LOCATION(5) out float v_ShoreDist;

void main()
{
    vec4 world = model * vec4(in_position, 1.0);

    // Amortece a amplitude das ondas na margem para evitar recorte seco contra o terreno
    float shore_damp = smoothstep(0.15, 2.8, in_water_meta.y) * smoothstep(0.05, 0.45, in_water_meta.x);

    float t = u_Time * u_WaveSpeed;
    float f = u_WaveFrequency;

    // Três ondas suaves em direções não-colineares
    float w1 = sin(dot(world.xz, vec2( 0.82,  0.57)) * f         + t * 1.15);
    float w2 = sin(dot(world.xz, vec2(-0.48,  0.88)) * (f * 1.37) - t * 0.92);
    float w3 = sin(dot(world.xz, vec2( 0.31, -0.95)) * (f * 2.05) + t * 1.48);
    float disp_y = (w1 * 0.50 + w2 * 0.32 + w3 * 0.18) * u_WaveAmplitude * shore_damp;

    // Micro-elevação vertical para ripples ativos
    for (int i = 0; i < MAX_WATER_RIPPLES; ++i)
    {
        float strength = u_Ripples[i].w;
        if (strength <= 0.001)
            continue;

        float age = u_Time - u_Ripples[i].z;
        if (age < 0.0 || age > 4.5)
            continue;

        float d = length(world.xz - u_Ripples[i].xy);
        float radius = age * 4.8;
        float band = exp(-abs(d - radius) * 0.85) * exp(-age * 1.15);
        disp_y += sin((d - radius) * 3.8) * band * strength * 0.035 * shore_damp;
    }

    world.y += disp_y;

    v_WorldPos   = world;
    v_BaseNormal = normalize((inverse(transpose(model)) * vec4(in_normal, 0.0)).xyz);
    v_TerrainUV  = in_uv;
    v_WaterMask  = in_water_meta.x;
    v_ShoreDist  = in_water_meta.y;

    v_ClipPos   = projection * view * world;
    gl_Position = v_ClipPos;
}
