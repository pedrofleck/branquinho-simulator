// ============================================================================
// antialiasing.h - Gerenciamento de Anti-Aliasing em tempo real (FXAA / MSAA)
//
// Suporta alternância em tempo de execução (tecla F12) entre:
//   FXAA (padrão) -> MSAA 2x -> MSAA 4x -> MSAA 8x -> OFF
// ============================================================================

#ifndef _ANTIALIASING_H
#define _ANTIALIASING_H


#include "gfx/mesh.h"
#include "gfx/render_target.h"
#include "gfx/program.h"

enum class AAMode
{
    FXAA = 0,
    MSAA2x,
    MSAA4x,
    MSAA8x,
    Off
};

class AntiAliasing
{
public:
    AntiAliasing();

    void Init(int width, int height);
    void ReloadShaders();
    void Resize(int width, int height);
    void CycleMode();
    void SetMode(AAMode mode);

    void BeginScenePass() const;
    void RebindSceneFbo() const;
    void EndScenePass() const;
    void Destroy();

    // Alvo da passada principal (nulo = janela, com AA desligado)
    gfx::RenderTargetHandle GetActiveSceneTarget() const;
    int         GetWidth() const  { return m_Width; }
    int         GetHeight() const { return m_Height; }
    AAMode      GetMode() const { return m_Mode; }
    const char* GetModeLabel() const;

private:
    void DestroyFramebuffers();
    void RebuildFramebuffers();

    AAMode m_Mode;
    bool   m_Initialized;
    int    m_Width;
    int    m_Height;
    int    m_MaxSamples;
    int    m_EffectiveSamples;

    gfx::ProgramHandle m_FxaaProgram;
    gfx::UniformLocation  m_SceneTexUniform;
    gfx::UniformLocation  m_InvResUniform;
    gfx::MeshHandle m_FullscreenTriangle;

    gfx::RenderTargetHandle m_FxaaTarget; // Cor amostrável + profundidade (pós-processada pelo FXAA)
    gfx::RenderTargetHandle m_MsaaTarget; // Cor + profundidade multisample (resolvida por blit)
};

extern AntiAliasing g_AntiAliasing;

#endif // _ANTIALIASING_H
