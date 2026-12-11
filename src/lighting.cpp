// ============================================================================
// lighting.cpp - Implementação da dinâmica solar, iluminação e névoa
//
// Modela a trajetória do Sol no céu como uma trajetória orbital no plano
// vertical, determinando a cada instante:
//   1. Vetor unitário de incidência da luz solar direta (l);
//   2. Temperatura e intensidade da luz solar (dispersão atmosférica aproximada);
//   3. Luz ambiente indireta espalhada pela abóbada celeste;
//   4. Cor do horizonte para fundos (skybox/clear) e névoa volumétrica.
//
// O modelo segue rigorosamente as diretrizes da disciplina, utilizando as
// funções de álgebra linear de "matrices.h" para cálculos com vetores homogêneos.
// ============================================================================

#include "lighting.h"

#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <algorithm>
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

#include "matrices.h"
#include "scene.h"

void TextRendering_PrintString(GLFWwindow* window, const std::string &str, float x, float y, float scale = 1.0f);
float TextRendering_CharWidth(GLFWwindow* window);

// Instância global declarada em lighting.h
Lighting g_Lighting;

// ----------------------------------------------------------------------------
// Função Auxiliar: Interpolação Linear de Cores (Lerp)
// Computa C(t) = (1 - t)*A + t*B com fator t limitado ao intervalo [0.0, 1.0].
// Utilizada para transição suave entre paletas de cores do dia, pôr do sol e noite.
// ----------------------------------------------------------------------------
static glm::vec3 LerpColor(const glm::vec3& a, const glm::vec3& b, float t)
{
    t = std::max(0.0f, std::min(1.0f, t));
    return a * (1.0f - t) + b * t;
}

static const double kNormalRealSecondsPerGameHour = 300.0; // 5 minutos reais = 1 hora no jogo
static const double kTwoPi                        = 6.28318530717958647692;

Lighting::Lighting()
    : selected_pole_index(-1)
    , bus_headlights_active(false)
    , bus_high_beams_active(false)
    , bus_rear_lights_active(false)
    , bus_blinker_light_count(0)
    , uniform_cache_count(0)
    , glare_gl_initialized(false)
    , glare_program_id(0)
    , glare_vao(0)
    , glare_vbo(0)
    , glare_loc_col(-1)
    , glare_loc_str(-1)
    , glare_loc_star(-1)
    , glare_loc_strk(-1)
    , glare_loc_mode(-1)
    , sun_gl_initialized(false)
    , sun_disc_program_id(0)
    , sun_occ_program_id(0)
    , sun_post_program_id(0)
    , sun_vao(0)
    , sun_vbo(0)
    , sun_depth_fbo(0)
    , sun_depth_tex(0)
    , sun_occ_fbo(0)
    , sun_occ_tex(0)
    , sun_fb_w(0)
    , sun_fb_h(0)
    , sun_occ_w(0)
    , sun_occ_h(0)
    , sun_depth_captured(false)
    , sun_angle(1.0f)
    , time_mode(TIME_MODE_NORMAL)
    , time_of_day_hours(6.75) // Começa às 06:45 da manhã
    , day_count(1)
    , day_of_year(105)
    , elapsed_sim_hours(0.0)
    , fog_density(0.005f)  // Densidade moderada de névoa atmosférica
{
    std::time_t now = std::time(nullptr);
    std::tm local_tm{};
#if defined(_WIN32)
    if (localtime_s(&local_tm, &now) == 0)
        day_of_year = local_tm.tm_yday + 1;
#else
    if (localtime_r(&now, &local_tm) != nullptr)
        day_of_year = local_tm.tm_yday + 1;
#endif
    SyncSunAngleFromTime();
}

void Lighting::SyncSunAngleFromTime()
{
    glm::vec4 sun_dir = GetSunDirection();
    float sy = std::max(-1.0f, std::min(1.0f, sun_dir.y));
    sun_angle = std::asin(sy);
}

void Lighting::AdvanceTimeHours(double delta_hours)
{
    time_of_day_hours += delta_hours;
    while (time_of_day_hours >= 24.0)
    {
        time_of_day_hours -= 24.0;
        day_count += 1;
        day_of_year = (day_of_year % 365) + 1;
    }
    while (time_of_day_hours < 0.0)
    {
        time_of_day_hours += 24.0;
        if (day_count > 1)
            day_count -= 1;
        day_of_year = (day_of_year > 1) ? (day_of_year - 1) : 365;
    }
    if (delta_hours > 0.0)
        elapsed_sim_hours += delta_hours;

    SyncSunAngleFromTime();
}

void Lighting::SetTimeOfDayHours(double hours)
{
    double wrapped = std::fmod(hours, 24.0);
    if (wrapped < 0.0)
        wrapped += 24.0;
    time_of_day_hours = wrapped;
    SyncSunAngleFromTime();
}

void Lighting::SetTimeMode(TimeMode mode)
{
    time_mode = mode;
    if (time_mode == TIME_MODE_REALTIME)
        UpdateTime(0.0);
    printf("Horario (T): modo %s (%s)\n", GetTimeModeLabel(), GetFormattedTime().c_str());
}

void Lighting::CycleTimeMode()
{
    int next = (static_cast<int>(time_mode) + 1) % 3;
    SetTimeMode(static_cast<TimeMode>(next));
}

const char* Lighting::GetTimeModeLabel() const
{
    switch (time_mode)
    {
        case TIME_MODE_NORMAL:   return "Normal";
        case TIME_MODE_REALTIME: return "Atual";
        case TIME_MODE_FREE:     return "Livre J/K";
    }
    return "Normal";
}

int Lighting::GetHour() const
{
    int total_sec = static_cast<int>(std::floor(time_of_day_hours * 3600.0 + 1e-6)) % 86400;
    if (total_sec < 0) total_sec += 86400;
    return total_sec / 3600;
}

int Lighting::GetMinute() const
{
    int total_sec = static_cast<int>(std::floor(time_of_day_hours * 3600.0 + 1e-6)) % 86400;
    if (total_sec < 0) total_sec += 86400;
    return (total_sec % 3600) / 60;
}

int Lighting::GetSecond() const
{
    int total_sec = static_cast<int>(std::floor(time_of_day_hours * 3600.0 + 1e-6)) % 86400;
    if (total_sec < 0) total_sec += 86400;
    return total_sec % 60;
}

bool Lighting::IsNight() const
{
    return std::sin(sun_angle) < 0.0f;
}

std::string Lighting::GetFormattedTime(bool include_seconds) const
{
    char buf[16];
    if (include_seconds)
        std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", GetHour(), GetMinute(), GetSecond());
    else
        std::snprintf(buf, sizeof(buf), "%02d:%02d", GetHour(), GetMinute());
    return std::string(buf);
}

void Lighting::UpdateTime(double deltaT)
{
    if (time_mode == TIME_MODE_NORMAL)
    {
        if (deltaT > 0.0)
            AdvanceTimeHours(deltaT / kNormalRealSecondsPerGameHour);
    }
    else if (time_mode == TIME_MODE_REALTIME)
    {
        std::time_t now = std::time(nullptr);
        std::tm local_tm{};
#if defined(_WIN32)
        if (localtime_s(&local_tm, &now) == 0)
#else
        if (localtime_r(&now, &local_tm) != nullptr)
#endif
        {
            double sys_hours = static_cast<double>(local_tm.tm_hour)
                             + static_cast<double>(local_tm.tm_min) / 60.0
                             + static_cast<double>(local_tm.tm_sec) / 3600.0;
            day_of_year = local_tm.tm_yday + 1;
            time_of_day_hours = sys_hours;
            SyncSunAngleFromTime();
        }
    }
}

// ----------------------------------------------------------------------------
// GetSunDirection()
// Calcula a posição astronômica real do Sol para o Campus do Vale (UFRGS):
//   - Latitude:  -30.073 deg (Porto Alegre, RS)
//   - Longitude: -51.119 deg (Fuso UTC-3, meridiano -45 deg)
//   - Eixos do mapa: +X = Leste, +Y = Cima, +Z = Sul (-Z = Norte)
// ----------------------------------------------------------------------------
glm::vec4 Lighting::GetSunDirection() const
{
    const double kPi       = 3.14159265358979323846;
    const double kDegToRad = kPi / 180.0;
    const double phi       = -30.073 * kDegToRad;
    const double B         = kTwoPi * static_cast<double>(day_of_year - 81) / 365.0;
    const double decl      = 23.44 * kDegToRad * std::sin(B);
    const double eot_min   = 9.87 * std::sin(2.0 * B) - 7.53 * std::cos(B) - 1.5 * std::sin(B);

    // Tempo solar verdadeiro com correção de longitude (-51.119 vs -45.0) e Equação do Tempo
    const double solar_hours = time_of_day_hours + (-51.119 + 45.0) / 15.0 + eot_min / 60.0;
    const double H           = (solar_hours - 12.0) * (kPi / 12.0);

    const float sx = static_cast<float>(-std::cos(decl) * std::sin(H));
    const float sy = static_cast<float>(std::sin(phi) * std::sin(decl) + std::cos(phi) * std::cos(decl) * std::cos(H));
    const float sz = static_cast<float>(std::sin(phi) * std::cos(decl) * std::cos(H) - std::cos(phi) * std::sin(decl));

    glm::vec4 dir(sx, sy, sz, 0.0f);
    // Normalização feita manualmente usando a função norm() do matrices.h
    return dir / norm(dir);
}

