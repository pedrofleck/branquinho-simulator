#ifndef _PASSENGERS_H
#define _PASSENGERS_H

#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "gfx/mesh.h"
#include "gfx/program.h"

struct GLFWwindow;
class Bus;
class PropManager;

enum StopFlowTier
{
    FLOW_VERY_LOW = 0,
    FLOW_LOW      = 1,
    FLOW_MEDIUM   = 2,
    FLOW_HIGH     = 3
};

struct Passenger
{
    int id                  = 0;
    int origin_stop_id      = -1;
    int destination_stop_id = -1;
};

struct BusStopState
{
    int                    parada_prop_id  = -1;
    int                    zone_prop_id    = -1;
    StopFlowTier           flow_tier       = FLOW_MEDIUM;
    bool                   is_portico      = false;
    bool                   is_ru6          = false;
    bool                   is_iph          = false;
    bool                   is_stop_28      = false;
    bool                   is_stop_29      = false;
    glm::vec3              zone_center     = glm::vec3(0.0f);
    float                  zone_ground_y   = 0.0f;
    float                  zone_min_half_w = 1.89f;
    glm::vec3              stop_forward    = glm::vec3(0.0f, 0.0f, -1.0f);
    glm::vec3              stop_right      = glm::vec3(1.0f, 0.0f, 0.0f);
    std::vector<Passenger> waiting;
    double                 arrival_timer   = 0.0;
    float                  random_variance = 1.0f;
};

class PassengerSystem
{
public:
    static const int kBusCapacity = 45;

    PassengerSystem();

    void Init(PropManager& props, double current_hour);
    void SyncStopsWithProps(PropManager& props, double current_hour);
    void Update(double deltaT, double current_hour, Bus& bus, PropManager& props);

    int  GetActiveStopParadaId() const;
    int  GetActiveStopWaitingCount() const;
    int  GetActiveStopAlightingCount() const;
    bool IsDoorDelayActive() const { return active_stop_index >= 0 && !boarding_active; }
    bool IsServicingStop() const { return active_stop_index >= 0 && boarding_active; }
    bool IsStopRequested() const { return stop_requested; }

    void ToggleNavArrow();
    bool IsNavArrowVisible() const { return show_nav_arrow; }

    void DrawStopGroundMarker(const glm::mat4& view, const glm::mat4& projection, const Bus& bus);
    void DrawNavArrowOverlay(GLFWwindow* window, const glm::mat4& view, const Bus& bus, bool is_bumper_cam);
    void DrawMissedStopWarning(GLFWwindow* window, const Bus& bus) const;

private:
    std::vector<BusStopState> stops;
    std::vector<Passenger>    onboard_passengers;
    int                       next_passenger_id;
    double                    last_update_hour;
    bool                      initialized;

    // Estado de embarque e desembarque simultâneos na parada atual
    int    active_stop_index;
    int    arrivals_locked_stop_id;
    double door_delay_timer;
    bool   boarding_active;
    bool   stop_serviced_at_active;
    bool   currently_boarding;
    bool   currently_alighting;
    double board_timer;
    double alight_timer;

    // Botão vermelho de parada solicitada e detecção de parada perdida
    bool        stop_requested;
    bool        stop_request_pending;
    double      stop_request_timer;
    int         next_expected_stop_id;
    bool        approached_expected_stop;
    float       min_dist_to_expected_stop;
    double      missed_stop_timer;
    std::string missed_stop_text;

    // Marcadores visuais estilo GTA PS2 (flecha 3D verde e cilindro luminoso na parada)
    bool    show_nav_arrow;
    double  anim_time;
    bool    gl_initialized;
    gfx::ProgramHandle  cylinder_program_id;
    gfx::ProgramHandle  arrow_program_id;
    gfx::MeshHandle   cylinder_mesh;
    gfx::BufferHandle cylinder_vbo;
    std::int32_t           cylinder_vert_count;
    gfx::MeshHandle   ring_mesh;
    gfx::BufferHandle ring_vbo;
    std::int32_t           ring_vert_count;
    gfx::MeshHandle   arrow_mesh;
    gfx::BufferHandle arrow_vbo;
    std::int32_t           arrow_vert_count;

    std::mt19937 rng;

    double RandomRange(double min_val, double max_val);
    double SampleStopRequestDelay();
    int    FindStopIndexByZoneId(int zone_prop_id) const;
    int    FindStopIndexByParadaId(int parada_prop_id) const;
    int    GetNextActiveRouteStopId(int current_parada_id) const;
    int    GetFirstActiveRouteStopId() const;
    bool   HasOnboardAlightingAt(int parada_id, bool closed_hours) const;
    bool   DoesStopNeedService(int parada_id, bool closed_hours) const;
    void   TriggerMissedStopWarning();
    void   ScheduleStopRequestForNextStop(bool closed_hours);
    void   AdvanceExpectedStopAfter(int parada_id, bool closed_hours);
    void   InitGLResources();

    void   ConfigureStopMetadata(BusStopState& stop) const;
    float  GetBaseTierWeight(StopFlowTier tier) const;
    void   ComputeStopWeights(double hour, const BusStopState& stop, float& out_board_w, float& out_alight_w) const;
    int    PickDestinationStop(size_t origin_idx, double hour);
    void   PopulateInitialWaiting(double current_hour, PropManager& props);
    void   SyncWaitingToTimeTarget(double current_hour, PropManager& props);
    void   PushAllStopCountsToProps(PropManager& props) const;
};

extern PassengerSystem g_Passengers;

#endif // _PASSENGERS_H
