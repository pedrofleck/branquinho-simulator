#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_text_fragment.glsl - Glifos do atlas de fonte (canal R = cobertura)
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(31) sampler2D tex; // kTextTextureUnit (textrendering.cpp)

#ifdef VULKAN
layout(push_constant) uniform TextConstants
{
    vec4 text_color;
};
#else
uniform vec4 text_color;
#endif

layout(location = 0) out vec4 fragColor;

void main()
{
    fragColor = vec4(text_color.rgb, text_color.a * texture(tex, v_uv).r);
}
