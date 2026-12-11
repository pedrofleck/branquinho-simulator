// ============================================================================
// bus.cpp - Entidade do ônibus "Branquinho" (Mascarello Gran Midi)
//
// Responsável pelo estado do veículo na cena (posição, escala e, futuramente,
// orientação/velocidade) e pela composição da sua matriz Model:
//
//     M_bus = Translate(pos) * Rotate_Y(yaw) * Translate(pivot) * Rotate_X(pitch)
//           * Rotate_Z(roll) * Translate(-pivot) * Scale(s)
//
// Modelo exportado do Blender em .obj usando Y up e -Z forward.
// A origem do modelo fica no eixo traseiro, ao nível do chão (base das rodas):
// o carregamento (scene.cpp, MoveBusOriginToRearAxle) translada os vértices para isso.
// Também desenha todas as shapes do ObjModel do ônibus, material por material,
// enviando a matriz Model e os parâmetros da tabela de bus_materials.cpp aos shaders
// (Draw: partes opacas; DrawGlass: vidros translúcidos, no fim da cena).
//
// Todas as transformações usam exclusivamente as funções de "matrices.h".
// ============================================================================

#include "bus.h"

#include <cstdio>
#include <cmath>
#include <algorithm>
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

#include "scene.h"
#include "bus_materials.h"
#include "matrices.h"
#include "collisions.h"
#include "mirrors.h"

void TextRendering_DrawPassengerBadge(
    GLFWwindow* window,
    float       ndc_x,
    float       ndc_y,
    float       radius_px,
    int         count,
    float       r,
    float       g,
    float       b,
    float       alpha
);

void TextRendering_DrawCircleIndicator(
    GLFWwindow* window,
    float       ndc_x,
    float       ndc_y,
    float       radius_px,
    float       r,
    float       g,
    float       b,
    float       alpha
);

Bus g_Bus;

Bus::Bus(){
    position = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    scale = glm::vec3(1.0f, 1.0f, 1.0f);
    forward_local = glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);
    up_local = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
    direction = 0.0f;
    wheel_angle = 0.0f;
    rear_wheel_angle = 0.0f;
    speedometer_angle = 0.0f;
    tachometer_angle  = 0.0f;
    gauges_initialized = false;
    turn = 0;
    air_resistance = 0.002f;
    rolling_resistance = 0.5f;
    engine_power = 2.0f;
    engine_specific_power = 15.0f; // ~220 kW / 15 t, típico de um ônibus urbano
    engine_max_accel      = 4.0f;  // sobe rampas de até ~20° em baixa velocidade

    // Physics
    speed = 0.0f;
    steering_target = 0.0f;
    steering_angle = 0.0f;
    steering_rate = 5.0f;
    pitch = 0.0f;
    yaw = 0.0f;
    roll = 0.0f;
    pitch_target = 0.0f;
    yaw_target = 0.0f;
    roll_target = 0.0f;

    // Freio, câmbio e gravidade
    gear               = 1;
    engine_on          = false;
    throttle_active    = false;
    brake_pedal_active = false;
    brake_force       = 0.0f;
    brake_max          = 6.0f;   // ~0.6 g
    brake_rise_rate    = 10.0f;   // Velocidade para atingir o máximo
    brake_release_rate = 12.0f;  // zera em ~0.5 s ao soltar
    brake_hold         = false;
    brake_hold_time    = 0.0f;
    gear_change_delay  = 0.25f;  // breve pausa parado antes de engatar a marcha oposta
    handbrake_engaged      = true;
    handbrake_active       = true;
    is_burnout_active      = false;
    handbrake_force        = 0.0f;
    handbrake_max          = 12.0f;  // trava firme em qualquer rampa
    handbrake_rise_rate    = 20.0f;  // atinge o máximo em ~0.35 s
    handbrake_release_rate = 20.0f;
    gravity            = 9.81f;
    terrain_pitch      = 0.0f;

    // Suspensão
    heave        = 0.0f;
    heave_target = 0.0f;
    heave_vel    = 0.0f;
    pitch_vel    = 0.0f;
    roll_vel     = 0.0f;
    pivot_fraction = 0.5f;  // meio do entre-eixos
    body_pivot_z = 0.0f;
    heave_omega  = 16.0f;
    heave_zeta   = 0.65f;
    body_omega   = 14.0f;
    body_zeta    = 0.6f;
    squat_gain   = 0.002f;
    lean_gain    = 0.008f;
    max_body_angle = 0.5f;
    ride_height  = 0.06f;
    wheel_travel = 0.2f;
    wheel_offset_fl = wheel_offset_fr = 0.0f;
    wheel_offset_rl = wheel_offset_rr = 0.0f;
    prev_speed   = 0.0f;
    longitudinal_accel = 0.0f;
    lateral_accel      = 0.0f;
    heave_terrain_prev = pitch_terrain_prev = roll_terrain_prev = 0.0f;
    suspension_initialized = false;

    // Keys & Headlights
    keyW = false;
    keyA = false;
    keyS = false;
    keyD = false;
    keySpace = false;
    headlight_state       = 0;
    main_headlight_on     = false;
    high_beam_held        = false;
    high_beam_latched     = false;
    high_beam_ignore_hold = false;
    high_beam_press_time  = 0.0;
    brake_lights_active   = false;
    reverse_light_active  = false;
    blinker_mode          = BLINKER_OFF;
    blinker_timer         = 0.0;
    blinker_turned        = false;
    blinker_yaw_accum     = 0.0f;
    is_at_bus_stop        = false;
    passenger_count       = 0;
    stop_requested        = false;
    front_door_open       = 0.0f;
    rear_door_open        = 0.0f;
    front_door_target     = false;
    rear_door_target      = false;
    door_travel_time      = 1.4f;
    front_door_max_angle  = 1.50f; // ~86°
    rear_door_max_angle   = 1.50f;
    last_badge_valid      = false;
    last_badge_mid_x      = 0.0f;
    last_badge_y          = 0.88f;
    last_badge_radius_px  = 21.0f;
}