// ----------------------------------------------------------------------------
// GetSunColor()
// Modela a variação da cor da luz solar em função da sua elevação (height = sin(angle)):
//   - Altura máxima (> 0.4): Luz branca-amarelada diurna (1.00, 0.98, 0.92)
//   - Horizonte (0.0 a 0.4): Transição para tons alaranjados de pôr do sol (1.00, 0.45, 0.15)
//   - Abaixo do horizonte (< 0.0): Luar azul bem escuro à noite
// ----------------------------------------------------------------------------
glm::vec3 Lighting::GetSunColor() const
{
    float height = std::sin(sun_angle); // Varia de -1.0 a +1.0

    glm::vec3 night_sun  = glm::vec3(0.008f, 0.014f, 0.032f); // Noite bem mais escura
    glm::vec3 sunset_sun = glm::vec3(1.00f, 0.45f, 0.15f);    // Sol poente alaranjado
    glm::vec3 noon_sun   = glm::vec3(1.00f, 0.98f, 0.92f);    // Luz branca solar do meio-dia

    if (height < 0.0f)
    {
        float t = (height + 0.16f) / 0.16f;
        return LerpColor(night_sun, sunset_sun, t);
    }
    else
    {
        float t = height / 0.4f;
        return LerpColor(sunset_sun, noon_sun, t);
    }
}

// ----------------------------------------------------------------------------
// GetSkyColor()
// Define a tonalidade do céu no horizonte (glClearColor e fog_color).
// ----------------------------------------------------------------------------
glm::vec3 Lighting::GetSkyColor() const
{
    float height = std::sin(sun_angle);

    glm::vec3 night_sky  = glm::vec3(0.009f, 0.013f, 0.028f); // Céu noturno profundo
    glm::vec3 sunset_sky = glm::vec3(0.85f, 0.50f, 0.35f);    // Céu quente de entardecer
    glm::vec3 day_sky    = glm::vec3(0.75f, 0.85f, 0.98f);    // Céu azul límpido de dia

    if (height < 0.0f)
    {
        float t = (height + 0.18f) / 0.18f;
        return LerpColor(night_sky, sunset_sky, t);
    }
    else
    {
        float t = height / 0.4f;
        return LerpColor(sunset_sky, day_sky, t);
    }
}

// ----------------------------------------------------------------------------
// GetAmbientColor()
// Computa a iluminação ambiente indireta proporcional à cor do céu.
// ----------------------------------------------------------------------------
glm::vec3 Lighting::GetAmbientColor() const
{
    return GetSkyColor() * 0.25f + glm::vec3(0.004f, 0.005f, 0.009f);
}

float Lighting::GetEffectiveFogDensity() const
{
    // Distância circular (em horas) até o pico de neblina matinal às 06:45
    double d = time_of_day_hours - 6.75;
    if (d > 12.0)  d -= 24.0;
    if (d < -12.0) d += 24.0;

    // Leve reforço da névoa no começo da manhã (pico ~1.45x às 06:45, dissipa até ~09:30)
    const double morning_gauss = std::exp(-(d * d) / (2.0 * 1.6 * 1.6));

    // À noite (Sol abaixo do horizonte), dissipa sutilmente até ~0.72x
    const float height = std::sin(sun_angle);
    const float u = std::max(0.0f, std::min(1.0f, (-height) / 0.5f));
    const float night_t = u * u * (3.0f - 2.0f * u);
    const double night_clear = -0.28 * static_cast<double>(night_t) * (1.0 - morning_gauss);

    return fog_density * static_cast<float>(1.0 + 0.45 * morning_gauss + night_clear);
}

float Lighting::GetStreetLampFactor() const
{
    const float height = std::sin(sun_angle);
    // Acesos à noite e em meia-luz (crepúsculo matinal/vespertino, sin <= 0.22),
    // apagando suavemente até sin >= 0.32 durante o dia pleno.
    if (height <= 0.22f) return 1.0f;
    if (height >= 0.32f) return 0.0f;
    const float t = (height - 0.22f) / (0.32f - 0.22f);
    return 1.0f - (t * t * (3.0f - 2.0f * t));
}

// ----------------------------------------------------------------------------
// OnKey()
// Interação em tempo real para controle da hora do dia:
// Permite que o usuário e avaliadores observem a transição de iluminação
// e névoa pressionando K (retroceder) ou L (avançar).
// ----------------------------------------------------------------------------
void Lighting::OnKey(int key, int action)
{
    if (key == GLFW_KEY_T && action == GLFW_PRESS)
    {
        CycleTimeMode();
        return;
    }

    if ((key == GLFW_KEY_J || key == GLFW_KEY_K) && (action == GLFW_PRESS || action == GLFW_REPEAT))
    {
        if (time_mode == TIME_MODE_FREE)
        {
            const double step_hours = 0.25; // 15 minutos por toque/repetição
            AdvanceTimeHours((key == GLFW_KEY_K) ? step_hours : -step_hours);
        }
        else if (action == GLFW_PRESS)
        {
            printf("Horario: aperte T para alternar para o modo Livre (J/K).\n");
        }
    }
}

// ----------------------------------------------------------------------------
// ApplyUniforms()
// Transfere o estado de iluminação da CPU para a memória da GPU (Fragment Shader)
// através de variáveis uniformes declaradas em shader_fragment.glsl.
// ----------------------------------------------------------------------------
void Lighting::InvalidateUniformCache() const
{
    uniform_cache_count = 0;
}

const Lighting::ProgramUniformCache& Lighting::GetOrBuildUniformCache(GLuint program_id) const
{
    for (int i = 0; i < uniform_cache_count; ++i)
    {
        if (uniform_cache[i].program_id == program_id)
            return uniform_cache[i];
    }

    int slot = uniform_cache_count;
    if (slot < kMaxCachedPrograms)
        ++uniform_cache_count;
    else
        slot = kMaxCachedPrograms - 1;

    ProgramUniformCache& c = uniform_cache[slot];
    c.program_id         = program_id;
    c.sun_direction      = glGetUniformLocation(program_id, "sun_direction");
    c.sun_color          = glGetUniformLocation(program_id, "sun_color");
    c.ambient_color      = glGetUniformLocation(program_id, "ambient_color");
    c.fog_color          = glGetUniformLocation(program_id, "fog_color");
    c.fog_density        = glGetUniformLocation(program_id, "fog_density");
    c.street_lamp_factor = glGetUniformLocation(program_id, "street_lamp_factor");
    c.num_point_lights   = glGetUniformLocation(program_id, "num_point_lights");

    char name_buf[64];
    for (int i = 0; i < kMaxPointLightsCache; ++i)
    {
        PointLightUniformLocs& pl = c.point_lights[i];
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].position", i);
        pl.position = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].direction", i);
        pl.direction = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].color", i);
        pl.color = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].intensity", i);
        pl.intensity = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].constant", i);
        pl.constant = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].linear", i);
        pl.linear = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].quadratic", i);
        pl.quadratic = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].inner_cutoff_cos", i);
        pl.inner_cutoff_cos = glGetUniformLocation(program_id, name_buf);
        std::snprintf(name_buf, sizeof(name_buf), "point_lights[%d].outer_cutoff_cos", i);
        pl.outer_cutoff_cos = glGetUniformLocation(program_id, name_buf);
    }
    return c;
}

