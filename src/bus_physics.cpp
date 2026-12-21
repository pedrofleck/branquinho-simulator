// ============================================================================
// bus_physics.cpp - Física do ônibus com o Jolt Physics (ver bus_physics.h)
// ============================================================================

#include "bus_physics.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Vehicle/VehicleCollisionTester.h>
#include <Jolt/Physics/Vehicle/VehicleConstraint.h>
#include <Jolt/Physics/Vehicle/WheeledVehicleController.h>
#include <Jolt/RegisterTypes.h>

#include "collisions.h"

namespace
{

// --- Parâmetros do veículo ---------------------------------------------------
// Ponto de fixação da suspensão: acima do centro da roda (m). A roda desce ao
// longo de -Y do corpo de kSuspensionMinLength (batente) a kSuspensionMaxLength.
constexpr float kAttachHeight        = 0.30f;
constexpr float kSuspensionMinLength = 0.12f;
constexpr float kSuspensionMaxLength = 0.50f;
constexpr float kSpringFrequency     = 1.4f;  // Hz; afundamento estático g/(2πf)² ≈ 0,13 m
constexpr float kSpringDamping       = 0.5f;
constexpr float kWheelMass           = 120.0f;   // kg (inércia da roda)
constexpr float kGroundFriction      = 0.8f;     // combinada com o atrito do pneu (raiz do produto)
constexpr float kMaxPitchRoll        = 35.0f * JPH::JPH_PI / 180.0f; // trava contra capotar
constexpr float kSettleSeconds       = 1.5f;     // assentamento na criação
// Aceleração máxima que os pneus traseiros transmitem (tração ou freio-motor), m/s²
constexpr float kMaxTractionAccel    = 4.0f;

constexpr JPH::ObjectLayer kLayerStatic = 0;
constexpr JPH::ObjectLayer kLayerMoving = 1;

void TraceImpl(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    std::fprintf(stderr, "Jolt: ");
    std::vfprintf(stderr, fmt, args);
    std::fprintf(stderr, "\n");
    va_end(args);
}

void InitJoltOnce()
{
    static bool ready = false;
    if (ready)
        return;
    JPH::RegisterDefaultAllocator();
    JPH::Trace = TraceImpl;
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    ready = true;
}

inline JPH::Vec3 ToJ(const glm::vec3& v) { return JPH::Vec3(v.x, v.y, v.z); }
inline glm::vec3 ToG(JPH::Vec3Arg v)     { return glm::vec3(v.GetX(), v.GetY(), v.GetZ()); }
inline glm::quat ToG(JPH::QuatArg q)     { return glm::quat(q.GetW(), q.GetX(), q.GetY(), q.GetZ()); }

// Yaw do corpo, na convenção de Matrix_Rotate_Y com frente em -Z
float YawOf(JPH::QuatArg rotation)
{
    const JPH::Vec3 f = rotation * JPH::Vec3(0.0f, 0.0f, -1.0f);
    return std::atan2(-f.GetX(), -f.GetZ());
}

float GroundHeight(float x, float z, float reference_y)
{
    return Collisions::GetDriveableSurfaceHeight(x, z, reference_y);
}

// Normal do chão por diferenças finitas. Em cada eixo usa o lado de menor
// inclinação, para que o degrau do meio-fio (descontínuo) não incline a normal
// de uma roda que está no asfalto junto à calçada.
JPH::Vec3 GroundNormal(float x, float z, float reference_y)
{
    constexpr float e = 0.15f;
    const float h0  = GroundHeight(x, z, reference_y);
    const float dxp = (GroundHeight(x + e, z, reference_y) - h0) / e;
    const float dxm = (h0 - GroundHeight(x - e, z, reference_y)) / e;
    const float dzp = (GroundHeight(x, z + e, reference_y) - h0) / e;
    const float dzm = (h0 - GroundHeight(x, z - e, reference_y)) / e;
    const float sx  = (std::fabs(dxp) < std::fabs(dxm)) ? dxp : dxm;
    const float sz  = (std::fabs(dzp) < std::fabs(dzm)) ? dzp : dzm;
    return JPH::Vec3(-sx, 1.0f, -sz).Normalized();
}

// Contato das rodas com o chão do jogo (no lugar de um raycast contra corpos do Jolt).
// O contato é atribuído a um corpo estático "chão" (longe da cena), que só serve de
// referência para os impulsos e o atrito.
class GroundTester final : public JPH::VehicleCollisionTester
{
public:
    explicit GroundTester(JPH::Body* ground) : m_Ground(ground) {}

