#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_sun_occlusion_fragment.glsl - Máscara de céu visível em torno do Sol
// (entrada dos god rays), a partir da profundidade da cena
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(27) sampler2D u_depth_tex; // kSunDepthTexUnit (lighting.cpp)

#ifdef VULKAN
layout(push_constant) uniform SunOcclusionConstants
{
    vec2  u_sun_uv;
    float u_aspect;
    float u_strength;
};
#else
uniform vec2  u_sun_uv;
uniform float u_aspect;
uniform float u_strength;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    float d   = texture(u_depth_tex, v_uv).r;
    float sky = step(0.99985, d);
    vec2  dv  = v_uv - u_sun_uv;
    dv.x     *= u_aspect;
    float r   = length(dv);
    float sun_mask = smoothstep(0.32, 0.03, r) * 0.70 + smoothstep(0.055, 0.015, r) * 0.90;
    FragColor = vec4(vec3(sky * sun_mask * u_strength), 1.0);
}
