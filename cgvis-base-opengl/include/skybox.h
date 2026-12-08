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

#include <glad/glad.h>
#include <glm/mat4x4.hpp>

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
        GLuint tex;
        float  exposure_scale;
        float  sun_yaw;
        bool   loaded;
    };

    Skybox();
    ~Skybox();

    bool Init(const char* sky_dir = "../../../data/sky/");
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
    GLuint   m_Program;
    GLuint   m_Vao;
    GLuint   m_Vbo;
    SkyLayer m_Layers[LAYER_COUNT];

    GLint m_LocViewRot;
    GLint m_LocProjection;
    GLint m_LocTex[LAYER_COUNT];
    GLint m_LocWeights;
    GLint m_LocExposures;
    GLint m_LocLayerYaw;
    GLint m_LocWorldSunYaw;
    GLint m_LocSunDir;
    GLint m_LocStarRot;
    GLint m_LocStarVisibility;
    GLint m_LocTime;
    GLint m_LocFogColor;
    GLint m_LocFogEnabled;

    bool LoadShaders();
    void CacheUniforms();
    bool LoadHdrLayer(int index, const char* filepath, float target_median_lum);
};

extern Skybox g_Skybox;

#endif // _SKYBOX_H