    bool Collide(JPH::PhysicsSystem&, const JPH::VehicleConstraint& vehicle, JPH::uint wheel_index,
                 JPH::RVec3Arg origin, JPH::Vec3Arg direction, const JPH::BodyID&,
                 JPH::Body*& out_body, JPH::SubShapeID& out_sub_shape, JPH::RVec3& out_position,
                 JPH::Vec3& out_normal, float& out_suspension_length) const override
    {
        const JPH::WheelSettings* ws = vehicle.GetWheel(wheel_index)->GetSettings();
        const float dy = direction.GetY();
        if (dy > -0.3f)
            return false; // suspensão quase horizontal (ônibus muito inclinado)

        // Interseção do raio da suspensão com o chão: ponto fixo t = (oy - h(p(t))) / -dy
        const float ox = origin.GetX(), oy = origin.GetY(), oz = origin.GetZ();
        float t = 0.0f;
        for (int i = 0; i < 3; ++i)
        {
            const float h = GroundHeight(ox + direction.GetX() * t, oz + direction.GetZ() * t, oy);
            t = (oy - h) / -dy;
        }
        if (t > ws->mSuspensionMaxLength + ws->mRadius)
            return false;
        t = std::max(t, 0.0f);

        out_body              = m_Ground;
        out_sub_shape         = JPH::SubShapeID();
        out_position          = origin + direction * t;
        out_normal            = GroundNormal(out_position.GetX(), out_position.GetZ(), oy);
        out_suspension_length = std::max(0.0f, t - ws->mRadius);
        return true;
    }

    void PredictContactProperties(JPH::PhysicsSystem& system, const JPH::VehicleConstraint& vehicle,
                                  JPH::uint wheel_index, JPH::RVec3Arg origin, JPH::Vec3Arg direction,
                                  const JPH::BodyID& vehicle_id, JPH::Body*& io_body,
                                  JPH::SubShapeID& io_sub_shape, JPH::RVec3& io_position,
                                  JPH::Vec3& io_normal, float& io_suspension_length) const override
    {
        // O teste completo é barato (algumas amostras de altura): refaz em vez de prever
        if (!Collide(system, vehicle, wheel_index, origin, direction, vehicle_id,
                     io_body, io_sub_shape, io_position, io_normal, io_suspension_length))
            io_suspension_length = vehicle.GetWheel(wheel_index)->GetSettings()->mSuspensionMaxLength;
    }

private:
    JPH::Body* m_Ground;
};

} // namespace

struct BusPhysics::Impl
{
    BusPhysicsSetup setup{};

    std::unique_ptr<JPH::TempAllocatorImpl>                  temp_allocator;
    std::unique_ptr<JPH::JobSystemSingleThreaded>            job_system;
    std::unique_ptr<JPH::BroadPhaseLayerInterfaceTable>      broad_phase_layers;
    std::unique_ptr<JPH::ObjectLayerPairFilterTable>         object_pair_filter;
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> object_vs_bp_filter;
    std::unique_ptr<JPH::PhysicsSystem>                      system;

    JPH::Body*                          ground = nullptr;
    JPH::Body*                          bus    = nullptr;
    JPH::Ref<JPH::VehicleConstraint>    vehicle;
    JPH::Ref<GroundTester>              tester;
    JPH::WheeledVehicleController*      controller = nullptr;
    BusDrivetrain                       drivetrain;

    struct Snapshot
    {
        glm::vec3 origin;
        glm::quat rotation;
    };
    Snapshot prev{}, curr{};
    float    accumulator = 0.0f;

    BusPhysicsState state{};

    // Estatísticas do passo (Jolt + meio-fio)
    std::uint64_t steps    = 0;
    double        total_ms = 0.0;
    double        max_ms   = 0.0;

    JPH::BodyInterface& Bodies() { return system->GetBodyInterfaceNoLock(); }

