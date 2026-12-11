// ============================================================================
// particles.cpp - Sistema de partículas de fumaça (Option A + C)
//
// Emite fumaça nos pneus em:
//   1. Burnout (motor ligado + acelerador + freio de mão)
//   2. Frenagem com freio de mão em movimento
//   3. Frenagem brusca no pedal
//   4. Arrancada brusca ou saída em rampa íngreme
//   5. Curva em alta velocidade (derrapagem lateral nas rodas externas)
// E emissão sutil contínua no escapamento traseiro esquerdo (VW 17-230 EOD)
// quando o motor está ligado, com deflexão para não atravessar a carroceria.
// ============================================================================

#include "particles.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include <glm/gtc/type_ptr.hpp>

#include "bus.h"
#include "lighting.h"
#include "matrices.h"
#include "scene.h"

SmokeSystem g_Smoke;

namespace
{
inline float ClampF(float v, float lo, float hi)
{
    return std::max(lo, std::min(hi, v));
}

inline float SmoothstepF(float edge0, float edge1, float x)
{
    float t = ClampF((x - edge0) / std::max(1e-6f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float FadeQuintic(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline int PositiveMod(int a, int m)
{
    int r = a % m;
    return (r < 0) ? (r + m) : r;
}

inline unsigned int Hash2D(int x, int y, unsigned int seed)
{
    unsigned int h = static_cast<unsigned int>(x) * 374761393u
                   + static_cast<unsigned int>(y) * 668265263u
                   + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float HashFloat01(int x, int y, unsigned int seed)
{
    return static_cast<float>(Hash2D(x, y, seed) & 0x00FFFFFFu) / 16777215.0f;
}

float PeriodicValueNoise(float u, float v, int period, unsigned int seed)
{
    float gx = u * static_cast<float>(period);
    float gy = v * static_cast<float>(period);
    int ix0 = static_cast<int>(std::floor(gx));
    int iy0 = static_cast<int>(std::floor(gy));
    float fx = gx - static_cast<float>(ix0);
    float fy = gy - static_cast<float>(iy0);

    int wx0 = PositiveMod(ix0, period);
    int wy0 = PositiveMod(iy0, period);
    int wx1 = PositiveMod(ix0 + 1, period);
    int wy1 = PositiveMod(iy0 + 1, period);

    float n00 = HashFloat01(wx0, wy0, seed);
    float n10 = HashFloat01(wx1, wy0, seed);
    float n01 = HashFloat01(wx0, wy1, seed);
    float n11 = HashFloat01(wx1, wy1, seed);

    float sx = FadeQuintic(fx);
    float sy = FadeQuintic(fy);
    float nx0 = n00 + sx * (n10 - n00);
    float nx1 = n01 + sx * (n11 - n01);
    return nx0 + sy * (nx1 - nx0);
}

float PeriodicFbm(float u, float v, int base_period, int octaves, unsigned int seed)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float norm_acc = 0.0f;
    int period = base_period;
    for (int o = 0; o < octaves; ++o)
    {
        sum += amp * PeriodicValueNoise(u, v, period, seed + static_cast<unsigned int>(o * 131));
        norm_acc += amp;
        amp *= 0.5f;
        period *= 2;
    }
    return (norm_acc > 0.0f) ? (sum / norm_acc) : 0.0f;
}

float NextRand01(unsigned int& state)
{
    state = state * 1664525u + 1013904223u;
    return static_cast<float>((state >> 8) & 0x00FFFFFFu) / 16777215.0f;
}

float RandRange(unsigned int& state, float lo, float hi)
{
    return lo + (hi - lo) * NextRand01(state);
}

glm::vec3 WheelContactWorld(
    const glm::mat4& bus_model,
    const char*      wheel_name,
    float            susp_offset,
    float            side_sign
)
{
    auto it = g_VirtualScene.find(wheel_name);
    if (it == g_VirtualScene.end())
        return glm::vec3(0.0f);

    const SceneObject& w = it->second;
    glm::vec3 c = (w.bbox_max + w.bbox_min) * 0.5f;
    float r = (w.bbox_max.y - w.bbox_min.y) * 0.5f;

    // Desloca ligeiramente para a face externa do pneu para a fumaça rolar por fora do para-lama
    glm::vec4 local_contact(c.x + side_sign * 0.18f, c.y + susp_offset - r * 0.88f, c.z, 1.0f);
    glm::vec4 world_contact = bus_model * local_contact;
    return glm::vec3(world_contact.x, world_contact.y, world_contact.z);
}

void GetBusCabinBounds(glm::vec3& out_min, glm::vec3& out_max)
{
    auto body_it = g_VirtualScene.find("Carroceria");
    if (body_it != g_VirtualScene.end())
    {
        out_min = body_it->second.bbox_min;
        out_max = body_it->second.bbox_max;
    }
    else
    {
        out_min = glm::vec3(-1.27f, 0.39f, -5.40f);
        out_max = glm::vec3( 1.25f, 3.21f,  6.64f);
    }
}

glm::mat4 ComputeBusInverseModel(const Bus& bus)
{
    const float inv_sx = (std::fabs(bus.scale.x) > 1e-5f) ? (1.0f / bus.scale.x) : 1.0f;
    const float inv_sy = (std::fabs(bus.scale.y) > 1e-5f) ? (1.0f / bus.scale.y) : 1.0f;
    const float inv_sz = (std::fabs(bus.scale.z) > 1e-5f) ? (1.0f / bus.scale.z) : 1.0f;

    return Matrix_Scale(inv_sx, inv_sy, inv_sz)
         * Matrix_Translate(0.0f, 0.0f, bus.body_pivot_z)
         * Matrix_Rotate_Z(-bus.roll)
         * Matrix_Rotate_X(-bus.pitch)
         * Matrix_Translate(0.0f, 0.0f, -bus.body_pivot_z)
         * Matrix_Rotate_Y(-bus.yaw)
         * Matrix_Translate(-bus.position.x, -bus.position.y, -bus.position.z);
}
} // namespace

SmokeSystem::SmokeSystem()
    : m_NextSlot(0)
    , m_ExhaustAccum(0.0f)
    , m_RngState(0x9E3779B9u)
    , m_Initialized(false)
    , m_ProgramID(0)
    , m_Vao(0)
    , m_QuadVbo(0)
    , m_InstanceVbo(0)
    , m_SmokeTex(0)
{
    std::memset(m_Particles, 0, sizeof(m_Particles));
    std::memset(m_InstanceBuffer, 0, sizeof(m_InstanceBuffer));
    for (int i = 0; i < 4; ++i)
        m_WheelAccum[i] = 0.0f;
}

void SmokeSystem::Init()
{
    if (m_Initialized)
        return;

    ReloadShaders();
    CreateProceduralTexture();
    CreateBuffers();
    Clear();

    m_Initialized = true;
}

void SmokeSystem::ReloadShaders()
{
    GLuint vs = LoadShader_Vertex("../../src/shaders/shader_smoke_vertex.glsl");
    GLuint fs = LoadShader_Fragment("../../src/shaders/shader_smoke_fragment.glsl");

    if (m_ProgramID != 0)
        glDeleteProgram(m_ProgramID);

    m_ProgramID = CreateGpuProgram(vs, fs);
}

void SmokeSystem::Destroy()
{
    if (m_ProgramID != 0)
    {
        glDeleteProgram(m_ProgramID);
        m_ProgramID = 0;
    }
    if (m_Vao != 0)
    {
        glDeleteVertexArrays(1, &m_Vao);
        m_Vao = 0;
    }
    if (m_QuadVbo != 0)
    {
        glDeleteBuffers(1, &m_QuadVbo);
        m_QuadVbo = 0;
    }
    if (m_InstanceVbo != 0)
    {
        glDeleteBuffers(1, &m_InstanceVbo);
        m_InstanceVbo = 0;
    }
    if (m_SmokeTex != 0)
    {
        glDeleteTextures(1, &m_SmokeTex);
        m_SmokeTex = 0;
    }
    m_Initialized = false;
}

void SmokeSystem::Clear()
{
    for (int i = 0; i < kMaxParticles; ++i)
        m_Particles[i].active = false;
    for (int i = 0; i < 4; ++i)
        m_WheelAccum[i] = 0.0f;
    m_ExhaustAccum = 0.0f;
    m_NextSlot = 0;
}

void SmokeSystem::CreateProceduralTexture()
{
    const int kSize = 256;
    std::vector<float> density_field(kSize * kSize, 0.0f);
    std::vector<float> fine_field(kSize * kSize, 0.0f);
    std::vector<unsigned char> pixels(kSize * kSize * 4, 0);

    for (int y = 0; y < kSize; ++y)
    {
        float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kSize);
        float dy = v * 2.0f - 1.0f;

        for (int x = 0; x < kSize; ++x)
        {
            float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kSize);
            float dx = u * 2.0f - 1.0f;
            float dist = std::sqrt(dx * dx + dy * dy);

            // Domain-warping para formar fiapos orgânicos em vez de disco uniforme
            float warp_x = (PeriodicFbm(u, v, 3, 3, 101u) - 0.5f) * 0.22f;
            float warp_y = (PeriodicFbm(u + 0.37f, v + 0.19f, 3, 3, 211u) - 0.5f) * 0.22f;

            float fbm_warped = PeriodicFbm(u + warp_x, v + warp_y, 4, 5, 17u);
            float fbm_fine   = PeriodicFbm(u * 1.5f + warp_y, v * 1.5f - warp_x, 8, 3, 79u);

            float radial     = 1.0f - SmoothstepF(0.08f, 0.96f, dist);
            float outer_fade = 1.0f - SmoothstepF(0.76f, 0.98f, dist);
            float wispy      = SmoothstepF(0.24f, 0.82f, fbm_warped);

            float d = radial * outer_fade * wispy;
            int idx = y * kSize + x;
            density_field[idx] = ClampF(d, 0.0f, 1.0f);
            fine_field[idx]    = ClampF(fbm_fine, 0.0f, 1.0f);
        }
    }

    // Calcula gradiente 2D da densidade para gerar relevo volumétrico (normal perturbation em GB)
    for (int y = 0; y < kSize; ++y)
    {
        int ym = std::max(0, y - 1);
        int yp = std::min(kSize - 1, y + 1);
        for (int x = 0; x < kSize; ++x)
        {
            int xm = std::max(0, x - 1);
            int xp = std::min(kSize - 1, x + 1);

            int idx = y * kSize + x;
            float gx = (density_field[y * kSize + xp] - density_field[y * kSize + xm]) * 6.0f;
            float gy = (density_field[yp * kSize + x] - density_field[ym * kSize + x]) * 6.0f;

            float packed_gx = 0.5f + 0.5f * ClampF(-gx, -1.0f, 1.0f);
            float packed_gy = 0.5f + 0.5f * ClampF(-gy, -1.0f, 1.0f);

            int p = idx * 4;
            pixels[p + 0] = static_cast<unsigned char>(density_field[idx] * 255.0f);
            pixels[p + 1] = static_cast<unsigned char>(packed_gx * 255.0f);
            pixels[p + 2] = static_cast<unsigned char>(packed_gy * 255.0f);
            pixels[p + 3] = static_cast<unsigned char>(fine_field[idx] * 255.0f);
        }
    }

    if (m_SmokeTex != 0)
        glDeleteTextures(1, &m_SmokeTex);

    glGenTextures(1, &m_SmokeTex);
    glBindTexture(GL_TEXTURE_2D, m_SmokeTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void SmokeSystem::CreateBuffers()
{
    static const float kQuadVertices[16] = {
        -1.0f, -1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 0.0f,
        -1.0f,  1.0f, 0.0f, 1.0f,
         1.0f,  1.0f, 1.0f, 1.0f
    };

    glGenVertexArrays(1, &m_Vao);
    glBindVertexArray(m_Vao);

    glGenBuffers(1, &m_QuadVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_QuadVbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVertices), kQuadVertices, GL_STATIC_DRAW);

    // layout(location = 0): vec2 quad_corner
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);

    // layout(location = 1): vec2 quad_uv
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));