void Lighting::ApplyUniforms(GLuint gpu_program_id, bool fog_enabled, glm::vec3 focus_pos) const
{
    const ProgramUniformCache& uc = GetOrBuildUniformCache(gpu_program_id);

    glm::vec4 sun_dir = GetSunDirection();
    glm::vec3 sun_col = GetSunColor();
    glm::vec3 amb_col = GetAmbientColor();
    glm::vec3 fog_col = GetSkyColor();
    float effective_fog_density = fog_enabled ? GetEffectiveFogDensity() : 0.0f;
    const float lamp_factor = GetStreetLampFactor();

    if (uc.sun_direction >= 0)      glUniform4fv(uc.sun_direction, 1, glm::value_ptr(sun_dir));
    if (uc.sun_color >= 0)          glUniform3fv(uc.sun_color,     1, glm::value_ptr(sun_col));
    if (uc.ambient_color >= 0)      glUniform3fv(uc.ambient_color, 1, glm::value_ptr(amb_col));
    if (uc.fog_color >= 0)          glUniform3fv(uc.fog_color,     1, glm::value_ptr(fog_col));
    if (uc.fog_density >= 0)        glUniform1f(uc.fog_density,   effective_fog_density);
    if (uc.street_lamp_factor >= 0) glUniform1f(uc.street_lamp_factor, lamp_factor);

    // Helper local para enviar uma única estrutura PointLight ao array do shader usando locations cacheadas
    auto UploadPointLight = [&](int idx, const PointLight& pl)
    {
        const PointLightUniformLocs& loc = uc.point_lights[idx];
        if (loc.position >= 0)         glUniform3fv(loc.position,   1, glm::value_ptr(pl.position));
        if (loc.direction >= 0)        glUniform3fv(loc.direction,  1, glm::value_ptr(pl.direction));
        if (loc.color >= 0)            glUniform3fv(loc.color,      1, glm::value_ptr(pl.color));
        if (loc.intensity >= 0)        glUniform1f(loc.intensity,        pl.intensity);
        if (loc.constant >= 0)         glUniform1f(loc.constant,         pl.constant);
        if (loc.linear >= 0)           glUniform1f(loc.linear,           pl.linear);
        if (loc.quadratic >= 0)        glUniform1f(loc.quadratic,        pl.quadratic);
        if (loc.inner_cutoff_cos >= 0) glUniform1f(loc.inner_cutoff_cos, pl.inner_cutoff_cos);
        if (loc.outer_cutoff_cos >= 0) glUniform1f(loc.outer_cutoff_cos, pl.outer_cutoff_cos);
    };

    const int kMaxPointLights = 24;
    int total_sent = 0;

    // 1. Faróis do ônibus têm prioridade absoluta (não podem ser deslocados pelos postes)
    if (bus_headlights_active)
    {
        for (int h = 0; h < 2 && total_sent < kMaxPointLights; ++h)
            UploadPointLight(total_sent++, bus_headlights[h]);
    }

    if (bus_high_beams_active)
    {
        for (int h = 0; h < 2 && total_sent < kMaxPointLights; ++h)
            UploadPointLight(total_sent++, bus_high_beams[h]);
    }

    if (bus_rear_lights_active)
    {
        for (int r = 0; r < 2 && total_sent < kMaxPointLights; ++r)
            UploadPointLight(total_sent++, bus_rear_lights[r]);
    }

    for (int b = 0; b < bus_blinker_light_count && total_sent < kMaxPointLights; ++b)
        UploadPointLight(total_sent++, bus_blinker_lights[b]);

    // 2. Seleciona os postes mais próximos de focus_pos dentro de 200 m (XZ) com fade suave 150..200 m
    int slots_left = kMaxPointLights - total_sent;
    if (lamp_factor > 0.001f && slots_left > 0)
    {
        const float kLightMaxDist   = 200.0f;
        const float kLightFadeStart = 150.0f;
        const float kLightMaxDist2  = kLightMaxDist * kLightMaxDist;

        struct LampCandidate
        {
            size_t idx;
            float  dist2;
        };
        std::vector<LampCandidate> nearby;
        nearby.reserve(128);

        for (size_t i = 0; i < point_lights.size(); ++i)
        {
            float dx = point_lights[i].position.x - focus_pos.x;
            float dz = point_lights[i].position.z - focus_pos.z;
            float d2 = dx * dx + dz * dz;
            if (d2 <= kLightMaxDist2)
                nearby.push_back({ i, d2 });
        }

        if (!nearby.empty())
        {
            size_t take = std::min(static_cast<size_t>(slots_left), nearby.size());
            std::partial_sort(
                nearby.begin(),
                nearby.begin() + take,
                nearby.end(),
                [](const LampCandidate& a, const LampCandidate& b) { return a.dist2 < b.dist2; }
            );

            for (size_t k = 0; k < take; ++k)
            {
                PointLight pl = point_lights[nearby[k].idx];
                float d = std::sqrt(nearby[k].dist2);
                if (d > kLightFadeStart)
                {
                    float u = std::min(1.0f, (d - kLightFadeStart) / (kLightMaxDist - kLightFadeStart));
                    float fade = 1.0f - (u * u * (3.0f - 2.0f * u));
                    pl.intensity *= fade;
                }
                pl.intensity *= lamp_factor;
                UploadPointLight(total_sent++, pl);
            }
        }
    }

    if (uc.num_point_lights >= 0)
        glUniform1i(uc.num_point_lights, total_sent);
}

// ----------------------------------------------------------------------------
// UpdateBusHeadlights()
// Atualiza a posição exata no mundo e os vetores de direção dos faróis
// frontais do ônibus a partir de sua matriz Model (via matrices.h):
//   1. Faróis da tecla L (bus_headlights):
//      - Estágio 1 (1x L): Luz menor do meio (emissive_electric em ±0.94, 1.08),
//        feixe curto e suave.
//      - Estágio 2 (2x L): Farol principal maior (emissive_lowbeam em ±1.07, 1.04),
//        facho baixo assimétrico realista (esquerdo contido, direito aberto para a calçada).
//   2. Farol separado de Luz Alta da tecla P (bus_high_beams):
//      - Posicionado na lente interna inferior (emissive_highbeam em ±0.87, 0.98),
//        projeta um feixe elevado (-2 graus), amplo e de longo alcance (somado ao estado atual de L).
// ----------------------------------------------------------------------------
void Lighting::UpdateBusHeadlights(const glm::mat4& bus_model_matrix, float bus_yaw, int headlight_state, bool high_beam_active)
{
    bus_headlights_active = (headlight_state > 0);
    bus_high_beams_active = high_beam_active;

    // Vetor frontal base no referencial local do ônibus (apontando para -Z)
    glm::vec4 forward_base = glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);

    if (headlight_state == 1)
    {
        // ====================================================================
        // ESTÁGIO 1 (1x L): LUZ MENOR DO MEIO (emissive_electric em ±0.94, 1.08)
        // ====================================================================
        glm::vec4 left_local_pos  = glm::vec4(-0.94f, 1.08f, -8.33f, 1.0f);
        glm::vec4 right_local_pos = glm::vec4( 0.94f, 1.08f, -8.33f, 1.0f);

        glm::vec4 left_world_pos  = bus_model_matrix * left_local_pos;
        glm::vec4 right_world_pos = bus_model_matrix * right_local_pos;

        // Feixe curto e mais inclinado para o chão próximo (-0.18 rad ~ -10.3 graus)
        glm::vec4 dir = Matrix_Rotate_Y(bus_yaw)
                      * Matrix_Rotate_X(-0.18f)
                      * forward_base;
        dir = dir / norm(dir);

        for (int h = 0; h < 2; ++h)
        {
            const glm::vec4& wpos = (h == 0) ? left_world_pos : right_world_pos;

            bus_headlights[h].position         = glm::vec3(wpos.x, wpos.y, wpos.z);
            bus_headlights[h].direction        = glm::vec3(dir.x, dir.y, dir.z);
            bus_headlights[h].color            = glm::vec3(1.0f, 0.94f, 0.82f);
            bus_headlights[h].intensity        = 0.35f; // Luz suave de presença/curto alcance
            bus_headlights[h].constant         = 1.0f;
            bus_headlights[h].linear           = 0.090f;
            bus_headlights[h].quadratic        = 0.032f;
            bus_headlights[h].inner_cutoff_cos = 0.955f; // ~17 graus
            bus_headlights[h].outer_cutoff_cos = 0.850f; // ~31.7 graus
        }
    }
    else if (headlight_state == 2)
    {
        // ====================================================================
        // ESTÁGIO 2 (2x L): FAROL PRINCIPAL MAIOR (emissive_lowbeam em ±1.07, 1.04)
        // ====================================================================
        glm::vec4 left_local_pos  = glm::vec4(-1.07f, 1.04f, -8.33f, 1.0f);
        glm::vec4 right_local_pos = glm::vec4( 1.07f, 1.04f, -8.33f, 1.0f);

        glm::vec4 left_world_pos  = bus_model_matrix * left_local_pos;
        glm::vec4 right_world_pos = bus_model_matrix * right_local_pos;

        // Direção do Farol Esquerdo: pitch de -0.14 rad (~-8 graus) e yaw levemente convergente
        glm::vec4 left_dir = Matrix_Rotate_Y(bus_yaw - 0.015f)
                           * Matrix_Rotate_X(-0.14f)
                           * forward_base;
        left_dir = left_dir / norm(left_dir);

        // Direção do Farol Direito: pitch de -0.105 rad (~-6 graus) e yaw aberto ~3.5 graus para a calçada (+X)
        glm::vec4 right_dir = Matrix_Rotate_Y(bus_yaw - 0.06f)
                            * Matrix_Rotate_X(-0.105f)
                            * forward_base;
        right_dir = right_dir / norm(right_dir);

        // Configuração do Farol Esquerdo (0 = Motorista)
        bus_headlights[0].position         = glm::vec3(left_world_pos.x, left_world_pos.y, left_world_pos.z);
        bus_headlights[0].direction        = glm::vec3(left_dir.x, left_dir.y, left_dir.z);
        bus_headlights[0].color            = glm::vec3(1.0f, 1.0f, 1.0f);
        bus_headlights[0].intensity        = 0.90f;
        bus_headlights[0].constant         = 1.0f;
        bus_headlights[0].linear           = 0.045f;
        bus_headlights[0].quadratic        = 0.0075f;
        bus_headlights[0].inner_cutoff_cos = 0.945f; // ~19 graus
        bus_headlights[0].outer_cutoff_cos = 0.820f; // ~35 graus

        // Configuração do Farol Direito (1 = Calçada/Acostamento)
        bus_headlights[1].position         = glm::vec3(right_world_pos.x, right_world_pos.y, right_world_pos.z);
        bus_headlights[1].direction        = glm::vec3(right_dir.x, right_dir.y, right_dir.z);
        bus_headlights[1].color            = glm::vec3(1.0f, 1.0f, 1.0f);
        bus_headlights[1].intensity        = 1.05f;
        bus_headlights[1].constant         = 1.0f;
        bus_headlights[1].linear           = 0.040f;
        bus_headlights[1].quadratic        = 0.0065f;
        bus_headlights[1].inner_cutoff_cos = 0.930f; // ~21.5 graus
        bus_headlights[1].outer_cutoff_cos = 0.780f; // ~38.7 graus
    }

    if (bus_high_beams_active)
    {
        // ====================================================================
        // LUZ ALTA SEPARADA (Tecla P - Lente interna emissive_highbeam em ±0.87, 0.98)
        // ====================================================================
        glm::vec4 left_local_pos  = glm::vec4(-0.87f, 0.98f, -8.33f, 1.0f);
        glm::vec4 right_local_pos = glm::vec4( 0.87f, 0.98f, -8.33f, 1.0f);

        glm::vec4 left_world_pos  = bus_model_matrix * left_local_pos;
        glm::vec4 right_world_pos = bus_model_matrix * right_local_pos;

        // Feixe quase horizontal (-0.035 rad ~ -2 graus) projetando longe à frente
        glm::vec4 left_dir = Matrix_Rotate_Y(bus_yaw + 0.01f)
                           * Matrix_Rotate_X(-0.035f)
                           * forward_base;
        left_dir = left_dir / norm(left_dir);

        glm::vec4 right_dir = Matrix_Rotate_Y(bus_yaw - 0.01f)
                            * Matrix_Rotate_X(-0.035f)
                            * forward_base;
        right_dir = right_dir / norm(right_dir);

        for (int h = 0; h < 2; ++h)
        {
            const glm::vec4& wpos = (h == 0) ? left_world_pos : right_world_pos;
            const glm::vec4& wdir = (h == 0) ? left_dir       : right_dir;

            bus_high_beams[h].position         = glm::vec3(wpos.x, wpos.y, wpos.z);
            bus_high_beams[h].direction        = glm::vec3(wdir.x, wdir.y, wdir.z);
            bus_high_beams[h].color            = glm::vec3(1.0f, 1.0f, 1.0f);
            bus_high_beams[h].intensity        = 1.85f;  // Potência máxima de luz alta
            bus_high_beams[h].constant         = 1.0f;
            bus_high_beams[h].linear           = 0.022f; // Longo alcance
            bus_high_beams[h].quadratic        = 0.0025f;
            bus_high_beams[h].inner_cutoff_cos = 0.885f; // ~27.7 graus (cone amplo e cheio)
            bus_high_beams[h].outer_cutoff_cos = 0.700f; // ~45.5 graus
        }
    }
}

