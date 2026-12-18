#include "passengers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>

#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

#include "bus.h"
#include "matrices.h"
#include "props.h"
#include "scene.h"
#include "gfx/render_state.h"

void TextRendering_PrintStringOutlinedCentered(
    GLFWwindow*        window,
    const std::string& str,
    float              ndc_x,
    float              ndc_y,
    float              scale,
    float              outline_px,
    float              alpha
);

PassengerSystem g_Passengers;

namespace
{
const int   kMaxWaitingPerStop  = 12;
const float kAvgPassengersScale = 4.0f * (2.0f / 3.0f);
const float kPi                 = 3.14159265358979323846f;

// Ordem circular das paradas (776 = Colégio Aplicação, 780 = IPH dentro)
const int kRouteOrder[] = { 27, 776, 26, 24, 23, 21, 129, 19, 33, 32, 29, 780, 28 };
const size_t kRouteOrderCount = sizeof(kRouteOrder) / sizeof(kRouteOrder[0]);

GLuint CompileMarkerShader(GLenum type, const char* src)
{
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, NULL);
    glCompileShader(shader);
    GLint ok = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[512];
        glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        std::fprintf(stderr, "Marker shader compile error: %s\n", log);
    }
    return shader;
}

GLuint LinkMarkerProgram(const char* vs_src, const char* fs_src)
{
    GLuint vs = CompileMarkerShader(GL_VERTEX_SHADER, vs_src);
    GLuint fs = CompileMarkerShader(GL_FRAGMENT_SHADER, fs_src);
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint ok = GL_FALSE;
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[512];
        glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        std::fprintf(stderr, "Marker shader link error: %s\n", log);
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}
} // namespace

PassengerSystem::PassengerSystem()
    : next_passenger_id(1)
    , last_update_hour(6.75)
    , initialized(false)
    , active_stop_index(-1)
    , arrivals_locked_stop_id(-1)
    , door_delay_timer(0.0)
    , boarding_active(false)
    , stop_serviced_at_active(false)
    , currently_boarding(false)
    , currently_alighting(false)
    , board_timer(0.0)
    , alight_timer(0.0)
    , stop_requested(false)
    , stop_request_pending(false)
    , stop_request_timer(0.0)
    , next_expected_stop_id(-1)
    , approached_expected_stop(false)
    , min_dist_to_expected_stop(1e9f)
    , missed_stop_timer(0.0)
    , show_nav_arrow(true)
    , anim_time(0.0)
    , gl_initialized(false)
    , cylinder_program_id(0)
    , arrow_program_id(0)
    , cylinder_vao(0)
    , cylinder_vbo(0)
    , cylinder_vert_count(0)
    , ring_vao(0)
    , ring_vbo(0)
    , ring_vert_count(0)
    , arrow_vao(0)
    , arrow_vbo(0)
    , arrow_vert_count(0)
    , rng(static_cast<unsigned int>(std::time(nullptr)))
{
}

void PassengerSystem::ToggleNavArrow()
{
    show_nav_arrow = !show_nav_arrow;
}

double PassengerSystem::RandomRange(double min_val, double max_val)
{
    std::uniform_real_distribution<double> dist(min_val, max_val);
    return dist(rng);
}

double PassengerSystem::SampleStopRequestDelay()
{
    // Distribuição triangular em [3.0, 6.0] com moda em 3.0 -> média exata (3 + 3 + 6) / 3 = 4.0 s
    double u = RandomRange(0.0, 1.0);
    return 3.0 + 3.0 * (1.0 - std::sqrt(1.0 - u));
}

int PassengerSystem::GetNextActiveRouteStopId(int current_parada_id) const
{
    int cur_pos = -1;
    for (size_t i = 0; i < kRouteOrderCount; ++i)
    {
        if (kRouteOrder[i] == current_parada_id)
        {
            cur_pos = static_cast<int>(i);
            break;
        }
    }
    if (cur_pos < 0)
        return -1;

    for (size_t step = 1; step <= kRouteOrderCount; ++step)
    {
        size_t idx = (static_cast<size_t>(cur_pos) + step) % kRouteOrderCount;
        int candidate_id = kRouteOrder[idx];
        if (candidate_id > 0 && FindStopIndexByParadaId(candidate_id) >= 0)
            return candidate_id;
    }
    return -1;
}

int PassengerSystem::GetFirstActiveRouteStopId() const
{
    for (size_t i = 0; i < kRouteOrderCount; ++i)
    {
        if (kRouteOrder[i] > 0 && FindStopIndexByParadaId(kRouteOrder[i]) >= 0)
            return kRouteOrder[i];
    }
    return stops.empty() ? -1 : stops[0].parada_prop_id;
}

bool PassengerSystem::HasOnboardAlightingAt(int parada_id, bool closed_hours) const
{
    if (closed_hours && !onboard_passengers.empty())
        return true;
    if (parada_id <= 0)
        return false;
    for (size_t i = 0; i < onboard_passengers.size(); ++i)
    {
        if (onboard_passengers[i].destination_stop_id == parada_id)
            return true;
    }
    return false;
}

bool PassengerSystem::DoesStopNeedService(int parada_id, bool closed_hours) const
{
    if (HasOnboardAlightingAt(parada_id, closed_hours))
        return true;
    if (stop_requested && parada_id == next_expected_stop_id)
        return true;
    const int idx = FindStopIndexByParadaId(parada_id);
    if (idx >= 0 && !stops[static_cast<size_t>(idx)].waiting.empty())
        return true;
    return false;
}

void PassengerSystem::TriggerMissedStopWarning()
{
    missed_stop_timer = 3.0;
    missed_stop_text  = "PARADA PERDIDA!";
}

void PassengerSystem::ScheduleStopRequestForNextStop(bool closed_hours)
{
    stop_requested       = false;
    stop_request_pending = false;

    if (HasOnboardAlightingAt(next_expected_stop_id, closed_hours))
    {
        stop_request_pending = true;
        stop_request_timer   = SampleStopRequestDelay();
    }
}

void PassengerSystem::AdvanceExpectedStopAfter(int parada_id, bool closed_hours)
{
    const int next_id = GetNextActiveRouteStopId(parada_id);
    if (next_id > 0)
        next_expected_stop_id = next_id;
    approached_expected_stop  = false;
    min_dist_to_expected_stop = 1e9f;
    ScheduleStopRequestForNextStop(closed_hours);
}

int PassengerSystem::FindStopIndexByZoneId(int zone_prop_id) const
{
    for (size_t i = 0; i < stops.size(); ++i)
    {
        if (stops[i].zone_prop_id == zone_prop_id)
            return static_cast<int>(i);
    }
    return -1;
}

int PassengerSystem::FindStopIndexByParadaId(int parada_prop_id) const
{
    for (size_t i = 0; i < stops.size(); ++i)
    {
        if (stops[i].parada_prop_id == parada_prop_id)
            return static_cast<int>(i);
    }
    return -1;
}

