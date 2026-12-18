#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_hud_badge_fragment.glsl - Ícone circular com borda do HUD
//
// v_uv vai de -1 a 1 no quad; fora do círculo unitário é descartado.
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

#ifdef VULKAN
layout(push_constant) uniform HudBadgeConstants
{
    vec4 fill_color;
    vec4 border_color;
};
#else
uniform vec4 fill_color;
uniform vec4 border_color;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    float d = length(v_uv);
    if (d > 1.0)
        discard;
    float aa = max(fwidth(d), 0.02);
    float outer_mask = 1.0 - smoothstep(1.0 - aa, 1.0, d);
    float border_t = smoothstep(0.82 - aa, 0.82 + aa, d);
    vec4 col = mix(fill_color, border_color, border_t);
    fragColor = vec4(col.rgb, col.a * outer_mask);
}