void Lighting::UpdateBusRearLights(
    const glm::mat4& bus_model_matrix,
    float            bus_yaw,
    bool             tail_on,
    bool             brake_on,
    bool             reverse_on,
    bool             left_blinker_lit,
    bool             right_blinker_lit
)
{
    bus_rear_lights_active = (tail_on || brake_on || reverse_on);
    if (bus_rear_lights_active)
    {
        glm::vec4 rear_dir = Matrix_Rotate_Y(bus_yaw) * glm::vec4(0.0f, -0.22f, 1.0f, 0.0f);
        rear_dir = rear_dir / norm(rear_dir);

        glm::vec3 col(0.0f);
        float intensity = 0.0f;
        float linear_att = 0.14f;
        float quad_att   = 0.045f;

        if (brake_on && reverse_on)
        {
            col        = glm::vec3(1.0f, 0.18f, 0.12f);
            intensity  = 0.22f;
            linear_att = 0.20f;
            quad_att   = 0.070f;
        }
        else if (brake_on)
        {
            col        = glm::vec3(1.0f, 0.008f, 0.003f);
            intensity  = 0.20f;
            linear_att = 0.20f;
            quad_att   = 0.070f;
        }
        else if (reverse_on)
        {
            col        = glm::vec3(1.0f, 0.97f, 0.92f);
            intensity  = 0.10f;
            linear_att = 0.25f;
            quad_att   = 0.095f;
        }
        else
        {
            col        = glm::vec3(1.0f, 0.008f, 0.003f);
            intensity  = 0.065f;
            linear_att = 0.26f;
            quad_att   = 0.100f;
        }

        const glm::vec4 local_pos[2] = {
            (reverse_on && !brake_on) ? glm::vec4(-1.00f, 1.10f, 3.53f, 1.0f) : glm::vec4(-1.09f, 1.43f, 3.55f, 1.0f),
            (reverse_on && !brake_on) ? glm::vec4( 1.00f, 1.10f, 3.53f, 1.0f) : glm::vec4( 1.09f, 1.43f, 3.55f, 1.0f)
        };
        for (int i = 0; i < 2; ++i)
        {
            glm::vec4 wpos = bus_model_matrix * local_pos[i];
            bus_rear_lights[i].position         = glm::vec3(wpos.x, wpos.y, wpos.z);
            bus_rear_lights[i].direction        = glm::vec3(rear_dir.x, rear_dir.y, rear_dir.z);
            bus_rear_lights[i].color            = col;
            bus_rear_lights[i].intensity        = intensity;
            bus_rear_lights[i].constant         = 1.0f;
            bus_rear_lights[i].linear           = linear_att;
            bus_rear_lights[i].quadratic        = quad_att;
            bus_rear_lights[i].inner_cutoff_cos = 0.20f;
            bus_rear_lights[i].outer_cutoff_cos = -0.35f;
        }
    }

    bus_blinker_light_count = 0;
    auto add_blinker_light = [&](const glm::vec4& local_pos, const glm::vec4& local_dir)
    {
        if (bus_blinker_light_count >= 4)
            return;
        glm::vec4 wpos = bus_model_matrix * local_pos;
        glm::vec4 wdir = Matrix_Rotate_Y(bus_yaw) * local_dir;
        wdir = wdir / norm(wdir);

        PointLight& pl = bus_blinker_lights[bus_blinker_light_count++];
        pl.position         = glm::vec3(wpos.x, wpos.y, wpos.z);
        pl.direction        = glm::vec3(wdir.x, wdir.y, wdir.z);
        pl.color            = glm::vec3(1.0f, 0.14f, 0.002f);
        pl.intensity        = 0.24f;
        pl.constant         = 1.0f;
        pl.linear           = 0.20f;
        pl.quadratic        = 0.075f;
        pl.inner_cutoff_cos = 0.15f;
        pl.outer_cutoff_cos = -0.45f;
    };

    if (left_blinker_lit)
    {
        add_blinker_light(glm::vec4(-1.11f, 1.16f, -8.22f, 1.0f), glm::vec4(-0.65f, -0.20f, -0.73f, 0.0f));
        add_blinker_light(glm::vec4(-1.08f, 1.24f,  3.48f, 1.0f), glm::vec4(-0.65f, -0.20f,  0.73f, 0.0f));
    }
    if (right_blinker_lit)
    {
        add_blinker_light(glm::vec4( 1.11f, 1.16f, -8.22f, 1.0f), glm::vec4( 0.65f, -0.20f, -0.73f, 0.0f));
        add_blinker_light(glm::vec4( 1.08f, 1.24f,  3.48f, 1.0f), glm::vec4( 0.65f, -0.20f,  0.73f, 0.0f));
    }
}

// ----------------------------------------------------------------------------
// AddStreetLamp()
// Posiciona um poste (lightpole.obj) com a base tocando ground_position,
// armazena sua matriz Model para renderização e cria automaticamente o ponto
// de luz direcionado para baixo na posição exata da lâmpada superior.
// ----------------------------------------------------------------------------
void Lighting::AddStreetLamp(glm::vec3 ground_position, float rotation_y, float scale, int id)
{
    // Ajusta automaticamente a cota Y para tocar o relevo do terreno em (X, Z)
    ground_position.y = GetTerrainHeight(ground_position.x, ground_position.z);

    // No modelo lightpole.obj, a base inferior fica em y = -1.682417 no espaço local.
    // Compensamos esse deslocamento para que a base toque exatamente ground_position.y.
    float base_offset_y = 1.682417f * scale;

    glm::mat4 model_pole = Matrix_Translate(ground_position.x, ground_position.y + base_offset_y, ground_position.z)
                         * Matrix_Rotate_Y(rotation_y)
                         * Matrix_Scale(scale, scale, scale);

    const float kRadToDeg = 180.0f / 3.14159265358979323846f;
    float rot_deg = std::fmod(rotation_y * kRadToDeg, 360.0f);
    if (rot_deg < 0.0f) rot_deg += 360.0f;

    int pole_id = (id >= 0) ? id : (static_cast<int>(light_poles.size()) + 1);
    LightPoleInstance inst;
    inst.id              = pole_id;
    inst.ground_position = ground_position;
    inst.rotation_y_deg  = rot_deg;
    inst.scale           = scale;
    inst.model_matrix    = model_pole;
    light_poles.push_back(inst);

    // Coordenada local da lâmpada superior (light_Cube.001) no arquivo lightpole.obj
    glm::vec4 lamp_world_pos = model_pole * glm::vec4(0.03f, 11.90f, 3.71f, 1.0f);

    PointLight lamp;
    lamp.position         = glm::vec3(lamp_world_pos.x, lamp_world_pos.y, lamp_world_pos.z);
    lamp.direction        = glm::vec3(0.0f, -1.0f, 0.0f); // Aponta para baixo (zero luz para cima)
    lamp.color            = glm::vec3(1.0f, 1.0f, 1.0f);  // Multiplicador neutro (ajustável em tempo real no shader)
    lamp.intensity        = 1.0f;                         // Multiplicador neutro (ajustável em tempo real no shader)
    lamp.constant         = 1.0f;
    lamp.linear           = 0.07f;
    lamp.quadratic        = 0.017f;
    lamp.inner_cutoff_cos = 0.45f;
    lamp.outer_cutoff_cos = 0.05f;

    point_lights.push_back(lamp);
}

