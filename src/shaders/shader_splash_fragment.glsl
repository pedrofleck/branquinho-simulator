#version 450

// ============================================================================
// shader_splash_fragment.glsl - Logos (alfa pré-multiplicado) e fundo da
// tela de abertura (SplashScreen)
// ============================================================================

layout(location = 0) in vec2 v_uv;

layout(set = 1, binding = 30) uniform sampler2D uTex; // kSplashTextureUnit (splash.cpp)

layout(push_constant) uniform SplashConstants
{
    vec4  uColor;
    float uAlpha;
    int   uUseTexture;
};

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
