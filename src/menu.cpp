// ============================================================================
// menu.cpp - Implementação do Menu Inicial, Menu em Jogo (Pause) e Configurações
// ============================================================================

#include <cstdint>
#include "menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "platform/platform.h"

#include "input/input.h"
#include <stb_image.h>

#include "antialiasing.h"
#include "audio.h"
#include "config.h"
#include "mirrors.h"
#include "scene.h"
#include "water.h"
#include "gfx/device.h"
#include "gfx/render_state.h"
#include "gfx/mesh.h"
#include "gfx/texture.h"
#include "gfx/render_target.h"
#include "gfx/program.h"

MenuSystem g_Menu;

// Símbolos definidos em main.cpp e textrendering.cpp
extern bool g_VsyncEnabled;
extern bool g_DebugMode;
extern float g_HudScale;
void UpdateHudScale();

void ApplyRenderScale(float scale);
void ApplyReflectionQuality(int quality);
void ApplyWaterQuality(int quality);
void ApplyWindowMode(platform::WindowMode mode);
void ApplyExclusiveResolution(platform::Resolution resolution);
void ApplyDebugMode(bool enabled);

void TextRendering_MeasureString(const std::string& str, float scale, float& out_width_ndc, float& out_height_ndc);
void TextRendering_PrintStringColored(const std::string& str, float x, float y, float scale, float r, float g, float b, float a);
void TextRendering_MeasurePalatino(const std::string& str, float scale, float& out_width_ndc, float& out_height_ndc);
void TextRendering_PrintPalatinoColored(const std::string& str, float x, float y, float scale, float r, float g, float b, float a);

namespace
{

const std::uint32_t kMenuTextureUnit = 29; // Livre (cena 0..8, AA 14, mat 15, splash 30, texto 31)

const char* const kReflectionLabels[] = {
    "Desativados",
    "Medio",
    "Alto"
};
const int kNumReflections = 3;

const char* const kWaterQualityLabels[] = {
    "Baixa",
    "Media",
    "Alta"
};
const int kNumWaterQualities = 3;

const char* const kShadowLabels[] = {
    "Desligado",
    "Baixo",
    "Alto"
};
const int kNumShadows = 3;

enum SettingsRow
{
    SET_WINDOW_MODE = 0,
    SET_RESOLUTION,
    SET_RENDER_SCALE,
    SET_VSYNC,
    SET_HUD_SCALE,
    SET_AA,
    SET_REFLECTIONS,
    SET_WATER,
    SET_SHADOWS,
    SET_TREES,
    SET_TERRAIN_PBR,
    SET_VOLUME,
    SET_DEBUG,
    SET_BACK,
    SET_COUNT
};

// Layout das linhas de configuração (coordenadas lógicas 1280x720, origem no centro)
const float kSettingsRowW      = 620.0f;
const float kSettingsRowH      = 30.0f;
const float kSettingsRowGap    = 2.0f;
const float kSettingsRowStartY = 192.0f;

// Slider de volume: trilho dentro da linha, porcentagem alinhada à direita
const float kVolumeTrackX0 = 52.0f;
const float kVolumeTrackX1 = 226.0f;
const float kVolumeStep    = 0.05f;

inline float SettingsRowCy(int i)
{
    return kSettingsRowStartY - i * (kSettingsRowH + kSettingsRowGap);
}

gfx::TextureHandle LoadMenuBackgroundTexture(const char* primaryPath, const char* fallbackPath)
{
    stbi_set_flip_vertically_on_load(true);
    int w = 0, h = 0, ch = 0;
    unsigned char* data = stbi_load(primaryPath, &w, &h, &ch, 4);
    if (!data && fallbackPath)
    {
        stbi_set_flip_vertically_on_load(true);
        data = stbi_load(fallbackPath, &w, &h, &ch, 4);
    }
    if (!data || w <= 0 || h <= 0)
    {
        if (data) stbi_image_free(data);
        fprintf(stderr, "WARNING: Menu background texture not found (%s).\n", primaryPath);
        return gfx::TextureHandle();
    }

    gfx::TextureDesc desc;
    desc.format  = gfx::TextureFormat::RGBA8;
    desc.width   = w;
    desc.height  = h;
    desc.mipmaps = true;
    desc.sampling.min_filter = gfx::Filter::LinearMipmapLinear;
    desc.sampling.mag_filter = gfx::Filter::Linear;
    desc.sampling.wrap_u     = gfx::Wrap::ClampToEdge;
    desc.sampling.wrap_v     = gfx::Wrap::ClampToEdge;
    const gfx::TextureHandle tex = gfx::CreateTexture(desc, gfx::PixelData::RGBA_U8, data);

    stbi_image_free(data);
    return tex;
}

inline void LogicalToNdcRect(
    float cx, float cy, float lw, float lh,
    int fbW, int fbH, float uiScale,
    float& x0, float& y0, float& x1, float& y1,
    float& pxW, float& pxH
)
{
    pxW = lw * uiScale;
    pxH = lh * uiScale;
    x0 = (2.0f * (cx - lw * 0.5f) * uiScale) / static_cast<float>(fbW);
    x1 = (2.0f * (cx + lw * 0.5f) * uiScale) / static_cast<float>(fbW);
    y0 = (2.0f * (cy - lh * 0.5f) * uiScale) / static_cast<float>(fbH);
    y1 = (2.0f * (cy + lh * 0.5f) * uiScale) / static_cast<float>(fbH);
}

void UploadQuad(const gfx::DynamicQuad& quad, float x0, float y0, float x1, float y1, float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f)
{
    const float verts[24] = {
        x0, y0, u0, v0,
        x1, y0, u1, v0,
        x1, y1, u1, v1,

        x0, y0, u0, v0,
        x1, y1, u1, v1,
        x0, y1, u0, v1
    };
    gfx::UpdateDynamicQuad(quad, verts);
}

void DrawRoundedRect(
    gfx::ProgramHandle program, const gfx::DynamicQuad& quad,
    gfx::UniformLocation rectSizeLoc, gfx::UniformLocation radiusLoc, gfx::UniformLocation fillLoc,
    gfx::UniformLocation borderLoc, gfx::UniformLocation borderWidthLoc, gfx::UniformLocation alphaLoc,
    float x0, float y0, float x1, float y1, float pxW, float pxH,
    float radiusPx, float borderWidthPx,
    float r, float g, float b, float a,
    float br, float bg, float bb, float ba,
    float masterAlpha
)
{
    UploadQuad(quad, x0, y0, x1, y1);
    gfx::UseProgram(program);
    gfx::SetUniform(rectSizeLoc, glm::vec2(pxW, pxH));
    gfx::SetUniform(radiusLoc, static_cast<float>(radiusPx));
    gfx::SetUniform(fillLoc, glm::vec4(r, g, b, a));
    gfx::SetUniform(borderLoc, glm::vec4(br, bg, bb, ba));
    gfx::SetUniform(borderWidthLoc, static_cast<float>(borderWidthPx));
    gfx::SetUniform(alphaLoc, static_cast<float>(masterAlpha));

    gfx::DrawDynamicQuad(quad);
    gfx::UseProgram(gfx::ProgramHandle());
}

void DrawCenteredText(const std::string& text, float ndcCx, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(text, scale, w, h);
    const float drawX = ndcCx - 0.5f * w;
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(text, drawX, drawY, scale, r, g, b, a);
}

void DrawLeftText(const std::string& text, float ndcLeftX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(text, scale, w, h);
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(text, ndcLeftX, drawY, scale, r, g, b, a);
}

void DrawLeftPalatinoText(const std::string& text, float ndcLeftX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasurePalatino(text, scale, w, h);
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintPalatinoColored(text, ndcLeftX, drawY, scale, r, g, b, a);
}

void DrawRightText(const std::string& text, float ndcRightX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(text, scale, w, h);
    const float drawX = ndcRightX - w;
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(text, drawX, drawY, scale, r, g, b, a);
}

} // namespace

