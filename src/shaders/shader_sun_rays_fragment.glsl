#version 330 core
#include "include/backend.glsl"

// ============================================================================
// shader_sun_rays_fragment.glsl - God rays, starburst, fantasmas de lente e
// véu solar a partir da máscara de oclusão (somado à tela com blend aditivo)
// ============================================================================

IO_LOCATION(0) in vec2 v_uv;

TEXTURE_UNIT(28) sampler2D u_occ_tex; // kSunOccTexUnit (lighting.cpp)

#ifdef VULKAN
layout(push_constant) uniform SunRaysConstants
{
    vec3  u_sun_color;
    float u_strength;
    vec2  u_sun_uv;
    float u_aspect;
};
#else
uniform vec3  u_sun_color;
uniform float u_strength;
uniform vec2  u_sun_uv;
uniform float u_aspect;
#endif

layout(location = 0) out vec4 FragColor;

float Bayer4(vec2 p)
{
    int x = int(mod(p.x, 4.0));
    int y = int(mod(p.y, 4.0));
    int idx = y * 4 + x;
    const float m[16] = float[16](
         0.0/16.0,  8.0/16.0,  2.0/16.0, 10.0/16.0,
        12.0/16.0,  4.0/16.0, 14.0/16.0,  6.0/16.0,
         3.0/16.0, 11.0/16.0,  1.0/16.0,  9.0/16.0,
        15.0/16.0,  7.0/16.0, 13.0/16.0,  5.0/16.0
    );
    return m[idx];
}

void main()
{
    // 1. God Rays (Radial Light Scattering em 48 amostras)
    const int NUM_SAMPLES = 48;
    vec2 delta = (v_uv - u_sun_uv) * (0.94 / float(NUM_SAMPLES));
    vec2 tc    = v_uv - delta * Bayer4(gl_FragCoord.xy);
    float illum_decay = 1.0;
    float rays = 0.0;
    for (int i = 0; i < NUM_SAMPLES; ++i)
    {
        tc -= delta;
        float s = texture(u_occ_tex, clamp(tc, 0.001, 0.999)).r;
        rays += s * illum_decay * 0.032;
        illum_decay *= 0.948;
    }
    vec3 out_col = u_sun_color * (rays * 0.62 * u_strength);

    // 2. Visibilidade real do disco solar (9 taps em torno de u_sun_uv, sem readback)
    float vis = 0.0;
    vec2  off = vec2(0.012 / u_aspect, 0.012);
    for (int oy = -1; oy <= 1; ++oy)
    {
        for (int ox = -1; ox <= 1; ++ox)
        {
            vec2 p = clamp(u_sun_uv + vec2(float(ox), float(oy)) * off, 0.001, 0.999);
            vis += texture(u_occ_tex, p).r;
        }
    }
    vis = clamp(vis / 9.0 * 1.4, 0.0, 1.0);

    if (vis > 0.01)
    {
        vec2 d = v_uv - u_sun_uv;
        d.x *= u_aspect;
        float r   = length(d);
        float ang = atan(d.y, d.x);

        // Starburst de 6 pontas + streak anamórfico horizontal
        float sb     = pow(abs(cos(ang * 3.0)), 26.0) * exp(-r * 6.5) * 0.42;
        float streak = exp(-abs(d.y) * 58.0) * exp(-abs(d.x) * 3.0) * 0.28;
        float halo   = exp(-r * 4.5) * 0.16;
        out_col += mix(u_sun_color, vec3(1.0), 0.45) * ((sb + streak + halo) * vis * u_strength);

        // Fantasmas de lente cromáticos ao longo do eixo Sol <-> centro da tela
        vec2 axis = vec2(0.5) - u_sun_uv;
        const float g_pos[4]  = float[4](0.45, 0.95, 1.45, 1.85);
        const float g_rad[4]  = float[4](0.045, 0.085, 0.030, 0.110);
        const float g_int[4]  = float[4](0.070, 0.045, 0.085, 0.035);
        const vec3  g_col[4]  = vec3[4](
            vec3(0.45, 0.78, 1.00),
            vec3(1.00, 0.65, 0.35),
            vec3(0.55, 1.00, 0.75),
            vec3(0.75, 0.55, 1.00)
        );
        for (int g = 0; g < 4; ++g)
        {
            vec2 gp = u_sun_uv + axis * g_pos[g];
            vec2 gd = v_uv - gp;
            gd.x *= u_aspect;
            float gr = length(gd) / g_rad[g];
            if (gr < 1.0)
            {
                float ring = smoothstep(0.60, 0.88, gr) * (1.0 - smoothstep(0.88, 1.0, gr));
                float disc = (1.0 - gr * gr) * 0.35;
                out_col += g_col[g] * u_sun_color * ((ring + disc) * g_int[g] * vis * u_strength);
            }
        }

        // Solar veil suave quando o Sol está próximo do centro da câmera
        vec2 sc = (u_sun_uv - 0.5);
        sc.x *= u_aspect;
        float center_align = exp(-dot(sc, sc) * 3.5);
        out_col += u_sun_color * (0.085 * center_align * vis * u_strength);
    }

    FragColor = vec4(out_col, 1.0);
}
