#ifndef _WATER_H
#define _WATER_H

// ============================================================================
// water.h - Sistema de renderização de água estilo Star Fox Adventures
//
// Recursos:
//   - Malha subdividida (1m x 1m) extraída automaticamente de splatmap_1.png
//   - Texturas procedurais tileáveis (normal map + DuDv + cáusticas Worley + fBm)
//   - Refração em screen-space com proteção contra vazamento de objetos acima
//   - Escurecimento físico Beer-Lambert com paleta escura, profunda e atmosférica
//   - Reflexo planar em FBO 50% (GL_CLIP_DISTANCE0) + fallback analítico + Fresnel
//   - Espuma orgânica de contato e até 32 ripples reativos (substitui o mais fraco)
// ============================================================================

#include <cstdint>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

#include "gfx/mesh.h"
#include "gfx/uniform_buffer.h"
#include "gfx/texture.h"
#include "gfx/render_target.h"
#include "gfx/program.h"

class Camera;
class Bus;
class Lighting;

// ----------------------------------------------------------------------------
// Painel centralizado de configuração visual e física da água
// ----------------------------------------------------------------------------
struct WaterConfig
{
    // Paleta escura, profunda e atmosférica (valores em espaço linear)
    glm::vec3 shallow_color = glm::vec3(0.025f, 0.115f, 0.125f); // Azul-petróleo/esverdeado escuro
    glm::vec3 deep_color    = glm::vec3(0.004f, 0.014f, 0.026f); // Azul-abissal / quase preto
    glm::vec3 extinction    = glm::vec3(1.18f,  0.54f,  0.42f);  // Coeficientes Beer-Lambert RGB

    // Profundidade sintética (derivada da distância à margem via EDT) e soft edges
    float fake_depth_slope = 0.58f;
    float fake_depth_max   = 6.5f;
    float soft_edge_depth  = 0.36f;

    // Distorção e animação em 2 camadas de normal/DuDv
    float     normal_strength       = 0.58f;
    float     refraction_distortion = 0.024f;
    float     reflection_distortion = 0.036f;
    float     flow_tiling_1         = 0.048f;
    float     flow_tiling_2         = 0.088f;
    glm::vec2 flow_speed_1          = glm::vec2( 0.022f,  0.015f);
    glm::vec2 flow_speed_2          = glm::vec2(-0.017f,  0.027f);

    // Reflexo (Fresnel de Schlick) e brilho especular molhado
    float fresnel_f0         = 0.04f;
    float fresnel_power      = 4.2f;
    float fresnel_strength   = 0.94f;
    float reflection_darken  = 0.76f;
    float specular_shininess = 190.0f;
    float specular_intensity = 1.35f;

    // Cáusticas rasas e espuma orgânica de contato
    float     caustic_intensity     = 0.24f;
    float     caustic_scale         = 0.16f;
    float     caustic_speed         = 0.032f;
    float     caustic_depth_falloff = 0.95f;
    float     foam_depth            = 0.42f;
    float     foam_intensity        = 0.42f;
    float     foam_scale            = 0.18f;
    glm::vec3 foam_color            = glm::vec3(0.52f, 0.64f, 0.66f);

    // Ondas suaves de vértice
    float wave_amplitude = 0.035f;
    float wave_frequency = 0.42f;
    float wave_speed     = 1.15f;

    // Passada de reflexo planar e refração
    bool  enable_planar_reflection = true;
    bool  enable_refraction        = true;
    float reflection_scale         = 0.33f;
    float reflection_max_fps       = 30.0f;
};

class Water
{
public:
    // Deve ser igual a MAX_WATER_RIPPLES em shader_water_{vertex,fragment}.glsl
    static const int kMaxRipples = 32;
    // Deve ser igual a MAX_WATER_WAKES em shader_water_fragment.glsl (esteira dos patos)
    static const int kMaxWakePoints = 64;

    WaterConfig config;

    Water();

    void Init(int fb_width, int fb_height);
    void ReloadShaders();
    void Resize(int fb_width, int fb_height);
    void Update(double deltaT);

    // Dispara uma ondulação circular expansiva na superfície da água em (world_x, world_z).
    // Com todos os slots ocupados, substitui o ripple com menor energia restante, de modo
    // que esteiras fracas (patos) não apagam ondas fortes recentes (ônibus).
    void AddRipple(float world_x, float world_z, float strength = 1.0f);