MenuSystem::MenuSystem()
    : m_Screen(MenuScreen::MainMenu)
    , m_ReturnScreen(MenuScreen::MainMenu)
    , m_Initialized(false)
    , m_FbW(1280)
    , m_FbH(720)
    , m_BlurW(640)
    , m_BlurH(360)
    , m_SelectedIndex(0)
    , m_OpenAlpha(0.0f)
    , m_ReflectionQuality(1)
    , m_ShadowQuality(0)
    , m_ItemCount(0)
    , m_VolumeTrackX0(0.0f)
    , m_VolumeTrackX1(0.0f)
    , m_VolumeDragging(false)
    , m_ResDropdownOpen(false)
    , m_ResDropdownHover(0)
    , m_ResDropdownScroll(0)
    , m_ResCurrentIndex(0)
    , m_DropdownVisibleCount(0)
{
    m_DropdownBoxRect = ItemHitRect{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false };
    for (int i = 0; i < kDropdownVisible; ++i)
        m_DropdownItemRects[i] = ItemHitRect{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false };
    for (int i = 0; i < kMaxItems; ++i)
    {
        m_HoverAnim[i] = 0.0f;
        m_HitRects[i]  = ItemHitRect{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false };
    }
}

MenuSystem::~MenuSystem()
{
    Destroy();
}

void MenuSystem::Init(int fbW, int fbH)
{
    if (m_Initialized)
        return;

    m_FbW = std::max(1, fbW);
    m_FbH = std::max(1, fbH);

    // Os três programas compartilham o vertex shader do quad (x, y, u, v) da UI
    m_PanelProgram = gfx::CreateProgramFromFiles("../../src/shaders/shader_ui_quad_vertex.glsl", "../../src/shaders/shader_ui_panel_fragment.glsl");
    if (m_PanelProgram)
    {
        m_PanelRectSizeLoc    = gfx::GetUniformLocation(m_PanelProgram, "uRectSize");
        m_PanelRadiusLoc      = gfx::GetUniformLocation(m_PanelProgram, "uRadius");
        m_PanelFillLoc        = gfx::GetUniformLocation(m_PanelProgram, "uFillColor");
        m_PanelBorderLoc      = gfx::GetUniformLocation(m_PanelProgram, "uBorderColor");
        m_PanelBorderWidthLoc = gfx::GetUniformLocation(m_PanelProgram, "uBorderWidth");
        m_PanelAlphaLoc       = gfx::GetUniformLocation(m_PanelProgram, "uAlpha");
    }
    m_TexProgram = gfx::CreateProgramFromFiles("../../src/shaders/shader_ui_quad_vertex.glsl", "../../src/shaders/shader_ui_texture_fragment.glsl");
    if (m_TexProgram)
    {
        m_TexSamplerLoc  = gfx::GetUniformLocation(m_TexProgram, "uTex");
        m_TexTintLoc     = gfx::GetUniformLocation(m_TexProgram, "uTint");
        m_TexVignetteLoc = gfx::GetUniformLocation(m_TexProgram, "uVignette");
        m_TexLeftGradLoc = gfx::GetUniformLocation(m_TexProgram, "uLeftGradient");
        m_TexAlphaLoc    = gfx::GetUniformLocation(m_TexProgram, "uAlpha");
    }
    m_BlurProgram = gfx::CreateProgramFromFiles("../../src/shaders/shader_ui_quad_vertex.glsl", "../../src/shaders/shader_ui_blur_fragment.glsl");
    if (m_BlurProgram)
    {
        m_BlurTexLoc  = gfx::GetUniformLocation(m_BlurProgram, "uTex");
        m_BlurDirLoc  = gfx::GetUniformLocation(m_BlurProgram, "uDir");
    }

    m_Quad = gfx::CreateDynamicQuad(gfx::QuadLayout::Vec4);

    m_BgTexture = LoadMenuBackgroundTexture(
        "../../data/splash/Vale.png",
        "data/splash/Vale.png"
    );

    CreateBlurFramebuffers(m_FbW, m_FbH);

    // Sincroniza estado inicial a partir de g_Config
    m_ReflectionQuality = std::max(0, std::min(2, g_Config.reflections));
    m_WaterQuality      = std::max(0, std::min(2, g_Config.water_quality));
    m_ShadowQuality     = g_Config.shadows;
    ApplyReflectionQuality(m_ReflectionQuality);
    ApplyWaterQuality(m_WaterQuality);

    m_Screen        = MenuScreen::MainMenu;
    m_ReturnScreen  = MenuScreen::MainMenu;
    m_SelectedIndex = 0;
    m_OpenAlpha     = 0.0f;
    m_Initialized   = true;
}

void MenuSystem::CreateBlurFramebuffers(int fbW, int fbH)
{
    DestroyBlurFramebuffers();

    m_BlurW = std::max(64, fbW / 2);
    m_BlurH = std::max(64, fbH / 2);

    gfx::RenderTargetDesc desc;
    desc.width  = m_BlurW;
    desc.height = m_BlurH;
    desc.color.format              = gfx::TextureFormat::RGBA8;
    desc.color.sampling.min_filter = gfx::Filter::Linear;
    desc.color.sampling.mag_filter = gfx::Filter::Linear;
    desc.color.sampling.wrap_u     = gfx::Wrap::ClampToEdge;
    desc.color.sampling.wrap_v     = gfx::Wrap::ClampToEdge;
    for (int i = 0; i < 2; ++i)
        m_BlurTarget[i] = gfx::CreateRenderTarget(desc);
}

void MenuSystem::DestroyBlurFramebuffers()
{
    gfx::DestroyRenderTarget(m_BlurTarget[0]);
    gfx::DestroyRenderTarget(m_BlurTarget[1]);
}

void MenuSystem::Resize(int fbW, int fbH)
{
    if (fbW <= 0 || fbH <= 0)
        return;

    m_FbW = fbW;
    m_FbH = fbH;

    if (m_Initialized)
        CreateBlurFramebuffers(fbW, fbH);
}

void MenuSystem::Destroy()
{
    DestroyBlurFramebuffers();

    gfx::DestroyTexture(m_BgTexture);
    gfx::DestroyDynamicQuad(m_Quad);
    gfx::DestroyProgram(m_PanelProgram);
    gfx::DestroyProgram(m_TexProgram);
    gfx::DestroyProgram(m_BlurProgram);

    m_Initialized = false;
}

void MenuSystem::OpenMainMenu()
{
    m_Screen          = MenuScreen::MainMenu;
    m_ReturnScreen    = MenuScreen::MainMenu;
    m_SelectedIndex   = 0;
    m_OpenAlpha       = 0.0f;
    m_ResDropdownOpen = false;
}

void MenuSystem::OpenPauseMenu()
{
    m_Screen          = MenuScreen::InGamePause;
    m_ReturnScreen    = MenuScreen::InGamePause;
    m_SelectedIndex   = 0;
    m_OpenAlpha       = 0.0f;
    m_ResDropdownOpen = false;
    for (int i = 0; i < kMaxItems; ++i)
        m_HoverAnim[i] = 0.0f;
}

