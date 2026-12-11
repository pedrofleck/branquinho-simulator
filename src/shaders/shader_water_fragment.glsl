#version 330 core

// ============================================================================
// shader_water_fragment.glsl - Água estilo Star Fox Adventures (Paleta Escura)
//
// Combina:
//   1. Refração real em screen-space com duas camadas de normal/DuDv + proteção
//      contra vazamento de objetos acima da superfície da água;
//   2. Absorção física Beer-Lambert (profundidade combinada via depth buffer +
//      distância à margem) e soft edges na borda;
//   3. Reflexo planar (FBO 50%) misturado com reflexão analítica em trechos
//      inclinados, via Fresnel de Schlick + brilho especular nítido do Sol e
//      das luzes pontuais (postes e faróis);
//   4. Cáusticas celulares sutis em águas rasas e espuma orgânica de contato;
//   5. Anéis expansivos de ripples reativos (até 32 eventos simultâneos).
// ============================================================================

in vec4 v_WorldPos;
in vec3 v_BaseNormal;
in vec4 v_ClipPos;
in vec2 v_TerrainUV;
in float v_WaterMask;
in float v_ShoreDist;

// Texturas dedicadas da água (Unidades 9..13, livres de terreno 0..8 / FXAA 14 / material 15)
uniform sampler2D u_WaterNormalMap;      // Unit 9:  RGB = normal tangente tileável
uniform sampler2D u_WaterDetailMap;      // Unit 10: RG = DuDv, B = cáusticas, A = ruído fBm orgânico
uniform sampler2D u_ReflectionTex;       // Unit 11: Reflexo planar (50% res, sRGB)
uniform sampler2D u_RefractionColorTex;  // Unit 12: Cena opaca submersa (sRGB)
uniform sampler2D u_RefractionDepthTex;  // Unit 13: Depth buffer da cena opaca

// Estado de tempo, câmera e projeção
uniform float u_Time;
uniform vec3  u_CameraPos;
uniform float u_WaterPlaneY;
uniform int   u_HasPlanarReflection;
uniform int   u_HasRefraction;
uniform float u_NearPlane;
uniform float u_FarPlane;
uniform int   u_IsPerspective;

// Parâmetros configuráveis de aparência (WaterConfig)
uniform vec3  u_ShallowColor;
uniform vec3  u_DeepColor;
uniform vec3  u_Extinction;
uniform float u_FakeDepthSlope;
uniform float u_FakeDepthMax;
uniform float u_SoftEdgeDepth;

uniform float u_NormalStrength;
uniform float u_RefractionDistortion;
uniform float u_ReflectionDistortion;
uniform float u_FlowTiling1;
uniform float u_FlowTiling2;
uniform vec2  u_FlowSpeed1;
uniform vec2  u_FlowSpeed2;

uniform float u_FresnelF0;
uniform float u_FresnelPower;
uniform float u_FresnelStrength;
uniform float u_ReflectionDarken;
uniform float u_SpecularShininess;
uniform float u_SpecularIntensity;

uniform float u_CausticIntensity;
uniform float u_CausticScale;
uniform float u_CausticSpeed;
uniform float u_CausticDepthFalloff;

uniform float u_FoamDepth;
uniform float u_FoamIntensity;
uniform float u_FoamScale;
uniform vec3  u_FoamColor;

#define MAX_WATER_RIPPLES 32 // igual a Water::kMaxRipples
uniform vec4 u_Ripples[MAX_WATER_RIPPLES]; // (x, z, startTime, strength)
#define MAX_WATER_WAKES 64 // igual a Water::kMaxWakePoints
uniform vec4 u_WakePoints[MAX_WATER_WAKES]; // esteira dos patos: (x, z, startTime, strength)

// Iluminação solar, postes, faróis e névoa (mesmos uniforms de shader_fragment.glsl)
uniform vec4  sun_direction;
uniform vec3  sun_color;
uniform vec3  ambient_color;
uniform vec3  fog_color;
uniform float fog_density;

struct PointLight
{
    vec3  position;
    vec3  direction;
    vec3  color;
    float intensity;
    float constant;
    float linear;
    float quadratic;
    float inner_cutoff_cos;
    float outer_cutoff_cos;
};