void PassengerSystem::ConfigureStopMetadata(BusStopState& stop) const
{
    stop.flow_tier  = FLOW_MEDIUM;
    stop.is_portico = false;
    stop.is_ru6     = false;
    stop.is_iph     = false;
    stop.is_stop_28 = false;
    stop.is_stop_29 = false;

    switch (stop.parada_prop_id)
    {
        case 19: stop.flow_tier = FLOW_HIGH;     break;
        case 21: stop.flow_tier = FLOW_HIGH;     stop.is_ru6 = true; break;
        case 23: stop.flow_tier = FLOW_LOW;      break;
        case 24: stop.flow_tier = FLOW_VERY_LOW; break;
        case 26: stop.flow_tier = FLOW_LOW;      break;
        case 27: stop.flow_tier = FLOW_HIGH;     stop.is_portico = true; break;
        case 28: stop.flow_tier = FLOW_MEDIUM;   stop.is_stop_28 = true; break;
        case 29: stop.flow_tier = FLOW_MEDIUM;   stop.is_stop_29 = true; break;
        case 32:  stop.flow_tier = FLOW_MEDIUM;   stop.is_iph = true; break;
        case 33:  stop.flow_tier = FLOW_MEDIUM;   break;
        case 129: stop.flow_tier = FLOW_LOW;      break;
        case 776: stop.flow_tier = FLOW_MEDIUM;   break; // Colégio Aplicação
        case 780: stop.flow_tier = FLOW_MEDIUM;   stop.is_iph = true; break; // IPH dentro
        default:
            stop.flow_tier = FLOW_MEDIUM;
            break;
    }
}

float PassengerSystem::GetBaseTierWeight(StopFlowTier tier) const
{
    switch (tier)
    {
        case FLOW_VERY_LOW: return 0.25f;
        case FLOW_LOW:      return 0.55f;
        case FLOW_MEDIUM:   return 1.00f;
        case FLOW_HIGH:     return 1.50f;
    }
    return 1.00f;
}

void PassengerSystem::ComputeStopWeights(double h, const BusStopState& stop, float& out_board_w, float& out_alight_w) const
{
    const float base = GetBaseTierWeight(stop.flow_tier);

    // 22:30 - 06:30: zero em tudo
    if (h >= 22.5 || h < 6.5)
    {
        out_board_w  = 0.0f;
        out_alight_w = 0.0f;
        return;
    }

    if (h < 8.0)
    {
        // 06:30 - 08:00: subida praticamente só no Pórtico (#27); descida distribuída
        out_board_w  = stop.is_portico ? (2.60f * base) : (0.06f * base);
        out_alight_w = stop.is_portico ? (0.15f * base) : (1.00f * base);
    }
    else if (h < 10.0)
    {
        // 08:00 - 10:00: mesmo do anterior, mas com mais gente subindo nas outras paradas
        out_board_w  = stop.is_portico ? (2.00f * base) : (0.55f * base);
        out_alight_w = stop.is_portico ? (0.35f * base) : (1.00f * base);
    }
    else if (h < 10.5)
    {
        // 10:00 - 10:30: médio e distribuído
        out_board_w  = 1.00f * base;
        out_alight_w = 1.00f * base;
    }
    else if (h < 11.5)
    {
        // 10:30 - 11:30: transição baixo-médio distribuído
        out_board_w  = 0.65f * base;
        out_alight_w = 0.65f * base;
    }
    else if (h < 12.0)
    {
        // 11:30 - 12:00: médio e distribuído
        out_board_w  = 1.05f * base;
        out_alight_w = 1.05f * base;
    }
    else if (h < 13.0)
    {
        // 12:00 - 13:00: alto e distribuído, picos em Pórtico, RU 6 e #28
        out_board_w  = 1.55f * base;
        out_alight_w = 1.55f * base;
        if (stop.is_portico)
        {
            out_board_w  = 2.60f * base;
            out_alight_w = 2.60f * base;
        }
        else if (stop.is_ru6)
        {
            out_board_w  = 2.60f * base;
            out_alight_w = 2.80f * base;
        }
        else if (stop.is_stop_28)
        {
            out_board_w  = 2.20f * base;
            out_alight_w = 2.20f * base;
        }
    }
    else if (h < 13.5)
    {
        // 13:00 - 13:30: alto e distribuído
        out_board_w  = 1.45f * base;
        out_alight_w = 1.45f * base;
    }
    else if (h < 15.0)
    {
        // 13:30 - 15:00: transição baixo-médio
        out_board_w  = 0.65f * base;
        out_alight_w = 0.65f * base;
    }
    else if (h < 15.5)
    {
        // 15:00 - 15:30: médio e distribuído
        out_board_w  = 1.00f * base;
        out_alight_w = 1.00f * base;
    }
    else if (h < 17.0)
    {
        // 15:30 - 17:00: transição baixo-médio
        out_board_w  = 0.70f * base;
        out_alight_w = 0.70f * base;
    }
    else if (h < 17.5)
    {
        // 17:00 - 17:30: alto e distribuído, com mais descidas no Pórtico e #29
        out_board_w  = 1.55f * base;
        out_alight_w = 1.55f * base;
        if (stop.is_portico) out_alight_w = 2.80f * base;
        if (stop.is_stop_29) out_alight_w = 2.30f * base;
    }
    else if (h < 18.0)
    {
        // 17:30 - 18:00: transição média-alta, descidas maiores no Pórtico e #29
        out_board_w  = 1.15f * base;
        out_alight_w = 1.15f * base;
        if (stop.is_portico) out_alight_w = 2.20f * base;
        if (stop.is_stop_29) out_alight_w = 1.80f * base;
    }
    else if (h < 19.0)
    {
        // 18:00 - 19:00: médio com pico de subida no RU 6 e descida no Pórtico e #29
        out_board_w  = stop.is_ru6 ? (2.60f * base) : (0.90f * base);
        out_alight_w = 0.90f * base;
        if (stop.is_portico) out_alight_w = 2.80f * base;
        if (stop.is_stop_29) out_alight_w = 2.30f * base;
    }
    else
    {
        // 19:00 - 22:30: baixo
        out_board_w  = 0.35f * base;
        out_alight_w = 0.35f * base;
    }

    // A partir das 18:30: zero na parada do IPH (atual + futura)
    if (stop.is_iph && h >= 18.5)
    {
        out_board_w  = 0.0f;
        out_alight_w = 0.0f;
    }
}

