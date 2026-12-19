#version 450

// ============================================================================
// shader_ui_texture_fragment.glsl - Imagem do menu com tint, vinheta e
// escurecimento à esquerda (fundo do menu inicial e cena borrada do pause)
// ============================================================================

layout(location = 0) in vec2 v_uv;

layout(set = 1, binding = 29) uniform sampler2D uTex; // kMenuTextureUnit (menu.cpp)

layout(push_constant) uniform UiTextureConstants
{
    vec4  uTint;
    float uVignette;
    float uLeftGradient;
    float uAlpha;
};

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
