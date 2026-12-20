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
#include "platform/platform.h"
#include "bus_physics.h"
#include "mirrors.h"
#include "gfx/object_uniforms.h"
#include "gfx/render_state.h"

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

Bus::~Bus() = default; // BusPhysics é incompleto em bus.h

Bus::Bus(){
    position = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    scale = glm::vec3(1.0f, 1.0f, 1.0f);
    forward_local = glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);
    up_local = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
    wheel_angle = 0.0f;
    rear_wheel_angle = 0.0f;
    speedometer_angle = 0.0f;
    tachometer_angle  = 0.0f;
    gauges_initialized = false;
    turn = 0;
    // Resistências por massa: ar = ½ρ·Cd·A/m (Cd ~0,65, A ~7,5 m², 11,5 t) e rolamento
    // (pneus + perdas na transmissão, Crr ~0,015)
    air_resistance     = 0.0004f;
    rolling_resistance = 0.15f;

    throttle_position     = 0.0f;
    throttle_rise_rate    = 4.0f;  // fundo em 0,25 s
    throttle_release_rate = 6.0f;
    engine_cranking       = false;
    engine_rpm            = 0.0f;
    engine_load           = 0.0f;
    transmission_gear     = 1;
    transmission_neutral  = true;
    clutch_engagement     = 0.0f;

    // Physics
    speed = 0.0f;
    steering_target = 0.0f;
    steering_angle = 0.0f;
    steering_rate = 5.0f;
    pitch = 0.0f;
    yaw = 0.0f;
    roll = 0.0f;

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

    // Física (Jolt)
    mass           = 11500.0f; // Gran Midi vazio + combustível
    pivot_fraction = 0.5f;     // meio do entre-eixos
    body_pivot_z   = 0.0f;
    wheel_offset_fl = wheel_offset_fr = 0.0f;
    wheel_offset_rl = wheel_offset_rr = 0.0f;
    prev_speed   = 0.0f;
    longitudinal_accel = 0.0f;
    lateral_accel      = 0.0f;

    // Keys & Headlights
    keyW = false;
    keyA = false;
    keyS = false;
    keyD = false;
    keySpace = false;
    pad_forward  = 0.0f;
    pad_backward = 0.0f;
    pad_steer    = 0.0f;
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
                high_beam_press_time  = platform::Now();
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

static const float kMaxSteerAngle      = 0.6f;  // esterço máximo das rodas dianteiras (rad)
static const float kCenterOfMassHeight = 0.95f; // altura do centro de massa acima do chão (m)

static const char* const kWheelNames[4] = { "wheel_fl", "wheel_fr", "wheel_rl", "wheel_rr" };

// Colisores esféricos das rodas (meio-fio e zonas de parada), das bounding boxes do .obj
static void BuildWheelColliders(const glm::vec3& scale, WheelCollider out[4])
{
    for (int i = 0; i < 4; ++i)
    {
        const SceneObject& w = g_VirtualScene[kWheelNames[i]];
        const glm::vec3 c = WheelCenter(w);
        const float half_width = (w.bbox_max.x - w.bbox_min.x) * 0.5f * scale.x;
        out[i] = { glm::vec4(c.x, 0.0f, c.z, 1.0f), std::max(0.22f, half_width) };
    }
}

// Caixa da carroceria no espaço do modelo (guarda-corpos e corpo rígido)
static BusBodyOBB GetBodyOBB()
{
    BusBodyOBB obb;
    auto body_it = g_VirtualScene.find("Carroceria");
    if (body_it != g_VirtualScene.end())
    {
        obb.min_local = body_it->second.bbox_min;
        obb.max_local = body_it->second.bbox_max;
    }
    else
    {
        obb.min_local = glm::vec3(-1.27f, 0.39f, -8.37f);
        obb.max_local = glm::vec3( 1.25f, 3.21f,  3.67f);
    }
    return obb;
}

void Bus::EnsurePhysics()
{
    if (!physics)
        physics = std::make_unique<BusPhysics>();
    if (physics->IsCreated())
        return;

    BusPhysicsSetup setup{};
    glm::vec3 centers[4];
    for (int i = 0; i < 4; ++i)
    {
        centers[i] = WheelCenter(g_VirtualScene[kWheelNames[i]]);
        setup.wheel_center[i] = centers[i] * scale;
    }
    const SceneObject& wheel_rr = g_VirtualScene["wheel_rr"];
    setup.wheel_radius    = WheelRadius(wheel_rr) * scale.y;
    setup.wheel_width     = (wheel_rr.bbox_max.x - wheel_rr.bbox_min.x) * scale.x;
    setup.max_steer_angle = kMaxSteerAngle;

    const float z_front = 0.5f * (centers[0].z + centers[1].z);
    const float z_rear  = 0.5f * (centers[2].z + centers[3].z);
    body_pivot_z = (z_rear + (z_front - z_rear) * pivot_fraction) * scale.z;

    const BusBodyOBB obb = GetBodyOBB();
    setup.body_min        = obb.min_local * scale;
    setup.body_max        = obb.max_local * scale;
    setup.center_of_mass  = glm::vec3(0.0f, kCenterOfMassHeight, body_pivot_z);
    setup.mass            = mass;
    setup.brake_decel     = brake_max;
    setup.handbrake_decel = handbrake_max;
    BuildWheelColliders(scale, setup.curb_wheels);
    setup.body_obb      = obb;
    setup.scale         = scale;
    setup.forward_local = forward_local;

    // position.xz = eixo traseiro; começa um pouco acima do chão e assenta na criação
    const float ground = Collisions::GetDriveableSurfaceHeight(position.x, position.z);
    physics->Create(setup, glm::vec3(position.x, ground + 0.05f, position.z), yaw);
    ApplyPhysicsState(0.0f);
}