    Snapshot Read()
    {
        Snapshot s;
        s.origin   = ToG(Bodies().GetPosition(bus->GetID()));
        s.rotation = ToG(Bodies().GetRotation(bus->GetID()));
        return s;
    }

    void Step(const BusPhysicsInput& in);
    void RefreshState(float alpha);
};

void BusPhysics::Impl::Step(const BusPhysicsInput& in)
{
    const float h  = 1.0f / kStepHz;
    const float m  = setup.mass;
    const JPH::BodyID id = bus->GetID();
    JPH::BodyInterface& bodies = Bodies();

    const JPH::RVec3 origin   = bodies.GetPosition(id);
    const JPH::Quat  rotation = bodies.GetRotation(id);
    const JPH::Vec3  velocity = bodies.GetLinearVelocity(id);
    const JPH::Vec3  forward  = rotation * JPH::Vec3(0.0f, 0.0f, -1.0f);
    const float      speed    = velocity.Dot(forward);

    bool rear_contact = false, any_contact = false;
    for (JPH::uint i = 0; i < 4; ++i)
    {
        const bool c = vehicle->GetWheel(i)->HasContact();
        any_contact |= c;
        if (i >= 2)
            rear_contact |= c;
    }

    // Tração: motor + embreagem + câmbio (bus_drivetrain.cpp), na velocidade atual das
    // rodas; a força vai no eixo traseiro ao nível do chão (a carroceria empina ao
    // acelerar e afunda ao frear) e é limitada pela aderência dos pneus.
    DrivetrainInput dti;
    dti.throttle    = in.throttle;
    dti.engine_on   = in.engine_on;
    dti.cranking    = in.cranking;
    dti.direction   = in.gear;
    dti.output_held = in.block_drive;
    dti.grade       = static_cast<float>(in.gear) * forward.GetY(); // + = subida no sentido da marcha
    const float drive_force = drivetrain.Step(h, dti, speed, setup.wheel_radius);
    float a_drive = 0.0f;
    if (rear_contact && drive_force != 0.0f)
    {
        a_drive = std::clamp(drive_force / m, -kMaxTractionAccel, kMaxTractionAccel);
        bodies.AddForce(id, forward * (m * a_drive), origin);
    }

    // Resistência ao rolamento + ar, como atrito: no máximo o necessário para parar
    // neste passo (contando gravidade e motor), então segura o ônibus parado em
    // rampas suaves sem inverter o movimento.
    if (any_contact)
    {
        const float a_gravity = -9.81f * forward.GetY();
        const float a_max     = in.rolling_resistance + in.air_resistance * speed * speed;
        const float a_needed  = -speed / h - (a_gravity + a_drive);
        bodies.AddForce(id, forward * (m * std::clamp(a_needed, -a_max, a_max)));
    }

    const float right = std::clamp(-in.steer_angle / setup.max_steer_angle, -1.0f, 1.0f);
    controller->SetDriverInput(0.0f, right, std::clamp(in.brake, 0.0f, 1.0f), std::clamp(in.handbrake, 0.0f, 1.0f));
    controller->GetTransmission().Set(0, 0.0f); // ponto morto: a tração vem da força acima

    const glm::vec4 prev_pos(origin.GetX(), 0.0f, origin.GetZ(), 1.0f);
    const float     prev_yaw = YawOf(rotation);

    system->Update(h, 1, temp_allocator.get(), job_system.get());

    // Meio-fio e guarda-corpos com as funções de sempre, sobre a pose nova
    const JPH::RVec3 new_origin   = bodies.GetPosition(id);
    const JPH::Quat  new_rotation = bodies.GetRotation(id);
    const JPH::Vec3  new_velocity = bodies.GetLinearVelocity(id);
    const JPH::Vec3  new_forward  = new_rotation * JPH::Vec3(0.0f, 0.0f, -1.0f);

    glm::vec4   pos(new_origin.GetX(), new_origin.GetY(), new_origin.GetZ(), 1.0f);
    float       yaw         = YawOf(new_rotation);
    const float speed_after = new_velocity.Dot(new_forward);
    float       new_speed   = speed_after;
    Collisions::ResolveBusCurbCollision(prev_pos, prev_yaw, pos, yaw, new_speed,
                                        setup.scale, setup.forward_local, setup.curb_wheels, h);
    Collisions::ResolveBusBridgeGuardrailCollision(pos, yaw, new_speed,
                                                   setup.scale, setup.forward_local, setup.body_obb, h);

    const float dx = pos.x - new_origin.GetX();
    const float dz = pos.z - new_origin.GetZ();
    const float push = std::sqrt(dx * dx + dz * dz);
    if (push > 0.0f || new_speed != speed_after)
    {
        JPH::Vec3 v = new_velocity;
        if (push > 1e-6f)
        {
            // Tira a parte da velocidade que entra no obstáculo (no Jolt o ônibus
            // também desliza de lado, não só na direção da frente)
            const JPH::Vec3 n(dx / push, 0.0f, dz / push);
            const float vn = v.Dot(n);
            if (vn < 0.0f)
                v -= n * vn;
        }
        // Mesma perda de velocidade que a função calculou para o ônibus arcade
        if (std::fabs(speed_after) > 1e-4f)
        {
            const float f = std::clamp(new_speed / speed_after, 0.0f, 1.0f);
            v = JPH::Vec3(v.GetX() * f, v.GetY(), v.GetZ() * f);
        }
        bodies.SetPosition(id, JPH::RVec3(pos.x, new_origin.GetY(), pos.z), JPH::EActivation::Activate);
        bodies.SetLinearVelocity(id, v);
    }
}

