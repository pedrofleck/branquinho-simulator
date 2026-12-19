#version 450

layout(location = 0) in vec2  v_uv;
layout(location = 1) in float v_layer;
layout(location = 2) in vec3  v_world_pos;
layout(location = 3) in float v_height_norm;
layout(location = 4) in vec3  v_normal;

layout(set = 1, binding = 19) uniform sampler2DArray TreeImpostorAtlas;
layout(set = 1, binding = 5) uniform  sampler2D      TerrainMacroAlbedo;

// Sol, luz ambiente e névoa (mesmo bloco de shader_fragment.glsl)
#include "include/lighting_block.glsl"
// Câmera da passada (camera_position)
#include "include/camera_block.glsl"
// Fade das árvores (tree_lod_fade, tree_outer_fade, tree_fade_center)
#include "include/scene_block.glsl"

layout(location = 0) out vec4 color;

float TreeBayer4(vec2 p)
{
    int x = int(mod(p.x, 4.0));
    int y = int(mod(p.y, 4.0));
    int idx = y * 4 + x;
    const float m[16] = float[16](
         0.5/16.0,  8.5/16.0,  2.5/16.0, 10.5/16.0,
        12.5/16.0,  4.5/16.0, 14.5/16.0,  6.5/16.0,
         3.5/16.0, 11.5/16.0,  1.5/16.0,  9.5/16.0,
        15.5/16.0,  7.5/16.0, 13.5/16.0,  5.5/16.0
    );
    return m[idx];
}

void main()
{
    float dist  = length(camera_position.xyz - v_world_pos);
    float bayer = TreeBayer4(gl_FragCoord.xy);
    if (dist < tree_lod_fade.y)
    {
        float lod_t = clamp((dist - tree_lod_fade.x) / max(tree_lod_fade.y - tree_lod_fade.x, 1.0), 0.0, 1.0);
        if (bayer >= lod_t)
            discard;
    }
    float outer_d = length(v_world_pos.xz - tree_fade_center.xz);
    if (outer_d > tree_outer_fade.x)
    {
        float out_t = clamp((outer_d - tree_outer_fade.x) / max(tree_outer_fade.y - tree_outer_fade.x, 1.0), 0.0, 1.0);
        if (bayer < out_t)
            discard;
    }

    vec4 tex = texture(TreeImpostorAtlas, vec3(v_uv, v_layer));
    if (tex.a < 0.42)
        discard;

    vec2 terrain_uv = vec2(v_world_pos.x / 1930.0 + 0.5, v_world_pos.z / 1703.0 + 0.5);
    vec3 local_sat  = texture(TerrainMacroAlbedo, clamp(terrain_uv, 0.0, 1.0)).rgb;
    vec3 Kd0        = mix(tex.rgb, tex.rgb * clamp(local_sat * 1.4, 0.7, 1.3), 0.18);

    vec3 n = normalize(v_normal);
    vec3 l = normalize(sun_direction.xyz);
    vec3 v = normalize(camera_position.xyz - v_world_pos);

    float NdotL        = dot(n, l);
    float diff         = max(NdotL, 0.0) * 0.85 + 0.15 * max(NdotL * 0.5 + 0.5, 0.0);
    float translucency = 0.24 * v_height_norm * pow(max(dot(v, -l), 0.0), 3.0);

    vec3 lit_color = Kd0 * (ambient_color + sun_color * (diff + translucency));
    lit_color      = pow(max(lit_color, vec3(0.0)), vec3(1.0 / 2.2));

    float fog_factor = clamp(exp(-fog_density * dist), 0.0, 1.0);
    color            = vec4(mix(fog_color, lit_color, fog_factor), 1.0);
}