bool Lighting::LoadStreetLampsFromFile(const char* filename)
{
    if (filename)
        street_lamps_file_path = filename;

    std::ifstream file(filename);
    if (!file.is_open())
    {
        fprintf(stderr, "WARNING: Could not open street lamps file: %s\n", filename);
        return false;
    }

    const float kDegToRad = 3.14159265358979323846f / 180.0f;
    std::string line;
    int count = 0;

    while (std::getline(file, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        std::istringstream iss(line);
        int id = 0;
        float wx = 0.0f, wz = 0.0f, rot_deg = 0.0f, scale = 0.5f;
        if (!(iss >> id >> wx >> wz >> rot_deg >> scale))
            continue;
        AddStreetLamp(glm::vec3(wx, 0.0f, wz), rot_deg * kDegToRad, scale, id);
        count++;
    }

    printf("Loaded %d street lamps from %s.\n", count, filename);
    return count > 0;
}

bool Lighting::ReloadStreetLampsFromFile()
{
    if (street_lamps_file_path.empty())
        return false;

    light_poles.clear();
    point_lights.clear();
    selected_pole_index = -1;
    return LoadStreetLampsFromFile(street_lamps_file_path.c_str());
}

void Lighting::RebuildStreetLamp(size_t index)
{
    if (index >= light_poles.size())
        return;

    const float kDegToRad = 3.14159265358979323846f / 180.0f;
    LightPoleInstance& pole = light_poles[index];
    pole.ground_position.y = GetTerrainHeight(pole.ground_position.x, pole.ground_position.z);

    float base_offset_y = 1.682417f * pole.scale;
    pole.model_matrix = Matrix_Translate(pole.ground_position.x, pole.ground_position.y + base_offset_y, pole.ground_position.z)
                      * Matrix_Rotate_Y(pole.rotation_y_deg * kDegToRad)
                      * Matrix_Scale(pole.scale, pole.scale, pole.scale);

    if (index < point_lights.size())
    {
        glm::vec4 lamp_world_pos = pole.model_matrix * glm::vec4(0.03f, 11.90f, 3.71f, 1.0f);
        point_lights[index].position = glm::vec3(lamp_world_pos.x, lamp_world_pos.y, lamp_world_pos.z);
    }
}

bool Lighting::DeleteStreetLamp(size_t index)
{
    if (index >= light_poles.size())
        return false;

    light_poles.erase(light_poles.begin() + index);
    if (index < point_lights.size())
        point_lights.erase(point_lights.begin() + index);

    if (selected_pole_index == static_cast<int>(index))
        selected_pole_index = -1;
    else if (selected_pole_index > static_cast<int>(index))
        selected_pole_index -= 1;

    return true;
}

bool Lighting::SaveStreetLampsToFile(const char* filename) const
{
    const char* target = (filename && filename[0] != '\0') ? filename : street_lamps_file_path.c_str();
    if (!target || target[0] == '\0')
        return false;

    std::ofstream file(target, std::ios::trunc);
    if (!file.is_open())
        return false;

    file << "# " << light_poles.size() << " light poles: id world_x world_z rotation_y_deg scale\n";
    for (size_t i = 0; i < light_poles.size(); ++i)
    {
        const LightPoleInstance& p = light_poles[i];
        float rot = std::fmod(p.rotation_y_deg, 360.0f);
        if (rot < 0.0f) rot += 360.0f;
        char buf[160];
        std::snprintf(buf, sizeof(buf), "%d %.2f %.2f %.2f %.2f\n",
                      p.id, p.ground_position.x, p.ground_position.z, rot, p.scale);
        file << buf;
    }
    return true;
}

void Lighting::RestoreStreetLamps(const std::vector<LightPoleInstance>& snapshot)
{
    light_poles.clear();
    point_lights.clear();
    selected_pole_index = -1;
    const float kDegToRad = 3.14159265358979323846f / 180.0f;
    for (size_t i = 0; i < snapshot.size(); ++i)
    {
        AddStreetLamp(snapshot[i].ground_position, snapshot[i].rotation_y_deg * kDegToRad, snapshot[i].scale, snapshot[i].id);
    }
}

// ----------------------------------------------------------------------------
// DrawLightPoles()
// Renderiza a estrutura metálica (pole_Cube) e o bulbo luminoso (light_Cube.001)
// dos postes dentro do raio max_dist (<= 0 desativa culling).
// ----------------------------------------------------------------------------
void Lighting::DrawLightPoles(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cull_pos, float max_dist) const
{
    if (light_poles.empty())
        return;

    const glm::mat4 vp = projection * view;
    const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);
    glm::vec4 planes[6] = {
        row3 + row0,
        row3 - row0,
        row3 + row1,
        row3 - row1,
        row3 + row2,
        row3 - row2
    };
    for (int p = 0; p < 6; ++p)
    {
        const float len = std::sqrt(planes[p].x * planes[p].x + planes[p].y * planes[p].y + planes[p].z * planes[p].z);
        if (len > 1e-6f)
            planes[p] /= len;
    }

    const float max_dist2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 0.0f;

    for (size_t i = 0; i < light_poles.size(); ++i)
    {
        if (max_dist > 0.0f)
        {
            float dx = light_poles[i].ground_position.x - cull_pos.x;
            float dz = light_poles[i].ground_position.z - cull_pos.z;
            if (dx * dx + dz * dz > max_dist2)
                continue;
        }

        const float sph_r = 7.5f * light_poles[i].scale + 1.5f;
        const glm::vec3 sph_c(
            light_poles[i].ground_position.x,
            light_poles[i].ground_position.y + 5.5f * light_poles[i].scale,
            light_poles[i].ground_position.z
        );
        bool visible = true;
        for (int p = 0; p < 6; ++p)
        {
            if (planes[p].x * sph_c.x + planes[p].y * sph_c.y + planes[p].z * sph_c.z + planes[p].w < -sph_r)
            {
                visible = false;
                break;
            }
        }
        if (!visible)
            continue;

        glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(light_poles[i].model_matrix));

        const bool is_sel = (static_cast<int>(i) == selected_pole_index);
        if (is_sel && g_prop_tint_uniform >= 0)
            glUniform3f(g_prop_tint_uniform, 1.35f, 0.92f, 0.28f);

        glUniform1i(g_object_id_uniform, LIGHTPOLE);
        DrawVirtualObject("pole_Cube");

        if (is_sel && g_prop_tint_uniform >= 0)
            glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);

        glUniform1i(g_object_id_uniform, LIGHTBULB);
        DrawVirtualObject("light_Cube.001");
    }
}

void Lighting::DrawLightPoleIDs(
    GLFWwindow*      window,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& focus_pos,
    float            max_dist
) const
{
    const float max_dist2 = (max_dist > 0.0f) ? (max_dist * max_dist) : 0.0f;
    const float char_w    = TextRendering_CharWidth(window);

    for (size_t i = 0; i < light_poles.size(); ++i)
    {
        const LightPoleInstance& pole = light_poles[i];
        if (max_dist > 0.0f)
        {
            float dx = pole.ground_position.x - focus_pos.x;
            float dz = pole.ground_position.z - focus_pos.z;
            if (dx * dx + dz * dz > max_dist2)
                continue;
        }

        glm::vec4 world_p(pole.ground_position.x, pole.ground_position.y + 7.6f, pole.ground_position.z, 1.0f);
        glm::vec4 clip = projection * view * world_p;
        if (clip.w <= 0.5f)
            continue;

        float ndc_x = clip.x / clip.w;
        float ndc_y = clip.y / clip.w;
        if (std::fabs(ndc_x) > 0.96f || std::fabs(ndc_y) > 0.96f)
            continue;

        std::string label = (static_cast<int>(i) == selected_pole_index)
            ? ("[*#" + std::to_string(pole.id) + " poste*]")
            : ("#" + std::to_string(pole.id));
        float scale = 1.1f;
        float x = ndc_x - 0.5f * static_cast<float>(label.size()) * char_w * scale;
        TextRendering_PrintString(window, label, x, ndc_y, scale);
    }
}

