#version 330 core

in vec3 v_dir;

uniform sampler2D u_tex_day;
uniform sampler2D u_tex_sunset;
uniform sampler2D u_tex_dusk;
uniform sampler2D u_tex_stars;

uniform vec4  u_weights;          // (day, sunset, dusk, night)
uniform vec3  u_exposures;        // (day, sunset, dusk)
uniform vec3  u_layer_yaw;        // azimute da região mais brilhante em cada HDRI
uniform float u_world_sun_yaw;    // atan(sun_dir.z, sun_dir.x)
uniform vec3  u_sun_dir;          // direção normalizada do Sol
uniform mat3  u_star_rot;         // rotação sideral + inclinação da latitude
uniform float u_star_visibility;  // [0..1]
uniform float u_time;             // tempo em segundos (cintilação e nuvens noturnas)
uniform vec3  u_fog_color;        // sRGB (mesmo espaço de glClearColor / fog_color)
uniform int   u_fog_enabled;

out vec4 FragColor;

const float M_PI = 3.14159265359;

vec2 EquirectUV(vec3 d)
{
    float u = atan(d.z, d.x) * (1.0 / (2.0 * M_PI)) + 0.5;
    float v = acos(clamp(d.y, -1.0, 1.0)) * (1.0 / M_PI);
    return vec2(u, v);
}

vec3 SampleEquirect(sampler2D tex, vec3 d)
{
    vec2 uv = EquirectUV(d);
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    if (abs(dx.x) > 0.5) dx.x -= sign(dx.x);
    if (abs(dy.x) > 0.5) dy.x -= sign(dy.x);
    return textureGrad(tex, uv, dx, dy).rgb;
}

vec3 RotateForSunAzimuth(vec3 d, float layer_yaw)
{
    float delta = u_world_sun_yaw - layer_yaw;
    float c = cos(delta);
    float s = sin(delta);
    return vec3(d.x * c + d.z * s, d.y, -d.x * s + d.z * c);
}

// Comprime picos extremos do disco solar embutidos no HDRI para não competir com DrawSunSkyDisc
vec3 SoftCompressSunPeak(vec3 c, float knee)
{
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    if (lum <= knee)
        return c;
    float compressed = knee + (lum - knee) / (1.0 + (lum - knee) * 0.65);
    return c * (compressed / max(lum, 1e-5));
}

vec3 ACESFilmic(vec3 x)
{
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// ============================================================================
// Céu Noturno Procedural (Estrelas nítidas + Via Láctea + Lua + Nuvens)
// ============================================================================

vec3 Hash33(vec3 p3)
{
    p3 = fract(p3 * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yxz + 33.33);
    return fract((p3.xxy + p3.yxx) * p3.zyx);
}

float Hash21(vec2 p)
{
    vec3 p3 = fract(vec3(p.xyx) * 0.1031);
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z);
}