void Bus::OnKey(int key, int action){
    bool isPressed = false;
    if (action == GLFW_PRESS || action == GLFW_REPEAT) isPressed = true;
    else if (action == GLFW_RELEASE) isPressed = false;

    if (key == GLFW_KEY_W){
        keyW = isPressed;
    } else if (key == GLFW_KEY_S){
        keyS = isPressed;
    } else if (key == GLFW_KEY_A){
        keyA = isPressed;
    } else if (key == GLFW_KEY_D){
        keyD = isPressed;
    } else if (key == GLFW_KEY_SPACE){
        if (action == GLFW_PRESS)
        {
            handbrake_engaged = !handbrake_engaged;
            printf("Freio de mao (Espaco): %s\n", handbrake_engaged ? "PUXADO" : "SOLTO");
        }
        keySpace = isPressed;
    }

    // Teclas 1 (pisca esquerda), 2 (pisca-alerta) e 3 (pisca direita)
    if (action == GLFW_PRESS)
    {
        if (key == GLFW_KEY_1)
        {
            if (blinker_mode != BLINKER_HAZARD)
            {
                blinker_mode      = (blinker_mode == BLINKER_LEFT) ? BLINKER_OFF : BLINKER_LEFT;
                blinker_timer     = 0.0;
                blinker_turned    = false;
                blinker_yaw_accum = 0.0f;
                printf("Pisca esquerda (1): %s\n", blinker_mode == BLINKER_LEFT ? "LIGADO" : "DESLIGADO");
            }
        }
        else if (key == GLFW_KEY_3)
        {
            if (blinker_mode != BLINKER_HAZARD)
            {
                blinker_mode      = (blinker_mode == BLINKER_RIGHT) ? BLINKER_OFF : BLINKER_RIGHT;
                blinker_timer     = 0.0;
                blinker_turned    = false;
                blinker_yaw_accum = 0.0f;
                printf("Pisca direita (3): %s\n", blinker_mode == BLINKER_RIGHT ? "LIGADO" : "DESLIGADO");
            }
        }
        else if (key == GLFW_KEY_2)
        {
            blinker_mode      = (blinker_mode == BLINKER_HAZARD) ? BLINKER_OFF : BLINKER_HAZARD;
            blinker_timer     = 0.0;
            blinker_turned    = false;
            blinker_yaw_accum = 0.0f;
            printf("Pisca-alerta (2): %s\n", blinker_mode == BLINKER_HAZARD ? "LIGADO" : "DESLIGADO");
        }
    }

    // Tecla L alterna apenas o farol principal (a luz menor do meio fica ligada com o motor)
    if (key == GLFW_KEY_L && action == GLFW_PRESS)
    {
        if (!engine_on)
        {
            printf("Farois do onibus (L): ligue o motor primeiro (E).\n");
        }
        else
        {
            main_headlight_on = !main_headlight_on;
            headlight_state   = main_headlight_on ? 2 : 1;
            printf("Farol principal (L): %s\n", main_headlight_on ? "LIGADO" : "DESLIGADO");
        }
    }

    // Tecla P controla o farol separado de Luz Alta (emissive_highbeam):
    //   - Toque curto: pisca a luz alta enquanto P está pressionada e apaga ao soltar.
    //   - Segurar P: trava a luz alta acesa continuamente até que P seja pressionada novamente.
    if (key == GLFW_KEY_P)
    {
        if (action == GLFW_PRESS)
        {
            if (high_beam_latched)
            {
                // Já estava travada acesa: apertar P novamente desliga a luz alta
                high_beam_latched     = false;
                high_beam_held        = false;
                high_beam_ignore_hold = true;
                printf("Luz Alta (P): DESLIGADA\n");
            }
            else
            {
                // Estava desligada: acende imediatamente (para piscar ou iniciar segurar)
                high_beam_held        = true;
                high_beam_ignore_hold = false;
                high_beam_press_time  = glfwGetTime();
            }
        }
        else if (action == GLFW_REPEAT)
        {
            if (!high_beam_ignore_hold && !high_beam_latched)
            {
                high_beam_latched = true;
                printf("Luz Alta (P): TRAVADA ACESA\n");
            }
        }
        else if (action == GLFW_RELEASE)
        {
            high_beam_held        = false;
            high_beam_ignore_hold = false;
        }
    }
}

// Centro da roda e raio, em coordenadas locais do modelo
static glm::vec3 WheelCenter(const SceneObject& w) { return (w.bbox_max + w.bbox_min) * 0.5f; }

// Volante (17.230\VW_Volante_Volks): o centro da caixa envolvente coincide com o centro
// do aro (diferença < 2 mm, conferida por ajuste de círculo nos vértices do aro). O eixo
// da coluna é a normal do plano do aro (componente principal de menor variância):
// (0, 0.8013, 0.5983), ou seja, inclinado 36.75° da vertical em direção ao motorista (+Z).
// kSteeringRatio: relação de direção (giro do volante / giro das rodas). Com o limite de
// 0.6 rad nas rodas e relação 10, o volante gira até 6 rad (~1 volta para cada lado).
static const char* const kSteeringWheelShape = "17.230\\VW_Volante_Volks";
static const glm::vec4   kSteeringColumnAxis = glm::vec4(0.0f, 0.8013f, 0.5983f, 0.0f);
static const float       kSteeringRatio      = 10.0f;

// ----------------------------------------------------------------------------
// Ponteiros do painel: velocímetro (VW_VELOC) e conta-giros (VW_RPM)
//
// Cada ponteiro tem um vértice central compartilhado por várias faces (o cubo do
// ponteiro) e uma aresta solta ("l" no .obj) que sai dele na direção do painel:
// essa aresta é o eixo de rotação. Pivô e eixo são lidos do modelo em InitGaugeNeedles.
//
// Escalas: ângulos das marcações do mostrador (graus, sentido horário a partir das
// 12 h, como vistos pelo motorista), medidos em texture/InstrumentalVolksOFF.png em
// torno do ponto onde o pivô 3D de cada ponteiro cai na textura (UV). As escalas não
// são uniformes no início (0–20 km/h e 0–500 rpm são comprimidos), por isso a
// interpolação é linear por partes. kRest*Deg é a direção do ponteiro no modelo
// (batente, ~2,7° abaixo do zero).
// ----------------------------------------------------------------------------
struct GaugeMark { float value; float angle_deg; };

static const char* const kSpeedometerShape = "17.230\\VW_VELOC";
static const char* const kTachometerShape  = "17.230\\VW_RPM";

static const float     kSpeedometerRestDeg = -136.6f;
static const GaugeMark kSpeedometerMarks[] = {      // km/h
    {   0.0f, -133.9f }, {  10.0f, -116.4f }, {  20.0f, -100.9f }, {  30.0f, -79.8f },
    {  40.0f,  -59.0f }, {  50.0f,  -36.5f }, {  60.0f,  -15.1f }, {  70.0f,   7.8f },
    {  80.0f,   29.0f }, { 100.0f,   72.4f }, { 110.0f,   95.1f }, { 120.0f, 115.8f },
    { 125.0f,  126.2f },
};

static const float     kTachometerRestDeg = -131.4f;
static const GaugeMark kTachometerMarks[] = {       // rpm (mostrador em 1/min x 100)
    {    0.0f, -128.8f }, {  500.0f, -111.8f }, {  750.0f, -90.0f }, { 1000.0f, -67.4f },
    { 1250.0f,  -44.8f }, { 1500.0f,  -23.1f }, { 1750.0f,  -1.2f }, { 2000.0f,  19.6f },
    { 2250.0f,   41.8f }, { 2500.0f,   60.7f }, { 2750.0f,  77.4f }, { 3000.0f,  97.6f },
    { 3250.0f,  115.8f }, { 3500.0f,  137.5f },
};