void MenuSystem::CloseMenu()
{
    if (m_VolumeDragging)
    {
        m_VolumeDragging = false;
        Config_Save(g_Config);
    }
    m_Screen          = MenuScreen::None;
    m_ResDropdownOpen = false;
}

void MenuSystem::Update(double deltaT)
{
    const float dt = std::min(0.1f, std::max(0.0f, static_cast<float>(deltaT)));

    if (!IsOpen())
    {
        m_OpenAlpha = 0.0f;
        return;
    }

    m_OpenAlpha = std::min(1.0f, m_OpenAlpha + dt * 6.5f);

    const float rate = 12.0f;
    const float k    = 1.0f - std::exp(-rate * dt);
    for (int i = 0; i < kMaxItems; ++i)
    {
        const float target = (i == m_SelectedIndex) ? 1.0f : 0.0f;
        m_HoverAnim[i] += (target - m_HoverAnim[i]) * k;
    }
}

void MenuSystem::CaptureAndBlurBackground(int fbW, int fbH)
{
    if (!m_Initialized || !m_BlurProgram || !m_BlurTarget[0] || !m_BlurTarget[1])
        return;
    if (fbW <= 0 || fbH <= 0)
        return;

    if (fbW != m_FbW || fbH != m_FbH)
        Resize(fbW, fbH);

    // Copia a janela para m_BlurTarget[0] em meia resolução
    gfx::BlitColor(gfx::RenderTargetHandle(), m_BlurTarget[0], fbW, fbH, m_BlurW, m_BlurH, gfx::BlitFilter::Linear);

    gfx::SetDepthTest(false);
    gfx::SetCullMode(gfx::CullMode::None);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);

    UploadQuad(m_Quad, -1.0f, -1.0f, 1.0f, 1.0f);

    gfx::UseProgram(m_BlurProgram);
    gfx::SetUniform(m_BlurTexLoc, static_cast<std::int32_t>(kMenuTextureUnit));
    gfx::SetViewport(0, 0, m_BlurW, m_BlurH);

    const float invW = 1.0f / static_cast<float>(m_BlurW);
    const float invH = 1.0f / static_cast<float>(m_BlurH);

    // 2 passadas separáveis (H + V) para um desfoque suave e limpo
    for (int pass = 0; pass < 2; ++pass)
    {
        // Horizontal: m_BlurTarget[0] -> m_BlurTarget[1]
        gfx::BindRenderTarget(m_BlurTarget[1]);
        gfx::BindTexture(kMenuTextureUnit, gfx::GetColorTexture(m_BlurTarget[0]));
        gfx::SetUniform(m_BlurDirLoc, glm::vec2(invW, 0.0f));
        gfx::DrawDynamicQuad(m_Quad);

        // Vertical: m_BlurTarget[1] -> m_BlurTarget[0]
        gfx::BindRenderTarget(m_BlurTarget[0]);
        gfx::BindTexture(kMenuTextureUnit, gfx::GetColorTexture(m_BlurTarget[1]));
        gfx::SetUniform(m_BlurDirLoc, glm::vec2(0.0f, invH));
        gfx::DrawDynamicQuad(m_Quad);
    }

    gfx::UseProgram(gfx::ProgramHandle());
    gfx::BindRenderTarget(gfx::RenderTargetHandle());
    gfx::SetViewport(0, 0, fbW, fbH);
}