float ValueNoise2D(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = Hash21(i + vec2(0.0, 0.0));
    float b = Hash21(i + vec2(1.0, 0.0));
    float c = Hash21(i + vec2(0.0, 1.0));
    float d = Hash21(i + vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float FbmClouds2D(vec2 p)
{
    float sum = 0.0;
    float amp = 0.50;
    mat2 rot = mat2(0.80, 0.60, -0.60, 0.80);
    for (int i = 0; i < 4; ++i)
    {
        sum += amp * ValueNoise2D(p);
        p = rot * (p * 2.07) + vec2(17.3, 9.1);
        amp *= 0.50;
    }
    return sum;
}

float ValueNoise3D(vec3 p)
{
    vec3 i = floor(p);
    vec3 f = fract(p);
    vec3 u = f * f * (3.0 - 2.0 * f);

    float n000 = Hash33(i + vec3(0.0, 0.0, 0.0)).x;
    float n100 = Hash33(i + vec3(1.0, 0.0, 0.0)).x;
    float n010 = Hash33(i + vec3(0.0, 1.0, 0.0)).x;
    float n110 = Hash33(i + vec3(1.0, 1.0, 0.0)).x;
    float n001 = Hash33(i + vec3(0.0, 0.0, 1.0)).x;
    float n101 = Hash33(i + vec3(1.0, 0.0, 1.0)).x;
    float n011 = Hash33(i + vec3(0.0, 1.0, 1.0)).x;
    float n111 = Hash33(i + vec3(1.0, 1.0, 1.0)).x;

    float nx00 = mix(n000, n100, u.x);
    float nx10 = mix(n010, n110, u.x);
    float nx01 = mix(n001, n101, u.x);
    float nx11 = mix(n011, n111, u.x);
    return mix(mix(nx00, nx10, u.y), mix(nx01, nx11, u.y), u.z);
}

void CubeFaceUV(vec3 d, out float face_id, out vec2 uv)
{
    vec3 a = abs(d);
    if (a.x >= a.y && a.x >= a.z)
    {
        face_id = (d.x > 0.0) ? 0.0 : 1.0;
        uv = vec2(d.z, d.y) / a.x;
    }
    else if (a.y >= a.x && a.y >= a.z)
    {
        face_id = (d.y > 0.0) ? 2.0 : 3.0;
        uv = vec2(d.x, d.z) / a.y;
    }
    else
    {
        face_id = (d.z > 0.0) ? 4.0 : 5.0;
        uv = vec2(d.x, d.y) / a.z;
    }
    // Projeção equiangular evita distorção nos cantos das faces do cubo
    uv = atan(uv) * (4.0 / M_PI);
}

vec3 StarBlackbodyColor(float t)
{
    // O/B azul-branco -> A/F branco -> G/K amarelo -> M laranja pálido
    if (t < 0.25) return mix(vec3(0.68, 0.80, 1.00), vec3(0.92, 0.96, 1.00), t / 0.25);
    if (t < 0.65) return mix(vec3(0.92, 0.96, 1.00), vec3(1.00, 0.94, 0.82), (t - 0.25) / 0.40);
    return mix(vec3(1.00, 0.94, 0.82), vec3(1.00, 0.76, 0.56), (t - 0.65) / 0.35);
}

vec3 EvalProceduralStars(vec3 d_stars, float elev_y, float time_sec)
{
    float face_id;
    vec2  base_uv;
    CubeFaceUV(d_stars, face_id, base_uv);

    const float scales[3]     = float[3](65.0, 140.0, 260.0);
    const float thresholds[3] = float[3](0.982, 0.986, 0.992);
    const float min_lum[3]    = float[3](0.06, 0.018, 0.006);
    const float max_lum[3]    = float[3](0.36, 0.11, 0.035);
    const float rad_mult[3]   = float[3](0.70, 0.50, 0.40);

    vec3 stars = vec3(0.0);
    float low_elev_twinkle = mix(1.0, 0.35, smoothstep(0.05, 0.55, elev_y));

    for (int oct = 0; oct < 3; ++oct)
    {
        vec2  st     = base_uv * scales[oct];
        float px     = max(length(fwidth(st)), 0.002);
        vec2  cell   = floor(st);
        vec2  f      = fract(st);
        vec3  rnd    = Hash33(vec3(cell, face_id * 19.0 + float(oct) * 71.0));

        if (rnd.z > thresholds[oct])
        {
            float prob   = (rnd.z - thresholds[oct]) / (1.0 - thresholds[oct]);
            vec2  center = vec2(0.20) + rnd.xy * 0.60;
            float dist   = length(f - center);
            float r      = clamp(px * 0.36 * rad_mult[oct], 0.008, 0.09);

            if (dist < r * 3.0)
            {
                float core    = exp(-(dist * dist) / (r * r));
                float halo    = exp(-(dist * dist) / (r * r * 2.5)) * 0.05;
                float mag     = mix(min_lum[oct], max_lum[oct], prob * prob);
                float speed   = 1.6 + rnd.x * 3.4;
                float phase   = rnd.y * 62.8318;
                float twinkle = 1.0 - low_elev_twinkle * 0.16 * (0.5 + 0.5 * sin(time_sec * speed + phase));
                vec3  col     = StarBlackbodyColor(fract(rnd.x * 13.37 + rnd.y * 7.13));
                stars += col * ((core + halo) * mag * twinkle);
            }
        }
    }
    return stars;
}

vec3 EvalProceduralNightSky(vec3 dir, float night_weight, float star_vis)
{
    vec3 out_hdr = vec3(0.0);

    // 1. Gradiente atmosférico noturno profundo
    float up       = clamp(dir.y, 0.0, 1.0);
    vec3  zenith   = vec3(0.0016, 0.0030, 0.0085);
    vec3  horizon  = vec3(0.0085, 0.0125, 0.0230);
    vec3  night_atm = mix(zenith, horizon, pow(1.0 - up, 3.6));

    // 2. Lua procedural (oposta ao Sol) com mares lunares e halo atmosférico
    vec3  moon_dir = normalize(vec3(-u_sun_dir.x * 0.90 + 0.16,
                                    -u_sun_dir.y * 0.85 + 0.08,
                                    -u_sun_dir.z * 0.90 - 0.14));
    float moon_elev = smoothstep(-0.04, 0.10, moon_dir.y);
    float moon_vis  = moon_elev * smoothstep(0.06, -0.10, u_sun_dir.y);
    float cos_m     = clamp(dot(dir, moon_dir), -1.0, 1.0);
    float ang_m     = acos(cos_m);

    float moon_halo = (exp(-ang_m * 9.0) * 0.035 + exp(-ang_m * 2.8) * 0.009) * moon_vis;
    float moon_disc = smoothstep(0.0145, 0.0128, ang_m) * moon_vis;

    vec3 moon_col = vec3(0.68, 0.78, 0.96) * moon_halo;
    if (moon_disc > 0.001)
    {
        float r_norm = clamp(ang_m / 0.0138, 0.0, 1.0);
        float limb   = sqrt(max(0.0, 1.0 - r_norm * r_norm));
        vec3  m_up   = (abs(moon_dir.y) < 0.99) ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3  m_tan  = normalize(cross(m_up, moon_dir));
        vec3  m_bit  = cross(moon_dir, m_tan);
        vec3  m_loc  = vec3(dot(dir, m_tan), dot(dir, m_bit), limb) * 45.0;
        float maria  = 0.65 * ValueNoise3D(m_loc * 1.4) + 0.35 * ValueNoise3D(m_loc * 3.1);
        float shade  = (0.68 + 0.32 * maria) * (0.55 + 0.45 * limb);
        moon_col += vec3(0.95, 0.93, 0.88) * (1.15 * shade * moon_disc);
    }

    // 3. Nuvens noturnas sutis em movimento lento
    float cloud_mask = 0.0;
    vec3  cloud_col  = vec3(0.0);
    if (dir.y > 0.01 && night_weight > 0.001)
    {
        vec2  cuv  = dir.xz / (dir.y + 0.20) * 0.48 + vec2(u_time * 0.0018, u_time * 0.0009);
        float fbm  = FbmClouds2D(cuv);
        cloud_mask = smoothstep(0.46, 0.82, fbm) * smoothstep(0.02, 0.22, dir.y) * 0.55;
        float moon_scatter = pow(max(0.0, cos_m), 4.0) * moon_vis;
        cloud_col  = mix(vec3(0.005, 0.008, 0.016), vec3(0.045, 0.058, 0.085), moon_scatter);
    }

    out_hdr += (mix(night_atm, cloud_col, cloud_mask) + moon_col) * night_weight;

    // 4. Estrelas nítidas urbanas (3 oitavas) + faixa muito sutil da Via Láctea
    if (star_vis > 0.001 && dir.y > 0.02)
    {
        vec3  d_stars      = normalize(u_star_rot * dir);
        vec3  mw_raw       = textureLod(u_tex_stars, EquirectUV(d_stars), 2.8).rgb;
        float mw_elev      = smoothstep(0.25, 0.65, dir.y);
        vec3  milky_way    = pow(max(mw_raw - vec3(0.006), vec3(0.0)), vec3(1.35)) * vec3(0.55, 0.62, 0.85) * (0.11 * mw_elev);
        vec3  stars        = EvalProceduralStars(d_stars, dir.y, u_time);
        float horizon_fade = smoothstep(0.10, 0.48, dir.y);
        float occ          = (1.0 - moon_disc) * (1.0 - cloud_mask * 0.85);
        out_hdr += (stars + milky_way) * (star_vis * horizon_fade * occ);
    }

    return out_hdr;
}

void main()
{
    vec3 dir = normalize(v_dir);
    vec3 hdr = vec3(0.0);

    if (u_weights.x > 0.001)
    {
        vec3 d_day = RotateForSunAzimuth(dir, u_layer_yaw.x);
        vec3 c_day = SoftCompressSunPeak(SampleEquirect(u_tex_day, d_day), 2.8);
        hdr += c_day * (u_weights.x * u_exposures.x);
    }

    if (u_weights.y > 0.001)
    {
        vec3 d_sun = RotateForSunAzimuth(dir, u_layer_yaw.y);
        vec3 c_sun = SoftCompressSunPeak(SampleEquirect(u_tex_sunset, d_sun), 3.4);
        hdr += c_sun * (u_weights.y * u_exposures.y);
    }

    if (u_weights.z > 0.001)
    {
        vec3 d_dusk = RotateForSunAzimuth(dir, u_layer_yaw.z);
        vec3 c_dusk = SoftCompressSunPeak(SampleEquirect(u_tex_dusk, d_dusk), 2.4);
        hdr += c_dusk * (u_weights.z * u_exposures.z);
    }

    if (u_weights.w > 0.001 || u_star_visibility > 0.001)
    {
        hdr += EvalProceduralNightSky(dir, u_weights.w, u_star_visibility);
    }

    vec3 col = ACESFilmic(hdr);
    col = pow(max(col, vec3(0.0)), vec3(1.0 / 2.2));

    if (u_fog_enabled == 1)
    {
        float h = smoothstep(-0.02, 0.14, dir.y);
        col = mix(u_fog_color, col, h);
    }
    else
    {
        // Mesmo em câmera livre (sem névoa), evita recorte brusco abaixo do horizonte do HDRI
        float h_low = smoothstep(-0.18, 0.02, dir.y);
        col = mix(u_fog_color * 0.65, col, h_low);
    }

    FragColor = vec4(col, 1.0);
}