static const float kGaugeNeedleTau = 0.12f; // constante de tempo (s) da inércia dos ponteiros

// Ângulo (rad, horário a partir do repouso) para um valor, interpolando as marcações
template <size_t N>
static float GaugeAngle(const GaugeMark (&marks)[N], float rest_deg, float value)
{
    float deg = marks[0].angle_deg;
    if (value >= marks[N - 1].value)
        deg = marks[N - 1].angle_deg;
    else
    {
        for (size_t i = 1; i < N; ++i)
        {
            if (value <= marks[i].value)
            {
                const float t = (value - marks[i - 1].value) / (marks[i].value - marks[i - 1].value);
                deg = marks[i - 1].angle_deg + std::max(0.0f, t) * (marks[i].angle_deg - marks[i - 1].angle_deg);
                break;
            }
        }
    }
    return (deg - rest_deg) * 3.14159265f / 180.0f;
}

void Bus::InitGaugeNeedles(const ObjModel& model)
{
    gauges_initialized = true;

    for (const tinyobj::shape_t& shape : model.shapes)
    {
        GaugeNeedle* needle = nullptr;
        if      (shape.name == kSpeedometerShape) needle = &speedometer_needle;
        else if (shape.name == kTachometerShape)  needle = &tachometer_needle;
        if (!needle)
            continue;

        if (shape.lines.indices.size() < 2)
        {
            fprintf(stderr, "AVISO: ponteiro %s sem aresta de pivo; ficara parado.\n", shape.name.c_str());
            continue;
        }

        // Extremo da aresta que pertence a mais faces = centro do ponteiro; o outro fica no painel
        const int a = shape.lines.indices[0].vertex_index;
        const int b = shape.lines.indices[1].vertex_index;
        int count_a = 0, count_b = 0;
        for (const tinyobj::index_t& idx : shape.mesh.indices)
        {
            if (idx.vertex_index == a) ++count_a;
            if (idx.vertex_index == b) ++count_b;
        }
        const int hub   = (count_a >= count_b) ? a : b;
        const int panel = (hub == a) ? b : a;

        const std::vector<float>& v = model.attrib.vertices;
        const glm::vec3 p_hub  (v[3 * hub],   v[3 * hub + 1],   v[3 * hub + 2]);
        const glm::vec3 p_panel(v[3 * panel], v[3 * panel + 1], v[3 * panel + 2]);
        const glm::vec3 d = p_hub - p_panel;
        const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
        if (len < 1e-7f)
            continue;

        needle->pivot = p_hub;
        needle->axis  = glm::vec4(d.x / len, d.y / len, d.z / len, 0.0f);
        needle->valid = true;
    }
}

void Bus::UpdateGauges(const double deltaT, float engine_rpm)
{
    const float speed_kmh = std::fabs(speed) * 3.6f;
    const float target_speed = GaugeAngle(kSpeedometerMarks, kSpeedometerRestDeg, speed_kmh);
    // Motor desligado (rpm = 0): o ponteiro volta ao batente
    const float target_rpm = (engine_rpm > 0.0f)
                           ? GaugeAngle(kTachometerMarks, kTachometerRestDeg, engine_rpm)
                           : 0.0f;

    // Aproximação exponencial independente da taxa de quadros
    const float alpha = 1.0f - std::exp(-(float)deltaT / kGaugeNeedleTau);
    speedometer_angle += (target_speed - speedometer_angle) * alpha;
    tachometer_angle  += (target_rpm   - tachometer_angle)  * alpha;
}
static float     WheelRadius(const SceneObject& w) { return (w.bbox_max.y - w.bbox_min.y) * 0.5f; }

// Mola amortecida de 2ª ordem (Euler semi-implícito):
//   x'' = omega² (alvo - x) - 2 zeta omega (x' - alvo')
// O amortecedor age sobre a velocidade RELATIVA ao alvo (como um amortecedor real,
// que fica entre carroceria e roda). Assim, quando o alvo se move a taxa constante
// (subida/descida), não sobra erro em regime: a carroceria acompanha sem comprimir
// nem esticar a suspensão.
static void SpringDamper(float& x, float& v, float target, float target_vel,
                         float omega, float zeta, float dt)
{
    const float k = omega * omega;
    const float c = 2.0f * zeta * omega;
    v += (k * (target - x) - c * (v - target_vel)) * dt;
    x += v * dt;
}

float Bus::GetTerrainHeightAtWheel(const SceneObject& wheel){
    // Projeção horizontal do centro da roda (só yaw + escala; pitch/roll pouco
    // alteram o XZ e incluí-los criaria realimentação com a própria suspensão)
    glm::vec3 c = WheelCenter(wheel);
    glm::vec4 c_world = Matrix_Translate(position.x, 0.0f, position.z)
                      * Matrix_Rotate_Y(yaw)
                      * Matrix_Scale(scale.x, scale.y, scale.z)
                      * glm::vec4(c.x, c.y, c.z, 1.0f);

    return Collisions::GetDriveableSurfaceHeight(
        c_world.x, c_world.z,
        suspension_initialized ? position.y : 1e9f
    );
}

