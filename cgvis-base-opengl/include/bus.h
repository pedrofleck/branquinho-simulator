#ifndef _BUS_H
#define _BUS_H

#include <glm/vec4.hpp>
#include <glm/vec3.hpp>
#include <glm/mat4x4.hpp>

#include "collisions.h"

struct ObjModel;    // declaração antecipada no lugar de #include "scene.h"
struct SceneObject; // declaração antecipada no lugar de #include "scene.h"
struct GLFWwindow;

// Classe que encapsula o estado e a renderização do ônibus
class Bus
{
public:
    Bus();

    // Data
    glm::vec4 position;
    glm::vec3 scale;
    glm::vec4 forward_local;
    glm::vec4 up_local;
    float direction;
    float wheel_angle;
    float rear_wheel_angle;
    int turn;
    float air_resistance;
    float rolling_resistance;
    float engine_power;          // aceleração mínima do motor, em alta velocidade (m/s²)
    // Curva de potência constante (simula marcha reduzida automática):
    //   a_motor(v) = clamp(engine_specific_power / |v|, engine_power, engine_max_accel)
    float engine_specific_power; // potência por massa (W/kg = m²/s³)
    float engine_max_accel;      // aceleração máxima em baixa velocidade (limite de tração, m/s²)
    
    // Physics
    float speed;
    float steering_target;
    float steering_angle;
    float steering_rate;
    float pitch, yaw, roll;
    float pitch_target, yaw_target, roll_target;

    // Freio, câmbio e gravidade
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

    // Suspensão
    //   A carroceria é um sistema massa-mola-amortecedor em 3 graus de liberdade
    //   (altura "heave", pitch e roll), puxado em direção a alvos calculados a
    //   partir do terreno sob as rodas + efeitos inerciais (aceleração/curva).
    //   As rodas seguem o chão independentemente, deslocando-se no eixo Y local
    //   da carroceria (limitado pelo curso da suspensão).
    float heave, heave_target;               // altura do pivô da carroceria (nível do chão)
    float pivot_fraction;                    // posição do pivô (centro de massa) entre eixos: 0 = traseiro, 1 = dianteiro
    float body_pivot_z;                      // z local do pivô em unidades de mundo (calculado em UpdateSuspension)
    float heave_vel, pitch_vel, roll_vel;    // velocidades dos graus de liberdade da carroceria
    float heave_omega, heave_zeta;           // frequência natural (rad/s) e razão de amortecimento da altura
    float body_omega,  body_zeta;            // idem, para pitch e roll
    float squat_gain;                        // rad por m/s² de aceleração longitudinal (empina/afunda)
    float lean_gain;                         // rad por m/s² de aceleração lateral (inclina na curva)
    float max_body_angle;                    // limite dos alvos de pitch/roll (rad)
    float ride_height;                       // elevação da carroceria em repouso (mundo); rodas estendem para baixo
    float wheel_travel;                      // curso máximo da roda em torno do repouso (unid. locais)
    float wheel_offset_fl, wheel_offset_fr;  // deslocamento Y local de cada roda (aplicado em Draw)
    float wheel_offset_rl, wheel_offset_rr;
    float prev_speed;
    float longitudinal_accel;
    float lateral_accel;
    // Alvos do terreno no quadro anterior (para a velocidade do terreno, usada no amortecedor)
    float heave_terrain_prev, pitch_terrain_prev, roll_terrain_prev;
    bool  suspension_initialized;

    // Keys
    bool keyW;
    bool keyA;
    bool keyS;
    bool keyD;
    bool keySpace;              // freio de mão (segurar)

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

    // Retorna altura do terreno na roda
    float GetTerrainHeightAtWheel(const SceneObject& wheel);

    // Atualiza a posição do ônibus
    void UpdatePos(const double deltaT);

    // Atualiza carroceria (molas) e rodas (contato com o chão)
    void UpdateSuspension(const double deltaT);

    // Atualiza teclas
    void OnKey(int key, int action);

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