void Lighting::InitGlareResources()
{
    if (glare_gl_initialized)
        return;
    glare_gl_initialized = true;

    const char* vs_src = R"glsl(
        #version 330 core
        layout (location = 0) in vec2 aPos;
        layout (location = 1) in vec2 aUv;
        out vec2 v_uv;
        void main()
        {
            v_uv = aUv;
            gl_Position = vec4(aPos, 0.0, 1.0);
        }
    )glsl";

    const char* fs_src = R"glsl(
        #version 330 core
        in vec2 v_uv;
        uniform vec3  u_color;
        uniform float u_strength;
        uniform float u_starburst;
        uniform float u_streak;
        uniform int   u_mode;
        out vec4 FragColor;
        void main()
        {
            if (u_mode == 0)
            {
                float r = length(v_uv);
                if (r > 1.0)
                    discard;
                float edge = 1.0 - smoothstep(0.80, 1.0, r);
                float core = exp(-r * 7.5) * 0.65 + exp(-r * 3.2) * 0.22;
                float ang  = atan(v_uv.y, v_uv.x);
                float rays = pow(abs(cos(ang * 3.0)), 22.0) * exp(-r * 4.2) * 0.14 * u_starburst;
                float streak = exp(-abs(v_uv.y) * 34.0) * exp(-abs(v_uv.x) * 3.2) * 0.22 * u_streak;
                float total = (core + rays + streak) * edge * u_strength;
                vec3 col = mix(u_color, vec3(1.0), exp(-r * 9.0) * 0.50);
                FragColor = vec4(col * total, 1.0);
            }
            else if (u_mode == 1)
            {
                float r = length(v_uv);
                if (r > 1.0)
                    discard;
                float disc = exp(-r * 2.8) * 0.06;
                float ring = smoothstep(0.68, 0.88, r) * (1.0 - smoothstep(0.88, 1.0, r)) * 0.08;
                FragColor = vec4(u_color * ((disc + ring) * u_strength), 1.0);
            }
            else
            {
                float r = length(v_uv);
                float vig = 1.0 - 0.35 * clamp(r * 0.707, 0.0, 1.0);
                FragColor = vec4(u_color * (u_strength * vig), 1.0);
            }
        }
    )glsl";

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, NULL);
        glCompileShader(s);
        return s;
    };
    GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
    GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
    glare_program_id = glCreateProgram();
    glAttachShader(glare_program_id, vs);
    glAttachShader(glare_program_id, fs);
    glLinkProgram(glare_program_id);
    glDeleteShader(vs);
    glDeleteShader(fs);

    glare_loc_col  = glGetUniformLocation(glare_program_id, "u_color");
    glare_loc_str  = glGetUniformLocation(glare_program_id, "u_strength");
    glare_loc_star = glGetUniformLocation(glare_program_id, "u_starburst");
    glare_loc_strk = glGetUniformLocation(glare_program_id, "u_streak");
    glare_loc_mode = glGetUniformLocation(glare_program_id, "u_mode");

    glGenVertexArrays(1, &glare_vao);
    glGenBuffers(1, &glare_vbo);
    glBindVertexArray(glare_vao);
    glBindBuffer(GL_ARRAY_BUFFER, glare_vbo);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void Lighting::DrawCameraLightGlare(
    GLFWwindow*      window,
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& cam_pos
)
{
    if (!window)
        return;

    int win_w = 0, win_h = 0;
    glfwGetWindowSize(window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0)
        return;

    struct GlareSource
    {
        glm::vec3 pos;
        glm::vec3 dir;
        glm::vec3 color;
        float     strength;
        float     beam_cos_min;
        float     starburst;
        float     streak;
        bool      causes_veil;
    };

    std::vector<GlareSource> sources;
    sources.reserve(16);

    if (bus_headlights_active)
    {
        for (int h = 0; h < 2; ++h)
        {
            const PointLight& pl = bus_headlights[h];
            const bool is_drl = (pl.intensity < 0.5f);
            sources.push_back({
                pl.position, pl.direction, pl.color,
                is_drl ? 0.20f : 0.50f,
                0.25f, 0.65f, 0.55f, true
            });
        }
    }

    if (bus_high_beams_active)
    {
        for (int h = 0; h < 2; ++h)
        {
            const PointLight& pl = bus_high_beams[h];
            sources.push_back({
                pl.position, pl.direction, pl.color,
                0.78f, 0.20f, 0.85f, 0.80f, true
            });
        }
    }

    if (bus_rear_lights_active)
    {
        for (int r = 0; r < 2; ++r)
        {
            const PointLight& pl = bus_rear_lights[r];
            if (pl.intensity < 0.15f)
                continue;
            const bool is_rev = (pl.color.g > 0.5f);
            sources.push_back({
                pl.position, pl.direction, pl.color,
                is_rev ? 0.15f : 0.26f,
                0.05f, 0.35f, 0.25f, false
            });
        }
    }

    for (int b = 0; b < bus_blinker_light_count; ++b)
    {
        const PointLight& pl = bus_blinker_lights[b];
        sources.push_back({
            pl.position, pl.direction, pl.color,
            0.20f, -0.10f, 0.30f, 0.20f, false
        });
    }

    const float lamp_factor = GetStreetLampFactor();
    if (lamp_factor > 0.05f)
    {
        struct LampDist { size_t idx; float d2; };
        std::vector<LampDist> near_lamps;
        const float kMaxLampDist2 = 55.0f * 55.0f;
        for (size_t i = 0; i < point_lights.size(); ++i)
        {
            const glm::vec3 d = point_lights[i].position - cam_pos;
            const float d2 = d.x * d.x + d.y * d.y + d.z * d.z;
            if (d2 <= kMaxLampDist2)
                near_lamps.push_back({ i, d2 });
        }
        size_t take = std::min<size_t>(6, near_lamps.size());
        if (take > 0)
        {
            std::partial_sort(near_lamps.begin(), near_lamps.begin() + take, near_lamps.end(),
                              [](const LampDist& a, const LampDist& b) { return a.d2 < b.d2; });
            for (size_t k = 0; k < take; ++k)
            {
                const PointLight& pl = point_lights[near_lamps[k].idx];
                sources.push_back({
                    pl.position, pl.direction, glm::vec3(1.0f, 0.84f, 0.52f),
                    0.22f * lamp_factor, -0.15f, 0.35f, 0.15f, false
                });
            }
        }
    }

    if (sources.empty())
        return;

    InitGlareResources();
    if (glare_program_id == 0)
        return;

    auto smoothstep_f = [](float e0, float e1, float x) -> float {
        float t = std::max(0.0f, std::min(1.0f, (x - e0) / (e1 - e0)));
        return t * t * (3.0f - 2.0f * t);
    };

    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    glUseProgram(glare_program_id);
    GLint loc_col   = glare_loc_col;
    GLint loc_str   = glare_loc_str;
    GLint loc_star  = glare_loc_star;
    GLint loc_strk  = glare_loc_strk;
    GLint loc_mode  = glare_loc_mode;

    auto draw_quad = [&](float ndc_x, float ndc_y, float rad_x_px, float rad_y_px)
    {
        const float rx = (2.0f * rad_x_px) / static_cast<float>(win_w);
        const float ry = (2.0f * rad_y_px) / static_cast<float>(win_h);
        const float x0 = ndc_x - rx, x1 = ndc_x + rx;
        const float y0 = ndc_y - ry, y1 = ndc_y + ry;
        const float quad[24] = {
            x0, y1, -1.0f,  1.0f,
            x0, y0, -1.0f, -1.0f,
            x1, y0,  1.0f, -1.0f,
            x0, y1, -1.0f,  1.0f,
            x1, y0,  1.0f, -1.0f,
            x1, y1,  1.0f,  1.0f
        };
        glBindBuffer(GL_ARRAY_BUFFER, glare_vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), quad);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(glare_vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
    };

    glm::vec3 total_veil(0.0f);

    for (size_t i = 0; i < sources.size(); ++i)
    {
        const GlareSource& src = sources[i];
        const glm::vec3 to_cam = cam_pos - src.pos;
        const float dist = std::sqrt(to_cam.x * to_cam.x + to_cam.y * to_cam.y + to_cam.z * to_cam.z);
        if (dist < 0.25f)
            continue;

        const float dlen = std::sqrt(src.dir.x * src.dir.x + src.dir.y * src.dir.y + src.dir.z * src.dir.z);
        if (dlen < 1e-5f)
            continue;

        const float beam_align = (to_cam.x * src.dir.x + to_cam.y * src.dir.y + to_cam.z * src.dir.z) / (dist * dlen);
        const float in_beam = smoothstep_f(src.beam_cos_min, 0.95f, beam_align);
        if (in_beam <= 0.005f)
            continue;

        const glm::vec4 clip = projection * view * glm::vec4(src.pos, 1.0f);
        if (clip.w <= 0.15f)
            continue;

        const float ndc_x = clip.x / clip.w;
        const float ndc_y = clip.y / clip.w;
        const float max_ndc = std::max(std::fabs(ndc_x), std::fabs(ndc_y));
        if (max_ndc > 1.35f)
            continue;

        const float edge_fade = 1.0f - smoothstep_f(0.95f, 1.35f, max_ndc);
        const float dist_att  = 1.0f / (1.0f + 0.022f * dist + 0.0014f * dist * dist);
        const float s = src.strength * in_beam * edge_fade * dist_att;
        if (s <= 0.01f)
            continue;

        const float base_rad = std::max(24.0f, std::min(220.0f, (110.0f + 70.0f * src.strength) / (0.45f + 0.10f * dist)));

        if (loc_col >= 0)  glUniform3fv(loc_col, 1, glm::value_ptr(src.color));
        if (loc_str >= 0)  glUniform1f(loc_str, std::min(0.85f, s));
        if (loc_star >= 0) glUniform1f(loc_star, src.starburst);
        if (loc_strk >= 0) glUniform1f(loc_strk, src.streak);
        if (loc_mode >= 0) glUniform1i(loc_mode, 0);
        draw_quad(ndc_x, ndc_y, base_rad * 1.20f, base_rad);

        if (src.causes_veil && s > 0.15f)
        {
            if (loc_mode >= 0) glUniform1i(loc_mode, 1);
            if (loc_str >= 0)  glUniform1f(loc_str, std::min(0.40f, s * 0.30f));
            draw_quad(-0.45f * ndc_x, -0.45f * ndc_y, 44.0f, 44.0f);
            if (loc_str >= 0)  glUniform1f(loc_str, std::min(0.32f, s * 0.22f));
            draw_quad(0.35f * ndc_x, 0.35f * ndc_y, 28.0f, 28.0f);

            total_veil += src.color * (s * 0.09f);
        }
    }

    const float veil_mag = std::max(total_veil.r, std::max(total_veil.g, total_veil.b));
    if (veil_mag > 0.004f)
    {
        const float clamped_mag = std::min(0.16f, veil_mag);
        const glm::vec3 veil_col = total_veil * (clamped_mag / veil_mag);
        if (loc_col >= 0)  glUniform3fv(loc_col, 1, glm::value_ptr(veil_col));
        if (loc_str >= 0)  glUniform1f(loc_str, 1.0f);
        if (loc_mode >= 0) glUniform1i(loc_mode, 2);

        const float full_quad[24] = {
            -1.0f,  1.0f, -1.0f,  1.0f,
            -1.0f, -1.0f, -1.0f, -1.0f,
             1.0f, -1.0f,  1.0f, -1.0f,
            -1.0f,  1.0f, -1.0f,  1.0f,
             1.0f, -1.0f,  1.0f, -1.0f,
             1.0f,  1.0f,  1.0f,  1.0f
        };
        glBindBuffer(GL_ARRAY_BUFFER, glare_vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(full_quad), full_quad);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glBindVertexArray(glare_vao);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
    }

    glUseProgram(0);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
}