void Bus::UpdateSuspension(double deltaT){
    const float dt = (float)deltaT;
    if (dt <= 0.0f) return;

    const SceneObject& wheel_fl = g_VirtualScene["wheel_fl"];
    const SceneObject& wheel_fr = g_VirtualScene["wheel_fr"];
    const SceneObject& wheel_rl = g_VirtualScene["wheel_rl"];
    const SceneObject& wheel_rr = g_VirtualScene["wheel_rr"];

    // --- 1. Geometria do chassi (a partir das bounding boxes das rodas) ---
    const glm::vec3 c_fl = WheelCenter(wheel_fl), c_fr = WheelCenter(wheel_fr);
    const glm::vec3 c_rl = WheelCenter(wheel_rl), c_rr = WheelCenter(wheel_rr);
    const float z_front = 0.5f * (c_fl.z + c_fr.z);
    const float z_rear  = 0.5f * (c_rl.z + c_rr.z);
    const float wheel_base  = std::abs(z_front - z_rear) * scale.z;
    const float track_front = std::abs(c_fr.x - c_fl.x) * scale.x;
    const float track_rear  = std::abs(c_rr.x - c_rl.x) * scale.x;
    const float track_width = 0.5f * (track_front + track_rear);

    // --- 2. Altura do terreno sob cada roda ---
    const float h_fl = GetTerrainHeightAtWheel(wheel_fl);
    const float h_fr = GetTerrainHeightAtWheel(wheel_fr);
    const float h_rl = GetTerrainHeightAtWheel(wheel_rl);
    const float h_rr = GetTerrainHeightAtWheel(wheel_rr);
    const float h_front = 0.5f * (h_fl + h_fr);
    const float h_rear  = 0.5f * (h_rl + h_rr);
    const float h_left  = 0.5f * (h_fl + h_rl);
    const float h_right = 0.5f * (h_fr + h_rr);

    // --- 3. Alvos da carroceria: plano do terreno + efeitos inerciais ---
    // Aceleração longitudinal: acelerar empina o nariz (pitch +), frear afunda (pitch -)
    const float accel = (speed - prev_speed) / dt;
    prev_speed = speed;
    // Aceleração lateral (centrípeta): v * taxa de giro. Positiva ao virar à esquerda;
    // a carroceria inclina para fora da curva (lado direito desce => roll -)
    const float yaw_rate = speed * std::tan(steering_angle) / wheel_base;
    const float lat_acc  = speed * yaw_rate;
    longitudinal_accel   = accel;
    lateral_accel        = lat_acc;

    // Parte que vem do terreno (o que as rodas "carregam") ...
    const float pitch_terrain = std::atan2(h_front - h_rear, wheel_base);
    const float roll_terrain  = std::atan2(h_right - h_left, track_width);
    terrain_pitch = pitch_terrain; // usado pela gravidade em UpdatePos (quadro seguinte)
    // ... e parte inercial (forças sobre a carroceria, não movem o "chão" do amortecedor)
    const float pitch_inertial = squat_gain * accel;
    const float roll_inertial  = -lean_gain * lat_acc;

    // Pivô da carroceria (aprox. centro de massa) entre os eixos. Pitch e roll
    // giram em torno dele, então sob aceleração a frente sobe e a traseira desce.
    // A altura alvo é a do plano do terreno nesse ponto, mais a altura de rodagem.
    body_pivot_z = (z_rear + (z_front - z_rear) * pivot_fraction) * scale.z;
    const float heave_terrain = h_rear + (h_front - h_rear) * pivot_fraction + ride_height;

    pitch_target = glm::clamp(pitch_terrain + pitch_inertial, -max_body_angle, max_body_angle);
    roll_target  = glm::clamp(roll_terrain  + roll_inertial,  -max_body_angle, max_body_angle);
    heave_target = heave_terrain;

    // No primeiro quadro, posiciona a carroceria direto no repouso (sem "queda")
    if (!suspension_initialized)
    {
        heave = heave_target;
        pitch = pitch_target;
        roll  = roll_target;
        heave_vel = pitch_vel = roll_vel = 0.0f;
        heave_terrain_prev = heave_terrain;
        pitch_terrain_prev = pitch_terrain;
        roll_terrain_prev  = roll_terrain;
        suspension_initialized = true;
    }

    // Velocidade com que o terreno se move sob o ônibus neste quadro
    // (ex.: subindo uma rampa, heave_terrain_vel = speed * inclinação)
    const float heave_terrain_vel = (heave_terrain - heave_terrain_prev) / dt;
    const float pitch_terrain_vel = (pitch_terrain - pitch_terrain_prev) / dt;
    const float roll_terrain_vel  = (roll_terrain  - roll_terrain_prev)  / dt;

    // --- 4. Integração das molas da carroceria, com sub-passos fixos de ~5 ms
    //        para manter a estabilidade mesmo com FPS baixo. O alvo do terreno é
    //        interpolado entre o quadro anterior e o atual dentro dos sub-passos ---
    const int   steps = std::min(200, std::max(1, (int)std::ceil(dt / 0.005f)));
    const float h     = dt / steps;
    for (int i = 0; i < steps; ++i)
    {
        const float s = (float)(i + 1) / steps;
        const float heave_t = heave_terrain_prev + (heave_terrain - heave_terrain_prev) * s;
        const float pitch_t = glm::clamp(pitch_terrain_prev + (pitch_terrain - pitch_terrain_prev) * s
                                         + pitch_inertial, -max_body_angle, max_body_angle);
        const float roll_t  = glm::clamp(roll_terrain_prev  + (roll_terrain  - roll_terrain_prev)  * s
                                         + roll_inertial,  -max_body_angle, max_body_angle);

        SpringDamper(heave, heave_vel, heave_t, heave_terrain_vel, heave_omega, heave_zeta, h);
        SpringDamper(pitch, pitch_vel, pitch_t, pitch_terrain_vel, body_omega,  body_zeta,  h);
        SpringDamper(roll,  roll_vel,  roll_t,  roll_terrain_vel,  body_omega,  body_zeta,  h);
    }
    heave_terrain_prev = heave_terrain;
    pitch_terrain_prev = pitch_terrain;
    roll_terrain_prev  = roll_terrain;
    position.y = heave;
    position.w = 1.0f;

    // --- 5. Rodas: com a pose final da carroceria, desloca cada roda no Y local
    //        até tocar o chão, limitado pelo curso da suspensão ---
    const glm::mat4 M = GetModelMatrix();
    auto WheelOffset = [&](const SceneObject& w, float ground) {
        const glm::vec3 c = WheelCenter(w);
        const float     r = WheelRadius(w);
        const glm::vec4 c_world = M * glm::vec4(c.x, c.y, c.z, 1.0f);
        // Quanto o centro precisa subir (+) ou descer (-) para a roda tocar o chão.
        // Divide pela escala para voltar a unidades locais (inclinação é pequena, cos ~ 1)
        // Em repouso a roda fica estendida em -ride_height; o curso é centrado nesse ponto.
        const float dy_world = (ground + r * scale.y) - c_world.y;
        const float rest     = -ride_height / scale.y;
        return glm::clamp(dy_world / scale.y, rest - wheel_travel, rest + wheel_travel);
    };
    wheel_offset_fl = WheelOffset(wheel_fl, h_fl);
    wheel_offset_fr = WheelOffset(wheel_fr, h_fr);
    wheel_offset_rl = WheelOffset(wheel_rl, h_rl);
    wheel_offset_rr = WheelOffset(wheel_rr, h_rr);
}