int PassengerSystem::PickDestinationStop(size_t origin_idx, double hour)
{
    if (stops.size() <= 1 || origin_idx >= stops.size())
        return -1;

    const BusStopState& orig = stops[origin_idx];
    std::vector<float> weights(stops.size(), 0.0f);
    float total_w = 0.0f;

    for (size_t i = 0; i < stops.size(); ++i)
    {
        if (i == origin_idx)
            continue;

        float bw = 0.0f, aw = 0.0f;
        ComputeStopWeights(hour, stops[i], bw, aw);

        // Afinidade extra no horário de almoço (12:00 - 13:00): Pórtico <-> RU 6
        if (hour >= 12.0 && hour < 13.0)
        {
            if (orig.is_portico && stops[i].is_ru6)
                aw *= 2.5f;
            else if (orig.is_ru6 && stops[i].is_portico)
                aw *= 2.5f;
        }

        weights[i] = aw;
        total_w += aw;
    }

    if (total_w <= 1e-5f)
    {
        size_t fallback = (origin_idx + 1) % stops.size();
        return stops[fallback].parada_prop_id;
    }

    double pick = RandomRange(0.0, static_cast<double>(total_w));
    double accum = 0.0;
    for (size_t i = 0; i < stops.size(); ++i)
    {
        if (weights[i] <= 0.0f)
            continue;
        accum += static_cast<double>(weights[i]);
        if (pick <= accum)
            return stops[i].parada_prop_id;
    }

    return stops[(origin_idx + 1) % stops.size()].parada_prop_id;
}

void PassengerSystem::PushAllStopCountsToProps(PropManager& props) const
{
    for (size_t i = 0; i < stops.size(); ++i)
        props.SetStopPassengers(stops[i].parada_prop_id, static_cast<int>(stops[i].waiting.size()));
}

void PassengerSystem::PopulateInitialWaiting(double current_hour, PropManager& props)
{
    for (size_t i = 0; i < stops.size(); ++i)
    {
        BusStopState& s = stops[i];
        s.waiting.clear();
        s.random_variance = static_cast<float>(RandomRange(0.75, 1.30));
        s.arrival_timer   = RandomRange(4.0, 14.0);

        float bw = 0.0f, aw = 0.0f;
        ComputeStopWeights(current_hour, s, bw, aw);
        if (bw <= 0.001f)
            continue;

        int target = static_cast<int>(std::round(kAvgPassengersScale * bw * s.random_variance));
        target = std::max(0, std::min(kMaxWaitingPerStop, target));
        for (int k = 0; k < target; ++k)
        {
            Passenger p;
            p.id                  = next_passenger_id++;
            p.origin_stop_id      = s.parada_prop_id;
            p.destination_stop_id = PickDestinationStop(i, current_hour);
            s.waiting.push_back(p);
        }
    }
    PushAllStopCountsToProps(props);
}

void PassengerSystem::SyncWaitingToTimeTarget(double current_hour, PropManager& props)
{
    for (size_t i = 0; i < stops.size(); ++i)
    {
        BusStopState& s = stops[i];
        s.random_variance = static_cast<float>(RandomRange(0.75, 1.30));

        float bw = 0.0f, aw = 0.0f;
        ComputeStopWeights(current_hour, s, bw, aw);
        if (bw <= 0.001f)
        {
            s.waiting.clear();
            continue;
        }

        int target = static_cast<int>(std::round(kAvgPassengersScale * bw * s.random_variance));
        target = std::max(0, std::min(kMaxWaitingPerStop, target));
        while (static_cast<int>(s.waiting.size()) > target)
            s.waiting.pop_back();
        while (static_cast<int>(s.waiting.size()) < target)
        {
            Passenger p;
            p.id                  = next_passenger_id++;
            p.origin_stop_id      = s.parada_prop_id;
            p.destination_stop_id = PickDestinationStop(i, current_hour);
            s.waiting.push_back(p);
        }
    }
    PushAllStopCountsToProps(props);
}

void PassengerSystem::Init(PropManager& props, double current_hour)
{
    SyncStopsWithProps(props, current_hour);
}

void PassengerSystem::SyncStopsWithProps(PropManager& props, double current_hour)
{
    stops.clear();
    active_stop_index         = -1;
    arrivals_locked_stop_id   = -1;
    boarding_active           = false;
    stop_serviced_at_active   = false;
    currently_boarding        = false;
    currently_alighting       = false;
    door_delay_timer          = 0.0;
    stop_requested            = false;
    stop_request_pending      = false;
    stop_request_timer        = 0.0;
    next_expected_stop_id     = -1;
    approached_expected_stop  = false;
    min_dist_to_expected_stop = 1e9f;
    missed_stop_timer         = 0.0;

    const std::vector<PropInstance>& all = props.GetInstances();

    std::vector<const PropInstance*> zonas;
    for (size_t i = 0; i < all.size(); ++i)
    {
        if (all[i].type == "zona_parada")
            zonas.push_back(&all[i]);
    }

    for (size_t i = 0; i < all.size(); ++i)
    {
        if (all[i].type != "parada")
            continue;

        BusStopState s;
        s.parada_prop_id  = all[i].id;
        s.zone_center     = all[i].ground_pos;
        s.zone_ground_y   = GetTerrainHeight(all[i].ground_pos.x, all[i].ground_pos.z);
        s.zone_min_half_w = 1.89f;
        ConfigureStopMetadata(s);

        float best_d2 = 25.0f * 25.0f;
        for (size_t z = 0; z < zonas.size(); ++z)
        {
            float dx = zonas[z]->ground_pos.x - all[i].ground_pos.x;
            float dz = zonas[z]->ground_pos.z - all[i].ground_pos.z;
            float d2 = dx * dx + dz * dz;
            if (d2 < best_d2)
            {
                best_d2 = d2;
                s.zone_prop_id = zonas[z]->id;
            }
        }

        if (s.zone_prop_id >= 0)
        {
            glm::vec3 zc(0.0f);
            float hx = 1.89f, hz = 9.03f, rot_deg = 0.0f;
            if (props.GetStopZoneGeometry(s.zone_prop_id, zc, hx, hz, &rot_deg))
            {
                s.zone_center     = zc;
                s.zone_ground_y   = GetTerrainHeight(zc.x, zc.z);
                s.zone_min_half_w = std::min(hx, hz);

                const float rad = rot_deg * (kPi / 180.0f);
                glm::vec3 axis_z(std::sin(rad), 0.0f, std::cos(rad));
                // Vetor da zona para o abrigo aponta para o lado direito (calçada):
                // forward = (-to_shelter.z, 0, to_shelter.x) -> ou seja, dot(raw_fwd, axis_z) define o sentido da via
                const float sx = all[i].ground_pos.x - zc.x;
                const float sz = all[i].ground_pos.z - zc.z;
                glm::vec3 raw_fwd(sz, 0.0f, -sx);
                if (raw_fwd.x * axis_z.x + raw_fwd.z * axis_z.z < 0.0f)
                    axis_z = -axis_z;
                s.stop_forward = axis_z;
                s.stop_right   = glm::vec3(-axis_z.z, 0.0f, axis_z.x);
            }
        }

        stops.push_back(s);
    }

    next_expected_stop_id = GetFirstActiveRouteStopId();
    last_update_hour      = current_hour;
    initialized           = true;
    PopulateInitialWaiting(current_hour, props);
}

