#ifndef _BUS_H
#define _BUS_H

#include <glm/vec4.hpp>
#include <glm/vec3.hpp>
#include <glm/mat4x4.hpp>

#include <memory>

#include "collisions.h"

class BusPhysics;

struct ObjModel;    // declaração antecipada no lugar de #include "scene.h"
struct SceneObject; // declaração antecipada no lugar de #include "scene.h"
struct GLFWwindow;

// Classe que encapsula o estado e a renderização do ônibus
class Bus
{
public:
    Bus();
    ~Bus();

    // Data
    glm::vec4 position;
    glm::vec3 scale;
    glm::vec4 forward_local;
    glm::vec4 up_local;
    float wheel_angle;
    float rear_wheel_angle;
    int turn;
    float air_resistance;
    float rolling_resistance;

    // Motor, embreagem e câmbio manual com trocas automáticas (bus_drivetrain.h, no passo da física).
    // O pedal do acelerador sobe/desce em rampa; o resto é lido da física a cada quadro.
    float throttle_position;      // posição do pedal do acelerador (0..1)
    float throttle_rise_rate;     // 1/s ao pisar
    float throttle_release_rate;  // 1/s ao soltar
    bool  engine_cranking;        // dando partida (controlado por audio.cpp, como engine_on)
    float engine_rpm;             // rotação do motor (0 = parado)
    float engine_load;            // fração do torque de plena carga injetada (0..1)
    int   transmission_gear;      // marcha engatada (1..6; ré usa 1)
    bool  transmission_neutral;   // nenhuma marcha transmitindo (troca em andamento ou embreagem aberta)
    float clutch_engagement;      // embreagem automática: 0 = aberta, 1 = fechada
    
    // Physics
    float speed;
    float steering_target;
    float steering_angle;
    float steering_rate;
    float pitch, yaw, roll;

    // Freio, câmbio e gravidade
    //   gear = sentido de marcha (à frente/ré); a marcha engatada é transmission_gear.
    //   gear = +1 (marcha à frente): W acelera, S freia.
    //   gear = -1 (marcha à ré):     S acelera para trás, W freia.
    //   Parado com o pedal de freio pressionado, o ônibus fica travado (brake_hold).
    //   Continuando a segurar o freio por gear_change_delay segundos, a marcha é trocada
    //   automaticamente e a mesma tecla passa a ser o acelerador no sentido oposto.
    int   gear;
    bool  engine_on;            // motor ligado (tecla E, controlado por audio.cpp); desligado, o acelerador não age
    bool  throttle_active;      // acelerador efetivamente pressionado neste quadro (usado pelo som do motor)
    bool  brake_pedal_active;   // pedal de freio pressionado neste quadro (S à frente, W em ré; usado pelos sons de freio)
    float brake_force;         // desaceleração atual do freio (m/s²)
    float brake_max;            // limite da desaceleração do freio (m/s²)
    float brake_rise_rate;      // aumento do freio com o pedal pressionado (m/s³)
    float brake_release_rate;   // queda do freio ao soltar o pedal (m/s³), mais rápida
    bool  brake_hold;           // parado com o freio pressionado: não se move
    float brake_hold_time;      // tempo (s) parado com o freio pressionado
    float gear_change_delay;    // tempo (s) parado segurando o freio até engatar a marcha oposta
    // Freio de mão (Espaço, alternar): trava o veículo parado até apertar Espaço novamente ou acelerar.
    bool  handbrake_engaged;
    bool  handbrake_active;
    bool  is_burnout_active;
    float handbrake_force;      // desaceleração atual do freio de mão (m/s²)
    float handbrake_max;        // limite da desaceleração do freio de mão (m/s²)
    float handbrake_rise_rate;  // aumento com a tecla pressionada (m/s³)
    float handbrake_release_rate; // queda ao soltar a tecla (m/s³)
    float gravity;              // aceleração da gravidade (m/s²)
    float terrain_pitch;        // inclinação longitudinal do terreno sob o ônibus (rad, + = frente mais alta)
    BusStopStatus stop_status;  // estado atual de parada em zona_parada
    bool          is_at_bus_stop; // true quando as 4 rodas estiverem sobre um prop zona_parada
    int           passenger_count; // quantidade atual de passageiros dentro do ônibus
    bool          stop_requested;  // true quando o botão vermelho de parada solicitada estiver aceso

