#ifndef _PARTICLES_H
#define _PARTICLES_H

// ============================================================================
// particles.h - Sistema de partículas de fumaça dos pneus e escapamento
//
// Implementa billboards instanciados (Option A + C):
//   - Textura procedural fBm macia gerada em Init()
//   - Normais esféricas reconstruídas no shader para iluminação 3D realista
//   - Soft fade de contato com o chão (v_world_pos.y - v_ground_y)
//   - Hook pronto para futuro Shadow Mapping
// ============================================================================

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "gfx/mesh.h"
#include "gfx/uniform_buffer.h"
#include "gfx/texture.h"
#include "gfx/program.h"

class Bus;
class Lighting;

class SmokeSystem
{
public:
    static const int kMaxParticles = 512;

    SmokeSystem();

    void Init();
    void ReloadShaders();
    void Destroy();
    void Clear();

    void Update(double deltaT, const Bus& bus);

    void Draw(
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& camera_pos,
        const Lighting&  lighting,
        const Bus&       bus,
        bool             fog_enabled,
        const glm::vec3& focus_pos
    );

private:
    struct Particle
    {
        glm::vec3 pos;
        glm::vec3 vel;
        glm::vec3 color;
        float     age;
        float     max_life;
        float     start_size;
        float     end_size;
        float     base_alpha;
        float     rot;
        float     ang_vel;
        float     drag;
        float     buoyancy;
        float     ground_y;
        float     seed;
        bool      active;
    };

    struct InstanceData
    {
        float pos_x, pos_y, pos_z, size;
        float col_r, col_g, col_b, alpha;
        float rot, ground_y, age_norm, seed;
    };

    void CreateProceduralTexture();
    void CreateBuffers();
    void SpawnParticle(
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
    );

    Particle     m_Particles[kMaxParticles];
    InstanceData m_InstanceBuffer[kMaxParticles];
    int          m_NextSlot;

    // Acumuladores fracionários para taxa de emissão independente do FPS
    float        m_WheelAccum[4]; // 0=FL, 1=FR, 2=RL, 3=RR
    float        m_ExhaustAccum;
    unsigned int m_RngState;

    bool   m_Initialized;
    gfx::ProgramHandle m_ProgramID;
    gfx::MeshHandle   m_Mesh;
    gfx::BufferHandle m_QuadVbo;
    gfx::BufferHandle m_InstanceVbo;
    gfx::TextureHandle m_SmokeTex; // Densidade (R), gradiente (G/B) e detalhe (A) procedurais
    gfx::UniformBuffer m_SmokeUbo; // gfx::SmokeBlock
};

extern SmokeSystem g_Smoke;

#endif // _PARTICLES_H