// ============================================================================
// Sol no Céu, God Rays Volumétricos e Lens Flare Solar
// ============================================================================

namespace
{
const GLuint kSunDepthTexUnit = 27;
const GLuint kSunOccTexUnit   = 28;
}

void Lighting::DestroySunFramebuffers()
{
    if (sun_depth_tex != 0) { glDeleteTextures(1, &sun_depth_tex);     sun_depth_tex = 0; }
    if (sun_depth_fbo != 0) { glDeleteFramebuffers(1, &sun_depth_fbo); sun_depth_fbo = 0; }
    if (sun_occ_tex != 0)   { glDeleteTextures(1, &sun_occ_tex);       sun_occ_tex   = 0; }
    if (sun_occ_fbo != 0)   { glDeleteFramebuffers(1, &sun_occ_fbo);   sun_occ_fbo   = 0; }
}

void Lighting::RebuildSunFramebuffers(int fb_width, int fb_height)
{
    DestroySunFramebuffers();
    if (fb_width <= 0 || fb_height <= 0)
        return;

    sun_fb_w  = fb_width;
    sun_fb_h  = fb_height;
    sun_occ_w = std::max(64, fb_width / 4);
    sun_occ_h = std::max(64, fb_height / 4);

    // Depth FBO em resolução nativa para capturar oclusão do framebuffer principal
    glGenFramebuffers(1, &sun_depth_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, sun_depth_fbo);
    glGenTextures(1, &sun_depth_tex);
    glActiveTexture(GL_TEXTURE0 + kSunDepthTexUnit);
    glBindSampler(kSunDepthTexUnit, 0);
    glBindTexture(GL_TEXTURE_2D, sun_depth_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, sun_fb_w, sun_fb_h, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, sun_depth_tex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    // FBO de oclusão em 1/4 de resolução para God Rays
    glGenFramebuffers(1, &sun_occ_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, sun_occ_fbo);
    glGenTextures(1, &sun_occ_tex);
    glActiveTexture(GL_TEXTURE0 + kSunOccTexUnit);
    glBindSampler(kSunOccTexUnit, 0);
    glBindTexture(GL_TEXTURE_2D, sun_occ_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sun_occ_w, sun_occ_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, sun_occ_tex, 0);

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Lighting::Resize(int fb_width, int fb_height)
{
    if (fb_width <= 0 || fb_height <= 0)
        return;
    if (fb_width == sun_fb_w && fb_height == sun_fb_h && sun_depth_fbo != 0)
        return;
    RebuildSunFramebuffers(fb_width, fb_height);
}

void Lighting::WarmupGpu(int fb_width, int fb_height)
{
    InitGlareResources();
    InitSunResources();
    Resize(fb_width, fb_height);
}

void Lighting::Destroy()
{
    DestroySunFramebuffers();
    if (sun_vbo != 0) { glDeleteBuffers(1, &sun_vbo); sun_vbo = 0; }
    if (sun_vao != 0) { glDeleteVertexArrays(1, &sun_vao); sun_vao = 0; }
    if (sun_disc_program_id != 0) { glDeleteProgram(sun_disc_program_id); sun_disc_program_id = 0; }
    if (sun_occ_program_id != 0)  { glDeleteProgram(sun_occ_program_id);  sun_occ_program_id  = 0; }
    if (sun_post_program_id != 0) { glDeleteProgram(sun_post_program_id); sun_post_program_id = 0; }
    sun_gl_initialized = false;
}

void Lighting::InitSunResources()
{
    if (sun_gl_initialized)
        return;
    sun_gl_initialized = true;

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, NULL);
        glCompileShader(s);
        GLint ok = GL_FALSE;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok)
        {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), NULL, log);
            fprintf(stderr, "Sun shader error: %s\n", log);
        }
        return s;
    };

    auto link_prog = [&](const char* vs_src, const char* fs_src) -> GLuint {
        GLuint vs = compile(GL_VERTEX_SHADER, vs_src);
        GLuint fs = compile(GL_FRAGMENT_SHADER, fs_src);
        GLuint p  = glCreateProgram();
        glAttachShader(p, vs);
        glAttachShader(p, fs);
        glLinkProgram(p);
        glDeleteShader(vs);
        glDeleteShader(fs);
        return p;
    };

    const char* vs_sky_disc = R"glsl(
        #version 330 core
        layout (location = 0) in vec2 aPos;
        layout (location = 1) in vec2 aUv;
        out vec2 v_uv;
        void main()
        {
            v_uv = aUv;
            gl_Position = vec4(aPos, 1.0, 1.0);
        }
    )glsl";

    const char* fs_sky_disc = R"glsl(
        #version 330 core
        in vec2 v_uv;
        uniform vec3  u_sun_color;
        uniform float u_strength;
        out vec4 FragColor;
        void main()
        {
            float r = length(v_uv);
            if (r > 1.0)
                discard;
            float disc   = smoothstep(0.14, 0.085, r);
            float corona = exp(-r * 8.5) * 0.85 + exp(-r * 2.8) * 0.22;
            vec3  col    = mix(u_sun_color, vec3(1.0, 0.99, 0.95), disc * 0.85 + exp(-r * 10.0) * 0.45);
            float lum    = (disc * 2.4 + corona) * u_strength;
            FragColor    = vec4(col * lum, 1.0);
        }
    )glsl";

    const char* vs_quad = R"glsl(
        #version 330 core
        layout (location = 0) in vec2 aPos;
        layout (location = 1) in vec2 aUv;
        out vec2 v_uv;
        void main()
        {
            v_uv = aUv;
            gl_Position = vec4(aPos, 0.0, 1.0);
        }
    )glsl";

    const char* fs_occ = R"glsl(
        #version 330 core
        in vec2 v_uv;
        uniform sampler2D u_depth_tex;
        uniform vec2  u_sun_uv;
        uniform float u_aspect;
        uniform float u_strength;
        out vec4 FragColor;
        void main()
        {
            float d   = texture(u_depth_tex, v_uv).r;
            float sky = step(0.99985, d);
            vec2  dv  = v_uv - u_sun_uv;
            dv.x     *= u_aspect;
            float r   = length(dv);
            float sun_mask = smoothstep(0.32, 0.03, r) * 0.70 + smoothstep(0.055, 0.015, r) * 0.90;
            FragColor = vec4(vec3(sky * sun_mask * u_strength), 1.0);
        }
    )glsl";

    const char* fs_post = R"glsl(
        #version 330 core
        in vec2 v_uv;
        uniform sampler2D u_occ_tex;
        uniform vec2  u_sun_uv;
        uniform float u_aspect;
        uniform vec3  u_sun_color;
        uniform float u_strength;
        out vec4 FragColor;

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
    )glsl";

    sun_disc_program_id = link_prog(vs_sky_disc, fs_sky_disc);
    sun_occ_program_id  = link_prog(vs_quad, fs_occ);
    sun_post_program_id = link_prog(vs_quad, fs_post);

    glGenVertexArrays(1, &sun_vao);
    glGenBuffers(1, &sun_vbo);
    glBindVertexArray(sun_vao);
    glBindBuffer(GL_ARRAY_BUFFER, sun_vbo);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