    glGenBuffers(1, &m_InstanceVbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_InstanceVbo);
    glBufferData(GL_ARRAY_BUFFER, kMaxParticles * sizeof(InstanceData), nullptr, GL_STREAM_DRAW);

    // layout(location = 2): vec4 inst_pos_size
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(InstanceData), (void*)0);
    glVertexAttribDivisor(2, 1);

    // layout(location = 3): vec4 inst_color_alpha
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, sizeof(InstanceData), (void*)(4 * sizeof(float)));
    glVertexAttribDivisor(3, 1);

    // layout(location = 4): vec4 inst_meta
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, sizeof(InstanceData), (void*)(8 * sizeof(float)));
    glVertexAttribDivisor(4, 1);

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void SmokeSystem::SpawnParticle(
    const glm::vec3& pos,
    const glm::vec3& vel,
    const glm::vec3& color,
    float            max_life,
    float            start_size,
    float            end_size,
    float            base_alpha,
    float            drag,
    float            buoyancy,
    float            ground_y
)
{
    int slot = -1;
    for (int i = 0; i < kMaxParticles; ++i)
    {
        int idx = (m_NextSlot + i) % kMaxParticles;
        if (!m_Particles[idx].active)
        {
            slot = idx;
            break;
        }
    }
    if (slot < 0)
    {
        slot = m_NextSlot;
    }
    m_NextSlot = (slot + 1) % kMaxParticles;

    Particle& p = m_Particles[slot];
    p.pos        = pos;
    p.vel        = vel;
    p.color      = color;
    p.age        = 0.0f;
    p.max_life   = max_life;
    p.start_size = start_size;
    p.end_size   = end_size;
    p.base_alpha = base_alpha;
    p.rot        = RandRange(m_RngState, 0.0f, 6.2831853f);
    p.ang_vel    = RandRange(m_RngState, -0.65f, 0.65f);
    p.drag       = drag;
    p.buoyancy   = buoyancy;
    p.ground_y   = ground_y;
    p.seed       = NextRand01(m_RngState);
    p.active     = true;
}

