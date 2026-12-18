#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_stop_marker_fragment.glsl - Marcador da parada
//
// u_mode: 0 = cilindro de luz com raios verticais, 1 = anel luminoso no chão.
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
#ifdef VULKAN
layout(push_constant) uniform StopMarkerConstants
{
    mat4  u_mvp;
    float u_time;
    float u_alpha;
    int   u_mode;
};
#else
uniform float u_time;
uniform float u_alpha;
uniform int   u_mode;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    if (u_mode == 0)
    {
        // Cilindro de luz GTA PS2: base suave e raios verticais subindo
        float v = clamp(v_uv.y, 0.0, 1.0);
        float theta = v_uv.x * 6.2831853;
        float fade_v = pow(1.0 - v, 1.85);
        float base_glow = exp(-v * 14.0);
        float rays = 0.55 + 0.45 * sin(theta * 14.0 + sin(v * 3.0));
        float rise = 0.65 + 0.35 * sin(v * 12.0 - u_time * 4.2);
        float intensity = fade_v * (0.35 + 0.45 * rays * rise) + 0.45 * base_glow;
        vec3 col = mix(vec3(0.08, 0.80, 0.24), vec3(0.55, 0.92, 0.62), base_glow);
        float a = clamp(intensity * u_alpha, 0.0, 0.70);
        FragColor = vec4(col, a);
    }
    else
    {
        // Anel luminoso no chão (r em [0, 1])
        float r = clamp(v_uv.x, 0.0, 1.0);
        float ring = smoothstep(0.62, 0.94, r) * (1.0 - smoothstep(0.95, 1.0, r));
        float fill = pow(r, 1.8) * 0.14;
        float pulse = 0.90 + 0.10 * sin(u_time * 4.5);
        vec3 col = mix(vec3(0.08, 0.82, 0.25), vec3(0.60, 0.94, 0.68), ring);
        float a = clamp((ring * 0.65 + fill) * pulse * u_alpha, 0.0, 0.70);
        FragColor = vec4(col, a);
    }
}
