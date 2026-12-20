// ============================================================================
// antialiasing.cpp - Implementação de FXAA (pós-processamento) e MSAA (FBO)
// ============================================================================

#include <cstdint>
#include "antialiasing.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "scene.h"
#include "gfx/render_state.h"
#include "gfx/mesh.h"
#include "gfx/render_target.h"
#include "gfx/texture.h"
#include "gfx/program.h"

AntiAliasing g_AntiAliasing;

namespace
{
const std::uint32_t kFxaaTextureUnit = 14; // Livre: cena usa 0..8, material 15, splash 30, texto 31
}

AntiAliasing::AntiAliasing()
    : m_Mode(AAMode::FXAA)
    , m_Initialized(false)
    , m_OutputWidth(0)
    , m_OutputHeight(0)
    , m_RenderScale(1.0f)
    , m_Width(0)
    , m_Height(0)
    , m_MaxSamples(1)
    , m_EffectiveSamples(0)
{
}

void AntiAliasing::ComputeRenderSize(int output_width, int output_height, float render_scale, int& out_width, int& out_height)
{
    const float scale = std::max(0.25f, std::min(1.0f, render_scale));
    out_width  = std::max(1, static_cast<int>(std::lround(static_cast<float>(output_width)  * scale)));
    out_height = std::max(1, static_cast<int>(std::lround(static_cast<float>(output_height) * scale)));
}

void AntiAliasing::Init(int output_width, int output_height, float render_scale)
{
    m_OutputWidth  = std::max(1, output_width);
    m_OutputHeight = std::max(1, output_height);
    m_RenderScale  = render_scale;

    m_MaxSamples = gfx::GetMaxSamples();

    // Triângulo de tela cheia gerado no vertex shader a partir de gl_VertexID: malha sem atributos
    if (!m_FullscreenTriangle)
        m_FullscreenTriangle = gfx::CreateMesh(gfx::MeshDesc());

    ReloadShaders();
    m_Initialized = true;
    RebuildFramebuffers();

    printf("Anti-Aliasing: %s (cena %dx%d, janela %dx%d, max MSAA=%dx)\n", GetModeLabel(),
           m_Width, m_Height, m_OutputWidth, m_OutputHeight, m_MaxSamples);
    fflush(stdout);
}

void AntiAliasing::ReloadShaders()
{
    gfx::DestroyProgram(m_FxaaProgram);

    m_FxaaProgram     = gfx::CreateProgramFromFiles("../../src/shaders/shader_fxaa_vertex.glsl",
                                                "../../src/shaders/shader_fxaa_fragment.glsl");
    m_SceneTexUniform = gfx::GetUniformLocation(m_FxaaProgram, "u_scene_tex");
    m_InvResUniform   = gfx::GetUniformLocation(m_FxaaProgram, "u_inv_resolution");
}

void AntiAliasing::Resize(int output_width, int output_height)
{
    if (output_width <= 0 || output_height <= 0)
        return;

    m_OutputWidth  = output_width;
    m_OutputHeight = output_height;

    if (m_Initialized)
        RebuildFramebuffers();
}

void AntiAliasing::SetRenderScale(float render_scale)
{
    if (render_scale == m_RenderScale)
        return;
    m_RenderScale = render_scale;
    if (m_Initialized)
        RebuildFramebuffers();
    printf("Escala de renderizacao: %d%% (cena %dx%d)\n", static_cast<int>(std::lround(m_RenderScale * 100.0f)), m_Width, m_Height);
    fflush(stdout);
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
    gfx::DestroyRenderTarget(m_SceneTarget);
    gfx::DestroyRenderTarget(m_MsaaTarget);
    gfx::DestroyRenderTarget(m_FxaaOutTarget);

    m_EffectiveSamples = 0;
}