void BusPhysics::Impl::RefreshState(float alpha)
{
    const JPH::BodyID id = bus->GetID();
    state.origin           = glm::mix(prev.origin, curr.origin, alpha);
    state.rotation         = glm::slerp(prev.rotation, curr.rotation, alpha);
    state.linear_velocity  = ToG(Bodies().GetLinearVelocity(id));
    state.angular_velocity = ToG(Bodies().GetAngularVelocity(id));
    state.attach_height    = kAttachHeight;
    for (JPH::uint i = 0; i < 4; ++i)
    {
        const JPH::Wheel* w = vehicle->GetWheel(i);
        state.suspension_length[i] = w->GetSuspensionLength();
        state.wheel_contact[i]     = w->HasContact();
        state.contact_position[i]  = w->HasContact() ? ToG(w->GetContactPosition()) : glm::vec3(0.0f);
    }
    state.engine_rpm  = drivetrain.EngineRpm();
    state.engine_load = drivetrain.Load();
    state.gear        = drivetrain.Gear();
    state.neutral     = drivetrain.IsNeutral();
    state.clutch      = drivetrain.Clutch();
}

BusPhysics::BusPhysics() : m(std::make_unique<Impl>()) {}

BusPhysics::~BusPhysics()
{
    if (!m->system)
        return;
    if (m->steps > 0)
        std::printf("Fisica (Jolt): %llu passos, media %.3f ms por passo, maximo %.3f ms\n",
                    static_cast<unsigned long long>(m->steps), m->total_ms / static_cast<double>(m->steps), m->max_ms);

    m->system->RemoveStepListener(m->vehicle);
    m->system->RemoveConstraint(m->vehicle);
    m->vehicle = nullptr;
    JPH::BodyInterface& bodies = m->Bodies();
    for (JPH::Body* b : { m->bus, m->ground })
    {
        bodies.RemoveBody(b->GetID());
        bodies.DestroyBody(b->GetID());
    }
}

bool BusPhysics::IsCreated() const { return m->vehicle != nullptr; }

const BusPhysicsState& BusPhysics::GetState() const { return m->state; }