#define MAX_POINT_LIGHTS 24
uniform int        num_point_lights;
uniform PointLight point_lights[MAX_POINT_LIGHTS];

const vec3  LAMP_COLOR          = vec3(1.00, 0.82, 0.50);
const float LAMP_INTENSITY      = 3.0;
const float LAMP_ATT_CONSTANT   = 1.0;
const float LAMP_ATT_LINEAR     = 0.07;
const float LAMP_ATT_QUADRATIC  = 0.017;
const float LAMP_INNER_COS      = 0.45;
const float LAMP_OUTER_COS      = 0.05;

const vec3  HEADLIGHT_COLOR           = vec3(1.00, 0.96, 0.88);
const float HEADLIGHT_INTENSITY       = 4.5;
const float HEADLIGHT_SPILL_INTENSITY = 0.18;
const float HEADLIGHT_SPILL_COS       = 0.45;

out vec4 color;

float LinearizeDepth(float depth_sample)
{
    float N = max(0.001, u_NearPlane);
    float F = max(N + 1.0, u_FarPlane);
    if (u_IsPerspective == 1)
    {
        float z_ndc = depth_sample * 2.0 - 1.0;
        return (2.0 * N * F) / max(0.0001, (F + N - z_ndc * (F - N)));
    }
    return N + depth_sample * (F - N);
}

vec3 CalcWaterPointLightSpecular(PointLight light, vec3 n, vec3 p, vec3 v, float shininess)
{
    vec3  light_vec = light.position - p;
    float dist      = length(light_vec);
    if (dist < 0.001)
        return vec3(0.0);
    vec3 l = light_vec / dist;

    vec3  light_to_frag = -l;
    vec3  spot_dir      = normalize(light.direction);
    float cos_theta     = dot(light_to_frag, spot_dir);

    bool  is_street_lamp = (spot_dir.y < -0.9);
    float spot_intensity = 0.0;
    float attenuation    = 0.0;
    vec3  final_light_color;

    if (is_street_lamp)
    {
        if (cos_theta <= LAMP_OUTER_COS)
            return vec3(0.0);
        float epsilon  = max(0.0001, LAMP_INNER_COS - LAMP_OUTER_COS);
        spot_intensity = clamp((cos_theta - LAMP_OUTER_COS) / epsilon, 0.0, 1.0);
        attenuation    = 1.0 / (LAMP_ATT_CONSTANT + LAMP_ATT_LINEAR * dist + LAMP_ATT_QUADRATIC * (dist * dist));
        final_light_color = (LAMP_COLOR * light.color) * (LAMP_INTENSITY * light.intensity);
    }
    else
    {
        if (cos_theta <= HEADLIGHT_SPILL_COS)
            return vec3(0.0);
        float core_eps   = max(0.0001, light.inner_cutoff_cos - light.outer_cutoff_cos);
        float core_beam  = clamp((cos_theta - light.outer_cutoff_cos) / core_eps, 0.0, 1.0);
        core_beam        = core_beam * core_beam;
        float spill_eps  = max(0.0001, light.outer_cutoff_cos - HEADLIGHT_SPILL_COS);
        float spill_beam = clamp((cos_theta - HEADLIGHT_SPILL_COS) / spill_eps, 0.0, 1.0);
        spot_intensity    = max(core_beam, spill_beam * HEADLIGHT_SPILL_INTENSITY);
        attenuation       = 1.0 / (light.constant + light.linear * dist + light.quadratic * (dist * dist));
        final_light_color = (HEADLIGHT_COLOR * light.color) * (HEADLIGHT_INTENSITY * light.intensity);
    }

    vec3  h     = normalize(l + v);
    float NdotL = max(0.0, dot(n, l));
    float NdotH = max(0.0, dot(n, h));
    float spec  = pow(NdotH, shininess) * NdotL;
    vec3  diff  = u_ShallowColor * 0.20 * NdotL;

    return (diff + vec3(spec) * 0.85) * final_light_color * attenuation * spot_intensity;
}

