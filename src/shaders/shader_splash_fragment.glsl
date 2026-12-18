#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_splash_fragment.glsl - Logos (alfa pré-multiplicado) e fundo da
// tela de abertura (SplashScreen)
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(30) sampler2D uTex; // kSplashTextureUnit (splash.cpp)

#ifdef VULKAN
layout(push_constant) uniform SplashConstants
{
    vec4  uColor;
    float uAlpha;
    int   uUseTexture;
};
#else
uniform vec4  uColor;
uniform float uAlpha;
uniform int   uUseTexture;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    if (uUseTexture != 0)
    {
        fragColor = texture(uTex, v_uv) * uAlpha;
    }
    else
    {
        float a = uColor.a * uAlpha;
        fragColor = vec4(uColor.rgb * a, a);
    }
}