void Bus::UpdatePos(double deltaT){
    // Se o jogador estiver segurando a tecla P por mais de 0.25s, trava a Luz Alta ligada
    if (high_beam_held && !high_beam_latched && !high_beam_ignore_hold)
    {
        if (glfwGetTime() - high_beam_press_time >= 0.25)
        {
            high_beam_latched = true;
            printf("Luz Alta (P): TRAVADA ACESA\n");
        }
    }

    const float dt = (float)deltaT;

    // --- Pedais conforme a marcha: em ré, S acelera e W freia ---
    bool throttle_pedal = (gear > 0) ? keyW : keyS;
    bool brake_pedal    = (gear > 0) ? keyS : keyW;
    // Soltou o freio com o ônibus travado: libera
    if (brake_hold && !brake_pedal)
    {
        brake_hold      = false;
        brake_hold_time = 0.0f;
    }

    // Parado e ainda segurando só o freio: após uma breve pausa, engata a marcha oposta.
    // A tecla segurada passa a ser o acelerador, sem precisar soltá-la e pressionar de novo.
    if (brake_hold && brake_pedal && !throttle_pedal)
    {
        brake_hold_time += dt;
        if (brake_hold_time >= gear_change_delay)
        {
            gear            = -gear;
            brake_hold      = false;
            brake_hold_time = 0.0f;
            std::swap(throttle_pedal, brake_pedal);
            printf("Cambio: %s\n", gear > 0 ? "MARCHA A FRENTE (D)" : "MARCHA A RE (R)");
        }
    }

    // Motor desligado (tecla E): o pedal do acelerador não tem efeito
    throttle_active = throttle_pedal && engine_on;
    // Pedal de freio após a troca automática de marcha (ao engatar a ré segurando S, o freio é solto)
    brake_pedal_active = brake_pedal;

    // Freio de mão solta automaticamente quando o motorista acelera,
    // exceto se Espaço estiver segurado (permite burnout)
    if (handbrake_engaged && throttle_active && !keySpace)
    {
        handbrake_engaged = false;
        handbrake_force   = 0.0f;
        printf("Freio de mao: SOLTO automaticamente ao acelerar\n");
    }

    handbrake_active  = handbrake_engaged || keySpace;
    is_burnout_active = engine_on && throttle_active && handbrake_active && std::fabs(speed) < 0.8f;

    // --- Força do freio: sobe devagar até o limite, cai rápido ao soltar ---
    if (brake_pedal) brake_force = std::min(brake_max, brake_force + brake_rise_rate * dt);
    else             brake_force = std::max(0.0f,      brake_force - brake_release_rate * dt);

    // --- Freio de mão: trava enquanto engatado ---
    if (handbrake_active) handbrake_force = std::min(handbrake_max, handbrake_force + handbrake_rise_rate * dt);
    else                  handbrake_force = std::max(0.0f,          handbrake_force - handbrake_release_rate * dt);

    // --- Dinâmica longitudinal (acelerações em m/s², + = para frente do ônibus) ---
    if (brake_hold || (handbrake_active && std::fabs(speed) < 0.05f))
    {
        // Parado com o freio pressionado ou freio de mão puxado: não se move nem desce em rampa
        speed = 0.0f;
    }
    else
    {
        // Potência constante: força = P / v. Devagar o motor tem muita força (marcha reduzida),
        // limitada pela tração; rápido, cai até o mínimo engine_power.
        const float engine_accel = glm::clamp(engine_specific_power / std::max(std::abs(speed), 0.1f),
                                              engine_power, engine_max_accel);
        const float a_engine  = throttle_active ? gear * engine_accel : 0.0f;
        const float a_gravity = -gravity * std::sin(terrain_pitch); // componente do peso ao longo da rampa
        const float a_applied = a_engine + a_gravity;
        // Rolamento + freio agem como atrito: opõem-se ao movimento, mas nunca o invertem
        const float a_friction = rolling_resistance + brake_force + handbrake_force;

        if (speed == 0.0f)
        {
            // Parado: o atrito (e o freio de mão) segura o ônibus
            if (!handbrake_active && std::abs(a_applied) > a_friction)
                speed = (a_applied > 0.0f ? 1.0f : -1.0f) * (std::abs(a_applied) - a_friction) * dt;
        }
        else
        {
            // Em movimento: atrito e resistência do ar contra o sentido da velocidade
            const float s = (speed > 0.0f) ? 1.0f : -1.0f;
            const float a_drag = air_resistance * speed * speed;
            const float new_speed = speed + (a_applied - s * (a_friction + a_drag)) * dt;
            // Cruzou o zero neste quadro: o ônibus para (se a rampa vencer o atrito, volta a andar no próximo)
            speed = (new_speed * s <= 0.0f) ? 0.0f : new_speed;
        }

        // Parou com o freio pressionado: trava
        if (brake_pedal && speed == 0.0f)
            brake_hold = true;
    }

    // Calculate turning rate/direction
    turn = keyA - keyD;

    // Wheel base (distance between rear and front axles), from the wheel bboxes
    const SceneObject& wheel_fl = g_VirtualScene["wheel_fl"];
    const SceneObject& wheel_fr = g_VirtualScene["wheel_fr"];
    const SceneObject& wheel_rl = g_VirtualScene["wheel_rl"];
    const SceneObject& wheel_rr = g_VirtualScene["wheel_rr"];
    const float wheel_base = std::abs(WheelCenter(wheel_fl).z - WheelCenter(wheel_rl).z) * scale.z;

    // Salva pose anterior para o teste contínuo de trajetória
    glm::vec4 prev_pos = position;
    float     prev_yaw = yaw;

    // Update steering angle
    steering_target = glm::clamp(turn * 3.0f / (std::abs(speed) + 1.0f), -0.6f, 0.6f);
    float alpha = 1.0f - std::exp(-steering_rate * deltaT);
    steering_angle += (steering_target - steering_angle) * alpha;

    // Update angle (only while moving, invert if reversing)
    yaw += speed * std::tan(steering_angle) / wheel_base * deltaT;

    // Update horizontal position (height is handled by the suspension)
    glm::vec4 forward = Matrix_Rotate_Y(yaw) * forward_local;
    position += forward * speed * (float)deltaT;
    position.w = 1.0f;

    // Monta os 4 colisores esféricos das rodas a partir das bounding boxes do .obj
    auto make_wheel = [&](const SceneObject& w) -> WheelCollider {
        glm::vec3 c = WheelCenter(w);
        float half_width = (w.bbox_max.x - w.bbox_min.x) * 0.5f * scale.x;
        return { glm::vec4(c.x, 0.0f, c.z, 1.0f), std::max(0.22f, half_width) };
    };
    WheelCollider wheels[4] = {
        make_wheel(wheel_fl),
        make_wheel(wheel_fr),
        make_wheel(wheel_rl),
        make_wheel(wheel_rr)
    };

    // Resolve colisão das rodas com o meio-fio ANTES da suspensão!
    Collisions::ResolveBusCurbCollision(
        prev_pos, prev_yaw,
        position, yaw, speed,
        scale, forward_local,
        wheels,
        dt
    );

    // Resolve colisão da lataria com os guarda-peitos laterais das pontes
    BusBodyOBB body_obb;
    auto body_it = g_VirtualScene.find("Carroceria");
    if (body_it != g_VirtualScene.end())
    {
        body_obb.min_local = body_it->second.bbox_min;
        body_obb.max_local = body_it->second.bbox_max;
    }
    else
    {
        body_obb.min_local = glm::vec3(-1.27f, 0.39f, -8.37f);
        body_obb.max_local = glm::vec3( 1.25f, 3.21f,  3.67f);
    }
    Collisions::ResolveBusBridgeGuardrailCollision(
        position, yaw, speed,
        scale, forward_local,
        body_obb,
        dt
    );

    // Detecta se o ônibus está dentro de alguma zona de parada (zona_parada)
    BusStopStatus prev_stop = stop_status;
    stop_status = Collisions::CheckBusAtStop(position, yaw, speed, scale, forward_local, wheels);
    is_at_bus_stop = stop_status.in_zone;

    // Atualiza estado das luzes de freio, ré e piscas (com auto-cancelamento ao finalizar curva)
    brake_lights_active  = brake_pedal || brake_hold;
    reverse_light_active = (gear < 0 && speed < -0.02f);

    if (blinker_mode != BLINKER_OFF)
    {
        blinker_timer += deltaT;
        const float yaw_delta = std::atan2(std::sin(yaw - prev_yaw), std::cos(yaw - prev_yaw));
        if (blinker_mode == BLINKER_LEFT)
        {
            if (yaw_delta > 0.0f)
                blinker_yaw_accum += yaw_delta;
            if ((steering_angle > 0.18f && std::fabs(speed) > 0.3f) || blinker_yaw_accum > 0.25f)
                blinker_turned = true;
            if (blinker_turned && steering_angle < 0.06f && !keyA)
            {
                blinker_mode      = BLINKER_OFF;
                blinker_turned    = false;
                blinker_yaw_accum = 0.0f;
            }
        }
        else if (blinker_mode == BLINKER_RIGHT)
        {
            if (yaw_delta < 0.0f)
                blinker_yaw_accum += -yaw_delta;
            if ((steering_angle < -0.18f && std::fabs(speed) > 0.3f) || blinker_yaw_accum > 0.25f)
                blinker_turned = true;
            if (blinker_turned && steering_angle > -0.06f && !keyD)
            {
                blinker_mode      = BLINKER_OFF;
                blinker_turned    = false;
                blinker_yaw_accum = 0.0f;
            }
        }
    }
    if (stop_status.in_zone != prev_stop.in_zone ||
        stop_status.stop_id != prev_stop.stop_id ||
        (stop_status.in_zone && stop_status.stopped != prev_stop.stopped))
    {
        if (stop_status.in_zone)
            printf("Zona de Parada #%d: %s%s\n",
                   stop_status.stop_id,
                   stop_status.stopped ? "PARADO NA PARADA" : "DENTRO DA ZONA",
                   stop_status.aligned ? " (alinhado)" : " (desalinhado)");
        else if (prev_stop.in_zone)
            printf("Saiu da Zona de Parada #%d\n", prev_stop.stop_id);
    }

    // Update wheel rotation
    const float wheel_r = WheelRadius(wheel_rr) * scale.y;
    wheel_angle += (speed * dt) / wheel_r;
    if (is_burnout_active)
        rear_wheel_angle += (gear * 14.0f * dt) / wheel_r;
    else if (handbrake_active && std::fabs(speed) > 0.5f)
        ; // Rodas traseiras travadas arrastando no asfalto
    else
        rear_wheel_angle += (speed * dt) / wheel_r;

    // Body height, pitch, roll and wheel contact
    UpdateSuspension(deltaT);
}