    // Portas (lado direito, duas folhas cada, abrindo para fora em torno das colunas):
    //   dianteira = externo_Porta1 + externo_Porta2 (embarque)
    //   traseira  = externo_Porta3 + externo_Porta4 (desembarque)
    // *_door_open vai de 0 (fechada) a 1 (aberta) a uma taxa de 1/door_travel_time por segundo,
    // seguindo os alvos definidos pelo sistema de passageiros (SetDoorTargets).
    float front_door_open;
    float rear_door_open;
    bool  front_door_target;
    bool  rear_door_target;
    float door_travel_time;          // tempo (s) para abrir ou fechar completamente
    float front_door_max_angle;      // ângulo (rad) de cada folha totalmente aberta
    float rear_door_max_angle;

    // Física (Jolt, ver bus_physics.h): corpo rígido, suspensão e pneus.
    //   position/yaw/pitch/roll são lidos da pose do corpo a cada quadro;
    //   pitch e roll giram em torno do pivô (0, 0, body_pivot_z), no meio do entre-eixos.
    float mass;                              // kg
    float pivot_fraction;                    // posição do pivô entre eixos: 0 = traseiro, 1 = dianteiro
    float body_pivot_z;                      // z local do pivô em unidades de mundo
    float wheel_offset_fl, wheel_offset_fr;  // deslocamento Y local de cada roda (aplicado em Draw)
    float wheel_offset_rl, wheel_offset_rr;
    float prev_speed;
    float longitudinal_accel;                // m/s², + = acelerando para a frente (suavizada)
    float lateral_accel;                     // m/s², + = curva para a esquerda

    // Comandos contínuos do motorista neste quadro (preenchidos pela camada de entrada,
    // input::Action::Throttle / BrakeReverse / Steer / Handbrake) e lidos em UpdatePos.
    //   throttle       = pedal "à frente" (0..1): acelera em D, freia em R
    //   brake_reverse  = pedal "para trás" (0..1): freia em D, acelera em R
    //   steer          = direção (-1 esquerda .. +1 direita)
    //   handbrake_held = freio de mão segurado (com o acelerador, faz burnout)
    struct Controls
    {
        float throttle       = 0.0f;
        float brake_reverse  = 0.0f;
        float steer          = 0.0f;
        bool  handbrake_held = false;
    };
    Controls controls;

    // Estado dos faróis frontais:
    //   headlight_state (tecla L):
    //     0 = Desligado
    //     1 = Luz menor do meio (_tex_electric__emissive_)
    //     2 = Farol principal maior (_tex_low_beam__emissive_)
    //   Luz alta separada (_tex_high_beam__emissive_, tecla P):
    //     Pisca ao dar um toque rápido em P; se segurar P, trava acesa até apertar P novamente.
    enum BlinkerMode
    {
        BLINKER_OFF    = 0,
        BLINKER_LEFT   = 1,
        BLINKER_RIGHT  = 2,
        BLINKER_HAZARD = 3
    };

    int         headlight_state;
    bool        main_headlight_on;
    bool        high_beam_held;
    bool        high_beam_latched;
    bool        high_beam_ignore_hold;
    double      high_beam_press_time;
    bool        brake_lights_active;
    bool        reverse_light_active;
    BlinkerMode blinker_mode;
    double      blinker_timer;
    bool        blinker_turned;
    float       blinker_yaw_accum;

    // Retorna true se o farol separado de luz alta estiver ativo (piscando ou travado aceso)
    bool IsHighBeamActive() const { return high_beam_held || high_beam_latched; }
    bool IsBrakeLightActive() const { return brake_lights_active; }
    bool IsReverseLightActive() const { return reverse_light_active; }
    bool IsBlinkerFlashOn() const;
    bool IsLeftBlinkerLit() const;
    bool IsRightBlinkerLit() const;

    // Atualiza comandos, física e estado do ônibus
    void UpdatePos(const double deltaT);

