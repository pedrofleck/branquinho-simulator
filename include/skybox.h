// ============================================================================
// skybox.h - Skybox equiretangular HDR dinâmico para ciclo de 24 horas
//
// Carrega mapas HDR (.hdr) para dia, pôr do sol/amanhecer, crepúsculo e o mapa
// estelar da NASA (para a faixa da Via Láctea), combinando-os com um céu
// noturno procedural de alta definição (estrelas nítidas em 3 oitavas, Lua,
// nuvens noturnas sutis e gradiente atmosférico).
// ============================================================================

#ifndef _SKYBOX_H
#define _SKYBOX_H

#include <glm/mat4x4.hpp>

#include "gfx/mesh.h"
#include "gfx/uniform_buffer.h"
#include "gfx/texture.h"
#include "gfx/program.h"

class Lighting;

class Skybox
{
public:
    enum LayerIndex
    {
        LAYER_DAY    = 0,
        LAYER_SUNSET = 1,
        LAYER_DUSK   = 2,
        LAYER_STARS  = 3,
        LAYER_COUNT  = 4
    };

    struct SkyLayer
    {
        gfx::TextureHandle tex;
        float  exposure_scale;
        float  sun_yaw;
        bool   loaded;
    };

    Skybox();
    ~Skybox();

    bool Init(const char* sky_dir = "../../data/sky/");
    void Destroy();
    bool ReloadShaders();
    bool IsReady() const;

    void Draw(
        const glm::mat4& view,
        const glm::mat4& projection,
        const Lighting&  lighting,
        bool             fog_enabled,
        float            time_sec = 0.0f
    ) const;

private:
    gfx::ProgramHandle   m_Program;
    gfx::MeshHandle   m_Mesh;
    gfx::BufferHandle m_Vbo;
    SkyLayer m_Layers[LAYER_COUNT];

    gfx::UniformLocation m_LocTex[LAYER_COUNT];
    mutable gfx::UniformBuffer m_SkyUbo; // gfx::SkyBlock

    bool LoadShaders();
    void CacheUniforms();
    bool LoadHdrLayer(int index, const char* filepath, float target_median_lum);
};

extern Skybox g_Skybox;

#endif // _SKYBOX_H
