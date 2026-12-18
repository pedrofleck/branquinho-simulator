// ============================================================================
// antialiasing.cpp - Implementação de FXAA (pós-processamento) e MSAA (FBO)
// ============================================================================

#include "antialiasing.h"

#include <algorithm>
#include <cstdio>

#include "scene.h"
#include "gfx/render_state.h"

AntiAliasing g_AntiAliasing;

namespace
{
const GLuint kFxaaTextureUnit = 14; // Livre: cena usa 0..8, material 15, splash 30, texto 31
}

AntiAliasing::AntiAliasing()
    : m_Mode(AAMode::FXAA)
    , m_Initialized(false)
    , m_Width(0)
    , m_Height(0)
    , m_MaxSamples(1)
    , m_EffectiveSamples(0)
    , m_FxaaProgram(0)
    , m_SceneTexUniform(-1)
    , m_InvResUniform(-1)
    , m_EmptyVao(0)
    , m_FxaaFbo(0)
    , m_FxaaColorTex(0)
    , m_FxaaDepthRbo(0)
    , m_MsaaFbo(0)
    , m_MsaaColorRbo(0)
    , m_MsaaDepthRbo(0)
{
}

void AntiAliasing::Init(int width, int height)
{
    m_Width  = std::max(1, width);
    m_Height = std::max(1, height);

    GLint max_s = 1;
    glGetIntegerv(GL_MAX_SAMPLES, &max_s);
    m_MaxSamples = std::max(1, static_cast<int>(max_s));

    if (m_EmptyVao == 0)
        glGenVertexArrays(1, &m_EmptyVao);

    ReloadShaders();
    m_Initialized = true;
    RebuildFramebuffers();

    printf("Anti-Aliasing: %s (%dx%d, max MSAA=%dx)\n", GetModeLabel(), m_Width, m_Height, m_MaxSamples);
    fflush(stdout);
}

void AntiAliasing::ReloadShaders()
{
    GLuint vs = LoadShader_Vertex("../../src/shaders/shader_fxaa_vertex.glsl");
    GLuint fs = LoadShader_Fragment("../../src/shaders/shader_fxaa_fragment.glsl");

    if (m_FxaaProgram != 0)
        glDeleteProgram(m_FxaaProgram);

    m_FxaaProgram     = CreateGpuProgram(vs, fs);
    m_SceneTexUniform = glGetUniformLocation(m_FxaaProgram, "u_scene_tex");
    m_InvResUniform   = glGetUniformLocation(m_FxaaProgram, "u_inv_resolution");
}

void AntiAliasing::Resize(int width, int height)
{
    if (width <= 0 || height <= 0)
        return;

    m_Width  = width;
    m_Height = height;

    if (m_Initialized)
        RebuildFramebuffers();
}

void AntiAliasing::CycleMode()
{
    switch (m_Mode)
    {
        case AAMode::FXAA:   m_Mode = AAMode::MSAA2x; break;
        case AAMode::MSAA2x: m_Mode = AAMode::MSAA4x; break;
        case AAMode::MSAA4x: m_Mode = AAMode::MSAA8x; break;
        case AAMode::MSAA8x: m_Mode = AAMode::Off;    break;
        case AAMode::Off:    m_Mode = AAMode::FXAA;   break;
    }

    if (m_Initialized)
        RebuildFramebuffers();

    printf("Anti-Aliasing (F12): %s\n", GetModeLabel());
    fflush(stdout);
}

void AntiAliasing::SetMode(AAMode mode)
{
    if (m_Mode == mode)
        return;

    m_Mode = mode;

    if (m_Initialized)
        RebuildFramebuffers();

    printf("Anti-Aliasing: %s\n", GetModeLabel());
    fflush(stdout);
}

const char* AntiAliasing::GetModeLabel() const
{
    switch (m_Mode)
    {
        case AAMode::FXAA:
            return "FXAA";
        case AAMode::MSAA2x:
            return (m_Initialized && m_EffectiveSamples < 2) ? "OFF (no MSAA)" : "MSAA 2x";
        case AAMode::MSAA4x:
            if (!m_Initialized || m_EffectiveSamples >= 4) return "MSAA 4x";
            return (m_EffectiveSamples >= 2) ? "MSAA 2x (max)" : "OFF (no MSAA)";
        case AAMode::MSAA8x:
            if (!m_Initialized || m_EffectiveSamples >= 8) return "MSAA 8x";
            if (m_EffectiveSamples >= 4) return "MSAA 4x (max)";
            return (m_EffectiveSamples >= 2) ? "MSAA 2x (max)" : "OFF (no MSAA)";
        case AAMode::Off:
        default:
            return "OFF";
    }
}

void AntiAliasing::DestroyFramebuffers()
{
    if (m_FxaaDepthRbo) { glDeleteRenderbuffers(1, &m_FxaaDepthRbo); m_FxaaDepthRbo = 0; }
    if (m_FxaaColorTex) { glDeleteTextures(1, &m_FxaaColorTex);      m_FxaaColorTex = 0; }
    if (m_FxaaFbo)      { glDeleteFramebuffers(1, &m_FxaaFbo);        m_FxaaFbo      = 0; }

    if (m_MsaaDepthRbo) { glDeleteRenderbuffers(1, &m_MsaaDepthRbo); m_MsaaDepthRbo = 0; }
    if (m_MsaaColorRbo) { glDeleteRenderbuffers(1, &m_MsaaColorRbo); m_MsaaColorRbo = 0; }
    if (m_MsaaFbo)      { glDeleteFramebuffers(1, &m_MsaaFbo);        m_MsaaFbo      = 0; }

    m_EffectiveSamples = 0;
}