void PassengerSystem::Update(double deltaT, double current_hour, Bus& bus, PropManager& props)
{
    if (!initialized || deltaT <= 0.0)
        return;

    anim_time += deltaT;
    if (missed_stop_timer > 0.0)
        missed_stop_timer = std::max(0.0, missed_stop_timer - deltaT);

    // Detecta salto de horário (ex.: usuário mudou com J/K ou trocou para Hora Atual)
    double hour_diff = std::fabs(current_hour - last_update_hour);
    if (hour_diff > 12.0)
        hour_diff = 24.0 - hour_diff;
    last_update_hour = current_hour;

    if (hour_diff > 0.20)
        SyncWaitingToTimeTarget(current_hour, props);

    // Atualiza trava de novas chegadas: enquanto estiver nesta parada (e até parar em outra),
    // não surgem novos passageiros nela.
    if (bus.is_at_bus_stop && bus.stop_status.stop_id >= 0)
    {
        const int zone_stop_idx = FindStopIndexByZoneId(bus.stop_status.stop_id);
        if (zone_stop_idx >= 0)
            arrivals_locked_stop_id = stops[static_cast<size_t>(zone_stop_idx)].parada_prop_id;
    }

    // 1. Chegada contínua de novos passageiros nas paradas
    for (size_t i = 0; i < stops.size(); ++i)
    {
        BusStopState& s = stops[i];
        float bw = 0.0f, aw = 0.0f;
        ComputeStopWeights(current_hour, s, bw, aw);

        if (bw <= 0.001f)
        {
            if (!s.waiting.empty())
            {
                s.waiting.clear();
                props.SetStopPassengers(s.parada_prop_id, 0);
            }
            continue;
        }

        if (s.parada_prop_id == arrivals_locked_stop_id)
            continue;

        const int target = std::max(0, std::min(kMaxWaitingPerStop, static_cast<int>(std::round(kAvgPassengersScale * bw * s.random_variance))));
        if (static_cast<int>(s.waiting.size()) >= target)
            continue;

        s.arrival_timer -= deltaT;
        if (s.arrival_timer <= 0.0)
        {
            Passenger p;
            p.id                  = next_passenger_id++;
            p.origin_stop_id      = s.parada_prop_id;
            p.destination_stop_id = PickDestinationStop(i, current_hour);
            s.waiting.push_back(p);
            props.SetStopPassengers(s.parada_prop_id, static_cast<int>(s.waiting.size()));

            const double base_interval = 18.0 / std::max(0.25, static_cast<double>(bw));
            s.arrival_timer = RandomRange(0.6 * base_interval, 1.4 * base_interval);
        }
    }

    // 2. Embarque e desembarque simultâneos quando o ônibus está completamente parado na zona
    const bool stopped_at_zone = bus.is_at_bus_stop && bus.stop_status.stopped && (bus.stop_status.stop_id >= 0);
    const int  stop_idx        = stopped_at_zone ? FindStopIndexByZoneId(bus.stop_status.stop_id) : -1;
    const bool closed_hours    = (current_hour >= 22.5 || current_hour < 6.5);

    // Portas fechadas por padrão (em movimento, fora da parada ou aguardando o atraso inicial);
    // só abrem abaixo, durante o atendimento, conforme houver embarque (dianteira) ou desembarque (traseira).
    bus.SetDoorTargets(false, false);

    if (stop_idx < 0)
    {
        currently_boarding  = false;
        currently_alighting = false;

        if (active_stop_index >= 0)
        {
            const int  departed_parada_id = stops[static_cast<size_t>(active_stop_index)].parada_prop_id;
            const bool was_serviced       = stop_serviced_at_active;
            active_stop_index             = -1;
            boarding_active               = false;
            stop_serviced_at_active       = false;
            door_delay_timer              = 0.0;

            if (was_serviced)
            {
                AdvanceExpectedStopAfter(departed_parada_id, closed_hours);
            }
            else
            {
                next_expected_stop_id     = departed_parada_id;
                approached_expected_stop  = true;
                min_dist_to_expected_stop = 0.0f;
                if (!stop_requested && HasOnboardAlightingAt(departed_parada_id, closed_hours))
                {
                    stop_requested       = true;
                    stop_request_pending = false;
                }
            }
        }

        // Detecta passagem direta pela parada esperada sem parar (apenas na direção/faixa da parada,
        // evitando falso positivo ao fazer retorno próximo à parada)
        const int exp_idx = FindStopIndexByParadaId(next_expected_stop_id);
        if (exp_idx >= 0)
        {
            const BusStopState& exp_stop = stops[static_cast<size_t>(exp_idx)];
            const glm::vec4 bus_c = bus.GetCenterGlobal();
            const float dx = bus_c.x - exp_stop.zone_center.x;
            const float dz = bus_c.z - exp_stop.zone_center.z;
            const float d  = std::sqrt(dx * dx + dz * dz);

            const float bus_fx = -std::sin(bus.yaw);
            const float bus_fz = -std::cos(bus.yaw);
            const float heading_dot = bus_fx * exp_stop.stop_forward.x + bus_fz * exp_stop.stop_forward.z;
            const float local_fwd   = dx * exp_stop.stop_forward.x + dz * exp_stop.stop_forward.z;
            const float local_lat   = dx * exp_stop.stop_right.x   + dz * exp_stop.stop_right.z;

            if (bus.is_at_bus_stop && bus.stop_status.stop_id == exp_stop.zone_prop_id)
                approached_expected_stop = true;
            else if (heading_dot > 0.55f && std::fabs(local_lat) < 5.5f && local_fwd > -14.0f && local_fwd < 14.0f)
                approached_expected_stop = true;

            if (approached_expected_stop && local_fwd > 20.0f && d > 22.0f)
            {
                if (DoesStopNeedService(next_expected_stop_id, closed_hours))
                    TriggerMissedStopWarning();
                AdvanceExpectedStopAfter(next_expected_stop_id, closed_hours);
            }
        }

        if (stop_request_pending && !stop_requested)
        {
            stop_request_timer -= deltaT;
            if (stop_request_timer <= 0.0)
            {
                stop_requested       = true;
                stop_request_pending = false;
            }
        }

        bus.SetStopRequested(stop_requested);
        return;
    }

    stop_request_pending = false;

    if (stop_idx != active_stop_index)
    {
        const int parada_id = stops[static_cast<size_t>(stop_idx)].parada_prop_id;

        // Resiliência para paradas puladas: se o ônibus parou numa parada mais adiante,
        // verifica se alguma intermediária precisava de serviço e ressincroniza a rota/botão.
        if (next_expected_stop_id > 0 && parada_id != next_expected_stop_id)
        {
            std::vector<int> skipped;
            int cursor = next_expected_stop_id;
            for (size_t guard = 0; guard < kRouteOrderCount; ++guard)
            {
                if (cursor == parada_id || cursor <= 0)
                    break;
                skipped.push_back(cursor);
                cursor = GetNextActiveRouteStopId(cursor);
            }

            if (cursor == parada_id && skipped.size() >= 1 && skipped.size() <= 6)
            {
                for (size_t k = 0; k < skipped.size(); ++k)
                {
                    if (DoesStopNeedService(skipped[k], closed_hours))
                    {
                        TriggerMissedStopWarning();
                        break;
                    }
                }
            }

            next_expected_stop_id     = parada_id;
            approached_expected_stop  = false;
            min_dist_to_expected_stop = 1e9f;
            if (!HasOnboardAlightingAt(parada_id, closed_hours))
                stop_requested = false;
        }

        active_stop_index       = stop_idx;
        boarding_active         = false;
        stop_serviced_at_active = false;
        currently_boarding      = false;
        currently_alighting     = false;
        door_delay_timer        = RandomRange(1.0, 3.0);
        bus.SetStopRequested(stop_requested);
        return;
    }

    if (!boarding_active)
    {
        currently_boarding  = false;
        currently_alighting = false;
        door_delay_timer -= deltaT;
        if (door_delay_timer <= 0.0)
        {
            boarding_active         = true;
            stop_serviced_at_active = true;
            stop_requested          = false;
            board_timer             = RandomRange(1.0, 3.0);
            alight_timer            = RandomRange(1.0, 3.0);
        }
        bus.SetStopRequested(stop_requested);
        return;
    }

    stop_serviced_at_active = true;
    stop_requested          = false;
    bus.SetStopRequested(false);

    BusStopState& active_stop = stops[static_cast<size_t>(active_stop_index)];
    const int parada_id       = active_stop.parada_prop_id;

    // Canal de desembarque (independente, simultâneo ao embarque)
    int alight_idx = -1;
    for (size_t i = 0; i < onboard_passengers.size(); ++i)
    {
        if (closed_hours || onboard_passengers[i].destination_stop_id == parada_id)
        {
            alight_idx = static_cast<int>(i);
            break;
        }
    }

    currently_alighting = (alight_idx >= 0);
    currently_boarding  = (!active_stop.waiting.empty() && static_cast<int>(onboard_passengers.size()) < kBusCapacity);

    // Porta dianteira abre enquanto houver quem embarcar; a traseira, enquanto houver quem desembarcar.
    // Cada passageiro só passa pela porta depois que ela estiver totalmente aberta.
    bus.SetDoorTargets(currently_boarding, currently_alighting);

    if (alight_idx >= 0)
    {
        if (bus.IsRearDoorFullyOpen())
            alight_timer -= deltaT;
        if (alight_timer <= 0.0)
        {
            onboard_passengers.erase(onboard_passengers.begin() + alight_idx);
            bus.SetPassengerCount(static_cast<int>(onboard_passengers.size()));
            alight_timer = RandomRange(1.0, 3.0);
        }
    }
    else
    {
        alight_timer = RandomRange(1.0, 3.0);
    }

    // Canal de embarque (independente, simultâneo ao desembarque)
    if (currently_boarding)
    {
        if (bus.IsFrontDoorFullyOpen())
            board_timer -= deltaT;
        if (board_timer <= 0.0)
        {
            Passenger p = active_stop.waiting.front();
            active_stop.waiting.erase(active_stop.waiting.begin());
            onboard_passengers.push_back(p);

            props.SetStopPassengers(parada_id, static_cast<int>(active_stop.waiting.size()));
            bus.SetPassengerCount(static_cast<int>(onboard_passengers.size()));
            board_timer = RandomRange(1.0, 3.0);
        }
    }
    else
    {
        board_timer = RandomRange(1.0, 3.0);
    }
}