glm::mat4 Bus::GetModelMatrix() const
{
    // position.xz = eixo traseiro; position.y = altura do pivô (heave).
    // Pitch/roll são aplicados em torno do pivô (0, 0, body_pivot_z) no referencial do ônibus.
    return Matrix_Translate(position.x, position.y, position.z)
         * Matrix_Rotate_Y(yaw)
         * Matrix_Translate(0.0f, 0.0f, body_pivot_z)
         * Matrix_Rotate_X(pitch)
         * Matrix_Rotate_Z(roll)
         * Matrix_Translate(0.0f, 0.0f, -body_pivot_z)
         * Matrix_Scale(scale.x, scale.y, scale.z);
}

glm::vec4 Bus::GetCenterGlobal() const
{
    // Meio do entre-eixos (body_pivot_z, já em unidades de mundo), a ~1.5 m de altura,
    // no referencial do ônibus. Só yaw: pitch/roll fariam a câmera balançar com a suspensão.
    // Como é reconstruído a partir do eixo traseiro + yaw, este ponto descreve um arco
    // em torno do eixo traseiro nas curvas, como o meio de um ônibus real.
    glm::vec4 center_local = glm::vec4(0.0f, 1.5f * scale.y, body_pivot_z + 1.0f, 0.0f);
    glm::vec4 center = position + Matrix_Rotate_Y(yaw) * center_local;
    center.w = 1.0f;
    return center;
}

void Bus::SetPassengerCount(int count)
{
    passenger_count = std::max(0, count);
}

void Bus::SetStopRequested(bool req)
{
    stop_requested = req;
}

void Bus::SetDoorTargets(bool front_open, bool rear_open)
{
    front_door_target = front_open;
    rear_door_target  = rear_open;
}

void Bus::UpdateDoors(const double deltaT)
{
    // Abertura linear no tempo (deltaT); a suavização do movimento é feita em DrawParts
    const float step = static_cast<float>(deltaT) / std::max(0.05f, door_travel_time);
    auto approach = [step](float current, bool target) {
        return target ? std::min(1.0f, current + step) : std::max(0.0f, current - step);
    };
    front_door_open = approach(front_door_open, front_door_target);
    rear_door_open  = approach(rear_door_open,  rear_door_target);
}

// Eixos de giro das folhas: origem de cada objeto de porta no Blender (Z up), onde está
// modelada a coluna. O .obj foi exportado com Y up e frente em -Z, então um ponto
// (bx, by, bz) do Blender vira (bx, bz, -by) no .obj; depois MoveBusOriginToRearAxle
// soma g_BusOriginShift a todos os vértices.
struct DoorLeafPivot
{
    const char* shape_name;
    bool        is_front_door;
    float       blender_x, blender_y, blender_z;
};

static const DoorLeafPivot kDoorLeafPivots[] = {
    { "Externo\\externo_Porta1", true,  1.06580f,  4.683030f, 2.63550f },
    { "Externo\\externo_Porta2", true,  1.06580f,  3.866910f, 2.63550f },
    { "Externo\\externo_Porta3", false, 1.00288f,  0.239205f, 2.63025f },
    { "Externo\\externo_Porta4", false, 1.00288f, -0.576911f, 2.63025f },
};

