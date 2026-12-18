#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_light_glare_fragment.glsl - Brilho de lente das luzes vistas pela
// câmera (Lighting::DrawCameraLightGlare)
//
// u_mode: 0 = glare com starburst e streak, 1 = disco/anel fraco,
//         2 = véu de tela cheia com vinheta.
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

#ifdef VULKAN
layout(push_constant) uniform LightGlareConstants
{
    vec3  u_color;
    float u_strength;
    float u_starburst;
    float u_streak;
    int   u_mode;
};
#else
uniform vec3  u_color;
uniform float u_strength;
uniform float u_starburst;
uniform float u_streak;
uniform int   u_mode;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    if (u_mode == 0)
    {
        float r = length(v_uv);
        if (r > 1.0)
            discard;
        float edge = 1.0 - smoothstep(0.80, 1.0, r);
        float core = exp(-r * 7.5) * 0.65 + exp(-r * 3.2) * 0.22;
        float ang  = atan(v_uv.y, v_uv.x);
        float rays = pow(abs(cos(ang * 3.0)), 22.0) * exp(-r * 4.2) * 0.14 * u_starburst;
        float streak = exp(-abs(v_uv.y) * 34.0) * exp(-abs(v_uv.x) * 3.2) * 0.22 * u_streak;
        float total = (core + rays + streak) * edge * u_strength;
        vec3 col = mix(u_color, vec3(1.0), exp(-r * 9.0) * 0.50);
        FragColor = vec4(col * total, 1.0);
    }
    else if (u_mode == 1)
    {
        float r = length(v_uv);
        if (r > 1.0)
            discard;
        float disc = exp(-r * 2.8) * 0.06;
        float ring = smoothstep(0.68, 0.88, r) * (1.0 - smoothstep(0.88, 1.0, r)) * 0.08;
        FragColor = vec4(u_color * ((disc + ring) * u_strength), 1.0);
    }
    else
    {
        float r = length(v_uv);
        float vig = 1.0 - 0.35 * clamp(r * 0.707, 0.0, 1.0);
        FragColor = vec4(u_color * (u_strength * vig), 1.0);
    }
}