void AntiAliasing::RebuildFramebuffers()
{
    DestroyFramebuffers();

    if (m_OutputWidth <= 0 || m_OutputHeight <= 0)
        return;
    ComputeRenderSize(m_OutputWidth, m_OutputHeight, m_RenderScale, m_Width, m_Height);

    // MSAA: cor + profundidade multisample na resolução interna (se a GPU suportar)
    if (m_Mode == AAMode::MSAA2x || m_Mode == AAMode::MSAA4x || m_Mode == AAMode::MSAA8x)
    {
        const int requested = (m_Mode == AAMode::MSAA2x) ? 2 : (m_Mode == AAMode::MSAA4x ? 4 : 8);
        const int samples   = std::min(requested, m_MaxSamples);
        if (samples >= 2)
        {
            gfx::RenderTargetDesc desc;
            desc.width        = m_Width;
            desc.height       = m_Height;
            desc.samples      = samples;
            desc.color.format = gfx::TextureFormat::RGBA8;
            desc.depth.format = gfx::DepthFormat::Depth24Stencil8;
            m_MsaaTarget = gfx::CreateRenderTarget(desc);
            if (m_MsaaTarget)
                m_EffectiveSamples = samples;
            else
                fprintf(stderr, "ERROR: MSAA %dx framebuffer incomplete.\n", samples);
        }
        if (m_MsaaTarget)
            return;
    }

    // FXAA, AA desligado ou MSAA indisponível: cor amostrável + profundidade
    gfx::RenderTargetDesc desc;
    desc.width  = m_Width;
    desc.height = m_Height;
    desc.color.format              = gfx::TextureFormat::RGBA8;
    desc.color.sampling.min_filter = gfx::Filter::Linear;
    desc.color.sampling.mag_filter = gfx::Filter::Linear;
    desc.color.sampling.wrap_u     = gfx::Wrap::ClampToEdge;
    desc.color.sampling.wrap_v     = gfx::Wrap::ClampToEdge;
    desc.depth.format              = gfx::DepthFormat::Depth24Stencil8;
    m_SceneTarget = gfx::CreateRenderTarget(desc);
    if (!m_SceneTarget)
        fprintf(stderr, "ERROR: framebuffer da cena incompleto.\n");

    // Com escala < 100%, o FXAA roda na resolução interna antes da ampliação
    if (m_Mode == AAMode::FXAA && IsScaled())
    {
        gfx::RenderTargetDesc out;
        out.width  = m_Width;
        out.height = m_Height;
        out.color.format = gfx::TextureFormat::RGBA8;
        m_FxaaOutTarget = gfx::CreateRenderTarget(out);
    }
}

gfx::RenderTargetHandle AntiAliasing::GetActiveSceneTarget() const
{
    if (!m_Initialized)
        return gfx::RenderTargetHandle();
    return m_MsaaTarget ? m_MsaaTarget : m_SceneTarget;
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

    const gfx::BlitFilter upscale = IsScaled() ? gfx::BlitFilter::Linear : gfx::BlitFilter::Nearest;

    if (m_MsaaTarget)
    {
        // Resolve as amostras e entrega à janela (ampliando se a escala for < 100%)
        gfx::BlitColor(m_MsaaTarget, gfx::RenderTargetHandle(), m_Width, m_Height, m_OutputWidth, m_OutputHeight, upscale);
    }
    else if (m_Mode == AAMode::FXAA && m_SceneTarget && m_FxaaProgram)
    {
        // FXAA na resolução interna: direto na janela a 100%, ou num alvo intermediário ampliado depois
        const bool via_target = IsScaled() && m_FxaaOutTarget;
        gfx::BindRenderTarget(via_target ? m_FxaaOutTarget : gfx::RenderTargetHandle());
        gfx::SetViewport(0, 0, m_Width, m_Height);

        gfx::SetDepthTest(false);
        gfx::SetCullMode(gfx::CullMode::None);
        gfx::SetBlendMode(gfx::BlendMode::Opaque);

        gfx::UseProgram(m_FxaaProgram);
        gfx::BindTexture(kFxaaTextureUnit, gfx::GetColorTexture(m_SceneTarget));
        gfx::SetUniform(m_SceneTexUniform, static_cast<std::int32_t>(kFxaaTextureUnit));
        gfx::SetUniform(m_InvResUniform, glm::vec2(1.0f / static_cast<float>(m_Width), 1.0f / static_cast<float>(m_Height)));

        gfx::Draw(m_FullscreenTriangle, 3);
        gfx::UseProgram(gfx::ProgramHandle());

        gfx::SetDepthTest(true);
        gfx::SetCullMode(gfx::CullMode::Back);

        if (via_target)
            gfx::BlitColor(m_FxaaOutTarget, gfx::RenderTargetHandle(), m_Width, m_Height, m_OutputWidth, m_OutputHeight, upscale);
    }
    else if (m_SceneTarget)
    {
        gfx::BlitColor(m_SceneTarget, gfx::RenderTargetHandle(), m_Width, m_Height, m_OutputWidth, m_OutputHeight, upscale);
    }

    // O que vem depois (glare do Sol, HUD, menu) é desenhado na janela, em resolução nativa
    gfx::BindRenderTarget(gfx::RenderTargetHandle());
    gfx::SetViewport(0, 0, m_OutputWidth, m_OutputHeight);
}

void AntiAliasing::Destroy()
{
    DestroyFramebuffers();

    gfx::DestroyMesh(m_FullscreenTriangle);
    gfx::DestroyProgram(m_FxaaProgram);

    m_Initialized = false;
}
