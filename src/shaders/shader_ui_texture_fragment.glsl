#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_ui_texture_fragment.glsl - Imagem do menu com tint, vinheta e
// escurecimento à esquerda (fundo do menu inicial e cena borrada do pause)
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(29) sampler2D uTex; // kMenuTextureUnit (menu.cpp)

#ifdef VULKAN
layout(push_constant) uniform UiTextureConstants
{
    vec4  uTint;
    float uVignette;
    float uLeftGradient;
    float uAlpha;
};
#else
uniform vec4  uTint;
uniform float uVignette;
uniform float uLeftGradient;
uniform float uAlpha;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    vec4 texCol = texture(uTex, v_uv);
    vec2 d = v_uv - vec2(0.5);
    float vig = 1.0 - uVignette * dot(d, d) * 1.6;
    vig = clamp(vig, 0.25, 1.0);
    float leftDark = 1.0 - uLeftGradient * smoothstep(0.68, 0.0, v_uv.x);
    fragColor = vec4(texCol.rgb * uTint.rgb * vig * leftDark, texCol.a * uTint.a * uAlpha);
}
