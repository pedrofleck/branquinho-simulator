#version 330 core
#include "include/backend.glsl"

IO_LOCATION(0) in vec2 v_texcoord;
layout(location = 0) out vec4 frag_color;

TEXTURE_UNIT(14) sampler2D u_scene_tex;

// 1 / resolução do alvo (push constant no Vulkan)
#ifdef VULKAN
layout(push_constant) uniform FxaaConstants
{
    vec2 u_inv_resolution;
};
#else
uniform vec2 u_inv_resolution;
#endif

const float FXAA_SPAN_MAX   = 8.0;
const float FXAA_REDUCE_MUL = 1.0 / 8.0;
const float FXAA_REDUCE_MIN = 1.0 / 128.0;

float luma(vec3 rgb)
{
    return dot(rgb, vec3(0.299, 0.587, 0.114));
}

void main()
{
    vec2 texel = u_inv_resolution;

    vec3 rgbNW = texture(u_scene_tex, v_texcoord + vec2(-1.0, -1.0) * texel).rgb;
    vec3 rgbNE = texture(u_scene_tex, v_texcoord + vec2( 1.0, -1.0) * texel).rgb;
    vec3 rgbSW = texture(u_scene_tex, v_texcoord + vec2(-1.0,  1.0) * texel).rgb;
    vec3 rgbSE = texture(u_scene_tex, v_texcoord + vec2( 1.0,  1.0) * texel).rgb;
    vec3 rgbM  = texture(u_scene_tex, v_texcoord).rgb;

    float lumaNW = luma(rgbNW);
    float lumaNE = luma(rgbNE);
    float lumaSW = luma(rgbSW);
    float lumaSE = luma(rgbSE);
    float lumaM  = luma(rgbM);

    float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
    float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

    if (lumaMax - lumaMin < max(0.0312, lumaMax * 0.125))
    {
        frag_color = vec4(rgbM, 1.0);
        return;
    }

    vec2 dir;
    dir.x = -((lumaNW + lumaNE) - (lumaSW + lumaSE));
    dir.y =  ((lumaNW + lumaSW) - (lumaNE + lumaSE));

    float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * (0.25 * FXAA_REDUCE_MUL), FXAA_REDUCE_MIN);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);

    dir = clamp(dir * rcpDirMin, vec2(-FXAA_SPAN_MAX), vec2(FXAA_SPAN_MAX)) * texel;

    vec3 rgbA = 0.5 * (
        texture(u_scene_tex, v_texcoord + dir * (1.0 / 3.0 - 0.5)).rgb +
        texture(u_scene_tex, v_texcoord + dir * (2.0 / 3.0 - 0.5)).rgb
    );

    vec3 rgbB = rgbA * 0.5 + 0.25 * (
        texture(u_scene_tex, v_texcoord + dir * -0.5).rgb +
        texture(u_scene_tex, v_texcoord + dir *  0.5).rgb
    );

    float lumaB = luma(rgbB);
    vec3 final_rgb = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;

    frag_color = vec4(final_rgb, 1.0);
}