bool Lighting::ProjectSunToScreen(
    const glm::mat4& view,
    const glm::mat4& projection,
    float&           out_ndc_x,
    float&           out_ndc_y
) const
{
    glm::vec4 sun_dir = GetSunDirection();
    if (sun_dir.y < -0.06f)
        return false;

    // Projeta a direção do Sol no infinito usando apenas a rotação da matriz View
    glm::mat4 view_rot = view;
    view_rot[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

    const glm::vec4 clip = projection * (view_rot * glm::vec4(sun_dir.x * 100.0f, sun_dir.y * 100.0f, sun_dir.z * 100.0f, 1.0f));
    if (clip.w <= 0.01f)
        return false;

    out_ndc_x = clip.x / clip.w;
    out_ndc_y = clip.y / clip.w;
    return true;
}

void Lighting::DrawSunSkyDisc(const glm::mat4& view, const glm::mat4& projection)
{
    float ndc_x = 0.0f, ndc_y = 0.0f;
    if (!ProjectSunToScreen(view, projection, ndc_x, ndc_y))
        return;

    if (std::max(std::fabs(ndc_x), std::fabs(ndc_y)) > 1.55f)
        return;

    InitSunResources();
    if (sun_disc_program_id == 0)
        return;

    const glm::vec4 sun_dir = GetSunDirection();
    const float h_t = std::max(0.0f, std::min(1.0f, (sun_dir.y + 0.04f) / 0.14f));
    const float strength = h_t * h_t * (3.0f - 2.0f * h_t);
    if (strength <= 0.005f)
        return;

    const float warm_t = std::max(0.0f, std::min(1.0f, sun_dir.y / 0.35f));
    const glm::vec3 sun_col = LerpColor(glm::vec3(1.00f, 0.45f, 0.14f), glm::vec3(1.00f, 0.97f, 0.88f), warm_t);

    // Ajusta largura/altura do quad pelo aspect ratio da projeção (projection[0][0] / projection[1][1])
    const float proj_aspect = (std::fabs(projection[0][0]) > 1e-5f)
        ? std::fabs(projection[1][1] / projection[0][0])
        : (16.0f / 9.0f);
    const float ry = 0.36f;
    const float rx = ry / std::max(0.5f, proj_aspect);

    const float x0 = ndc_x - rx, x1 = ndc_x + rx;
    const float y0 = ndc_y - ry, y1 = ndc_y + ry;
    const float quad[24] = {
        x0, y1, -1.0f,  1.0f,
        x0, y0, -1.0f, -1.0f,
        x1, y0,  1.0f, -1.0f,
        x0, y1, -1.0f,  1.0f,
        x1, y0,  1.0f, -1.0f,
        x1, y1,  1.0f,  1.0f
    };

    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    glUseProgram(sun_disc_program_id);
    glUniform3fv(glGetUniformLocation(sun_disc_program_id, "u_sun_color"), 1, glm::value_ptr(sun_col));
    glUniform1f(glGetUniformLocation(sun_disc_program_id, "u_strength"), strength);

    glBindBuffer(GL_ARRAY_BUFFER, sun_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), quad);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(sun_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
}

void Lighting::CaptureSunDepth(
    GLuint           src_fbo,
    int              fb_width,
    int              fb_height,
    const glm::mat4& view,
    const glm::mat4& projection
)
{
    sun_depth_captured = false;

    float ndc_x = 0.0f, ndc_y = 0.0f;
    if (!ProjectSunToScreen(view, projection, ndc_x, ndc_y))
        return;
    if (std::max(std::fabs(ndc_x), std::fabs(ndc_y)) > 1.65f)
        return;

    InitSunResources();
    Resize(fb_width, fb_height);
    if (sun_depth_fbo == 0 || sun_fb_w <= 0 || sun_fb_h <= 0)
        return;

    const int copy_w = std::min(fb_width, sun_fb_w);
    const int copy_h = std::min(fb_height, sun_fb_h);

    glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, sun_depth_fbo);
    glBlitFramebuffer(0, 0, copy_w, copy_h, 0, 0, copy_w, copy_h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    while (glGetError() != GL_NO_ERROR) {}

    glBindFramebuffer(GL_FRAMEBUFFER, src_fbo);
    sun_depth_captured = true;
}

void Lighting::DrawSunPostEffects(GLFWwindow* window, const glm::mat4& view, const glm::mat4& projection)
{
    if (!sun_depth_captured || !window || sun_occ_fbo == 0 || sun_occ_program_id == 0 || sun_post_program_id == 0)
        return;

    float ndc_x = 0.0f, ndc_y = 0.0f;
    if (!ProjectSunToScreen(view, projection, ndc_x, ndc_y))
        return;

    const float max_ndc = std::max(std::fabs(ndc_x), std::fabs(ndc_y));
    if (max_ndc > 1.65f)
        return;

    int fb_w = 0, fb_h = 0;
    glfwGetFramebufferSize(window, &fb_w, &fb_h);
    if (fb_w <= 0 || fb_h <= 0)
        return;

    const glm::vec4 sun_dir = GetSunDirection();
    const float h_t = std::max(0.0f, std::min(1.0f, (sun_dir.y + 0.02f) / 0.14f));
    const float edge_t = 1.0f - std::max(0.0f, std::min(1.0f, (max_ndc - 1.05f) / 0.60f));
    const float strength = (h_t * h_t * (3.0f - 2.0f * h_t)) * (edge_t * edge_t * (3.0f - 2.0f * edge_t));
    if (strength <= 0.005f)
        return;

    const float sun_u  = ndc_x * 0.5f + 0.5f;
    const float sun_v  = ndc_y * 0.5f + 0.5f;
    const float aspect = static_cast<float>(fb_w) / static_cast<float>(fb_h);

    const float warm_t = std::max(0.0f, std::min(1.0f, sun_dir.y / 0.35f));
    const glm::vec3 sun_col = LerpColor(glm::vec3(1.00f, 0.52f, 0.22f), glm::vec3(1.00f, 0.96f, 0.86f), warm_t);

    const float full_quad[24] = {
        -1.0f,  1.0f, 0.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 1.0f
    };

    glDisable(GL_CULL_FACE);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);

    glBindBuffer(GL_ARRAY_BUFFER, sun_vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(full_quad), full_quad);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    // 1. Passada de oclusão em 1/4 de resolução
    glBindFramebuffer(GL_FRAMEBUFFER, sun_occ_fbo);
    glViewport(0, 0, sun_occ_w, sun_occ_h);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    glUseProgram(sun_occ_program_id);
    glActiveTexture(GL_TEXTURE0 + kSunDepthTexUnit);
    glBindSampler(kSunDepthTexUnit, 0);
    glBindTexture(GL_TEXTURE_2D, sun_depth_tex);
    glUniform1i(glGetUniformLocation(sun_occ_program_id, "u_depth_tex"), static_cast<GLint>(kSunDepthTexUnit));
    glUniform2f(glGetUniformLocation(sun_occ_program_id, "u_sun_uv"), sun_u, sun_v);
    glUniform1f(glGetUniformLocation(sun_occ_program_id, "u_aspect"), aspect);
    glUniform1f(glGetUniformLocation(sun_occ_program_id, "u_strength"), strength);

    glBindVertexArray(sun_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    // 2. Passada aditiva final (God Rays + Lens Flare solar) sobre o framebuffer 0
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fb_w, fb_h);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE);

    glUseProgram(sun_post_program_id);
    glActiveTexture(GL_TEXTURE0 + kSunOccTexUnit);
    glBindSampler(kSunOccTexUnit, 0);
    glBindTexture(GL_TEXTURE_2D, sun_occ_tex);
    glUniform1i(glGetUniformLocation(sun_post_program_id, "u_occ_tex"), static_cast<GLint>(kSunOccTexUnit));
    glUniform2f(glGetUniformLocation(sun_post_program_id, "u_sun_uv"), sun_u, sun_v);
    glUniform1f(glGetUniformLocation(sun_post_program_id, "u_aspect"), aspect);
    glUniform3fv(glGetUniformLocation(sun_post_program_id, "u_sun_color"), 1, glm::value_ptr(sun_col));
    glUniform1f(glGetUniformLocation(sun_post_program_id, "u_strength"), strength);

    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);

    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_CULL_FACE);
}