void Bus::ApplyPhysicsState(float dt)
{
    const BusPhysicsState& st = physics->GetState();

    // Orientação do corpo = Rotate_Y(yaw) * Rotate_X(pitch) * Rotate_Z(roll)
    const glm::mat3 R = glm::mat3_cast(st.rotation);
    yaw   = std::atan2(R[2][0], R[2][2]);
    pitch = std::asin(glm::clamp(-R[2][1], -1.0f, 1.0f));
    roll  = std::atan2(R[0][1], R[1][1]);

    // GetModelMatrix gira pitch/roll em torno do pivô: position = origem + R*p - Ry*p
    const glm::vec3 p(0.0f, 0.0f, body_pivot_z);
    const glm::vec3 ry_p(Matrix_Rotate_Y(yaw) * glm::vec4(p, 0.0f));
    position = glm::vec4(st.origin + R * p - ry_p, 1.0f);

    const glm::vec3 fwd = R * glm::vec3(forward_local);
    speed = glm::dot(st.linear_velocity, fwd);

    engine_rpm           = st.engine_rpm;
    engine_load          = st.engine_load;
    transmission_gear    = st.gear;
    transmission_neutral = st.neutral;
    clutch_engagement    = st.clutch;

    float* offsets[4] = { &wheel_offset_fl, &wheel_offset_fr, &wheel_offset_rl, &wheel_offset_rr };
    for (int i = 0; i < 4; ++i)
        *offsets[i] = (st.attach_height - st.suspension_length[i]) / scale.y;

    // Inclinação do chão sob o ônibus (gatilho de fumaça em aclive), pelos contatos das rodas
    if (st.wheel_contact[0] && st.wheel_contact[1] && st.wheel_contact[2] && st.wheel_contact[3])
    {
        const glm::vec3 front = 0.5f * (st.contact_position[0] + st.contact_position[1]);
        const glm::vec3 rear  = 0.5f * (st.contact_position[2] + st.contact_position[3]);
        const float     base  = glm::length(glm::vec2(front.x - rear.x, front.z - rear.z));
        terrain_pitch = (base > 0.1f) ? std::atan2(front.y - rear.y, base) : pitch;
    }
    else
        terrain_pitch = pitch;

    // Acelerações para partículas e efeitos (suavizadas: o passo fixo deixa ruído)
    if (dt > 0.0f)
    {
        const float k = 1.0f - std::exp(-dt / 0.15f);
        longitudinal_accel += ((speed - prev_speed) / dt - longitudinal_accel) * k;
        lateral_accel      += (speed * st.angular_velocity.y - lateral_accel) * k; // v * taxa de giro
    }
    prev_speed = speed;
}

