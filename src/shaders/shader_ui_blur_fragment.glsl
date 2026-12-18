#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_ui_blur_fragment.glsl - Blur gaussiano separável (fundo do pause)
//
// 9 taps com filtragem bilinear; uDir = (1/largura, 0) ou (0, 1/altura).
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(29) sampler2D uTex; // kMenuTextureUnit (menu.cpp)

#ifdef VULKAN
layout(push_constant) uniform UiBlurConstants
{
    vec2 uDir;
};
#else
uniform vec2 uDir;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    vec3 sum = texture(uTex, v_uv).rgb * 0.227027;
    sum += texture(uTex, v_uv + uDir * 1.384615).rgb * 0.316216;
    sum += texture(uTex, v_uv - uDir * 1.384615).rgb * 0.316216;
    sum += texture(uTex, v_uv + uDir * 3.230769).rgb * 0.070270;
    sum += texture(uTex, v_uv - uDir * 3.230769).rgb * 0.070270;
    fragColor = vec4(sum, 1.0);
}
