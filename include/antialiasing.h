// ============================================================================
// antialiasing.h - Gerenciamento de Anti-Aliasing em tempo real (FXAA / MSAA)
//
// Suporta alternância em tempo de execução (tecla F12) entre:
//   FXAA (padrão) -> MSAA 2x -> MSAA 4x -> MSAA 8x -> OFF
// ============================================================================

#ifndef _ANTIALIASING_H
#define _ANTIALIASING_H

#include <glad/glad.h>

#include "gfx/mesh.h"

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

    GLuint      GetActiveSceneFbo() const;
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

    GLuint m_FxaaProgram;
    GLint  m_SceneTexUniform;
    GLint  m_InvResUniform;
    gfx::MeshHandle m_FullscreenTriangle;

    GLuint m_FxaaFbo;
    GLuint m_FxaaColorTex;
    GLuint m_FxaaDepthRbo;

    GLuint m_MsaaFbo;
    GLuint m_MsaaColorRbo;
    GLuint m_MsaaDepthRbo;
};

extern AntiAliasing g_AntiAliasing;

#endif // _ANTIALIASING_H