    // Comandos pontuais do motorista
    void ToggleHandbrake();                    // puxa/solta o freio de mão
    void ToggleMainHeadlight();                // farol principal (só com o motor ligado)
    void HighBeamPress();                      // luz alta: acende ao apertar; segurando 0.25 s trava acesa
    void HighBeamRelease();                    //   ao soltar, apaga (se não travou)
    void ToggleBlinker(BlinkerMode mode);      // pisca esquerda/direita ou alerta (liga/desliga)

    // Retorna a matriz Model computada via matrices.h
    glm::mat4 GetModelMatrix() const;

    // Ponto central do ônibus em coordenadas de mundo (alvo da câmera orbital)
    glm::vec4 GetCenterGlobal() const;

    // Renderiza as partes opacas do ônibus (exterior_only pula formas internas pesadas em reflexos)
    void Draw(ObjModel& model, bool exterior_only = false);

    // Renderiza os vidros translúcidos (com blending); chamar depois de toda a cena opaca
    void DrawGlass(ObjModel& model);

    void SetPassengerCount(int count);
    int  GetPassengerCount() const { return passenger_count; }
    void SetStopRequested(bool req);
    bool IsStopRequested() const { return stop_requested; }

    // Portas: alvos (aberta/fechada), animação baseada em deltaT e consulta de estado
    void SetDoorTargets(bool front_open, bool rear_open);
    void UpdateDoors(const double deltaT);
    bool IsFrontDoorFullyOpen() const { return front_door_target && front_door_open >= 1.0f; }
    bool IsRearDoorFullyOpen() const { return rear_door_target && rear_door_open >= 1.0f; }

    // Centro do topo de uma folha de porta (0-1 = dianteira, 2-3 = traseira), no referencial
    // do modelo e já com a abertura atual (usado como posição do som das portas).
    // Retorna false se a folha não existir no modelo carregado.
    bool GetDoorLeafTopLocal(int leaf, glm::vec4& out_local) const;

    // Ponteiros do painel (17.230\VW_VELOC e 17.230\VW_RPM): ângulo atual (rad, sentido
    // horário visto pelo motorista, a partir da posição de repouso do modelo), suavizado.
    float speedometer_angle;
    float tachometer_angle;
    // Atualiza os ponteiros a partir da velocidade do ônibus e do giro do motor (rpm; 0 = desligado)
    void UpdateGauges(const double deltaT, float engine_rpm);

    bool GetLastBadgeScreenPos(float& out_ndc_x, float& out_ndc_y, float& out_radius_px) const;

    // Renderiza o ícone redondo flutuante com a lotação atual do ônibus
    void DrawPassengerBadge(
        GLFWwindow*      window,
        const glm::mat4& view,
        const glm::mat4& projection,
        bool             is_bumper_cam
    ) const;

private:
    // Cria a física na pose atual (position/yaw) na primeira atualização
    void EnsurePhysics();
    // Copia a pose interpolada da física para position/yaw/pitch/roll e derivados
    void ApplyPhysicsState(float dt);
    std::unique_ptr<BusPhysics> physics;

    // Desenha os materiais opacos (translucent = false) ou só os translúcidos (true)
    void DrawParts(ObjModel& model, bool translucent, bool exterior_only = false);

    // Pivô de um ponteiro: ponto central (vértice compartilhado por várias faces) e eixo
    // de rotação, dado pela aresta solta ("l" no .obj) que sai dele na direção do painel.
    struct GaugeNeedle
    {
        bool      valid = false;
        glm::vec3 pivot = glm::vec3(0.0f);
        glm::vec4 axis  = glm::vec4(0.0f, 0.0f, 1.0f, 0.0f); // aponta do painel para o motorista
    };
    bool        gauges_initialized;
    GaugeNeedle speedometer_needle;
    GaugeNeedle tachometer_needle;
    void InitGaugeNeedles(const ObjModel& model);

    mutable bool  last_badge_valid;
    mutable float last_badge_mid_x;
    mutable float last_badge_y;
    mutable float last_badge_radius_px;
};

// Instância global do ônibus
extern Bus g_Bus;

#endif // _BUS_H