void MenuSystem::ComputeLayout(int fbW, int fbH)
{
    for (int i = 0; i < kMaxItems; ++i)
        m_HitRects[i].valid = false;

    const float uiScale = std::min(static_cast<float>(fbW) / 1280.0f,
                                   static_cast<float>(fbH) / 720.0f);

    if (m_Screen == MenuScreen::MainMenu || m_Screen == MenuScreen::InGamePause)
    {
        m_ItemCount = 3;
        const float itemW   = 420.0f;
        const float itemH   = 46.0f;
        const float gap     = 10.0f;
        const float startCy = -10.0f;
        const float cx      = -310.0f; // Alinhado à esquerda (-520 .. -100)

        for (int i = 0; i < 3; ++i)
        {
            const float cy = startCy - i * (itemH + gap);
            float x0, y0, x1, y1, pxW, pxH;
            LogicalToNdcRect(cx, cy, itemW, itemH, fbW, fbH, uiScale, x0, y0, x1, y1, pxW, pxH);
            m_HitRects[i] = ItemHitRect{ x0, y0, x1, y1, x0, x1, true };
        }
    }
    else if (m_Screen == MenuScreen::Settings)
    {
        m_ItemCount = SET_COUNT;

        for (int i = 0; i < SET_BACK; ++i)
        {
            const float cy = SettingsRowCy(i);
            float x0, y0, x1, y1, pxW, pxH;
            LogicalToNdcRect(0.0f, cy, kSettingsRowW, kSettingsRowH, fbW, fbH, uiScale, x0, y0, x1, y1, pxW, pxH);
            const float valMid = x0 + 0.72f * (x1 - x0);
            m_HitRects[i] = ItemHitRect{ x0, y0, x1, y1, valMid, x1, true };
        }

        // Trilho do slider de volume (em NDC, para o mouse)
        m_VolumeTrackX0 = (2.0f * kVolumeTrackX0 * uiScale) / static_cast<float>(fbW);
        m_VolumeTrackX1 = (2.0f * kVolumeTrackX1 * uiScale) / static_cast<float>(fbW);

        // Botão Voltar na base
        float bx0, by0, bx1, by1, bpxW, bpxH;
        LogicalToNdcRect(0.0f, -252.0f, 220.0f, 40.0f, fbW, fbH, uiScale, bx0, by0, bx1, by1, bpxW, bpxH);
        m_HitRects[SET_BACK] = ItemHitRect{ bx0, by0, bx1, by1, bx0, bx1, true };

        // Lista suspensa de resolução: logo abaixo da linha, alinhada à direita dela
        m_DropdownBoxRect.valid = false;
        m_DropdownVisibleCount  = 0;
        for (int k = 0; k < kDropdownVisible; ++k)
            m_DropdownItemRects[k].valid = false;
        if (m_ResDropdownOpen && !m_ResOptions.empty())
        {
            const int total = static_cast<int>(m_ResOptions.size());
            m_DropdownVisibleCount = std::min(total, static_cast<int>(kDropdownVisible));
            m_ResDropdownScroll = std::max(0, std::min(m_ResDropdownScroll, total - m_DropdownVisibleCount));

            const float dropW  = 260.0f;
            const float itemH  = 32.0f;
            const float padY   = 6.0f;
            const float dropH  = m_DropdownVisibleCount * itemH + padY * 2.0f;
            const float topY   = SettingsRowCy(SET_RESOLUTION) - 0.5f * kSettingsRowH - 1.0f;
            const float dropCx = 0.5f * kSettingsRowW - 0.5f * dropW;

            float dx0, dy0, dx1, dy1, dpxW, dpxH;
            LogicalToNdcRect(dropCx, topY - 0.5f * dropH, dropW, dropH, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
            m_DropdownBoxRect = ItemHitRect{ dx0, dy0, dx1, dy1, dx0, dx1, true };
            for (int k = 0; k < m_DropdownVisibleCount; ++k)
            {
                const float itemCy = topY - padY - (k + 0.5f) * itemH;
                float ix0, iy0, ix1, iy1, ipxW, ipxH;
                LogicalToNdcRect(dropCx, itemCy, dropW - 8.0f, itemH, fbW, fbH, uiScale, ix0, iy0, ix1, iy1, ipxW, ipxH);
                m_DropdownItemRects[k] = ItemHitRect{ ix0, iy0, ix1, iy1, ix0, ix1, true };
            }
        }

    }
    else
    {
        m_ItemCount = 0;
    }
}

void MenuSystem::Render()
{
    if (!m_Initialized || !IsOpen())
        return;

    int fbW = 0, fbH = 0;
    platform::GetWindowPixelSize(fbW, fbH);
    if (fbW <= 0 || fbH <= 0)
        return;

    // A lista de resolução só existe na tela cheia exclusiva (Alt+Enter pode sair dela)
    if (m_ResDropdownOpen && (m_Screen != MenuScreen::Settings ||
                              platform::GetWindowMode() != platform::WindowMode::Exclusive))
        m_ResDropdownOpen = false;

    ComputeLayout(fbW, fbH);

    const float uiScale = std::min(static_cast<float>(fbW) / 1280.0f,
                                   static_cast<float>(fbH) / 720.0f);

    gfx::SetViewport(0, 0, fbW, fbH);
    gfx::SetDepthTest(false);
    gfx::SetCullMode(gfx::CullMode::None);
    gfx::SetBlendMode(gfx::BlendMode::Alpha);

    // 1. Fundo: imagem placeholder (fluxo MainMenu) ou cena borrada (fluxo Pause)
    if (IsMainMenuFlow())
    {
        gfx::Clear(true, false, glm::vec4(0.04f, 0.06f, 0.11f, 1.0f));

        if (m_BgTexture && m_TexProgram)
        {
            // Cover mantendo proporção (assume imagem 16:9 como splash_loading.png)
            const float imgAspect = 16.0f / 9.0f;
            const float fbAspect  = static_cast<float>(fbW) / static_cast<float>(fbH);
            float quadW = 2.0f;
            float quadH = 2.0f;
            if (fbAspect > imgAspect)
                quadH = 2.0f * (fbAspect / imgAspect);
            else
                quadW = 2.0f * (imgAspect / fbAspect);

            UploadQuad(m_Quad, -quadW * 0.5f, -quadH * 0.5f, quadW * 0.5f, quadH * 0.5f);

            gfx::UseProgram(m_TexProgram);
            gfx::BindTexture(kMenuTextureUnit, m_BgTexture);
            gfx::SetUniform(m_TexSamplerLoc, static_cast<std::int32_t>(kMenuTextureUnit));
            gfx::SetUniform(m_TexTintLoc, glm::vec4(0.88f, 0.90f, 0.94f, 1.0f));
            gfx::SetUniform(m_TexVignetteLoc, 0.35f);
            gfx::SetUniform(m_TexLeftGradLoc, static_cast<float>(m_Screen == MenuScreen::Settings ? 0.45f : 0.72f));
            gfx::SetUniform(m_TexAlphaLoc, 1.0f);

            gfx::DrawDynamicQuad(m_Quad);
            gfx::UseProgram(gfx::ProgramHandle());
        }
    }
    else if (IsPauseFlow())
    {
        if (m_BlurTarget[0] && m_TexProgram)
        {
            UploadQuad(m_Quad, -1.0f, -1.0f, 1.0f, 1.0f);
            gfx::UseProgram(m_TexProgram);
            gfx::BindTexture(kMenuTextureUnit, gfx::GetColorTexture(m_BlurTarget[0]));
            gfx::SetUniform(m_TexSamplerLoc, static_cast<std::int32_t>(kMenuTextureUnit));
            gfx::SetUniform(m_TexTintLoc, glm::vec4(0.68f, 0.68f, 0.70f, 1.0f));
            gfx::SetUniform(m_TexVignetteLoc, 0.45f);
            gfx::SetUniform(m_TexLeftGradLoc, static_cast<float>(m_Screen == MenuScreen::Settings ? 0.25f : 0.55f));
            gfx::SetUniform(m_TexAlphaLoc, 1.0f);

            gfx::DrawDynamicQuad(m_Quad);
            gfx::UseProgram(gfx::ProgramHandle());
        }
    }

    const float alpha = m_OpenAlpha;

    // 2. Elementos da tela ativa
    if (m_Screen == MenuScreen::MainMenu || m_Screen == MenuScreen::InGamePause)
    {
        const bool isMain = (m_Screen == MenuScreen::MainMenu);
        const float leftNdc = (2.0f * -520.0f * uiScale) / static_cast<float>(fbW);

        // Título limpo alinhado à esquerda
        if (isMain)
        {
            const float titleY = (2.0f * 100.0f * uiScale) / static_cast<float>(fbH);
            DrawLeftPalatinoText("BRANQUINHO: ROTA DO VALE", leftNdc, titleY, 0.42f * uiScale, 0.97f, 0.97f, 0.98f, alpha);
        }
        else
        {
            const float titleY    = (2.0f * 116.0f * uiScale) / static_cast<float>(fbH);
            const float subtitleY = (2.0f * 72.0f * uiScale) / static_cast<float>(fbH);
            DrawLeftText("PAUSADO", leftNdc, titleY, 1.80f * uiScale, 0.97f, 0.97f, 0.98f, alpha);
            DrawLeftText("BRANQUINHO: ROTA DO VALE", leftNdc, subtitleY, 1.0f * uiScale, 0.70f, 0.73f, 0.78f, alpha);
        }

        // Linha divisória fina
        float dx0, dy0, dx1, dy1, dpxW, dpxH;
        LogicalToNdcRect(-310.0f, 40.0f, 420.0f, 1.0f, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
        DrawRoundedRect(
            m_PanelProgram, m_Quad,
            m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
            dx0, dy0, dx1, dy1, dpxW, dpxH,
            0.5f, 0.0f,
            1.0f, 1.0f, 1.0f, 0.22f,
            0.0f, 0.0f, 0.0f, 0.0f,
            alpha
        );

        const char* labels[3] = {
            isMain ? "Jogar" : "Continuar",
            "Configuracoes",
            "Voltar para a Area de Trabalho"
        };

        for (int i = 0; i < 3; ++i)
        {
            const float h = m_HoverAnim[i];
            const ItemHitRect& r = m_HitRects[i];
            const float pxW = 420.0f * uiScale;
            const float pxH = 46.0f * uiScale;
            const float cyLogical = -10.0f - i * (46.0f + 10.0f);

            gfx::SetBlendMode(gfx::BlendMode::Alpha);

            if (h > 0.01f)
            {
                DrawRoundedRect(
                    m_PanelProgram, m_Quad,
                    m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                    r.x0, r.y0, r.x1, r.y1, pxW, pxH,
                    6.0f * uiScale, 0.0f,
                    1.0f, 1.0f, 1.0f, 0.09f * h,
                    0.0f, 0.0f, 0.0f, 0.0f,
                    alpha
                );

                float bx0, by0, bx1, by1, bpxW, bpxH;
                LogicalToNdcRect(-514.0f, cyLogical, 3.0f, 22.0f * (0.35f + 0.65f * h), fbW, fbH, uiScale, bx0, by0, bx1, by1, bpxW, bpxH);
                DrawRoundedRect(
                    m_PanelProgram, m_Quad,
                    m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                    bx0, by0, bx1, by1, bpxW, bpxH,
                    1.5f * uiScale, 0.0f,
                    1.0f, 1.0f, 1.0f, 0.92f * h,
                    0.0f, 0.0f, 0.0f, 0.0f,
                    alpha
                );
            }

            const float textOffsetNdc = (2.0f * (12.0f + 10.0f * h) * uiScale) / static_cast<float>(fbW);
            const float bright = 0.72f + 0.28f * h;
            DrawLeftText(
                labels[i],
                leftNdc + textOffsetNdc, 0.5f * (r.y0 + r.y1),
                1.02f * uiScale,
                bright, bright, bright, alpha
            );
        }

        const float hintY = (2.0f * -290.0f * uiScale) / static_cast<float>(fbH);
        DrawLeftText(
            isMain ? "Enter: confirmar" : "ESC: voltar ao jogo",
            leftNdc, hintY, 0.68f * uiScale, 0.55f, 0.58f, 0.62f, alpha * 0.85f
        );
    }
    else if (m_Screen == MenuScreen::Settings)
    {
        // Painel neutro grafite translúcido
        float cx0, cy0, cx1, cy1, cpxW, cpxH;
        LogicalToNdcRect(0.0f, 2.0f, 700.0f, 586.0f, fbW, fbH, uiScale, cx0, cy0, cx1, cy1, cpxW, cpxH);
        DrawRoundedRect(
            m_PanelProgram, m_Quad,
            m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
            cx0, cy0, cx1, cy1, cpxW, cpxH,
            10.0f * uiScale, 1.0f * uiScale,
            0.050f, 0.055f, 0.065f, 0.82f,
            1.0f, 1.0f, 1.0f, 0.14f,
            alpha
        );

        const float titleY = (2.0f * 250.0f * uiScale) / static_cast<float>(fbH);
        DrawCenteredText("CONFIGURACOES", 0.0f, titleY, 1.18f * uiScale, 0.96f, 0.96f, 0.97f, alpha);

        // Divisória
        float dx0, dy0, dx1, dy1, dpxW, dpxH;
        LogicalToNdcRect(0.0f, 220.0f, 620.0f, 1.0f, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
        DrawRoundedRect(
            m_PanelProgram, m_Quad,
            m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
            dx0, dy0, dx1, dy1, dpxW, dpxH,
            0.5f, 0.0f,
            1.0f, 1.0f, 1.0f, 0.14f,
            0.0f, 0.0f, 0.0f, 0.0f,
            alpha
        );

        // Prepara rótulos e valores atuais
        const char* treeLabel = "Media";
        if (g_TreeDrawRadius <= 0.0f)
            treeLabel = "Todas";
        else if (g_TreeDrawRadius <= kTreeRadiusLow + 1.0f)
            treeLabel = "Baixa";

        char scaleBuf[16];
        snprintf(scaleBuf, sizeof(scaleBuf), "%d%%", static_cast<int>(std::lround(g_Config.render_scale * 100.0f)));

        char hudBuf[32];
        if (g_Config.hud_scale <= 0.0f)
            snprintf(hudBuf, sizeof(hudBuf), "Automatica (%.2gx)", g_HudScale);
        else
            snprintf(hudBuf, sizeof(hudBuf), "%.1fx", g_Config.hud_scale);

        // Modo de tela e resolução da tela cheia exclusiva (só editável nela)
        const platform::WindowMode windowMode = platform::GetWindowMode();
        const bool exclusive = (windowMode == platform::WindowMode::Exclusive);
        const char* windowModeLabel = (windowMode == platform::WindowMode::Exclusive)  ? "Tela Cheia Exclusiva" :
                                      (windowMode == platform::WindowMode::Borderless) ? "Tela Cheia sem Borda" : "Janela";
        char resBuf[48];
        {
            platform::Resolution res = platform::GetExclusiveResolution();
            const platform::Resolution desktop = platform::GetDesktopResolution();
            if (res.width <= 0 || res.height <= 0)
                res = desktop;
            if (!exclusive)
                snprintf(resBuf, sizeof(resBuf), "So na tela cheia exclusiva");
            else if (res.width == desktop.width && res.height == desktop.height)
                snprintf(resBuf, sizeof(resBuf), "%d x %d (nativa)", res.width, res.height);
            else
                snprintf(resBuf, sizeof(resBuf), "%d x %d", res.width, res.height);
        }

        const char* rowNames[SET_BACK] = {
            "Modo de Tela",
            "Resolucao",
            "Escala de Renderizacao",
            "V-Sync",
            "Escala da HUD (Hi-DPI)",
            "Anti-Aliasing",
            "Reflexos",
            "Qualidade da Agua",
            "Sombras",
            "Distancia de Visao",
            "Detalhes do Terreno",
            "Volume",
            "Modo Debug"
        };

        std::string rowValues[SET_BACK] = {
            windowModeLabel,
            resBuf,
            scaleBuf,
            g_VsyncEnabled ? "Ativado" : "Desativado",
            hudBuf,
            g_AntiAliasing.GetModeLabel(),
            kReflectionLabels[m_ReflectionQuality],
            kWaterQualityLabels[m_WaterQuality],
            kShadowLabels[m_ShadowQuality],
            treeLabel,
            g_TerrainPbrEnabled ? "Detalhado" : "Simples",
            "", // Volume: desenhado como slider
            g_DebugMode ? "Ativado" : "Desativado"
        };

        for (int i = 0; i < SET_BACK; ++i)
        {
            const float h = m_HoverAnim[i];
            const ItemHitRect& r = m_HitRects[i];
            const float pxW = 620.0f * uiScale;
            const float pxH = 32.0f * uiScale;

            gfx::SetBlendMode(gfx::BlendMode::Alpha);

            if (h > 0.01f)
            {
                DrawRoundedRect(
                    m_PanelProgram, m_Quad,
                    m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                    r.x0, r.y0, r.x1, r.y1, pxW, pxH,
                    6.0f * uiScale, 0.0f,
                    1.0f, 1.0f, 1.0f, 0.09f * h,
                    0.0f, 0.0f, 0.0f, 0.0f,
                    alpha
                );
            }

            const float padX = (2.0f * 16.0f * uiScale) / static_cast<float>(fbW);
            const float cy   = 0.5f * (r.y0 + r.y1);

            // Linha desativada (resolução fora da tela cheia exclusiva): apagada e sem setas
            const bool disabled = (i == SET_RESOLUTION && !exclusive);
            const float lblB = disabled ? 0.46f : 0.76f + 0.24f * h;
            DrawLeftText(rowNames[i], r.x0 + padX, cy, 0.84f * uiScale, lblB, lblB, lblB, alpha);
            if (disabled)
            {
                DrawRightText(rowValues[i], r.x1 - padX, cy, 0.84f * uiScale, 0.46f, 0.46f, 0.46f, alpha);
                continue;
            }

            if (i == SET_VOLUME)
            {
                const float vol    = g_Audio.GetVolume();
                const bool  muted  = g_Audio.IsMuted();
                const float rowCy  = SettingsRowCy(i);

                // Encurta o trilho se o texto "100%" (que escala com a HUD) não couber à direita
                float maxTxtW = 0.0f, maxTxtH = 0.0f;
                TextRendering_MeasureString("100%", 0.84f * uiScale, maxTxtW, maxTxtH);
                const float gapNdc = (2.0f * 14.0f * uiScale) / static_cast<float>(fbW);
                const float minW   = (2.0f * 60.0f * uiScale) / static_cast<float>(fbW);
                m_VolumeTrackX1 = std::max(m_VolumeTrackX0 + minW,
                                           std::min(m_VolumeTrackX1, r.x1 - padX - maxTxtW - gapNdc));
                const float ndcToLogical = static_cast<float>(fbW) / (2.0f * uiScale);
                const float trackX1      = m_VolumeTrackX1 * ndcToLogical;
                const float trackW       = trackX1 - kVolumeTrackX0;
                const float fillW  = trackW * vol;
                const float active = muted ? 0.40f : (0.82f + 0.18f * h);

                // Trilho completo
                float tx0, ty0, tx1, ty1, tpxW, tpxH;
                LogicalToNdcRect(0.5f * (kVolumeTrackX0 + trackX1), rowCy, trackW, 4.0f,
                                 fbW, fbH, uiScale, tx0, ty0, tx1, ty1, tpxW, tpxH);
                DrawRoundedRect(
                    m_PanelProgram, m_Quad,
                    m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                    tx0, ty0, tx1, ty1, tpxW, tpxH,
                    2.0f * uiScale, 0.0f,
                    1.0f, 1.0f, 1.0f, 0.16f + 0.06f * h,
                    0.0f, 0.0f, 0.0f, 0.0f,
                    alpha
                );

                // Parte preenchida
                if (fillW > 0.5f)
                {
                    float fx0, fy0, fx1, fy1, fpxW, fpxH;
                    LogicalToNdcRect(kVolumeTrackX0 + 0.5f * fillW, rowCy, fillW, 4.0f,
                                     fbW, fbH, uiScale, fx0, fy0, fx1, fy1, fpxW, fpxH);
                    DrawRoundedRect(
                        m_PanelProgram, m_Quad,
                        m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                        fx0, fy0, fx1, fy1, fpxW, fpxH,
                        2.0f * uiScale, 0.0f,
                        active, active, active, 0.90f,
                        0.0f, 0.0f, 0.0f, 0.0f,
                        alpha
                    );
                }

                // Pegador (círculo)
                const float knobD = 12.0f + 2.0f * h + (m_VolumeDragging ? 2.0f : 0.0f);
                float kx0, ky0, kx1, ky1, kpxW, kpxH;
                LogicalToNdcRect(kVolumeTrackX0 + fillW, rowCy, knobD, knobD,
                                 fbW, fbH, uiScale, kx0, ky0, kx1, ky1, kpxW, kpxH);
                DrawRoundedRect(
                    m_PanelProgram, m_Quad,
                    m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                    kx0, ky0, kx1, ky1, kpxW, kpxH,
                    0.5f * knobD * uiScale, 1.0f * uiScale,
                    active, active, active, 1.0f,
                    0.0f, 0.0f, 0.0f, 0.35f,
                    alpha
                );

                char volBuf[16];
                if (muted)
                    snprintf(volBuf, sizeof(volBuf), "Mudo");
                else
                    snprintf(volBuf, sizeof(volBuf), "%d%%", static_cast<int>(std::lround(vol * 100.0f)));
                const float valB = 0.80f + 0.20f * h;
                DrawRightText(volBuf, r.x1 - padX, cy, 0.84f * uiScale, valB, valB, valB, alpha);
                continue;
            }

            const std::string valStr = (i == SET_RESOLUTION)
                ? (rowValues[i] + (m_ResDropdownOpen ? "  ^" : "  v"))
                : ("<  " + rowValues[i] + "  >");
            const float valB = 0.80f + 0.20f * h;
            DrawRightText(valStr, r.x1 - padX, cy, 0.84f * uiScale, valB, valB, valB, alpha);
        }

        // Botão Voltar
        {
            const float h = m_HoverAnim[SET_BACK];
            const ItemHitRect& r = m_HitRects[SET_BACK];
            const float pxW = 220.0f * uiScale;
            const float pxH = 42.0f * uiScale;

            gfx::SetBlendMode(gfx::BlendMode::Alpha);

            DrawRoundedRect(
                m_PanelProgram, m_Quad,
                m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                r.x0, r.y0, r.x1, r.y1, pxW, pxH,
                6.0f * uiScale, 1.0f * uiScale,
                1.0f, 1.0f, 1.0f, 0.06f + 0.10f * h,
                1.0f, 1.0f, 1.0f, 0.14f + 0.28f * h,
                alpha
            );

            const float tb = 0.80f + 0.20f * h;
            DrawCenteredText("Voltar", 0.5f * (r.x0 + r.x1), 0.5f * (r.y0 + r.y1), 0.92f * uiScale, tb, tb, tb, alpha);
        }

        // Lista suspensa de resolução, por cima das linhas
        if (m_ResDropdownOpen && m_DropdownBoxRect.valid && m_DropdownVisibleCount > 0)
        {
            const float dropW = 260.0f * uiScale;
            const float dropH = (m_DropdownVisibleCount * 32.0f + 12.0f) * uiScale;
            gfx::SetBlendMode(gfx::BlendMode::Alpha);
            DrawRoundedRect(
                m_PanelProgram, m_Quad,
                m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                m_DropdownBoxRect.x0, m_DropdownBoxRect.y0, m_DropdownBoxRect.x1, m_DropdownBoxRect.y1,
                dropW, dropH,
                8.0f * uiScale, 1.0f * uiScale,
                0.055f, 0.060f, 0.075f, 0.96f,
                1.0f, 1.0f, 1.0f, 0.22f,
                alpha
            );

            const platform::Resolution desktop = platform::GetDesktopResolution();
            for (int k = 0; k < m_DropdownVisibleCount; ++k)
            {
                const int idx = m_ResDropdownScroll + k;
                if (idx < 0 || idx >= static_cast<int>(m_ResOptions.size()))
                    continue;
                const ItemHitRect& ir = m_DropdownItemRects[k];
                const bool isHover  = (idx == m_ResDropdownHover);
                const bool isActive = (idx == m_ResCurrentIndex);
                if (isHover)
                {
                    gfx::SetBlendMode(gfx::BlendMode::Alpha); // o texto dos itens anteriores muda o blend
                    DrawRoundedRect(
                        m_PanelProgram, m_Quad,
                        m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                        ir.x0, ir.y0, ir.x1, ir.y1, (260.0f - 8.0f) * uiScale, 32.0f * uiScale,
                        5.0f * uiScale, 0.0f,
                        1.0f, 1.0f, 1.0f, 0.14f,
                        0.0f, 0.0f, 0.0f, 0.0f,
                        alpha
                    );
                }

                const platform::Resolution& opt = m_ResOptions[idx];
                const bool native = (opt.width == desktop.width && opt.height == desktop.height);
                char optBuf[48];
                snprintf(optBuf, sizeof(optBuf), "%s%d x %d%s", isActive ? "* " : "  ",
                         opt.width, opt.height, native ? " (nativa)" : "");
                const float padX = (2.0f * 14.0f * uiScale) / static_cast<float>(fbW);
                const float tb = (isHover || isActive) ? 1.0f : 0.74f;
                DrawLeftText(optBuf, ir.x0 + padX, 0.5f * (ir.y0 + ir.y1), 0.80f * uiScale, tb, tb, tb, alpha);
            }
        }

    }

    gfx::SetBlendMode(gfx::BlendMode::Opaque);
    gfx::SetCullMode(gfx::CullMode::Back);
    gfx::SetDepthTest(true);
}

void MenuSystem::ActivateItem(int index, int dir)
{
    if (m_Screen == MenuScreen::MainMenu)
    {
        if (index == 0)
            CloseMenu();
        else if (index == 1)
        {
            m_ReturnScreen  = MenuScreen::MainMenu;
            m_Screen        = MenuScreen::Settings;
            m_SelectedIndex = 0;
        }
        else if (index == 2)
            platform::RequestQuit();
    }
    else if (m_Screen == MenuScreen::InGamePause)
    {
        if (index == 0)
            CloseMenu();
        else if (index == 1)
        {
            m_ReturnScreen  = MenuScreen::InGamePause;
            m_Screen        = MenuScreen::Settings;
            m_SelectedIndex = 0;
        }
        else if (index == 2)
            platform::RequestQuit();
    }
    else if (m_Screen == MenuScreen::Settings)
    {
        bool changed = false;
        switch (index)
        {
            case SET_RENDER_SCALE:
            {
                // Escalas em ordem decrescente: "direita" diminui a resolução interna
                int idx = 0;
                for (int k = 0; k < kRenderScaleCount; ++k)
                    if (std::fabs(kRenderScales[k] - g_Config.render_scale) < 0.01f)
                        idx = k;
                idx = (idx + dir + kRenderScaleCount) % kRenderScaleCount;
                ApplyRenderScale(kRenderScales[idx]);
                changed = true;
                break;
            }

            case SET_WINDOW_MODE:
            {
                // Sem borda -> exclusiva -> janela (ApplyWindowMode salva)
                const platform::WindowMode modes[3] = {
                    platform::WindowMode::Borderless, platform::WindowMode::Exclusive, platform::WindowMode::Windowed
                };
                int cur = 0;
                for (int k = 0; k < 3; ++k)
                    if (modes[k] == platform::GetWindowMode())
                        cur = k;
                ApplyWindowMode(modes[(cur + dir + 3) % 3]);
                break;
            }

            case SET_RESOLUTION:
                // Abre/fecha a lista suspensa (só na tela cheia exclusiva)
                if (m_ResDropdownOpen)
                    m_ResDropdownOpen = false;
                else
                    OpenResolutionDropdown();
                break;

            case SET_VSYNC:
                g_VsyncEnabled = !g_VsyncEnabled;
                g_Config.vsync = g_VsyncEnabled;
                gfx::SetVsync(g_VsyncEnabled);
                changed = true;
                break;

            case SET_HUD_SCALE:
            {
                // Automática (escala do monitor) -> 1.0x -> 1.5x -> 2.0x
                const float scales[4] = { 0.0f, 1.0f, 1.5f, 2.0f };
                int cur = 0;
                for (int k = 0; k < 4; ++k)
                    if (std::fabs(scales[k] - g_Config.hud_scale) < 0.01f)
                        cur = k;
                g_Config.hud_scale = scales[(cur + dir + 4) % 4];
                UpdateHudScale();
                changed = true;
                break;
            }

            case SET_AA:
            {
                const AAMode modes[5] = {
                    AAMode::Off, AAMode::FXAA, AAMode::MSAA2x, AAMode::MSAA4x, AAMode::MSAA8x
                };
                int cur = 1;
                for (int k = 0; k < 5; ++k)
                {
                    if (modes[k] == g_AntiAliasing.GetMode())
                    {
                        cur = k;
                        break;
                    }
                }
                int next = (cur + dir + 5) % 5;
                g_AntiAliasing.SetMode(modes[next]);
                g_Config.aa_mode = next;
                changed = true;
                break;
            }

            case SET_REFLECTIONS:
                m_ReflectionQuality = (m_ReflectionQuality + dir + kNumReflections) % kNumReflections;
                ApplyReflectionQuality(m_ReflectionQuality);
                changed = true;
                break;

            case SET_WATER:
                m_WaterQuality = (m_WaterQuality + dir + kNumWaterQualities) % kNumWaterQualities;
                ApplyWaterQuality(m_WaterQuality);
                changed = true;
                break;

            case SET_SHADOWS:
                m_ShadowQuality  = (m_ShadowQuality + dir + kNumShadows) % kNumShadows;
                g_Config.shadows = m_ShadowQuality;
                changed = true;
                break;

            case SET_TREES:
            {
                const float radii[3] = { kTreeRadiusLow, kTreeRadiusMed, kTreeRadiusAll };
                int cur = 1;
                if (g_TreeDrawRadius <= 0.0f)                   cur = 2;
                else if (g_TreeDrawRadius <= kTreeRadiusLow + 1.0f) cur = 0;
                int next = (cur + dir + 3) % 3;
                g_TreeDrawRadius       = radii[next];
                g_Config.view_distance = next;
                changed = true;
                break;
            }

            case SET_TERRAIN_PBR:
                SetTerrainPbrEnabled(!g_TerrainPbrEnabled);
                g_Config.terrain_pbr = g_TerrainPbrEnabled;
                changed = true;
                break;

            case SET_VOLUME:
            {
                // Passos de 5%, sempre arredondados para um múltiplo do passo
                const float steps = std::round(g_Audio.GetVolume() / kVolumeStep) + static_cast<float>(dir);
                ApplyVolume(steps * kVolumeStep, false);
                changed = true;
                break;
            }

            case SET_DEBUG:
                ApplyDebugMode(!g_DebugMode);
                g_Config.debug_mode = g_DebugMode;
                changed = true;
                break;

            case SET_BACK:
                m_Screen        = m_ReturnScreen;
                m_SelectedIndex = 1;
                break;

            default:
                break;
        }
        if (changed)
            Config_Save(g_Config);
    }
}

void MenuSystem::OpenResolutionDropdown()
{
    if (platform::GetWindowMode() != platform::WindowMode::Exclusive)
        return;
    m_ResOptions = platform::GetExclusiveResolutions();
    if (m_ResOptions.empty())
        return;

    platform::Resolution cur = platform::GetExclusiveResolution();
    if (cur.width <= 0 || cur.height <= 0)
        cur = platform::GetDesktopResolution();
    m_ResCurrentIndex = 0;
    for (int k = 0; k < static_cast<int>(m_ResOptions.size()); ++k)
        if (m_ResOptions[k].width == cur.width && m_ResOptions[k].height == cur.height)
            m_ResCurrentIndex = k;

    m_ResDropdownOpen   = true;
    m_ResDropdownHover  = m_ResCurrentIndex;
    m_ResDropdownScroll = std::max(0, m_ResCurrentIndex - 3);
}

void MenuSystem::ChooseResolution(int index)
{
    m_ResDropdownOpen = false;
    if (index < 0 || index >= static_cast<int>(m_ResOptions.size()))
        return;
    // A resolução do desktop fica como 0 x 0 ("nativa"), que acompanha o monitor
    platform::Resolution next = m_ResOptions[index];
    const platform::Resolution desktop = platform::GetDesktopResolution();
    if (next.width == desktop.width && next.height == desktop.height)
        next = platform::Resolution{};
    ApplyExclusiveResolution(next); // salva
}

void MenuSystem::ApplyVolume(float v, bool save)
{
    g_Audio.SetVolume(v);
    g_Config.audio_volume = g_Audio.GetVolume();

    // Mexer no volume tira o som do mudo (tecla M)
    if (g_Audio.IsMuted())
    {
        g_Audio.SetMuted(false);
        g_Config.audio_muted = false;
    }

    if (save)
        Config_Save(g_Config);
}

void MenuSystem::SetVolumeFromNdcX(float ndcX)
{
    const float span = m_VolumeTrackX1 - m_VolumeTrackX0;
    if (span <= 0.0f)
        return;
    const float t = std::max(0.0f, std::min(1.0f, (ndcX - m_VolumeTrackX0) / span));
    // Arredonda para 1% para a porcentagem exibida bater com o valor salvo
    ApplyVolume(std::round(t * 100.0f) / 100.0f, false);
}

void MenuSystem::HandleInput()
{
    using input::Action;
    if (!IsOpen())
        return;

    // Lista de resolução aberta: cima/baixo escolhem, Enter aplica, Esc fecha
    if (m_Screen == MenuScreen::Settings && m_ResDropdownOpen)
    {
        const int total = static_cast<int>(m_ResOptions.size());
        auto scroll_to_hover = [&]() {
            if (m_ResDropdownHover < m_ResDropdownScroll)
                m_ResDropdownScroll = m_ResDropdownHover;
            else if (m_ResDropdownHover >= m_ResDropdownScroll + kDropdownVisible)
                m_ResDropdownScroll = m_ResDropdownHover - (kDropdownVisible - 1);
        };
        if (input::Pressed(Action::UiBack) || total <= 0)
            m_ResDropdownOpen = false;
        else if (input::Triggered(Action::UiUp))
        {
            m_ResDropdownHover = (m_ResDropdownHover - 1 + total) % total;
            scroll_to_hover();
        }
        else if (input::Triggered(Action::UiDown))
        {
            m_ResDropdownHover = (m_ResDropdownHover + 1) % total;
            scroll_to_hover();
        }
        else if (input::Pressed(Action::UiConfirm))
            ChooseResolution(m_ResDropdownHover);
        return;
    }

    if (input::Pressed(Action::UiBack))
    {
        if (m_Screen == MenuScreen::Settings)
        {
            m_Screen          = m_ReturnScreen;
            m_SelectedIndex   = 1;
        }
        else if (m_Screen == MenuScreen::InGamePause)
        {
            CloseMenu();
        }
        return;
    }

    if (m_ItemCount <= 0)
        return;

    if (input::Triggered(Action::UiUp))
    {
        m_SelectedIndex = (m_SelectedIndex - 1 + m_ItemCount) % m_ItemCount;
    }
    else if (input::Triggered(Action::UiDown))
    {
        m_SelectedIndex = (m_SelectedIndex + 1) % m_ItemCount;
    }
    else if (m_Screen == MenuScreen::Settings &&
             (input::Triggered(Action::UiLeft) || input::Triggered(Action::UiRight)))
    {
        // Esquerda/direita mudam o valor do item; segurando, só o slider de volume repete
        const int  dir    = input::Triggered(Action::UiLeft) ? -1 : 1;
        const bool repeat = !input::Pressed(Action::UiLeft) && !input::Pressed(Action::UiRight);
        if (m_SelectedIndex != SET_BACK && (!repeat || m_SelectedIndex == SET_VOLUME))
            ActivateItem(m_SelectedIndex, dir);
    }
    else if (input::Pressed(Action::UiConfirm))
    {
        // O slider de volume só responde a esquerda/direita, mouse e roda
        if (!(m_Screen == MenuScreen::Settings && m_SelectedIndex == SET_VOLUME))
            ActivateItem(m_SelectedIndex, 1);
    }
}

void MenuSystem::OnCursorPos(double xpos, double ypos)
{
    if (!IsOpen())
        return;

    int winW = 0, winH = 0;
    platform::GetWindowPixelSize(winW, winH);
    if (winW <= 0 || winH <= 0)
        return;

    const float ndcX = 2.0f * static_cast<float>(xpos / winW) - 1.0f;
    const float ndcY = 1.0f - 2.0f * static_cast<float>(ypos / winH);

    if (m_VolumeDragging)
    {
        if (m_Screen == MenuScreen::Settings)
        {
            SetVolumeFromNdcX(ndcX);
            return;
        }
        m_VolumeDragging = false; // saiu da tela (ESC) durante o arraste
        Config_Save(g_Config);
    }

    if (m_Screen == MenuScreen::Settings && m_ResDropdownOpen)
    {
        for (int k = 0; k < m_DropdownVisibleCount; ++k)
        {
            const ItemHitRect& ir = m_DropdownItemRects[k];
            if (ir.valid && ndcX >= ir.x0 && ndcX <= ir.x1 && ndcY >= ir.y0 && ndcY <= ir.y1)
            {
                m_ResDropdownHover = m_ResDropdownScroll + k;
                break;
            }
        }
        return;
    }

    for (int i = 0; i < m_ItemCount; ++i)
    {
        const ItemHitRect& r = m_HitRects[i];
        if (!r.valid)
            continue;
        if (ndcX >= r.x0 && ndcX <= r.x1 && ndcY >= r.y0 && ndcY <= r.y1)
        {
            m_SelectedIndex = i;
            break;
        }
    }
}

void MenuSystem::OnMouseButton(input::MouseButton button, bool down, double xpos, double ypos)
{
    if (button == input::MouseButton::Left && !down && m_VolumeDragging)
    {
        // Fim do arraste do slider: salva uma única vez
        m_VolumeDragging = false;
        Config_Save(g_Config);
        return;
    }

    if (!IsOpen() || button != input::MouseButton::Left || !down)
        return;

    int winW = 0, winH = 0;
    platform::GetWindowPixelSize(winW, winH);
    if (winW <= 0 || winH <= 0)
        return;

    const float ndcX = 2.0f * static_cast<float>(xpos / winW) - 1.0f;
    const float ndcY = 1.0f - 2.0f * static_cast<float>(ypos / winH);

    // Lista de resolução aberta: clique num item aplica; fora dela, só fecha
    if (m_Screen == MenuScreen::Settings && m_ResDropdownOpen)
    {
        for (int k = 0; k < m_DropdownVisibleCount; ++k)
        {
            const ItemHitRect& ir = m_DropdownItemRects[k];
            if (ir.valid && ndcX >= ir.x0 && ndcX <= ir.x1 && ndcY >= ir.y0 && ndcY <= ir.y1)
            {
                ChooseResolution(m_ResDropdownScroll + k);
                return;
            }
        }
        m_ResDropdownOpen = false;
        return;
    }

    for (int i = 0; i < m_ItemCount; ++i)
    {
        const ItemHitRect& r = m_HitRects[i];
        if (!r.valid)
            continue;
        if (ndcX >= r.x0 && ndcX <= r.x1 && ndcY >= r.y0 && ndcY <= r.y1)
        {
            m_SelectedIndex = i;

            if (m_Screen == MenuScreen::Settings && i == SET_VOLUME)
            {
                // Clique no trilho (com folga para o pegador) posiciona e começa a arrastar
                const float grab = 0.06f * (m_VolumeTrackX1 - m_VolumeTrackX0);
                if (ndcX >= m_VolumeTrackX0 - grab && ndcX <= m_VolumeTrackX1 + grab)
                {
                    m_VolumeDragging = true;
                    SetVolumeFromNdcX(ndcX);
                }
                break;
            }

            int dir = 1;
            if (m_Screen == MenuScreen::Settings && i != SET_BACK && i != SET_RESOLUTION)
            {
                // Metade esquerda da área de valor decrementa, metade direita incrementa
                const float mid = 0.5f * (r.valX0 + r.valX1);
                if (ndcX >= r.valX0 && ndcX < mid)
                    dir = -1;
            }
            ActivateItem(i, dir);
            break;
        }
    }
}

void MenuSystem::OnScroll(double yoffset)
{
    if (!IsOpen() || m_Screen != MenuScreen::Settings)
        return;

    // Roda do mouse rola a lista de resolução aberta
    if (m_ResDropdownOpen)
    {
        const int maxScroll = static_cast<int>(m_ResOptions.size()) - m_DropdownVisibleCount;
        if (maxScroll > 0 && yoffset != 0.0)
            m_ResDropdownScroll = std::max(0, std::min(maxScroll, m_ResDropdownScroll + (yoffset > 0.0 ? -1 : 1)));
        return;
    }

    // Roda do mouse sobre a linha de volume ajusta em passos de 5%
    if (m_SelectedIndex == SET_VOLUME && yoffset != 0.0)
    {
        const float steps = std::round(g_Audio.GetVolume() / kVolumeStep) + (yoffset > 0.0 ? 1.0f : -1.0f);
        ApplyVolume(steps * kVolumeStep, true);
        return;
    }
}
