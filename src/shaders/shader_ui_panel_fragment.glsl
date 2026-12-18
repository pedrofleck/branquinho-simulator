#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_ui_panel_fragment.glsl - Painel arredondado com borda (menus)
//
// Retângulo arredondado por SDF com antialiasing por fwidth (MenuSystem).
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

#ifdef VULKAN
layout(push_constant) uniform UiPanelConstants
{
    vec4  uFillColor;
    vec4  uBorderColor;
    vec2  uRectSize;
    float uRadius;
    float uBorderWidth;
    float uAlpha;
};
#else
uniform vec4  uFillColor;
uniform vec4  uBorderColor;
uniform vec2  uRectSize;
uniform float uRadius;
uniform float uBorderWidth;
uniform float uAlpha;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    vec2 halfSize = 0.5 * uRectSize;
    vec2 p = (v_uv - 0.5) * uRectSize;
    float r = min(uRadius, min(halfSize.x, halfSize.y));
    vec2 q = abs(p) - (halfSize - vec2(r));
    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
    float aa = max(fwidth(dist), 1.0);
    float outerAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);
    if (outerAlpha <= 0.001)
        discard;
    float innerMask = (uBorderWidth > 0.0)
        ? smoothstep(-uBorderWidth - aa * 0.5, -uBorderWidth + aa * 0.5, dist)
        : 0.0;
    vec4 col = mix(uFillColor, uBorderColor, innerMask);
    fragColor = vec4(col.rgb, col.a * outerAlpha * uAlpha);
}