int PassengerSystem::GetActiveStopParadaId() const
{
    if (active_stop_index < 0 || active_stop_index >= static_cast<int>(stops.size()))
        return -1;
    return stops[static_cast<size_t>(active_stop_index)].parada_prop_id;
}

int PassengerSystem::GetActiveStopWaitingCount() const
{
    if (active_stop_index < 0 || active_stop_index >= static_cast<int>(stops.size()))
        return 0;
    return static_cast<int>(stops[static_cast<size_t>(active_stop_index)].waiting.size());
}

int PassengerSystem::GetActiveStopAlightingCount() const
{
    if (active_stop_index < 0 || active_stop_index >= static_cast<int>(stops.size()))
        return 0;
    const int parada_id = stops[static_cast<size_t>(active_stop_index)].parada_prop_id;
    int count = 0;
    for (size_t i = 0; i < onboard_passengers.size(); ++i)
    {
        if (onboard_passengers[i].destination_stop_id == parada_id)
            count++;
    }
    return count;
}

void PassengerSystem::InitGLResources()
{
    if (gl_initialized)
        return;
    gl_initialized = true;

    const char* cyl_vs = R"glsl(
        #version 330 core
        layout (location = 0) in vec3 aPos;
        layout (location = 1) in vec2 aUv;
        uniform mat4 u_mvp;
        out vec2 v_uv;
        void main()
        {
            v_uv = aUv;
            gl_Position = u_mvp * vec4(aPos, 1.0);
        }
    )glsl";

    const char* cyl_fs = R"glsl(
        #version 330 core
        in vec2 v_uv;
        uniform float u_time;
        uniform float u_alpha;
        uniform int   u_mode;
        out vec4 FragColor;
        void main()
        {
            if (u_mode == 0)
            {
                // Cilindro de luz GTA PS2: base suave e raios verticais subindo
                float v = clamp(v_uv.y, 0.0, 1.0);
                float theta = v_uv.x * 6.2831853;
                float fade_v = pow(1.0 - v, 1.85);
                float base_glow = exp(-v * 14.0);
                float rays = 0.55 + 0.45 * sin(theta * 14.0 + sin(v * 3.0));
                float rise = 0.65 + 0.35 * sin(v * 12.0 - u_time * 4.2);
                float intensity = fade_v * (0.35 + 0.45 * rays * rise) + 0.45 * base_glow;
                vec3 col = mix(vec3(0.08, 0.80, 0.24), vec3(0.55, 0.92, 0.62), base_glow);
                float a = clamp(intensity * u_alpha, 0.0, 0.70);
                FragColor = vec4(col, a);
            }
            else
            {
                // Anel luminoso no chão (r em [0, 1])
                float r = clamp(v_uv.x, 0.0, 1.0);
                float ring = smoothstep(0.62, 0.94, r) * (1.0 - smoothstep(0.95, 1.0, r));
                float fill = pow(r, 1.8) * 0.14;
                float pulse = 0.90 + 0.10 * sin(u_time * 4.5);
                vec3 col = mix(vec3(0.08, 0.82, 0.25), vec3(0.60, 0.94, 0.68), ring);
                float a = clamp((ring * 0.65 + fill) * pulse * u_alpha, 0.0, 0.70);
                FragColor = vec4(col, a);
            }
        }
    )glsl";

    cylinder_program_id = LinkMarkerProgram(cyl_vs, cyl_fs);

    const char* arrow_vs = R"glsl(
        #version 330 core
        layout (location = 0) in vec3 aPos;
        layout (location = 1) in vec3 aNormal;
        uniform mat4 u_model;
        uniform mat4 u_proj;
        out vec3 v_normal_view;
        out vec3 v_pos_view;
        void main()
        {
            vec4 pv = u_model * vec4(aPos, 1.0);
            v_pos_view = pv.xyz;
            v_normal_view = normalize(mat3(u_model) * aNormal);
            gl_Position = u_proj * pv;
        }
    )glsl";

    const char* arrow_fs = R"glsl(
        #version 330 core
        in vec3 v_normal_view;
        in vec3 v_pos_view;
        uniform vec3 u_color;
        out vec4 FragColor;
        void main()
        {
            vec3 n = normalize(v_normal_view);
            vec3 l = normalize(vec3(0.35, 0.85, 0.45));
            vec3 v = normalize(-v_pos_view);
            float diff = max(dot(n, l), 0.0);
            float rim  = pow(1.0 - max(dot(n, v), 0.0), 2.0);
            vec3 rim_col = mix(u_color, vec3(1.0), 0.45);
            vec3 lit_col = u_color * (0.45 + 0.65 * diff) + rim_col * (0.35 * rim);
            FragColor = vec4(lit_col, 0.66);
        }
    )glsl";

    arrow_program_id = LinkMarkerProgram(arrow_vs, arrow_fs);

    // 1. Cilindro aberto (48 segmentos radiais)
    const int segs = 48;
    std::vector<float> cyl_verts;
    cyl_verts.reserve(static_cast<size_t>(segs) * 6 * 5);
    for (int i = 0; i < segs; ++i)
    {
        float u0 = static_cast<float>(i) / static_cast<float>(segs);
        float u1 = static_cast<float>(i + 1) / static_cast<float>(segs);
        float a0 = u0 * 2.0f * kPi;
        float a1 = u1 * 2.0f * kPi;
        float x0 = std::cos(a0), z0 = std::sin(a0);
        float x1 = std::cos(a1), z1 = std::sin(a1);

        // Triângulo 1
        cyl_verts.push_back(x0); cyl_verts.push_back(0.0f); cyl_verts.push_back(z0); cyl_verts.push_back(u0); cyl_verts.push_back(0.0f);
        cyl_verts.push_back(x1); cyl_verts.push_back(0.0f); cyl_verts.push_back(z1); cyl_verts.push_back(u1); cyl_verts.push_back(0.0f);
        cyl_verts.push_back(x1); cyl_verts.push_back(1.0f); cyl_verts.push_back(z1); cyl_verts.push_back(u1); cyl_verts.push_back(1.0f);
        // Triângulo 2
        cyl_verts.push_back(x0); cyl_verts.push_back(0.0f); cyl_verts.push_back(z0); cyl_verts.push_back(u0); cyl_verts.push_back(0.0f);
        cyl_verts.push_back(x1); cyl_verts.push_back(1.0f); cyl_verts.push_back(z1); cyl_verts.push_back(u1); cyl_verts.push_back(1.0f);
        cyl_verts.push_back(x0); cyl_verts.push_back(1.0f); cyl_verts.push_back(z0); cyl_verts.push_back(u0); cyl_verts.push_back(1.0f);
    }
    cylinder_vert_count = static_cast<GLsizei>(cyl_verts.size() / 5);
    glGenVertexArrays(1, &cylinder_vao);
    glGenBuffers(1, &cylinder_vbo);
    glBindVertexArray(cylinder_vao);
    glBindBuffer(GL_ARRAY_BUFFER, cylinder_vbo);
    glBufferData(GL_ARRAY_BUFFER, cyl_verts.size() * sizeof(float), cyl_verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    // 2. Disco/anel no chão
    std::vector<float> ring_verts;
    ring_verts.reserve(static_cast<size_t>(segs) * 3 * 5);
    for (int i = 0; i < segs; ++i)
    {
        float a0 = (static_cast<float>(i) / static_cast<float>(segs)) * 2.0f * kPi;
        float a1 = (static_cast<float>(i + 1) / static_cast<float>(segs)) * 2.0f * kPi;
        float x0 = std::cos(a0), z0 = std::sin(a0);
        float x1 = std::cos(a1), z1 = std::sin(a1);

        ring_verts.push_back(0.0f); ring_verts.push_back(0.02f); ring_verts.push_back(0.0f); ring_verts.push_back(0.0f); ring_verts.push_back(0.0f);
        ring_verts.push_back(x0);   ring_verts.push_back(0.02f); ring_verts.push_back(z0);   ring_verts.push_back(1.0f); ring_verts.push_back(0.0f);
        ring_verts.push_back(x1);   ring_verts.push_back(0.02f); ring_verts.push_back(z1);   ring_verts.push_back(1.0f); ring_verts.push_back(0.0f);
    }
    ring_vert_count = static_cast<GLsizei>(ring_verts.size() / 5);
    glGenVertexArrays(1, &ring_vao);
    glGenBuffers(1, &ring_vbo);
    glBindVertexArray(ring_vao);
    glBindBuffer(GL_ARRAY_BUFFER, ring_vbo);
    glBufferData(GL_ARRAY_BUFFER, ring_verts.size() * sizeof(float), ring_verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    // 3. Flecha 3D estilo GTA PS2 (apontando para -Z)
    std::vector<float> arrow_verts;
    auto push_tri = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c)
    {
        glm::vec3 e1 = b - a;
        glm::vec3 e2 = c - a;
        glm::vec3 n(
            e1.y * e2.z - e1.z * e2.y,
            e1.z * e2.x - e1.x * e2.z,
            e1.x * e2.y - e1.y * e2.x
        );
        float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len > 1e-6f)
            n /= len;
        const glm::vec3 pts[3] = { a, b, c };
        for (int k = 0; k < 3; ++k)
        {
            arrow_verts.push_back(pts[k].x);
            arrow_verts.push_back(pts[k].y);
            arrow_verts.push_back(pts[k].z);
            arrow_verts.push_back(n.x);
            arrow_verts.push_back(n.y);
            arrow_verts.push_back(n.z);
        }
    };
    auto push_quad = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d)
    {
        push_tri(a, b, c);
        push_tri(a, c, d);
    };

    const float h = 0.16f;
    const float sw = 0.24f;  // meia-largura da haste
    const float hw = 0.64f;  // meia-largura da ponta
    const float z_back =  1.02f;
    const float z_neck =  0.08f;
    const float z_tip  = -1.04f;

    // Haste (prismático)
    glm::vec3 st0(-sw,  h, z_back), st1( sw,  h, z_back), st2( sw,  h, z_neck), st3(-sw,  h, z_neck);
    glm::vec3 sb0(-sw, -h, z_back), sb1( sw, -h, z_back), sb2( sw, -h, z_neck), sb3(-sw, -h, z_neck);
    push_quad(st0, st1, st2, st3); // topo
    push_quad(sb3, sb2, sb1, sb0); // baixo
    push_quad(sb0, sb1, st1, st0); // trás (+Z)
    push_quad(sb3, sb0, st0, st3); // esquerda (-X)
    push_quad(sb1, sb2, st2, st1); // direita (+X)

    // Ponta triangular
    glm::vec3 htL(-hw,  h, z_neck), htR( hw,  h, z_neck), htT(0.0f,  h, z_tip);
    glm::vec3 hbL(-hw, -h, z_neck), hbR( hw, -h, z_neck), hbT(0.0f, -h, z_tip);
    push_tri(htL, htR, htT); // topo
    push_tri(hbR, hbL, hbT); // baixo
    push_quad(hbL, sb3, st3, htL); // ombro esquerdo
    push_quad(sb2, hbR, htR, st2); // ombro direito
    push_quad(hbT, hbL, htL, htT); // lateral esquerda da ponta
    push_quad(hbR, hbT, htT, htR); // lateral direita da ponta

    arrow_vert_count = static_cast<GLsizei>(arrow_verts.size() / 6);
    glGenVertexArrays(1, &arrow_vao);
    glGenBuffers(1, &arrow_vbo);
    glBindVertexArray(arrow_vao);
    glBindBuffer(GL_ARRAY_BUFFER, arrow_vbo);
    glBufferData(GL_ARRAY_BUFFER, arrow_verts.size() * sizeof(float), arrow_verts.data(), GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void PassengerSystem::DrawStopGroundMarker(const glm::mat4& view, const glm::mat4& projection, const Bus& bus)
{
    if (!initialized || next_expected_stop_id <= 0)
        return;

    const int exp_idx = FindStopIndexByParadaId(next_expected_stop_id);
    if (exp_idx < 0)
        return;

    InitGLResources();
    if (cylinder_program_id == 0)
        return;

    const BusStopState& s = stops[static_cast<size_t>(exp_idx)];
    const float radius     = (2.0f / 3.0f) * s.zone_min_half_w;
    const float height     = 2.3f;
    const float ground_y   = s.zone_ground_y;
    const bool  in_target  = (bus.is_at_bus_stop && bus.stop_status.stop_id == s.zone_prop_id);
    const float base_alpha = in_target ? 0.16f : 0.40f;

    glm::mat4 model_ring = Matrix_Translate(s.zone_center.x, ground_y + 0.04f, s.zone_center.z)
                         * Matrix_Scale(radius, 1.0f, radius);
    glm::mat4 model_cyl = Matrix_Translate(s.zone_center.x, ground_y - 0.12f, s.zone_center.z)
                        * Matrix_Scale(radius, height, radius);
    glm::mat4 model_inner = Matrix_Translate(s.zone_center.x, ground_y - 0.12f, s.zone_center.z)
                          * Matrix_Scale(radius * 0.94f, height * 0.92f, radius * 0.94f);
    glm::mat4 mvp_ring  = projection * view * model_ring;
    glm::mat4 mvp_cyl   = projection * view * model_cyl;
    glm::mat4 mvp_inner = projection * view * model_inner;

    gfx::SetCullMode(gfx::CullMode::None);
    gfx::SetDepthTest(true);
    gfx::SetDepthWrite(false);

    glUseProgram(cylinder_program_id);
    GLint loc_mvp   = glGetUniformLocation(cylinder_program_id, "u_mvp");
    GLint loc_time  = glGetUniformLocation(cylinder_program_id, "u_time");
    GLint loc_alpha = glGetUniformLocation(cylinder_program_id, "u_alpha");
    GLint loc_mode  = glGetUniformLocation(cylinder_program_id, "u_mode");

    if (loc_time >= 0)
        glUniform1f(loc_time, static_cast<float>(anim_time));

    // Passada 1: anel luminoso no chão
    gfx::SetBlendMode(gfx::BlendMode::Alpha);
    if (loc_mvp >= 0)   glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, glm::value_ptr(mvp_ring));
    if (loc_alpha >= 0) glUniform1f(loc_alpha, base_alpha);
    if (loc_mode >= 0)  glUniform1i(loc_mode, 1);
    glBindVertexArray(ring_vao);
    glDrawArrays(GL_TRIANGLES, 0, ring_vert_count);

    // Passada 2: cilindro externo translúcido
    if (loc_mvp >= 0)   glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, glm::value_ptr(mvp_cyl));
    if (loc_mode >= 0)  glUniform1i(loc_mode, 0);
    glBindVertexArray(cylinder_vao);
    glDrawArrays(GL_TRIANGLES, 0, cylinder_vert_count);

    // Passada 3: brilho aditivo interno com raios subindo
    gfx::SetBlendMode(gfx::BlendMode::AlphaAdditive);
    if (loc_mvp >= 0)   glUniformMatrix4fv(loc_mvp, 1, GL_FALSE, glm::value_ptr(mvp_inner));
    if (loc_alpha >= 0) glUniform1f(loc_alpha, base_alpha * 0.20f);
    glDrawArrays(GL_TRIANGLES, 0, cylinder_vert_count);

    glBindVertexArray(0);
    glUseProgram(0);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
    gfx::SetDepthWrite(true);
    gfx::SetCullMode(gfx::CullMode::Back);
}