void BusPhysics::Create(const BusPhysicsSetup& setup, const glm::vec3& origin, float yaw)
{
    if (IsCreated())
        return;
    InitJoltOnce();
    Impl& s = *m;
    s.setup = setup;

    s.temp_allocator = std::make_unique<JPH::TempAllocatorImpl>(2 * 1024 * 1024);
    s.job_system     = std::make_unique<JPH::JobSystemSingleThreaded>(JPH::cMaxPhysicsJobs);

    // Duas camadas que não colidem entre si: o único contato do ônibus com o mundo
    // é pelas rodas (GroundTester) e pelas colisões de collisions.cpp.
    s.broad_phase_layers = std::make_unique<JPH::BroadPhaseLayerInterfaceTable>(2, 2);
    s.broad_phase_layers->MapObjectToBroadPhaseLayer(kLayerStatic, JPH::BroadPhaseLayer(0));
    s.broad_phase_layers->MapObjectToBroadPhaseLayer(kLayerMoving, JPH::BroadPhaseLayer(1));
    s.object_pair_filter  = std::make_unique<JPH::ObjectLayerPairFilterTable>(2);
    s.object_vs_bp_filter = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
        *s.broad_phase_layers, 2, *s.object_pair_filter, 2);

    s.system = std::make_unique<JPH::PhysicsSystem>();
    s.system->Init(16, 0, 64, 64, *s.broad_phase_layers, *s.object_vs_bp_filter, *s.object_pair_filter);
    JPH::BodyInterface& bodies = s.Bodies();

    // Corpo estático de referência para os contatos das rodas
    JPH::BodyCreationSettings ground_settings(new JPH::BoxShape(JPH::Vec3(1.0f, 1.0f, 1.0f)),
                                              JPH::RVec3(0.0f, -10000.0f, 0.0f), JPH::Quat::sIdentity(),
                                              JPH::EMotionType::Static, kLayerStatic);
    ground_settings.mFriction = kGroundFriction;
    s.ground = bodies.CreateBody(ground_settings);
    bodies.AddBody(s.ground->GetID(), JPH::EActivation::DontActivate);

    // Carroceria: caixa da "Carroceria" com o centro de massa deslocado para baixo
    const glm::vec3 half   = 0.5f * (setup.body_max - setup.body_min);
    const glm::vec3 center = 0.5f * (setup.body_max + setup.body_min);
    JPH::RefConst<JPH::Shape> box = new JPH::BoxShape(ToJ(half), std::min(0.05f, std::min(half.x, std::min(half.y, half.z))));
    JPH::RotatedTranslatedShapeSettings placed(ToJ(center), JPH::Quat::sIdentity(), box);
    JPH::OffsetCenterOfMassShapeSettings with_com(ToJ(setup.center_of_mass - center), placed.Create().Get());
    JPH::RefConst<JPH::Shape> body_shape = with_com.Create().Get();

    const JPH::Quat start_rotation = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), yaw);
    JPH::BodyCreationSettings bus_settings(body_shape, JPH::RVec3(origin.x, origin.y, origin.z), start_rotation,
                                           JPH::EMotionType::Dynamic, kLayerMoving);
    bus_settings.mOverrideMassProperties       = JPH::EOverrideMassProperties::CalculateInertia;
    bus_settings.mMassPropertiesOverride.mMass = setup.mass;
    bus_settings.mAllowSleeping                = false;
    bus_settings.mLinearDamping                = 0.0f; // resistências aplicadas em Step
    s.bus = bodies.CreateBody(bus_settings);
    bodies.AddBody(s.bus->GetID(), JPH::EActivation::Activate);

    // Veículo: 4 rodas, dianteiras esterçam, freio de mão só atrás
    JPH::VehicleConstraintSettings vehicle_settings;
    vehicle_settings.mUp                 = JPH::Vec3(0.0f, 1.0f, 0.0f);
    vehicle_settings.mForward            = JPH::Vec3(0.0f, 0.0f, -1.0f);
    vehicle_settings.mMaxPitchRollAngle  = kMaxPitchRoll;
    const float r = setup.wheel_radius;
    for (int i = 0; i < 4; ++i)
    {
        const bool front = (i < 2);
        JPH::WheelSettingsWV* w = new JPH::WheelSettingsWV();
        w->mPosition             = ToJ(setup.wheel_center[i] + glm::vec3(0.0f, kAttachHeight, 0.0f));
        w->mWheelForward         = JPH::Vec3(0.0f, 0.0f, -1.0f);
        // Forças do pneu aplicadas no centro da roda (mais estável que no ponto de contato)
        w->mEnableSuspensionForcePoint = true;
        w->mSuspensionForcePoint       = ToJ(setup.wheel_center[i]);
        w->mRadius               = r;
        w->mWidth                = setup.wheel_width;
        w->mSuspensionMinLength  = kSuspensionMinLength;
        w->mSuspensionMaxLength  = kSuspensionMaxLength;
        // Rigidez explícita a partir de 1/4 da massa (no modo "frequência" o Jolt usa a
        // massa efetiva de cada roda, que inclui a inércia de rotação e deixa as molas
        // bem mais duras que o esperado)
        const float omega       = 2.0f * JPH::JPH_PI * kSpringFrequency;
        const float corner_mass = 0.25f * setup.mass;
        w->mSuspensionSpring.mMode      = JPH::ESpringMode::StiffnessAndDamping;
        w->mSuspensionSpring.mStiffness = corner_mass * omega * omega;
        w->mSuspensionSpring.mDamping   = 2.0f * kSpringDamping * corner_mass * omega;
        w->mMaxSteerAngle        = front ? setup.max_steer_angle : 0.0f;
        w->mInertia              = 0.5f * kWheelMass * r * r;
        // Torque de freio que daria brake_decel com as 4 rodas (o atrito do pneu limita)
        w->mMaxBrakeTorque       = setup.mass * setup.brake_decel * r / 4.0f;
        w->mMaxHandBrakeTorque   = front ? 0.0f : setup.mass * setup.handbrake_decel * r / 2.0f;
        vehicle_settings.mWheels.push_back(w);
    }
    // Sem barras estabilizadoras: no Jolt o "impulso" da barra entra no solver como
    // velocidade (rigidez * diferença * dt), e com a massa do ônibus valores que
    // segurariam a rolagem lançam a carroceria. A rolagem já fica pequena (o atrito
    // lateral do pneu a segura).

    JPH::WheeledVehicleControllerSettings* controller_settings = new JPH::WheeledVehicleControllerSettings();
    // Sem trem de força do Jolt (a tração vem de BusDrivetrain). O controlador do Jolt, porém,
    // supõe ao menos um diferencial: sem nenhum, o JPH_ASSERT da soma das frações de torque
    // (WheeledVehicleController::PostCollide) aborta o build Debug. Fica um diferencial no
    // eixo traseiro com a caixa manual em neutro (marcha 0, a padrão, que o modo Manual nunca
    // troca): relação 0 zera a força da embreagem e o motor do Jolt nunca toca as rodas.
    controller_settings->mTransmission.mMode = JPH::ETransmissionMode::Manual;
    controller_settings->mDifferentials.resize(1);
    controller_settings->mDifferentials[0].mLeftWheel  = 2;
    controller_settings->mDifferentials[0].mRightWheel = 3;
    vehicle_settings.mController = controller_settings;

    s.vehicle    = new JPH::VehicleConstraint(*s.bus, vehicle_settings);
    s.tester     = new GroundTester(s.ground);
    s.vehicle->SetVehicleCollisionTester(s.tester);
    s.controller = static_cast<JPH::WheeledVehicleController*>(s.vehicle->GetController());
    s.system->AddConstraint(s.vehicle);
    s.system->AddStepListener(s.vehicle);

    // Assenta a suspensão parado, com os freios puxados
    BusPhysicsInput settle;
    settle.brake     = 1.0f;
    settle.handbrake = 1.0f;
    const int settle_steps = static_cast<int>(kSettleSeconds * kStepHz);
    for (int i = 0; i < settle_steps; ++i)
        s.Step(settle);
    s.Bodies().SetLinearVelocity(s.bus->GetID(), JPH::Vec3::sZero());
    s.Bodies().SetAngularVelocity(s.bus->GetID(), JPH::Vec3::sZero());

    s.curr = s.prev = s.Read();
    s.accumulator   = 0.0f;
    s.RefreshState(1.0f);
}

void BusPhysics::Update(float dt, const BusPhysicsInput& input)
{
    if (!IsCreated())
        return;
    Impl& s = *m;
    const float h = 1.0f / kStepHz;

    // Limita o atraso acumulado (pausas, carregamento): no máximo 8 passos por quadro
    s.accumulator += std::clamp(dt, 0.0f, 8.0f * h);
    while (s.accumulator >= h)
    {
        const auto t0 = std::chrono::steady_clock::now();
        s.prev = s.curr;
        s.Step(input);
        s.curr = s.Read();
        s.accumulator -= h;
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        ++s.steps;
        s.total_ms += ms;
        s.max_ms = std::max(s.max_ms, ms);
    }
    s.RefreshState(s.accumulator / h);
}
