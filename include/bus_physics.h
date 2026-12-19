// ============================================================================
// bus_physics.h - Física do ônibus com o Jolt Physics
//
// O Jolt simula o corpo rígido (massa, inércia, gravidade), a suspensão e o
// atrito dos pneus (WheeledVehicleController, sem trem de força próprio). O
// resto continua do jogo:
//   - chão: as rodas consultam Collisions::GetDriveableSurfaceHeight (terreno
//     com o degrau do meio-fio, pontes, quebra-molas e edições do F5) por um
//     testador de colisão próprio, sem cópia do terreno dentro do Jolt;
//   - tração: motor, embreagem e câmbio manual com embreagem e trocas automáticas
//     (BusDrivetrain, bus_drivetrain.h), integrados a cada passo; a força
//     resultante é aplicada no eixo traseiro e limitada pela aderência;
//   - meio-fio e guarda-corpos das pontes: Collisions::ResolveBusCurbCollision e
//     ResolveBusBridgeGuardrailCollision, aplicadas a cada passo de física;
//   - freios e freio de mão: torque nas rodas do Jolt.
//
// Espaço do corpo = espaço do modelo do ônibus em metros (modelo * escala):
// origem no eixo traseiro ao nível do chão, Y para cima e frente em -Z.
//
// A física roda em passo fixo (kStepHz) com acumulador do Δt real; a pose
// devolvida é interpolada entre os dois últimos passos. O job system é de uma
// thread só: com um único veículo não há o que paralelizar.
// ============================================================================

#ifndef _BUS_PHYSICS_H
#define _BUS_PHYSICS_H

#include <memory>

#include <glm/gtc/quaternion.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "bus_drivetrain.h"
#include "collisions.h"

// Dados fixos do ônibus, lidos do modelo na criação.
struct BusPhysicsSetup
{
    // Rodas na ordem FL, FR, RL, RR (dianteira/traseira, esquerda/direita)
    glm::vec3 wheel_center[4]; // centro de cada roda no espaço do corpo (m)
    float     wheel_radius;    // m
    float     wheel_width;     // m
    float     max_steer_angle; // esterço máximo das rodas dianteiras (rad)

    glm::vec3 body_min, body_max; // caixa da carroceria no espaço do corpo (m)
    glm::vec3 center_of_mass;     // no espaço do corpo (m)
    float     mass;               // kg
    float     brake_decel;        // desaceleração com o freio no máximo (m/s², se os pneus aguentarem)
    float     handbrake_decel;    // idem para o freio de mão (só rodas traseiras; trava as rodas)

    // Colisão com meio-fio e guarda-corpos (mesmos dados que bus.cpp usava antes)
    WheelCollider curb_wheels[4];
    BusBodyOBB    body_obb;
    glm::vec3     scale;
    glm::vec4     forward_local;
};

// Comandos do quadro (valem para todos os passos de física do quadro).
struct BusPhysicsInput
{
    float throttle    = 0.0f;  // pedal do acelerador, 0..1
    bool  engine_on   = false; // motor funcionando
    bool  cranking    = false; // dando partida
    int   gear        = 1;     // sentido: +1 à frente, -1 ré
    bool  block_drive = false; // rodas seguras parado (freio/freio de mão, burnout): embreagem aberta
    float brake       = 0.0f;  // 0..1 (fração do torque máximo dos freios)
    float handbrake   = 0.0f;  // 0..1, só nas rodas traseiras
    float steer_angle = 0.0f;  // rad, positivo para a esquerda

    // Resistências (m/s², ver Bus)
    float rolling_resistance    = 0.0f;
    float air_resistance        = 0.0f;
};

// Pose interpolada para desenhar e estado derivado.
struct BusPhysicsState
{
    glm::vec3 origin;            // origem do corpo no mundo (eixo traseiro, nível do chão)
    glm::quat rotation;          // orientação do corpo
    glm::vec3 linear_velocity;   // m/s
    glm::vec3 angular_velocity;  // rad/s
    float     suspension_length[4]; // comprimento atual de cada suspensão (m)
    float     attach_height;        // altura do ponto de fixação acima do centro da roda em repouso (m)
    bool      wheel_contact[4];
    glm::vec3 contact_position[4];

    // Trem de força (do último passo)
    float engine_rpm;
    float engine_load;   // fração do torque de plena carga injetada (0..1)
    int   gear;          // marcha engatada (1..BusDrivetrain::kNumGears; ré: 1)
    bool  neutral;       // nenhuma marcha transmitindo (troca em andamento ou embreagem aberta)
    float clutch;        // acoplamento da embreagem (0 = aberta, 1 = fechada)
};

class BusPhysics
{
public:
    static constexpr float kStepHz = 60.0f;

    BusPhysics();
    ~BusPhysics(); // imprime as estatísticas de tempo do passo

    // Cria o mundo, o corpo e o veículo na posição dada (origem do corpo e yaw) e
    // deixa a suspensão assentar com os freios puxados.
    void Create(const BusPhysicsSetup& setup, const glm::vec3& origin, float yaw);
    bool IsCreated() const;

    // Avança a simulação por dt segundos reais (0 = só atualiza a pose).
    void Update(float dt, const BusPhysicsInput& input);

    const BusPhysicsState& GetState() const;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

#endif // _BUS_PHYSICS_H