void PassengerSystem::DrawNavArrowOverlay(GLFWwindow* window, const glm::mat4& view, const Bus& bus, bool is_bumper_cam)
{
    if (!initialized || !window)
        return;

    int win_w = 0, win_h = 0;
    glfwGetWindowSize(window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0)
        return;

    const bool show_status_icons = (currently_boarding || currently_alighting);
    if (!show_status_icons && (!show_nav_arrow || next_expected_stop_id <= 0))
        return;

    InitGLResources();
    if (arrow_program_id == 0)
        return;

    const float aspect  = static_cast<float>(win_w) / static_cast<float>(win_h);
    const float arrow_y = is_bumper_cam ? 1.00f : 1.26f;
    const float bob     = 0.03f * static_cast<float>(std::sin(anim_time * 3.2));
    glm::mat4 proj = Matrix_Perspective(kPi / 4.0f, aspect, -0.1f, -50.0f);

    auto draw_3d_arrow = [&](const glm::mat4& model_mat, float r, float g, float b)
    {
        glUseProgram(arrow_program_id);
        GLint loc_model = glGetUniformLocation(arrow_program_id, "u_model");
        GLint loc_proj  = glGetUniformLocation(arrow_program_id, "u_proj");
        GLint loc_col   = glGetUniformLocation(arrow_program_id, "u_color");
        if (loc_model >= 0) glUniformMatrix4fv(loc_model, 1, GL_FALSE, glm::value_ptr(model_mat));
        if (loc_proj >= 0)  glUniformMatrix4fv(loc_proj, 1, GL_FALSE, glm::value_ptr(proj));
        if (loc_col >= 0)   glUniform3f(loc_col, r, g, b);

        glBindVertexArray(arrow_vao);

        // Passada 1 (Depth pre-pass): evita sobreposição interna na transparência
        gfx::SetColorWrite(false);
        gfx::SetDepthWrite(true);
        gfx::SetDepthCompare(gfx::CompareOp::Less);
        gfx::SetBlendMode(gfx::BlendMode::Opaque);
        glDrawArrays(GL_TRIANGLES, 0, arrow_vert_count);

        // Passada 2 (Cor semitransparente)
        gfx::SetColorWrite(true);
        gfx::SetDepthWrite(false);
        gfx::SetDepthCompare(gfx::CompareOp::LessEqual);
        gfx::SetBlendMode(gfx::BlendMode::Alpha);
        glDrawArrays(GL_TRIANGLES, 0, arrow_vert_count);

        glBindVertexArray(0);
        glUseProgram(0);
    };

    if (show_status_icons)
    {
        glClear(GL_DEPTH_BUFFER_BIT);
        gfx::SetDepthTest(true);
        gfx::SetCullMode(gfx::CullMode::Back);

        const float spin = static_cast<float>(anim_time * 1.8);
        if (currently_boarding && currently_alighting)
        {
            // Subida (azul para cima) + descida (vermelho para baixo) simultâneas
            glm::mat4 m_up = Matrix_Translate(-0.22f, arrow_y + bob, -4.2f)
                           * Matrix_Rotate_Y(spin)
                           * Matrix_Rotate_X(kPi * 0.5f)
                           * Matrix_Scale(0.22f, 0.22f, 0.22f);
            glm::mat4 m_dn = Matrix_Translate(0.22f, arrow_y - bob, -4.2f)
                           * Matrix_Rotate_Y(-spin)
                           * Matrix_Rotate_X(-kPi * 0.5f)
                           * Matrix_Scale(0.22f, 0.22f, 0.22f);
            draw_3d_arrow(m_up, 0.14f, 0.56f, 1.00f);
            draw_3d_arrow(m_dn, 0.96f, 0.16f, 0.14f);
        }
        else if (currently_boarding)
        {
            glm::mat4 m_up = Matrix_Translate(0.0f, arrow_y + bob, -4.2f)
                           * Matrix_Rotate_Y(spin)
                           * Matrix_Rotate_X(kPi * 0.5f)
                           * Matrix_Scale(0.26f, 0.26f, 0.26f);
            draw_3d_arrow(m_up, 0.14f, 0.56f, 1.00f);
        }
        else
        {
            glm::mat4 m_dn = Matrix_Translate(0.0f, arrow_y - bob, -4.2f)
                           * Matrix_Rotate_Y(spin)
                           * Matrix_Rotate_X(-kPi * 0.5f)
                           * Matrix_Scale(0.26f, 0.26f, 0.26f);
            draw_3d_arrow(m_dn, 0.96f, 0.16f, 0.14f);
        }

        gfx::SetBlendMode(gfx::BlendMode::Opaque);
        gfx::SetDepthWrite(true);
        gfx::SetDepthCompare(gfx::CompareOp::Less);
        return;
    }

    // Quando o embarque/desembarque na parada atual já terminou, aponta logo para a próxima parada da rota
    int target_parada_id = next_expected_stop_id;
    if (active_stop_index >= 0 && boarding_active)
    {
        const int next_id = GetNextActiveRouteStopId(stops[static_cast<size_t>(active_stop_index)].parada_prop_id);
        if (next_id > 0)
            target_parada_id = next_id;
    }

    const int exp_idx = FindStopIndexByParadaId(target_parada_id);
    if (exp_idx < 0)
        return;

    const BusStopState& s = stops[static_cast<size_t>(exp_idx)];
    if (bus.is_at_bus_stop && bus.stop_status.stop_id == s.zone_prop_id)
        return;

    const glm::vec4 bus_c = bus.GetCenterGlobal();
    const float dx = s.zone_center.x - bus_c.x;
    const float dz = s.zone_center.z - bus_c.z;
    if (dx * dx + dz * dz < 25.0f)
        return;

    // Extrai o eixo horizontal "right" da câmera a partir da view matrix (invariante ao pitch)
    float ux = view[0][0];
    float uz = view[2][0];
    float u_len = std::sqrt(ux * ux + uz * uz);
    if (u_len < 1e-5f)
    {
        ux = 1.0f;
        uz = 0.0f;
    }
    else
    {
        ux /= u_len;
        uz /= u_len;
    }
    // Forward horizontal = cross(up=(0,1,0), right=(ux,0,uz)) = (uz, 0, -ux)
    const float fx =  uz;
    const float fz = -ux;

    const float local_x =  dx * ux + dz * uz;
    const float local_z = -(dx * fx + dz * fz);
    const float rel_yaw = std::atan2(-local_x, -local_z);

    glm::mat4 model = Matrix_Translate(0.0f, arrow_y + bob, -4.2f)
                    * Matrix_Rotate_X(0.48f)
                    * Matrix_Rotate_Y(rel_yaw)
                    * Matrix_Scale(0.26f, 0.26f, 0.26f);

    glClear(GL_DEPTH_BUFFER_BIT);
    gfx::SetDepthTest(true);
    gfx::SetCullMode(gfx::CullMode::Back);

    draw_3d_arrow(model, 0.08f, 0.92f, 0.26f);

    gfx::SetBlendMode(gfx::BlendMode::Opaque);
    gfx::SetDepthWrite(true);
    gfx::SetDepthCompare(gfx::CompareOp::Less);
}

void PassengerSystem::DrawMissedStopWarning(GLFWwindow* window, const Bus& bus) const
{
    if (missed_stop_timer <= 0.0 || missed_stop_text.empty() || !window)
        return;

    int win_w = 0, win_h = 0;
    glfwGetWindowSize(window, &win_w, &win_h);
    if (win_w <= 0 || win_h <= 0)
        return;

    float mid_x = 0.0f;
    float base_y = 0.88f;
    float rad_px = 21.0f;
    if (!bus.GetLastBadgeScreenPos(mid_x, base_y, rad_px))
    {
        mid_x  = 0.0f;
        base_y = 0.88f;
        rad_px = 21.0f;
    }

    const float gap_ndc = (2.0f * (rad_px + 18.0f)) / static_cast<float>(win_h);
    const float text_y  = base_y - gap_ndc;
    const float alpha   = static_cast<float>(std::min(1.0, missed_stop_timer * 2.0));

    TextRendering_PrintStringOutlinedCentered(window, missed_stop_text, mid_x, text_y, 1.35f, 2.0f, alpha);
}