void SmokeSystem::Update(double deltaT, const Bus& bus)
{
    if (!m_Initialized)
        return;

    const float dt = std::min(0.1f, std::max(0.0f, static_cast<float>(deltaT)));
    if (dt <= 0.0f)
        return;

    // 1. Geometria de referência do ônibus (via matrices.h) para atualização e deflexão
    const glm::mat4 bus_model     = bus.GetModelMatrix();
    const glm::mat4 bus_inv_model = ComputeBusInverseModel(bus);
    glm::vec3 cabin_min, cabin_max;
    GetBusCabinBounds(cabin_min, cabin_max);

    const glm::vec3 defl_min = cabin_min + glm::vec3(-0.15f, -0.05f, -0.10f);
    const glm::vec3 defl_max = cabin_max + glm::vec3( 0.15f,  0.10f,  0.10f);

    // 2. Atualiza partículas vivas e deflete fora da carroceria
    for (int i = 0; i < kMaxParticles; ++i)
    {
        Particle& p = m_Particles[i];
        if (!p.active)
            continue;

        p.age += dt;
        if (p.age >= p.max_life)
        {
            p.active = false;
            continue;
        }

        const float horiz_damp = std::exp(-p.drag * dt);
        p.vel.x *= horiz_damp;
        p.vel.z *= horiz_damp;
        p.vel.y  = p.vel.y * std::exp(-1.1f * dt) + p.buoyancy * dt;

        p.pos += p.vel * dt;
        p.rot += p.ang_vel * dt;

        // Mantém os centros das partículas fora do interior da carroceria
        glm::vec4 p_loc4 = bus_inv_model * glm::vec4(p.pos, 1.0f);
        if (p_loc4.x > defl_min.x && p_loc4.x < defl_max.x &&
            p_loc4.y > defl_min.y && p_loc4.y < defl_max.y &&
            p_loc4.z > defl_min.z && p_loc4.z < defl_max.z)
        {
            float d_left  = p_loc4.x - defl_min.x;
            float d_right = defl_max.x - p_loc4.x;
            float d_rear  = defl_max.z - p_loc4.z;

            glm::vec3 local_n(0.0f);
            if (d_left <= d_right && d_left <= d_rear)
            {
                p_loc4.x = defl_min.x;
                local_n  = glm::vec3(-1.0f, 0.15f, 0.0f);
            }
            else if (d_right <= d_rear)
            {
                p_loc4.x = defl_max.x;
                local_n  = glm::vec3(1.0f, 0.15f, 0.0f);
            }
            else
            {
                p_loc4.z = defl_max.z;
                local_n  = glm::vec3(0.0f, 0.15f, 1.0f);
            }

            glm::vec4 pushed_w = bus_model * p_loc4;
            p.pos = glm::vec3(pushed_w.x, pushed_w.y, pushed_w.z);

            glm::vec4 world_n4 = Matrix_Rotate_Y(bus.yaw) * glm::vec4(local_n, 0.0f);
            p.vel += glm::vec3(world_n4.x, world_n4.y, world_n4.z) * 1.1f;
        }
    }

    const glm::vec4 fwd4 = Matrix_Rotate_Y(bus.yaw) * bus.forward_local;
    const glm::vec3 fwd(fwd4.x, fwd4.y, fwd4.z);
    const glm::vec3 right(fwd.z, 0.0f, -fwd.x);
    const glm::vec3 bus_vel = fwd * bus.speed;

    // Contatos externos das 4 rodas: 0=FL, 1=FR, 2=RL, 3=RR
    const glm::vec3 contacts[4] = {
        WheelContactWorld(bus_model, "wheel_fl", bus.wheel_offset_fl, -1.0f),
        WheelContactWorld(bus_model, "wheel_fr", bus.wheel_offset_fr,  1.0f),
        WheelContactWorld(bus_model, "wheel_rl", bus.wheel_offset_rl, -1.0f),
        WheelContactWorld(bus_model, "wheel_rr", bus.wheel_offset_rr,  1.0f)
    };

    float rates[4]      = { 0.0f, 0.0f, 0.0f, 0.0f };
    float alpha_hint[4] = { 0.14f, 0.14f, 0.14f, 0.14f };
    const float abs_speed = std::fabs(bus.speed);

    // Gatilho 1: Burnout (acelerar com freio de mão segurado) -> rodas traseiras
    if (bus.is_burnout_active)
    {
        rates[2] = std::max(rates[2], 24.0f);
        rates[3] = std::max(rates[3], 24.0f);
        alpha_hint[2] = 0.22f;
        alpha_hint[3] = 0.22f;
    }

    // Gatilho 2: Frenagem com freio de mão em movimento -> rodas traseiras travadas
    if (bus.handbrake_active && abs_speed > 3.0f)
    {
        float t = ClampF((abs_speed - 3.0f) / 10.0f, 0.25f, 1.0f);
        float r = 12.0f + 8.0f * t;
        rates[2] = std::max(rates[2], r);
        rates[3] = std::max(rates[3], r);
        alpha_hint[2] = std::max(alpha_hint[2], 0.18f);
        alpha_hint[3] = std::max(alpha_hint[3], 0.18f);
    }

    // Gatilho 3: Frenagem brusca no pedal -> 4 rodas
    if (bus.brake_force > 0.72f * bus.brake_max && abs_speed > 6.5f)
    {
        float brake_ratio = ClampF((bus.brake_force - 0.72f * bus.brake_max) / (0.28f * bus.brake_max), 0.2f, 1.0f);
        float speed_ratio = ClampF((abs_speed - 6.5f) / 12.0f, 0.2f, 1.0f);
        float r = 7.0f + 6.0f * brake_ratio * speed_ratio;
        for (int w = 0; w < 4; ++w)
            rates[w] = std::max(rates[w], r);
    }

    // Gatilho 4: Arrancada brusca / saída em aclive forte -> rodas traseiras
    if (bus.engine_on && bus.throttle_active && abs_speed < 3.8f &&
        (bus.longitudinal_accel > 2.2f || bus.terrain_pitch > 0.07f))
    {
        rates[2] = std::max(rates[2], 10.0f);
        rates[3] = std::max(rates[3], 10.0f);
    }

    // Gatilho 5: Curva em alta velocidade -> rodas externas à curva
    if (std::fabs(bus.lateral_accel) > 4.2f && abs_speed > 5.0f)
    {
        float excess = ClampF((std::fabs(bus.lateral_accel) - 4.2f) / 5.0f, 0.2f, 1.0f);
        float r = 9.0f + 6.0f * excess;
        if (bus.lateral_accel > 0.0f)
        {
            rates[1] = std::max(rates[1], r);
            rates[3] = std::max(rates[3], r);
        }
        else
        {
            rates[0] = std::max(rates[0], r);
            rates[2] = std::max(rates[2], r);
        }
    }

    // Emite partículas das rodas (cinza natural translúcido rolando para fora dos para-lamas)
    for (int w = 0; w < 4; ++w)
    {
        if (rates[w] <= 0.01f)
        {
            m_WheelAccum[w] = 0.0f;
            continue;
        }

        m_WheelAccum[w] += rates[w] * dt;
        int count = static_cast<int>(m_WheelAccum[w]);
        if (count > 4) count = 4;
        m_WheelAccum[w] -= static_cast<float>(count);

        for (int c = 0; c < count; ++c)
        {
            float side_sign = (w == 0 || w == 2) ? -1.0f : 1.0f;
            glm::vec3 jitter(
                RandRange(m_RngState, -0.10f, 0.10f),
                RandRange(m_RngState,  0.03f, 0.10f),
                RandRange(m_RngState, -0.10f, 0.10f)
            );
            glm::vec3 spawn_pos = contacts[w] + jitter;

            glm::vec3 kick = -fwd * static_cast<float>(bus.gear) * RandRange(m_RngState, 0.8f, 2.2f)
                           + right * (side_sign * RandRange(m_RngState, 0.65f, 1.65f))
                           + glm::vec3(0.0f, RandRange(m_RngState, 0.15f, 0.45f), 0.0f);
            glm::vec3 vel = bus_vel * 0.30f + kick;

            // Albedo cinza linear moderado (após gamma, resulta em fumaça cinza-clara natural, sem branco estourado)
            float shade = RandRange(m_RngState, 0.24f, 0.38f);
            glm::vec3 col(shade, shade * 1.01f, shade * 1.03f);

            float life = bus.is_burnout_active
                       ? RandRange(m_RngState, 1.4f, 2.3f)
                       : RandRange(m_RngState, 1.0f, 1.7f);
            float start_sz = RandRange(m_RngState, 0.24f, 0.36f);
            float end_sz   = start_sz * RandRange(m_RngState, 3.0f, 4.4f);
            float alpha    = alpha_hint[w] * RandRange(m_RngState, 0.80f, 1.15f);

            SpawnParticle(spawn_pos, vel, col, life, start_sz, end_sz, alpha, 2.4f, 0.30f, contacts[w].y);
        }
    }

    // Gatilho 6: Escapamento traseiro esquerdo sob o para-choque (VW 17-230 EOD), bem sutil
    if (bus.engine_on)
    {
        float exhaust_rate = bus.throttle_active ? 8.5f : 4.5f;
        m_ExhaustAccum += exhaust_rate * dt;
        int count = static_cast<int>(m_ExhaustAccum);
        if (count > 2) count = 2;
        m_ExhaustAccum -= static_cast<float>(count);

        glm::vec3 exh_local(
            cabin_min.x + 0.30f,
            cabin_min.y - 0.06f,
            cabin_max.z + 0.05f
        );
        glm::vec4 exh_w4 = bus_model * glm::vec4(exh_local, 1.0f);
        glm::vec3 exh_pos(exh_w4.x, exh_w4.y, exh_w4.z);
        float ground_y = 0.5f * (contacts[2].y + contacts[3].y);

        for (int c = 0; c < count; ++c)
        {
            glm::vec3 jitter(
                RandRange(m_RngState, -0.03f, 0.03f),
                RandRange(m_RngState, -0.02f, 0.02f),
                RandRange(m_RngState, -0.03f, 0.03f)
            );
            glm::vec3 vel = bus_vel * 0.20f
                          - fwd * RandRange(m_RngState, 1.6f, 2.6f)
                          + right * RandRange(m_RngState, -0.18f, 0.12f)
                          + glm::vec3(0.0f, RandRange(m_RngState, 0.12f, 0.30f), 0.0f);

            float shade = bus.throttle_active
                        ? RandRange(m_RngState, 0.18f, 0.26f)
                        : RandRange(m_RngState, 0.22f, 0.30f);
            glm::vec3 col(shade, shade, shade * 1.02f);

            float alpha = bus.throttle_active
                        ? RandRange(m_RngState, 0.05f, 0.08f)
                        : RandRange(m_RngState, 0.03f, 0.05f);
            float start_sz = RandRange(m_RngState, 0.09f, 0.14f);
            float end_sz   = start_sz * RandRange(m_RngState, 2.6f, 3.6f);
            float life     = RandRange(m_RngState, 0.70f, 1.20f);

            SpawnParticle(exh_pos + jitter, vel, col, life, start_sz, end_sz, alpha, 2.8f, 0.24f, ground_y);
        }
    }
    else
    {
        m_ExhaustAccum = 0.0f;
    }
}

