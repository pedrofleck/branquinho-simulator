#ifndef _MIRRORS_H
#define _MIRRORS_H

// ============================================================================
// mirrors.h - Retrovisores externos com câmera traseira fixa em FBO (opção B)
//
// Cada retrovisor externo (reflexion0 = esquerdo, reflexion1 = direito) possui
// uma câmera virtual fixa no referencial do ônibus, renderizando a cena em
// baixa resolução para um FBO dedicado. A textura resultante é amostrada no
// vidro do retrovisor com coordenada U espelhada horizontalmente.
// ============================================================================

#include <string>
#include <glad/glad.h>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include "gfx/render_target.h"

struct ObjModel;

class RearViewMirrors
{
public:
    static const int kMaxMirrors = 2; // 0 = esquerdo (reflexion0), 1 = direito (reflexion1)

    RearViewMirrors();

    void Init(const ObjModel& bus_model, const glm::vec3& body_min, const glm::vec3& body_max);
    void Destroy();

    bool IsReady() const;
    int  Count() const { return kMaxMirrors; }

    void  SetEnabled(bool enabled) { m_Enabled = enabled; }
    bool  IsEnabled() const { return m_Enabled; }
    void  SetMaxFps(float fps) { m_MaxFps = fps; }
    float GetMaxFps() const { return m_MaxFps; }

    bool ShouldRender(
        int              i,
        const glm::mat4& bus_model_matrix,
        const glm::vec3& camera_pos,
        unsigned int     frame_index,
        double           now_time = 0.0
    ) const;

    void BeginPass(
        int              i,
        const glm::mat4& bus_model_matrix,
        glm::mat4&       out_view,
        glm::mat4&       out_projection,
        glm::vec3&       out_cam_pos,
        double           now_time = 0.0
    );
    void EndPass(int i);

    bool IsRenderingPass() const { return m_InPass; }

    // Chamado por Bus::DrawParts: se material_name corresponder a um retrovisor
    // com conteúdo e não estivermos em uma passada de espelho, liga sua textura
    // na unidade kMaterialTextureUnit, envia mirror_uv_min/max e retorna true.
    bool BindForMaterial(const std::string& material_name) const;

private:
    struct Mirror
    {
        const char* material_base;
        glm::vec3   bbox_min;
        glm::vec3   bbox_max;
        glm::vec3   cam_pos_local;
        glm::vec3   cam_dir_local;
        float       fov_y;
        float       aspect;
        int         tex_w;
        int         tex_h;
        gfx::RenderTargetHandle target; // Cor com mipmaps (amostrada pelo vidro) + profundidade
        bool        valid;
        bool        has_content;
        double      last_render_time;
    };

    Mirror m_Mirrors[kMaxMirrors];
    bool   m_InPass;
    bool   m_Enabled;
    float  m_MaxFps;
};

extern RearViewMirrors g_Mirrors;

#endif // _MIRRORS_H