void main()
{
    if (v_WaterMask < 0.02)
        discard;

    vec3  world_p = v_WorldPos.xyz;
    vec2  world_xz = world_p.xz;
    vec3  base_n = normalize(v_BaseNormal);
    vec3  v = normalize(u_CameraPos - world_p);
    vec3  l = normalize(sun_direction.xyz);

    // ------------------------------------------------------------------------
    // 1. Duas camadas de Normal Map + DuDv deslizando + Ripples reativos
    // ------------------------------------------------------------------------
    vec2 uv1 = world_xz * u_FlowTiling1 + u_FlowSpeed1 * u_Time;
    vec2 uv2 = world_xz * u_FlowTiling2 + u_FlowSpeed2 * u_Time;

    vec3 n1 = texture(u_WaterNormalMap, uv1).xyz * 2.0 - 1.0;
    vec3 n2 = texture(u_WaterNormalMap, uv2).xyz * 2.0 - 1.0;

    vec2 dudv1 = texture(u_WaterDetailMap, uv1 * 0.85).rg * 2.0 - 1.0;
    vec2 dudv2 = texture(u_WaterDetailMap, uv2 * 1.15).rg * 2.0 - 1.0;
    vec2 dudv  = (dudv1 + dudv2) * 0.5;

    // Combina as duas camadas em espaço tangente (X, Z) com leve acoplamento DuDv
    vec2 perturb_xz = (n1.xy + n2.xy) * 0.55 + dudv * 0.35;

    // Contribuição dos ripples reativos em anéis expansivos
    float ripple_foam = 0.0;
    for (int i = 0; i < MAX_WATER_RIPPLES; ++i)
    {
        float strength = u_Ripples[i].w;
        if (strength <= 0.001)
            continue;

        float age = u_Time - u_Ripples[i].z;
        if (age < 0.0 || age > 4.5)
            continue;

        vec2  delta = world_xz - u_Ripples[i].xy;
        float d     = length(delta);
        if (d > 0.02 && d < 24.0)
        {
            float radius   = age * 4.8;
            float envelope = exp(-abs(d - radius) * 0.72) * exp(-age * 1.05);
            float phase    = (d - radius) * 4.2;
            float slope    = cos(phase) * envelope * strength;
            vec2  dir_xz   = delta / d;
            perturb_xz    += dir_xz * slope * 1.15;
            ripple_foam   += max(0.0, sin(phase)) * envelope * strength * 0.25;
        }
    }

    // Esteira dos patos: anéis curtos e lentos (mais lentos que o nado) que, somados, formam um V fino
    for (int i = 0; i < MAX_WATER_WAKES; ++i)
    {
        float wstrength = u_WakePoints[i].w;
        if (wstrength <= 0.001)
            continue;
        float wage = u_Time - u_WakePoints[i].z;
        if (wage < 0.0 || wage > 2.6)
            continue;
        vec2  wdelta  = world_xz - u_WakePoints[i].xy;
        float wd      = length(wdelta);
        float wradius = 0.06 + wage * 0.30;
        if (wd < 0.01 || abs(wd - wradius) > 0.35)
            continue;
        float wband = exp(-abs(wd - wradius) * 9.0);
        float wfade = (1.0 - smoothstep(1.4, 2.6, wage)) * exp(-wage * 0.9);
        float wslope = cos((wd - wradius) * 16.0) * wband * wfade * wstrength;
        perturb_xz += (wdelta / wd) * wslope * 0.22;
    }

    // Constrói a normal perturbada em torno da normal da superfície (base_n ~ +Y)
    vec3 tangent_x = normalize(cross(vec3(0.0, 0.0, 1.0), base_n));
    vec3 tangent_z = normalize(cross(base_n, tangent_x));
    vec3 n = normalize(base_n + (tangent_x * perturb_xz.x + tangent_z * perturb_xz.y) * u_NormalStrength);

    // ------------------------------------------------------------------------
    // 2. Coordenadas Screen-Space e Profundidade Linear Real vs Sintética
    // ------------------------------------------------------------------------
    vec2 ndc_xy    = v_ClipPos.xy / max(0.0001, v_ClipPos.w);
    vec2 screen_uv = clamp(ndc_xy * 0.5 + 0.5, vec2(0.001), vec2(0.999));

    float water_depth_ndc    = gl_FragCoord.z;
    float water_linear_depth = LinearizeDepth(water_depth_ndc);

    // Ruído orgânico para variar a profundidade aparente e a linha de espuma
    float organic_noise = texture(u_WaterDetailMap, world_xz * u_FoamScale + u_FlowSpeed1 * (u_Time * 0.35)).a;
    float fake_depth    = clamp(v_ShoreDist * u_FakeDepthSlope + (organic_noise - 0.5) * 0.45, 0.0, u_FakeDepthMax);

    float effective_depth = fake_depth;
    vec3  subsurface      = mix(u_ShallowColor, u_DeepColor, clamp(1.0 - exp(-effective_depth * 0.48), 0.0, 1.0));

    // Iluminação difusa suave no volume raso (respeita ciclo solar dia/noite)
    float sun_wrap = max(0.10, dot(n, l) * 0.55 + 0.45);
    vec3  water_illumination = ambient_color + sun_color * sun_wrap;

    if (u_HasRefraction == 1)
    {
        // Distorção proporcional à proximidade, suavizada perto das margens
        float shore_distort_damp = smoothstep(0.05, 1.25, v_ShoreDist);
        vec2  refract_offset     = perturb_xz * u_RefractionDistortion * shore_distort_damp;
        vec2  refract_uv         = clamp(screen_uv + refract_offset, vec2(0.002), vec2(0.998));

        float scene_depth_sample = texture(u_RefractionDepthTex, refract_uv).r;
        float scene_linear_depth = LinearizeDepth(scene_depth_sample);

        // Evita vazamento de objetos acima da água na refração
        if (scene_linear_depth < water_linear_depth - 0.02)
        {
            refract_uv         = screen_uv;
            scene_depth_sample = texture(u_RefractionDepthTex, screen_uv).r;
            scene_linear_depth = LinearizeDepth(scene_depth_sample);
        }

        float real_water_depth = max(0.0, scene_linear_depth - water_linear_depth);
        effective_depth = max(real_water_depth, fake_depth);

        // Refração + Absorção Física Beer-Lambert (Paleta Escura/Abissal)
        vec3 refract_srgb   = texture(u_RefractionColorTex, refract_uv).rgb;
        vec3 refract_linear = pow(max(refract_srgb, vec3(0.0)), vec3(2.2));

        vec3 transmittance  = exp(-effective_depth * u_Extinction);
        vec3 bed_tinted     = refract_linear * mix(u_ShallowColor, vec3(1.0), 0.38);
        float deep_blend    = 1.0 - exp(-effective_depth * 0.42);
        vec3 water_body_col = mix(u_ShallowColor, u_DeepColor, clamp(deep_blend, 0.0, 1.0));
        subsurface          = mix(water_body_col, bed_tinted, transmittance);
    }
    subsurface *= mix(vec3(1.0), water_illumination, 0.65);

    // ------------------------------------------------------------------------
    // 4. Cáusticas Sutis em Águas Rasas
    // ------------------------------------------------------------------------
    vec2  c_uv1 = world_xz * u_CausticScale + vec2( u_Time * u_CausticSpeed,  u_Time * u_CausticSpeed * 0.7) + perturb_xz * 0.14;
    vec2  c_uv2 = world_xz * (u_CausticScale * 1.28) + vec2(-u_Time * u_CausticSpeed * 0.8, u_Time * u_CausticSpeed * 0.5) - perturb_xz * 0.12;
    float c1    = texture(u_WaterDetailMap, c_uv1).b;
    float c2    = texture(u_WaterDetailMap, c_uv2).b;
    float caustic_pattern = pow(min(c1, c2) * 1.35, 2.2);
    float caustic_mask    = exp(-effective_depth * u_CausticDepthFalloff) * smoothstep(0.04, 0.45, v_WaterMask);
    subsurface += caustic_pattern * caustic_mask * u_CausticIntensity * (sun_color * 0.85 + ambient_color * 0.45);

    // ------------------------------------------------------------------------
    // 5. Reflexo Planar (FBO 50%) + Fallback Analítico Atmosférico + Fresnel
    // ------------------------------------------------------------------------
    vec3 r = reflect(-v, n);
    vec3 hor_linear = pow(max(fog_color, vec3(0.0)), vec3(2.2));
    vec3 zenith_col = hor_linear * vec3(0.32, 0.46, 0.78);
    vec3 dark_ground = u_DeepColor * 0.65;
    vec3 env_reflect = (r.y >= 0.0)
                     ? mix(hor_linear * 0.72, zenith_col, clamp(pow(r.y, 0.65), 0.0, 1.0))
                     : mix(hor_linear * 0.55, dark_ground, clamp(-r.y * 3.5, 0.0, 1.0));

    vec3 reflection_col = env_reflect;
    if (u_HasPlanarReflection == 1)
    {
        vec2 reflect_uv = clamp(vec2(screen_uv.x, 1.0 - screen_uv.y) + perturb_xz * u_ReflectionDistortion,
                                vec2(0.002), vec2(0.998));
        vec3 planar_srgb   = texture(u_ReflectionTex, reflect_uv).rgb;
        vec3 planar_linear = pow(max(planar_srgb, vec3(0.0)), vec3(2.2));

        // No canal inclinado sob a Ponte #11 (fora da cota horizontal do lago), suaviza para o reflexo analítico
        float plane_match = 1.0 - smoothstep(0.18, 0.85, abs(world_p.y - u_WaterPlaneY));
        reflection_col = mix(env_reflect, planar_linear, plane_match);
    }

    // Escurece sutilmente o reflexo para preservar o clima sombrio/profundo
    reflection_col *= u_ReflectionDarken;

    float NdotV   = clamp(dot(n, v), 0.0, 1.0);
    float fresnel = u_FresnelF0 + (1.0 - u_FresnelF0) * pow(1.0 - NdotV, u_FresnelPower);
    fresnel = clamp(fresnel * u_FresnelStrength, 0.0, 0.92);

    vec3 water_col = mix(subsurface, reflection_col, fresnel);

    // ------------------------------------------------------------------------
    // 6. Brilho Especular Nítido (Sol + Postes / Faróis)
    // ------------------------------------------------------------------------
    vec3  h_sun     = normalize(l + v);
    float NdotL_sun = max(0.0, dot(n, l));
    float NdotH_sun = max(0.0, dot(n, h_sun));
    float spec_sharp = pow(NdotH_sun, u_SpecularShininess) * NdotL_sun;
    float spec_broad = pow(NdotH_sun, max(24.0, u_SpecularShininess * 0.18)) * NdotL_sun * 0.14;
    water_col += (spec_sharp * u_SpecularIntensity + spec_broad) * sun_color;

    for (int i = 0; i < num_point_lights; ++i)
    {
        water_col += CalcWaterPointLightSpecular(point_lights[i], n, world_p, v, max(48.0, u_SpecularShininess * 0.55));
    }

    // ------------------------------------------------------------------------
    // 7. Espuma Orgânica de Borda e Contato
    // ------------------------------------------------------------------------
    float shore_band = 1.0 - smoothstep(0.04, max(0.12, u_FoamDepth), effective_depth);
    float wave_pulse = 0.5 + 0.5 * sin(v_ShoreDist * 4.5 - u_Time * 2.2 + organic_noise * 4.0);
    float foam_noise = smoothstep(0.38, 0.78, organic_noise * 0.72 + wave_pulse * 0.42);
    float foam_mask  = clamp((shore_band * foam_noise + ripple_foam) * smoothstep(0.02, 0.25, v_WaterMask), 0.0, 1.0);

    vec3 foam_lit = u_FoamColor * (ambient_color + sun_color * max(0.25, NdotL_sun));
    water_col = mix(water_col, foam_lit, foam_mask * u_FoamIntensity);

    // ------------------------------------------------------------------------
    // 8. Soft Edges (Alpha Suave na Margem), Correção Gamma e Névoa
    // ------------------------------------------------------------------------
    float edge_alpha = smoothstep(0.02, 0.28, v_WaterMask)
                     * smoothstep(0.0, max(0.05, u_SoftEdgeDepth), max(effective_depth, v_ShoreDist * 0.65));
    float final_alpha = clamp(max(edge_alpha, foam_mask * 0.75), 0.0, 1.0);
    if (final_alpha < 0.01)
        discard;

    vec3 water_srgb = pow(max(water_col, vec3(0.0)), vec3(1.0 / 2.2));

    float dist       = length(u_CameraPos - world_p);
    float fog_factor = clamp(exp(-fog_density * dist), 0.0, 1.0);
    color.rgb = mix(fog_color, water_srgb, fog_factor);
    color.a   = final_alpha;
}
