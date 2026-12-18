#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_sun_disc_fragment.glsl - Disco e coroa do Sol
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

#ifdef VULKAN
layout(push_constant) uniform SunDiscConstants
{
    vec3  u_sun_color;
    float u_strength;
};
#else
uniform vec3  u_sun_color;
uniform float u_strength;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    float r = length(v_uv);
    if (r > 1.0)
        discard;
    float disc   = smoothstep(0.14, 0.085, r);
    float corona = exp(-r * 8.5) * 0.85 + exp(-r * 2.8) * 0.22;
    vec3  col    = mix(u_sun_color, vec3(1.0, 0.99, 0.95), disc * 0.85 + exp(-r * 10.0) * 0.45);
    float lum    = (disc * 2.4 + corona) * u_strength;
    FragColor    = vec4(col * lum, 1.0);
}
