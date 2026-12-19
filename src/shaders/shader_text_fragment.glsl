#version 450

// ============================================================================
// shader_text_fragment.glsl - Glifos do atlas de fonte (canal R = cobertura)
// ============================================================================

layout(location = 0) in vec2 v_uv;

layout(set = 1, binding = 31) uniform sampler2D tex; // kTextTextureUnit (textrendering.cpp)

layout(push_constant) uniform TextConstants
{
    vec4 text_color;
};

layout(location = 0) out vec4 fragColor;

void main()
{
    fragColor = vec4(text_color.rgb, text_color.a * texture(tex, v_uv).r);
}
