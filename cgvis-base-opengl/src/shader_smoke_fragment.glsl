#version 330 core

// ============================================================================
// shader_smoke_fragment.glsl - Fragment Shader para fumaça (Option A + C)
//
// Recursos:
//   - Soft-fade contra o interior da carroceria do ônibus (bus_inv_model + AABB)
//   - Descarte antecipado (alpha < 0.008) antes do loop de luzes
//   - Option C: fade suave de contato com o chão (v_world_pos.y - v_ground_y)
//   - Option A: normal esférica 3D + relevo procedural (gradiente packed em GB)
//     para iluminação volumétrica realista por Sol + PointLights + névoa
//   - Hook pronto para futuro Shadow Mapping
// ============================================================================

const vec3  LAMP_COLOR                = vec3(1.00, 0.82, 0.50);
const float LAMP_INTENSITY            = 3.0;
const float LAMP_ATT_CONSTANT         = 1.0;
const float LAMP_ATT_LINEAR           = 0.07;
const float LAMP_ATT_QUADRATIC        = 0.017;
const float LAMP_INNER_COS            = 0.45;
const float LAMP_OUTER_COS            = 0.05;

const vec3  HEADLIGHT_COLOR           = vec3(1.00, 0.96, 0.88);
const float HEADLIGHT_INTENSITY       = 4.5;
const float HEADLIGHT_SPILL_INTENSITY = 0.18;
const float HEADLIGHT_SPILL_COS       = 0.45;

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

uniform vec4  sun_direction;
uniform vec3  sun_color;
uniform vec3  ambient_color;
uniform float street_lamp_factor;
uniform vec3  fog_color;
uniform float fog_density;

uniform vec3      camera_pos;
uniform sampler2D SmokeTex;

uniform mat4 bus_inv_model;
uniform vec3 bus_cabin_min;
uniform vec3 bus_cabin_max;

in vec3 v_world_pos;
in vec2 v_uv;
in vec2 v_local_xy;
in vec4 v_color_alpha;
in float v_ground_y;
in float v_age;
in float v_seed;

flat in vec3 v_cam_right;
flat in vec3 v_cam_up;
flat in vec3 v_cam_forward;

out vec4 color;

vec3 CalcSmokePointLight(PointLight light, vec3 n, vec3 p, vec3 albedo)
{
    vec3  light_vec = light.position - p;
    float dist      = length(light_vec);
    if (dist < 1e-4)
        return vec3(0.0);
    vec3  l         = light_vec / dist;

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
    else if (light.outer_cutoff_cos < 0.0)
    {
        if (cos_theta <= light.outer_cutoff_cos)
            return vec3(0.0);

        float eps      = max(0.0001, light.inner_cutoff_cos - light.outer_cutoff_cos);
        spot_intensity = clamp((cos_theta - light.outer_cutoff_cos) / eps, 0.0, 1.0);
        spot_intensity = spot_intensity * (0.5 + 0.5 * spot_intensity);
        attenuation    = 1.0 / (light.constant + light.linear * dist + light.quadratic * (dist * dist));
        final_light_color = light.color * (HEADLIGHT_INTENSITY * light.intensity);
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

    // Wrap diffuse suave para volume de fumaça (sem especular/Fresnel)
    float wrap_diff = clamp((dot(n, l) + 0.55) / 1.55, 0.0, 1.0);
    return albedo * wrap_diff * final_light_color * attenuation * spot_intensity;
}

void main()
{
    // Amostragem de textura fBm com domain-warping (R = densidade, GB = gradiente 2D, A = detalhe)
    vec4 tex_base  = texture(SmokeTex, v_uv);
    vec2 detail_uv = clamp(v_uv + vec2(v_seed * 0.31 + v_age * 0.06, v_seed * 0.67 - v_age * 0.05), 0.02, 0.98);
    float fine     = texture(SmokeTex, detail_uv).a;

    // Erosão orgânica com a idade para que a nuvem se desfaça em fiapos ao dissipar
    float eroded  = smoothstep(v_age * 0.25, 0.85, tex_base.r);
    float density = eroded * mix(0.75, 1.15, fine);

    // Option C: fade suave de contato com o chão
    float ground_fade = smoothstep(-0.04, 0.28, v_world_pos.y - v_ground_y);

    // Impede a fumaça de atravessar/aparecer dentro do interior do ônibus
    vec3  p_bus            = (bus_inv_model * vec4(v_world_pos, 1.0)).xyz;
    vec3  d_box            = max(bus_cabin_min - p_bus, p_bus - bus_cabin_max);
    float dist_outside_bus = max(max(d_box.x, d_box.y), d_box.z);
    float bus_fade         = smoothstep(-0.02, 0.24, dist_outside_bus);

    float alpha = density * v_color_alpha.a * ground_fade * bus_fade;
    if (alpha < 0.008)
        discard;

    // Option A: normal esférica em view space -> world space + relevo procedural (gradiente GB)
    float r2     = dot(v_local_xy, v_local_xy);
    float z      = sqrt(max(0.0, 1.0 - r2));
    vec2  billow = (tex_base.gb * 2.0 - 1.0) * 0.45;
    vec3  n      = normalize(v_cam_right   * (v_local_xy.x + billow.x)
                           + v_cam_up      * (v_local_xy.y + billow.y)
                           + v_cam_forward * z);
    n = normalize(mix(n, vec3(0.0, 1.0, 0.0), 0.22));

    vec3 sun_dir  = normalize(sun_direction.xyz);
    vec3 view_dir = normalize(camera_pos - v_world_pos);

    // Wrap diffuse mais contrastado + sombreamento vertical próprio + back-scattering suave
    float sun_wrap     = clamp((dot(n, sun_dir) + 0.35) / 1.35, 0.0, 1.0);
    float self_shade   = mix(0.72, 1.08, clamp(v_local_xy.y * 0.5 + 0.5, 0.0, 1.0));
    float back_scatter = pow(max(0.0, dot(-view_dir, sun_dir)), 3.0) * (1.0 - 0.65 * z) * 0.24;
    float shadow_visibility = 1.0; // Hook para futuro Shadow Mapping

    vec3 albedo = v_color_alpha.rgb * self_shade;
    vec3 lit    = albedo * (ambient_color * 0.62 + sun_color * (sun_wrap + back_scatter) * shadow_visibility);

    for (int i = 0; i < num_point_lights; ++i)
    {
        lit += CalcSmokePointLight(point_lights[i], n, v_world_pos, albedo);
    }

    // Correção Gamma (Linear -> sRGB)
    lit = pow(max(lit, vec3(0.0)), vec3(1.0 / 2.2));

    // Névoa Atmosférica Exponencial
    float dist       = length(camera_pos - v_world_pos);
    float fog_factor = clamp(exp(-fog_density * dist), 0.0, 1.0);

    color = vec4(mix(fog_color, lit, fog_factor), alpha);
}
