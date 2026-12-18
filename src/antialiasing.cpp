// ============================================================================
// antialiasing.cpp - Implementação de FXAA (pós-processamento) e MSAA (FBO)
// ============================================================================

#include "antialiasing.h"

#include <algorithm>
#include <cstdio>

#include "scene.h"
#include "gfx/render_state.h"
#include "gfx/mesh.h"
#include "gfx/render_target.h"
#include "gfx/texture.h"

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
{
}

void AntiAliasing::Init(int width, int height)
{
    m_Width  = std::max(1, width);
    m_Height = std::max(1, height);

    m_MaxSamples = gfx::GetMaxSamples();

    // Triângulo de tela cheia gerado no vertex shader a partir de gl_VertexID: malha sem atributos
    if (!m_FullscreenTriangle)
        m_FullscreenTriangle = gfx::CreateMesh(gfx::MeshDesc());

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
    gfx::DestroyRenderTarget(m_FxaaTarget);
    gfx::DestroyRenderTarget(m_MsaaTarget);

    m_EffectiveSamples = 0;
}

void AntiAliasing::RebuildFramebuffers()
{
    DestroyFramebuffers();

    if (m_Width <= 0 || m_Height <= 0)
        return;

    if (m_Mode == AAMode::FXAA)
    {
        gfx::RenderTargetDesc desc;
        desc.width  = m_Width;
        desc.height = m_Height;
        desc.color.format              = gfx::TextureFormat::RGBA8;
        desc.color.sampling.min_filter = gfx::Filter::Linear;
        desc.color.sampling.mag_filter = gfx::Filter::Linear;
        desc.color.sampling.wrap_u     = gfx::Wrap::ClampToEdge;
        desc.color.sampling.wrap_v     = gfx::Wrap::ClampToEdge;
        desc.depth.format              = gfx::DepthFormat::Depth24Stencil8;
        m_FxaaTarget = gfx::CreateRenderTarget(desc);
        if (!m_FxaaTarget)
            fprintf(stderr, "ERROR: FXAA framebuffer incomplete.\n");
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

        gfx::RenderTargetDesc desc;
        desc.width        = m_Width;
        desc.height       = m_Height;
        desc.samples      = samples;
        desc.color.format = gfx::TextureFormat::RGBA8;
        desc.depth.format = gfx::DepthFormat::Depth24Stencil8;
        m_MsaaTarget = gfx::CreateRenderTarget(desc);
        if (!m_MsaaTarget)
        {
            fprintf(stderr, "ERROR: MSAA %dx framebuffer incomplete.\n", samples);
            DestroyFramebuffers();
        }
    }
}

gfx::RenderTargetHandle AntiAliasing::GetActiveSceneTarget() const
{
    if (!m_Initialized)
        return gfx::RenderTargetHandle();

    if (m_Mode == AAMode::FXAA && m_FxaaTarget)
        return m_FxaaTarget;
    if ((m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x) && m_MsaaTarget)
        return m_MsaaTarget;

    return gfx::RenderTargetHandle();
}

void AntiAliasing::RebindSceneFbo() const
{
    if (!m_Initialized)
        return;

    gfx::BindRenderTarget(GetActiveSceneTarget());
    gfx::SetViewport(0, 0, m_Width, m_Height);
}

void AntiAliasing::BeginScenePass() const
{
    RebindSceneFbo();
}

void AntiAliasing::EndScenePass() const
{
    if (!m_Initialized)
        return;

    if (m_Mode == AAMode::FXAA && m_FxaaTarget && m_FxaaProgram != 0)
    {
        gfx::BindRenderTarget(gfx::RenderTargetHandle());
        gfx::SetViewport(0, 0, m_Width, m_Height);

        gfx::SetDepthTest(false);
        gfx::SetCullMode(gfx::CullMode::None);
        gfx::SetBlendMode(gfx::BlendMode::Opaque);

        glUseProgram(m_FxaaProgram);
        gfx::BindTexture(kFxaaTextureUnit, gfx::GetColorTexture(m_FxaaTarget));
        glUniform1i(m_SceneTexUniform, static_cast<GLint>(kFxaaTextureUnit));
        glUniform2f(m_InvResUniform, 1.0f / static_cast<float>(m_Width), 1.0f / static_cast<float>(m_Height));

        gfx::Draw(m_FullscreenTriangle, 3);
        glUseProgram(0);

        gfx::SetDepthTest(true);
        gfx::SetCullMode(gfx::CullMode::Back);
    }
    else if ((m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x) && m_MsaaTarget)
    {
        // Resolve as amostras direto na janela
        gfx::BlitColor(m_MsaaTarget, gfx::RenderTargetHandle(), m_Width, m_Height, m_Width, m_Height, gfx::BlitFilter::Nearest);
        gfx::BindRenderTarget(gfx::RenderTargetHandle());
    }
}

void AntiAliasing::Destroy()
{
    DestroyFramebuffers();

    gfx::DestroyMesh(m_FullscreenTriangle);
    if (m_FxaaProgram != 0)
    {
        glDeleteProgram(m_FxaaProgram);
        m_FxaaProgram = 0;
    }

    m_Initialized = false;
}