    // Ponto de esteira sutil (só normal no fragment shader, não desloca a malha).
    // Ocupa um slot expirado ou substitui o ponto mais antigo.
    void AddWakePoint(float world_x, float world_z, float strength = 1.0f);

    // Consulta rápida na grade do lago para detectar contato de objetos/veículos com a água.
    bool IsPointInWater(float world_x, float world_z) const;

    // Altura (Y) da superfície renderizada em (world_x, world_z): reproduz na CPU o
    // shader_water_vertex.glsl (elevação da malha + 3 ondas + ripples ativos) nos 4
    // vértices da célula de 1 m e interpola pelos mesmos 2 triângulos da malha.
    // Retorna false fora da malha de água.
    bool SampleSurfaceHeight(float world_x, float world_z, float& out_y) const;

    void SetQuality(int quality);
    bool  IsReady() const { return m_Initialized && m_HasWaterMesh && m_ProgramID; }
    float GetWaterPlaneY() const { return m_WaterPlaneY; }
    bool  ShouldRenderPlanarReflection(const glm::vec3& cam_pos, double cur_time = -1.0) const;

    // Calcula a matriz View espelhada no plano da água usando apenas matrices.h.
    glm::mat4 ComputeReflectionViewMatrix(const Camera& camera, const Bus& bus) const;

    void BeginReflectionPass(double cur_time = -1.0) const;
    void EndReflectionPass() const;
    void CaptureSceneRefraction(gfx::RenderTargetHandle src, int fb_width, int fb_height) const;

    void Draw(
        const glm::mat4& view,
        const glm::mat4& projection,
        const glm::vec3& camera_pos,
        const Lighting&  lighting,
        bool             fog_enabled,
        const glm::vec3& focus_pos,
        bool             is_perspective,
        float            near_plane,
        float            far_plane
    ) const;

    void Destroy();

private:
    void GenerateProceduralTextures();
    bool BuildWaterMesh(const char* splat1_filename);
    void DestroyFramebuffers();
    void RebuildFramebuffers();
    float VertexSurfaceY(int gx, int gz) const;

    bool  m_Initialized;
    bool  m_HasWaterMesh;
    int   m_Width;
    int   m_Height;
    int   m_ReflWidth;
    int   m_ReflHeight;
    float m_Time;
    float m_WaterPlaneY;

    glm::vec3 m_WaterCenterXZ;
    float     m_WaterMaxDistSq;

    // Máscara compacta em 1m/px para IsPointInWater()
    int                m_GridW;
    int                m_GridH;
    float              m_WorldW;
    float              m_WorldH;
    std::vector<float> m_WaterMaskGrid;
    std::vector<float> m_ShoreDistGrid; // distância até a margem (m) por vértice da grade

    mutable double m_LastReflRenderTime;
    mutable bool   m_HasValidReflection;

    // Slots de ripples reativos: (x, z, startTime, strength)
    glm::vec4 m_Ripples[kMaxRipples];
    // Pontos de esteira: (x, z, startTime, strength)
    glm::vec4 m_WakePoints[kMaxWakePoints];

    // Programa de shader e uniforms da água
    gfx::ProgramHandle m_ProgramID;
    mutable gfx::UniformBuffer m_WaterUbo; // gfx::WaterBlock (tempo, WaterConfig, ondas, ripples, esteiras)
    gfx::UniformLocation  m_ModelUniform;
    gfx::UniformLocation  m_NormalMapUniform;
    gfx::UniformLocation  m_DetailMapUniform;
    gfx::UniformLocation  m_ReflectionTexUniform;
    gfx::UniformLocation  m_RefractionColorUniform;
    gfx::UniformLocation  m_RefractionDepthUniform;

    // Geometria da superfície
    gfx::MeshHandle   m_Mesh;
    gfx::BufferHandle m_Vbo;
    gfx::BufferHandle m_Ebo;
    std::int32_t           m_IndexCount;

    // Texturas procedurais tileáveis
    gfx::TextureHandle m_NormalMapTex;
    gfx::TextureHandle m_DetailMapTex;

    // FBO de reflexo planar (50% res)
    gfx::RenderTargetHandle m_ReflectionTarget; // Reflexo planar: cor amostrável + profundidade

    // FBO de refração (100% res: cor + depth)
    gfx::RenderTargetHandle m_RefractionTarget; // Cópia da cena opaca: cor e profundidade amostráveis
};

extern Water g_Water;

#endif // _WATER_H