// Transformação local de uma folha de porta (coordenadas do modelo, Y up, frente em -Z).
// Cada folha gira em torno do eixo vertical da sua coluna (kDoorLeafPivots); a parte
// livre da folha (onde as duas folhas se encontram) sai para fora do ônibus (+X, lado direito).
// Retorna false se a shape não for uma folha de porta.
static bool DoorLeafMatrix(const std::string& shape_name, const SceneObject& leaf,
                           float front_open, float rear_open,
                           float front_max_angle, float rear_max_angle,
                           glm::mat4& out_local)
{
    const DoorLeafPivot* pivot = nullptr;
    for (const DoorLeafPivot& p : kDoorLeafPivots)
        if (shape_name == p.shape_name) { pivot = &p; break; }
    if (!pivot)
        return false;

    const float open_amount = pivot->is_front_door ? front_open : rear_open;
    const float max_angle   = pivot->is_front_door ? front_max_angle : rear_max_angle;

    // Suavização (smoothstep): a folha acelera e desacelera como num acionamento pneumático
    const float t = open_amount * open_amount * (3.0f - 2.0f * open_amount);

    // Eixo da coluna em coordenadas do modelo carregado (Blender -> .obj -> origem no eixo traseiro)
    const float hinge_x =  pivot->blender_x + g_BusOriginShift.x;
    const float hinge_z = -pivot->blender_y + g_BusOriginShift.z;

    // Matrix_Rotate_Y leva (0,0,1) em (sin a, 0, cos a). Se a folha se estende da coluna
    // para +Z, essa direção deve ir para +X (fora) => a = +ang; se para -Z, a = -ang.
    const float leaf_center_z = 0.5f * (leaf.bbox_min.z + leaf.bbox_max.z);
    const float angle = (leaf_center_z > hinge_z ? 1.0f : -1.0f) * max_angle * t;

    out_local = Matrix_Translate(hinge_x, 0.0f, hinge_z)
              * Matrix_Rotate_Y(angle)
              * Matrix_Translate(-hinge_x, 0.0f, -hinge_z);
    return true;
}

bool Bus::GetDoorLeafTopLocal(int leaf, glm::vec4& out_local) const
{
    const int num_leaves = (int)(sizeof(kDoorLeafPivots) / sizeof(kDoorLeafPivots[0]));
    if (leaf < 0 || leaf >= num_leaves)
        return false;

    const std::string name = kDoorLeafPivots[leaf].shape_name;
    auto it = g_VirtualScene.find(name);
    if (it == g_VirtualScene.end())
        return false;
    const SceneObject& obj = it->second;

    glm::mat4 door_local;
    if (!DoorLeafMatrix(name, obj, front_door_open, rear_door_open,
                        front_door_max_angle, rear_door_max_angle, door_local))
        return false;

    // Topo da folha, no meio da sua largura e espessura (posição fechada), girado com a folha
    out_local = door_local * glm::vec4(0.5f * (obj.bbox_min.x + obj.bbox_max.x),
                                       obj.bbox_max.y,
                                       0.5f * (obj.bbox_min.z + obj.bbox_max.z),
                                       1.0f);
    return true;
}

bool Bus::IsBlinkerFlashOn() const
{
    return std::fmod(blinker_timer, 0.75) < 0.375;
}

bool Bus::IsLeftBlinkerLit() const
{
    return (blinker_mode == BLINKER_LEFT || blinker_mode == BLINKER_HAZARD) && IsBlinkerFlashOn();
}

bool Bus::IsRightBlinkerLit() const
{
    return (blinker_mode == BLINKER_RIGHT || blinker_mode == BLINKER_HAZARD) && IsBlinkerFlashOn();
}

bool Bus::GetLastBadgeScreenPos(float& out_ndc_x, float& out_ndc_y, float& out_radius_px) const
{
    out_ndc_x     = last_badge_mid_x;
    out_ndc_y     = last_badge_y;
    out_radius_px = last_badge_radius_px;
    return last_badge_valid;
}

void Bus::DrawPassengerBadge(
    GLFWwindow*      window,
    const glm::mat4& view,
    const glm::mat4& projection,
    bool             is_bumper_cam
) const
{
    int win_w = 0, win_h = 0;
    glfwGetWindowSize(window, &win_w, &win_h);

    auto draw_pair = [&](float mid_ndc_x, float base_ndc_y, float base_radius_px)
    {
        float half_sep_ndc = (win_w > 0) ? ((base_radius_px * 2.15f) / static_cast<float>(win_w)) : 0.0f;
        TextRendering_DrawPassengerBadge(
            window, mid_ndc_x - half_sep_ndc, base_ndc_y, base_radius_px,
            passenger_count,
            0.12f, 0.48f, 0.88f, 0.62f
        );

        float btn_radius = base_radius_px * 0.72f;
        if (stop_requested)
            TextRendering_DrawCircleIndicator(window, mid_ndc_x + half_sep_ndc, base_ndc_y, btn_radius, 0.95f, 0.12f, 0.10f, 0.95f);
        else
            TextRendering_DrawCircleIndicator(window, mid_ndc_x + half_sep_ndc, base_ndc_y, btn_radius, 0.30f, 0.06f, 0.06f, 0.35f);

        last_badge_valid     = true;
        last_badge_mid_x     = mid_ndc_x;
        last_badge_y         = base_ndc_y;
        last_badge_radius_px = base_radius_px;
    };

    if (is_bumper_cam)
    {
        draw_pair(0.0f, 0.88f, 21.0f);
        return;
    }

    glm::vec4 world_p = GetCenterGlobal();
    world_p.y += 2.7f * scale.y;

    glm::vec4 clip = projection * view * world_p;
    if (clip.w <= 0.5f)
    {
        last_badge_valid = false;
        return;
    }

    float ndc_x = clip.x / clip.w;
    float ndc_y = clip.y / clip.w;
    if (std::fabs(ndc_x) > 0.96f || std::fabs(ndc_y) > 0.96f)
    {
        last_badge_valid = false;
        return;
    }

    float radius_px = std::max(15.0f, std::min(24.0f, 300.0f / clip.w));
    draw_pair(ndc_x, ndc_y, radius_px);
}

void Bus::Draw(ObjModel& model, bool exterior_only)
{
    DrawParts(model, false, exterior_only);
}

void Bus::DrawGlass(ObjModel& model)
{
    // Vidros translúcidos: misturados sobre o que já foi desenhado, sem escrever
    // no Z-buffer (um vidro não esconde o outro). O alfa do framebuffer é preservado.
    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);

    DrawParts(model, true, false);

    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}

static bool IsInteriorBusShape(const std::string& shape_name)
{
    auto starts_with = [&](const char* prefix) {
        const size_t n = std::strlen(prefix);
        return shape_name.size() >= n && shape_name.compare(0, n, prefix) == 0;
    };
    return starts_with("17.230\\") ||
           starts_with("Interno\\") ||
           starts_with("interior\\") ||
           starts_with("Money\\");
}