void AntiAliasing::RebuildFramebuffers()
{
    DestroyFramebuffers();

    if (m_Width <= 0 || m_Height <= 0)
        return;

    if (m_Mode == AAMode::FXAA)
    {
        glGenFramebuffers(1, &m_FxaaFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m_FxaaFbo);

        glGenTextures(1, &m_FxaaColorTex);
        glActiveTexture(GL_TEXTURE0 + kFxaaTextureUnit);
        glBindSampler(kFxaaTextureUnit, 0);
        glBindTexture(GL_TEXTURE_2D, m_FxaaColorTex);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_Width, m_Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_FxaaColorTex, 0);

        glGenRenderbuffers(1, &m_FxaaDepthRbo);
        glBindRenderbuffer(GL_RENDERBUFFER, m_FxaaDepthRbo);
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, m_Width, m_Height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_FxaaDepthRbo);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            fprintf(stderr, "ERROR: FXAA framebuffer incomplete.\n");
            DestroyFramebuffers();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    else if (m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x)
    {
        int requested = (m_Mode == AAMode::MSAA2x) ? 2 : (m_Mode == AAMode::MSAA4x ? 4 : 8);
        int samples   = std::min(requested, m_MaxSamples);
        if (samples < 2)
        {
            m_EffectiveSamples = 0;
            return;
        }
        m_EffectiveSamples = samples;

        glGenFramebuffers(1, &m_MsaaFbo);
        glBindFramebuffer(GL_FRAMEBUFFER, m_MsaaFbo);

        glGenRenderbuffers(1, &m_MsaaColorRbo);
        glBindRenderbuffer(GL_RENDERBUFFER, m_MsaaColorRbo);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, m_Width, m_Height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, m_MsaaColorRbo);

        glGenRenderbuffers(1, &m_MsaaDepthRbo);
        glBindRenderbuffer(GL_RENDERBUFFER, m_MsaaDepthRbo);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, m_Width, m_Height);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_MsaaDepthRbo);

        if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
        {
            fprintf(stderr, "ERROR: MSAA %dx framebuffer incomplete.\n", samples);
            DestroyFramebuffers();
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
}

GLuint AntiAliasing::GetActiveSceneFbo() const
{
    if (!m_Initialized)
        return 0;

    if (m_Mode == AAMode::FXAA && m_FxaaFbo != 0)
        return m_FxaaFbo;
    if ((m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x) && m_MsaaFbo != 0)
        return m_MsaaFbo;

    return 0;
}

void AntiAliasing::RebindSceneFbo() const
{
    if (!m_Initialized)
        return;

    if (m_Mode == AAMode::FXAA && m_FxaaFbo != 0)
    {
        glDisable(GL_MULTISAMPLE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_FxaaFbo);
    }
    else if ((m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x) && m_MsaaFbo != 0)
    {
        glEnable(GL_MULTISAMPLE);
        glBindFramebuffer(GL_FRAMEBUFFER, m_MsaaFbo);
    }
    else
    {
        glDisable(GL_MULTISAMPLE);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    glViewport(0, 0, m_Width, m_Height);
}

void AntiAliasing::BeginScenePass() const
{
    RebindSceneFbo();
}

void AntiAliasing::EndScenePass() const
{
    if (!m_Initialized)
        return;

    if (m_Mode == AAMode::FXAA && m_FxaaFbo != 0 && m_FxaaProgram != 0)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, m_Width, m_Height);

        gfx::SetDepthTest(false);
        gfx::SetCullMode(gfx::CullMode::None);
        gfx::SetBlendMode(gfx::BlendMode::Opaque);

        glUseProgram(m_FxaaProgram);
        glActiveTexture(GL_TEXTURE0 + kFxaaTextureUnit);
        glBindSampler(kFxaaTextureUnit, 0);
        glBindTexture(GL_TEXTURE_2D, m_FxaaColorTex);
        glUniform1i(m_SceneTexUniform, static_cast<GLint>(kFxaaTextureUnit));
        glUniform2f(m_InvResUniform, 1.0f / static_cast<float>(m_Width), 1.0f / static_cast<float>(m_Height));

        glBindVertexArray(m_EmptyVao);
        glDrawArrays(GL_TRIANGLES, 0, 3);
        glBindVertexArray(0);
        glUseProgram(0);

        gfx::SetDepthTest(true);
        gfx::SetCullMode(gfx::CullMode::Back);
    }
    else if ((m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x) && m_MsaaFbo != 0)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_MsaaFbo);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, m_Width, m_Height, 0, 0, m_Width, m_Height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
}

void AntiAliasing::Destroy()
{
    DestroyFramebuffers();

    if (m_EmptyVao != 0)
    {
        glDeleteVertexArrays(1, &m_EmptyVao);
        m_EmptyVao = 0;
    }
    if (m_FxaaProgram != 0)
    {
        glDeleteProgram(m_FxaaProgram);
        m_FxaaProgram = 0;
    }

    m_Initialized = false;
}
