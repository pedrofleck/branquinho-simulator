// ============================================================================
// antialiasing.h - Alvo da cena: escala de renderização e Anti-Aliasing (FXAA / MSAA)
//
// A cena 3D é sempre desenhada num alvo próprio, na resolução interna
// (tamanho da janela x escala de renderização), e EndScenePass a entrega à
// janela: FXAA ou resolução do MSAA na resolução interna e, se a escala for
// menor que 100%, ampliação bilinear. HUD, textos e menu são desenhados depois,
// já na resolução da janela.
//
// Anti-Aliasing alternável em tempo de execução (tecla F12):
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

    // output_* = tamanho da janela em pixels; render_scale = fração da resolução interna (0.5..1)
    void Init(int output_width, int output_height, float render_scale);
    void ReloadShaders();
    void Resize(int output_width, int output_height);
    void SetRenderScale(float render_scale);
    void CycleMode();
    void SetMode(AAMode mode);

    void BeginScenePass() const;
    void RebindSceneFbo() const;
    void EndScenePass() const;   // entrega a cena à janela (FXAA/resolução e ampliação)
    void Destroy();

    // Alvo da passada principal, na resolução interna (cópias de refração da água e de profundidade do Sol)
    gfx::RenderTargetHandle GetActiveSceneTarget() const;
    int         GetWidth() const  { return m_Width; }    // resolução interna da cena
    int         GetHeight() const { return m_Height; }
    AAMode      GetMode() const { return m_Mode; }
    const char* GetModeLabel() const;

    // Resolução interna para uma janela e escala (a mesma conta usada pelos alvos)
    static void ComputeRenderSize(int output_width, int output_height, float render_scale, int& out_width, int& out_height);

private:
    void DestroyFramebuffers();
    void RebuildFramebuffers();
    bool IsScaled() const { return m_Width != m_OutputWidth || m_Height != m_OutputHeight; }

    AAMode m_Mode;
    bool   m_Initialized;
    int    m_OutputWidth;   // janela
    int    m_OutputHeight;
    float  m_RenderScale;
    int    m_Width;         // cena (resolução interna)
    int    m_Height;
    int    m_MaxSamples;
    int    m_EffectiveSamples;

    gfx::ProgramHandle m_FxaaProgram;
    gfx::UniformLocation  m_SceneTexUniform;
    gfx::UniformLocation  m_InvResUniform;
    gfx::MeshHandle m_FullscreenTriangle;

    gfx::RenderTargetHandle m_SceneTarget;   // Cor amostrável + profundidade (FXAA e AA desligado)
    gfx::RenderTargetHandle m_MsaaTarget;    // Cor + profundidade multisample (resolvida na entrega)
    gfx::RenderTargetHandle m_FxaaOutTarget; // Saída do FXAA antes da ampliação (só com escala < 100%)
};

extern AntiAliasing g_AntiAliasing;

#endif // _ANTIALIASING_H