void Bus::UpdatePos(double deltaT){
    // Se o jogador estiver segurando a tecla P por mais de 0.25s, trava a Luz Alta ligada
    if (high_beam_held && !high_beam_latched && !high_beam_ignore_hold)
    {
        if (platform::Now() - high_beam_press_time >= 0.25)
        {
            high_beam_latched = true;
            printf("Luz Alta (P): TRAVADA ACESA\n");
        }
    }

    const float dt = (float)deltaT;

    // --- Pedais conforme a marcha: em ré, S acelera e W freia ---
    // Teclado vale 0 ou 1; os gatilhos do controle dão a posição analógica (vale o maior).
    const float forward_amount  = std::max(keyW ? 1.0f : 0.0f, pad_forward);
    const float backward_amount = std::max(keyS ? 1.0f : 0.0f, pad_backward);
    float throttle_amount = (gear > 0) ? forward_amount : backward_amount;
    float brake_amount    = (gear > 0) ? backward_amount : forward_amount;
    constexpr float kPedalThreshold = 0.02f;
    bool throttle_pedal = throttle_amount > kPedalThreshold;
    bool brake_pedal    = brake_amount > kPedalThreshold;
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
            std::swap(throttle_amount, brake_amount);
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

    // --- Pedal do acelerador: rampa até a posição pedida (a carga do motor não salta de 0 a 100%) ---
    const float throttle_target = throttle_active ? throttle_amount : 0.0f;
    if (throttle_position < throttle_target)
        throttle_position = std::min(throttle_target, throttle_position + throttle_rise_rate * dt);
    else
        throttle_position = std::max(throttle_target, throttle_position - throttle_release_rate * dt);

    // --- Força do freio: sobe devagar até o pedido (limite no fundo), cai rápido ao soltar ---
    const float brake_target = brake_pedal ? brake_amount * brake_max : 0.0f;
    if (brake_force < brake_target) brake_force = std::min(brake_target, brake_force + brake_rise_rate * dt);
    else                            brake_force = std::max(brake_target, brake_force - brake_release_rate * dt);

    // --- Freio de mão: trava enquanto engatado ---
    if (handbrake_active) handbrake_force = std::min(handbrake_max, handbrake_force + handbrake_rise_rate * dt);
    else                  handbrake_force = std::max(0.0f,          handbrake_force - handbrake_release_rate * dt);

    // --- Esterço: mais fechado devagar, suavizado no tempo ---
    // Teclado em -1/0/+1; o analógico esquerdo do controle soma um valor contínuo
    const float steer_input = glm::clamp((float)keyA - (float)keyD + pad_steer, -1.0f, 1.0f);
    turn = (steer_input > 0.01f) - (steer_input < -0.01f);
    steering_target = glm::clamp(steer_input * 3.0f / (std::abs(speed) + 1.0f), -kMaxSteerAngle, kMaxSteerAngle);
    const float steer_alpha = 1.0f - std::exp(-steering_rate * dt);
    steering_angle += (steering_target - steering_angle) * steer_alpha;

    // --- Física (Jolt): tração, freios, suspensão, pneus, meio-fio e guarda-corpos ---
    EnsurePhysics();
    BusPhysicsInput in;
    in.throttle              = throttle_position;
    in.engine_on             = engine_on;
    in.cranking              = engine_cranking;
    in.gear                  = gear;
    // Parado com o freio pressionado ou o freio de mão puxado: o motor não move o ônibus
    // (com o freio de mão e o acelerador, só as rodas traseiras giram: burnout).
    // Nesse caso a embreagem automática fica aberta e o motor gira em vazio.
    in.block_drive           = brake_hold || (handbrake_active && std::fabs(speed) < 0.05f);
    in.brake                 = brake_hold ? 1.0f : brake_force / brake_max;
    in.handbrake             = handbrake_force / handbrake_max;
    in.steer_angle           = steering_angle;
    in.rolling_resistance    = rolling_resistance;
    in.air_resistance        = air_resistance;

    const float prev_yaw = yaw;
    physics->Update(dt, in);
    ApplyPhysicsState(dt);

    // Parou com o freio pressionado: trava (até soltar o pedal)
    if (brake_pedal && std::fabs(speed) < 0.05f)
        brake_hold = true;

    WheelCollider wheels[4];
    BuildWheelColliders(scale, wheels);

    // Detecta se o ônibus está dentro de alguma zona de parada (zona_parada)
    BusStopStatus prev_stop = stop_status;
    stop_status = Collisions::CheckBusAtStop(position, yaw, speed, scale, forward_local, wheels);
    is_at_bus_stop = stop_status.in_zone;

    // Atualiza estado das luzes de freio, ré e piscas (com auto-cancelamento ao finalizar curva)
    brake_lights_active  = brake_pedal || brake_hold;
    // Luz de ré: acesa com a ré engatada e o sistema elétrico ligado (mesma condição do bipe em audio.cpp)
    reverse_light_active = (gear < 0) && (engine_on || engine_cranking);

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
            if (blinker_turned && steering_angle < 0.06f && steer_input <= 0.1f)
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
            if (blinker_turned && steering_angle > -0.06f && steer_input >= -0.1f)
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
    const float wheel_r = WheelRadius(g_VirtualScene["wheel_rr"]) * scale.y;
    wheel_angle += (speed * dt) / wheel_r;
    if (is_burnout_active)
        rear_wheel_angle += (gear * 14.0f * dt) / wheel_r;
    else if (handbrake_active && std::fabs(speed) > 0.5f)
        ; // Rodas traseiras travadas arrastando no asfalto
    else
        rear_wheel_angle += (speed * dt) / wheel_r;

}

glm::mat4 Bus::GetModelMatrix() const
{
    // position.xz = eixo traseiro; position.y = altura do pivô (meio do entre-eixos).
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
    gfx::SetBlendMode(gfx::BlendMode::AlphaKeepDstAlpha);
    gfx::SetDepthWrite(false);

    DrawParts(model, true, false);

    gfx::SetDepthWrite(true);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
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

        gfx::SetModelMatrix(new_model_mat);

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
        gfx::SetObjectId(object_id);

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
                gfx::SetObjectId(MIRROR);
                DrawVirtualSubMesh(obj, sub);
                gfx::SetObjectId(object_id);
                continue;
            }
            DrawVirtualSubMesh(obj, sub);
        }
    }

    BindSceneMaterialTexture(nullptr); // não deixa a textura ligada para os próximos objetos
}
