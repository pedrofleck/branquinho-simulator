#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_tree_impostor_bake_fragment.glsl - Albedo com recorte de alfa e
// oclusão vertical simples, gravado em sRGB no atlas de impostores
// ============================================================================

IO_LOCATION(0) in vec2  v_uv;
IO_LOCATION(1) in float v_h_norm;

TEXTURE_UNIT(15) sampler2D MaterialDiffuseTex; // kMaterialTextureUnit (scene.h)

// Push constants compartilhados pelos dois estágios (mesmo bloco nos dois arquivos)
#ifdef VULKAN
layout(push_constant) uniform ImpostorBakeConstants
{
    mat4  u_mvp;
    vec3  u_kd;
    float u_y_min;
    float u_y_max;
    int   use_tex;
};
#else
uniform vec3 u_kd;
uniform int  use_tex;
#endif

layout(location = 0) out vec4 FragColor;

void main()
{
    vec3 albedo = u_kd;
    if (use_tex == 1)
    {
        vec4 tex = texture(MaterialDiffuseTex, v_uv);
        if (tex.a < 0.42)
            discard;
        albedo *= tex.rgb;
    }
    float ao = mix(0.45, 1.08, smoothstep(0.0, 0.85, v_h_norm));
    FragColor = vec4(pow(max(albedo * ao, vec3(0.0)), vec3(1.0 / 2.2)), 1.0);
}