void Bus::DrawParts(ObjModel& model, bool translucent, bool exterior_only)
{
    glm::mat4 model_mat = GetModelMatrix();

    if (!gauges_initialized)
        InitGaugeNeedles(model);

    // Desenha todas as partes que compõem o modelo .obj
    for (size_t s = 0; s < model.shapes.size(); ++s)
    {
        const std::string& shape_name = model.shapes[s].name;
        if (exterior_only && IsInteriorBusShape(shape_name))
            continue;
        glm::mat4 new_model_mat;

        // Rodas: sobe/desce pela suspensão, esterça (dianteiras) e gira, em torno do seu centro
        const bool is_front = (shape_name == "wheel_fr" || shape_name == "wheel_fl");
        const bool is_rear  = (shape_name == "wheel_rr" || shape_name == "wheel_rl");
        if (is_front || is_rear){
            float susp_offset = 0.0f;
            if      (shape_name == "wheel_fl") susp_offset = wheel_offset_fl;
            else if (shape_name == "wheel_fr") susp_offset = wheel_offset_fr;
            else if (shape_name == "wheel_rl") susp_offset = wheel_offset_rl;
            else                               susp_offset = wheel_offset_rr;

            const glm::vec3 wheel_c = WheelCenter(g_VirtualScene[shape_name]);
            const float steer = is_front ? steering_angle : 0.0f;
            const float spin  = is_rear  ? rear_wheel_angle : wheel_angle;

            new_model_mat = model_mat
                          * Matrix_Translate(wheel_c.x, wheel_c.y + susp_offset, wheel_c.z)
                          * Matrix_Rotate_Y(steer)
                          * Matrix_Rotate_X(-spin)
                          * Matrix_Translate(-wheel_c.x, -wheel_c.y, -wheel_c.z);
        }
        else if (shape_name == kSteeringWheelShape)
        {
            // Volante: gira em torno do eixo da coluna de direção (inclinada ~37° em
            // relação à vertical, apontando para o motorista), proporcional ao
            // esterçamento das rodas dianteiras. steering_angle > 0 = rodas para a
            // esquerda = volante anti-horário visto pelo motorista (rotação positiva
            // em torno de +kSteeringColumnAxis, pela regra da mão direita).
            const glm::vec3 c = WheelCenter(g_VirtualScene[shape_name]);
            new_model_mat = model_mat
                          * Matrix_Translate(c.x, c.y, c.z)
                          * Matrix_Rotate(steering_angle * kSteeringRatio, kSteeringColumnAxis)
                          * Matrix_Translate(-c.x, -c.y, -c.z);
        }
        else if ((shape_name == kSpeedometerShape && speedometer_needle.valid) ||
                 (shape_name == kTachometerShape  && tachometer_needle.valid))
        {
            // Ponteiros: giram em torno da aresta-pivô. O eixo aponta para o motorista,
            // então o sentido horário (visto por ele) é uma rotação negativa.
            const bool speedo = (shape_name == kSpeedometerShape);
            const GaugeNeedle& n = speedo ? speedometer_needle : tachometer_needle;
            const float angle    = speedo ? speedometer_angle  : tachometer_angle;
            new_model_mat = model_mat
                          * Matrix_Translate(n.pivot.x, n.pivot.y, n.pivot.z)
                          * Matrix_Rotate(-angle, n.axis)
                          * Matrix_Translate(-n.pivot.x, -n.pivot.y, -n.pivot.z);
        }
        else new_model_mat = model_mat;

        // Portas: folhas giram em torno das colunas conforme a abertura atual
        {
            auto door_it = g_VirtualScene.find(shape_name);
            glm::mat4 door_local;
            if (door_it != g_VirtualScene.end()
                && DoorLeafMatrix(shape_name, door_it->second, front_door_open, rear_door_open,
                                  front_door_max_angle, rear_door_max_angle, door_local))
                new_model_mat = model_mat * door_local;
        }

        glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(new_model_mat));

        // 1. Luz menor do meio (emissive_electric em ±0.94, 1.08):
        //    acende ao apertar L 1 vez (estágio 1) e continua acesa no estágio 2
        bool middle_small_lit = (headlight_state >= 1) && (shape_name == "emissive_electric");

        // 2. Farol principal maior (emissive_lowbeam em ±1.07, 1.04):
        //    acende ao apertar L 2 vezes (estágio 2)
        bool main_large_lit = (headlight_state == 2) && (shape_name == "emissive_lowbeam");

        // 3. Farol separado de Luz Alta (emissive_highbeam em ±0.87, 0.98):
        //    pisca ao apertar P ou fica aceso continuamente ao segurar P
        bool high_beam_lit = IsHighBeamActive() && (shape_name == "emissive_highbeam");

        // Faróis e lanternas usam shaders emissivos dedicados;
        // todo o resto usa a tabela de materiais (bus_materials.cpp)
        int object_id = BUS;
        if (middle_small_lit || main_large_lit || high_beam_lit)
            object_id = (middle_small_lit && headlight_state == 2) ? HEADLIGHT_LENS_WITH_REAR : HEADLIGHT_LENS;
        else if (shape_name == "emissive_brake")
        {
            if (brake_lights_active)
                object_id = BRAKE_LIGHT_BRIGHT;
            else if (headlight_state == 2)
                object_id = TAIL_LIGHT_DIM;
        }
        else if (shape_name == "emissive_reverse" && reverse_light_active)
            object_id = REVERSE_LIGHT;
        else if (shape_name == "emissive_blinkerL" && IsLeftBlinkerLit())
            object_id = BLINKER_LIGHT;
        else if (shape_name == "emissive_blinkerR" && IsRightBlinkerLit())
            object_id = BLINKER_LIGHT;
        else if (headlight_state >= 1 && shape_name == "Letreiros\\M_Matrix_Z")
            object_id = BUS_SIGN_LIGHT;
        else if (stop_requested && shape_name == "17.230\\VW_PARADASOLICITADAPAINEL")
            object_id = STOP_REQUEST_LIGHT;
        glUniform1i(g_object_id_uniform, object_id);

        auto it = g_VirtualScene.find(shape_name);
        if (it == g_VirtualScene.end())
            continue;
        const SceneObject& obj = it->second;

        // Um draw por material do objeto (ex.: porta = chapa + vidro + adesivo),
        // cada um com seus parâmetros e textura. Nesta passada, só os materiais
        // opacos ou só os translúcidos; materiais ocultos (chuva) nunca são desenhados.
        for (const SceneSubMesh& sub : obj.submeshes)
        {
            const SceneMaterial* scene_mat = GetSceneMaterial(sub.material_index);
            const BusMaterial& bus_mat = GetBusMaterial(scene_mat);
            if (bus_mat.hidden || (bus_mat.alpha_mode == BUS_ALPHA_BLEND) != translucent)
                continue;
            ApplyBusMaterial(bus_mat, scene_mat);
            if (!translucent && scene_mat && g_Mirrors.BindForMaterial(scene_mat->name))
            {
                glUniform1i(g_object_id_uniform, MIRROR);
                DrawVirtualSubMesh(obj, sub);
                glUniform1i(g_object_id_uniform, object_id);
                continue;
            }
            DrawVirtualSubMesh(obj, sub);
        }
    }

    BindSceneMaterialTexture(nullptr); // não deixa a textura ligada para os próximos objetos
}