void SmokeSystem::Draw(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& camera_pos,
    const Lighting&  lighting,
    const Bus&       bus,
    bool             fog_enabled,
    const glm::vec3& focus_pos
)
{
    if (!m_Initialized || m_ProgramID == 0 || m_Vao == 0)
        return;

    struct SortItem
    {
        int   idx;
        float dist2;
    };
    SortItem items[kMaxParticles];
    int active_count = 0;

    for (int i = 0; i < kMaxParticles; ++i)
    {
        const Particle& p = m_Particles[i];
        if (!p.active)
            continue;
        glm::vec3 d = p.pos - camera_pos;
        items[active_count].idx   = i;
        items[active_count].dist2 = d.x * d.x + d.y * d.y + d.z * d.z;
        ++active_count;
    }

    if (active_count == 0)
        return;

    std::sort(items, items + active_count, [](const SortItem& a, const SortItem& b) {
        return a.dist2 > b.dist2;
    });

    for (int k = 0; k < active_count; ++k)
    {
        const Particle& p = m_Particles[items[k].idx];
        float t = ClampF(p.age / p.max_life, 0.0f, 1.0f);

        float fade_in  = SmoothstepF(0.0f, 0.10f, t);
        float fade_out = std::pow(1.0f - SmoothstepF(0.14f, 1.0f, t), 1.5f);
        float alpha    = p.base_alpha * fade_in * fade_out;

        float size = p.start_size + (p.end_size - p.start_size) * std::sqrt(t);

        InstanceData& inst = m_InstanceBuffer[k];
        inst.pos_x    = p.pos.x;
        inst.pos_y    = p.pos.y;
        inst.pos_z    = p.pos.z;
        inst.size     = size;
        inst.col_r    = p.color.r;
        inst.col_g    = p.color.g;
        inst.col_b    = p.color.b;
        inst.alpha    = alpha;
        inst.rot      = p.rot;
        inst.ground_y = p.ground_y;
        inst.age_norm = t;
        inst.seed     = p.seed;
    }

    glBindBuffer(GL_ARRAY_BUFFER, m_InstanceVbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, active_count * sizeof(InstanceData), m_InstanceBuffer);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glm::vec3 cabin_min, cabin_max;
    GetBusCabinBounds(cabin_min, cabin_max);
    glm::mat4 bus_inv_model = ComputeBusInverseModel(bus);

    glUseProgram(m_ProgramID);
    glUniformMatrix4fv(glGetUniformLocation(m_ProgramID, "view"),          1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(glGetUniformLocation(m_ProgramID, "projection"),    1, GL_FALSE, glm::value_ptr(projection));
    glUniform3fv(glGetUniformLocation(m_ProgramID, "camera_pos"),          1, glm::value_ptr(camera_pos));
    glUniformMatrix4fv(glGetUniformLocation(m_ProgramID, "bus_inv_model"), 1, GL_FALSE, glm::value_ptr(bus_inv_model));
    glUniform3fv(glGetUniformLocation(m_ProgramID, "bus_cabin_min"),       1, glm::value_ptr(cabin_min));
    glUniform3fv(glGetUniformLocation(m_ProgramID, "bus_cabin_max"),       1, glm::value_ptr(cabin_max));

    lighting.ApplyUniforms(m_ProgramID, fog_enabled, focus_pos);

    glActiveTexture(GL_TEXTURE15);
    glBindTexture(GL_TEXTURE_2D, m_SmokeTex);
    glUniform1i(glGetUniformLocation(m_ProgramID, "SmokeTex"), 15);

    glEnable(GL_BLEND);
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);

    glBindVertexArray(m_Vao);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, active_count);
    glBindVertexArray(0);

    glBindTexture(GL_TEXTURE_2D, 0);
    glEnable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
}
