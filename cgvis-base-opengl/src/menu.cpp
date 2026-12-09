// ============================================================================
// menu.cpp - Implementação do Menu Inicial, Menu em Jogo (Pause) e Configurações
// ============================================================================

#include "menu.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <GLFW/glfw3.h>
#include <stb_image.h>

#include "antialiasing.h"
#include "audio.h"
#include "config.h"
#include "mirrors.h"
#include "scene.h"
#include "water.h"

MenuSystem g_Menu;

// Símbolos definidos em main.cpp e textrendering.cpp
extern bool g_VsyncEnabled;
extern bool g_IsFullscreen;
extern bool g_DebugMode;
extern float g_HudScale;
extern std::vector<ResolutionOption> g_AvailableResolutions;

void ApplyVideoMode(GLFWwindow* window, int width, int height, bool fullscreen);
void ApplyReflectionQuality(int quality);
void ApplyWaterQuality(int quality);
void ToggleFullscreen(GLFWwindow* window);
void ApplyDebugMode(bool enabled);

void TextRendering_MeasureString(GLFWwindow* window, const std::string& str, float scale, float& out_width_ndc, float& out_height_ndc);
void TextRendering_PrintStringColored(GLFWwindow* window, const std::string& str, float x, float y, float scale, float r, float g, float b, float a);
void TextRendering_MeasurePalatino(GLFWwindow* window, const std::string& str, float scale, float& out_width_ndc, float& out_height_ndc);
void TextRendering_PrintPalatinoColored(GLFWwindow* window, const std::string& str, float x, float y, float scale, float r, float g, float b, float a);

namespace
{

const GLuint kMenuTextureUnit = 29; // Livre (cena 0..8, AA 14, mat 15, splash 30, texto 31)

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
    SET_RESOLUTION = 0,
    SET_FULLSCREEN,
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
const float kSettingsRowGap    = 3.5f;
const float kSettingsRowStartY = 192.0f;

// Slider de volume: trilho dentro da linha, porcentagem alinhada à direita
const float kVolumeTrackX0 = 52.0f;
const float kVolumeTrackX1 = 226.0f;
const float kVolumeStep    = 0.05f;

inline float SettingsRowCy(int i)
{
    return kSettingsRowStartY - i * (kSettingsRowH + kSettingsRowGap);
}

const GLchar* const kQuadVertexShader =
    "#version 330 core\n"
    "layout (location = 0) in vec4 aPosUV;\n"
    "out vec2 vUV;\n"
    "void main()\n"
    "{\n"
    "    gl_Position = vec4(aPosUV.xy, 0.0, 1.0);\n"
    "    vUV = aPosUV.zw;\n"
    "}\n";

const GLchar* const kPanelFragmentShader =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform vec2  uRectSize;\n"
    "uniform float uRadius;\n"
    "uniform vec4  uFillColor;\n"
    "uniform vec4  uBorderColor;\n"
    "uniform float uBorderWidth;\n"
    "uniform float uAlpha;\n"
    "out vec4 fragColor;\n"
    "void main()\n"
    "{\n"
    "    vec2 halfSize = 0.5 * uRectSize;\n"
    "    vec2 p = (vUV - 0.5) * uRectSize;\n"
    "    float r = min(uRadius, min(halfSize.x, halfSize.y));\n"
    "    vec2 q = abs(p) - (halfSize - vec2(r));\n"
    "    float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;\n"
    "    float aa = max(fwidth(dist), 1.0);\n"
    "    float outerAlpha = 1.0 - smoothstep(-aa * 0.5, aa * 0.5, dist);\n"
    "    if (outerAlpha <= 0.001)\n"
    "        discard;\n"
    "    float innerMask = (uBorderWidth > 0.0)\n"
    "        ? smoothstep(-uBorderWidth - aa * 0.5, -uBorderWidth + aa * 0.5, dist)\n"
    "        : 0.0;\n"
    "    vec4 col = mix(uFillColor, uBorderColor, innerMask);\n"
    "    fragColor = vec4(col.rgb, col.a * outerAlpha * uAlpha);\n"
    "}\n";

const GLchar* const kTexFragmentShader =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec4  uTint;\n"
    "uniform float uVignette;\n"
    "uniform float uLeftGradient;\n"
    "uniform float uAlpha;\n"
    "out vec4 fragColor;\n"
    "void main()\n"
    "{\n"
    "    vec4 texCol = texture(uTex, vUV);\n"
    "    vec2 d = vUV - vec2(0.5);\n"
    "    float vig = 1.0 - uVignette * dot(d, d) * 1.6;\n"
    "    vig = clamp(vig, 0.25, 1.0);\n"
    "    float leftDark = 1.0 - uLeftGradient * smoothstep(0.68, 0.0, vUV.x);\n"
    "    fragColor = vec4(texCol.rgb * uTint.rgb * vig * leftDark, texCol.a * uTint.a * uAlpha);\n"
    "}\n";

const GLchar* const kBlurFragmentShader =
    "#version 330 core\n"
    "in vec2 vUV;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec2 uDir;\n"
    "out vec4 fragColor;\n"
    "void main()\n"
    "{\n"
    "    vec3 sum = texture(uTex, vUV).rgb * 0.227027;\n"
    "    sum += texture(uTex, vUV + uDir * 1.384615).rgb * 0.316216;\n"
    "    sum += texture(uTex, vUV - uDir * 1.384615).rgb * 0.316216;\n"
    "    sum += texture(uTex, vUV + uDir * 3.230769).rgb * 0.070270;\n"
    "    sum += texture(uTex, vUV - uDir * 3.230769).rgb * 0.070270;\n"
    "    fragColor = vec4(sum, 1.0);\n"
    "}\n";

GLuint CompileMenuShader(GLenum type, const GLchar* src)
{
    GLuint id = glCreateShader(type);
    glShaderSource(id, 1, &src, NULL);
    glCompileShader(id);

    GLint ok = GL_FALSE;
    glGetShaderiv(id, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLint len = 0;
        glGetShaderiv(id, GL_INFO_LOG_LENGTH, &len);
        std::string log(static_cast<size_t>(std::max(1, len)), '\0');
        glGetShaderInfoLog(id, len, &len, &log[0]);
        fprintf(stderr, "Menu shader error:\n%s\n", log.c_str());
        glDeleteShader(id);
        return 0;
    }
    return id;
}

GLuint LoadMenuBackgroundTexture(const char* primaryPath, const char* fallbackPath)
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
        return 0;
    }

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0 + kMenuTextureUnit);
    glBindSampler(kMenuTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    GLint prevAlign = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);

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

void UploadQuad(GLuint vbo, float x0, float y0, float x1, float y1, float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f)
{
    const float verts[24] = {
        x0, y0, u0, v0,
        x1, y0, u1, v0,
        x1, y1, u1, v1,

        x0, y0, u0, v0,
        x1, y1, u1, v1,
        x0, y1, u0, v1
    };
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void DrawRoundedRect(
    GLuint program, GLuint vao, GLuint vbo,
    GLint rectSizeLoc, GLint radiusLoc, GLint fillLoc, GLint borderLoc, GLint borderWidthLoc, GLint alphaLoc,
    float x0, float y0, float x1, float y1, float pxW, float pxH,
    float radiusPx, float borderWidthPx,
    float r, float g, float b, float a,
    float br, float bg, float bb, float ba,
    float masterAlpha
)
{
    UploadQuad(vbo, x0, y0, x1, y1);
    glUseProgram(program);
    glUniform2f(rectSizeLoc, pxW, pxH);
    glUniform1f(radiusLoc, radiusPx);
    glUniform4f(fillLoc, r, g, b, a);
    glUniform4f(borderLoc, br, bg, bb, ba);
    glUniform1f(borderWidthLoc, borderWidthPx);
    glUniform1f(alphaLoc, masterAlpha);

    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
}

void DrawCenteredText(GLFWwindow* window, const std::string& text, float ndcCx, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(window, text, scale, w, h);
    const float drawX = ndcCx - 0.5f * w;
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(window, text, drawX, drawY, scale, r, g, b, a);
}

void DrawLeftText(GLFWwindow* window, const std::string& text, float ndcLeftX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(window, text, scale, w, h);
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(window, text, ndcLeftX, drawY, scale, r, g, b, a);
}

void DrawLeftPalatinoText(GLFWwindow* window, const std::string& text, float ndcLeftX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasurePalatino(window, text, scale, w, h);
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintPalatinoColored(window, text, ndcLeftX, drawY, scale, r, g, b, a);
}

void DrawRightText(GLFWwindow* window, const std::string& text, float ndcRightX, float ndcCy, float scale, float r, float g, float b, float a)
{
    float w = 0.0f, h = 0.0f;
    TextRendering_MeasureString(window, text, scale, w, h);
    const float drawX = ndcRightX - w;
    const float drawY = ndcCy - 0.30f * h;
    TextRendering_PrintStringColored(window, text, drawX, drawY, scale, r, g, b, a);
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
    , m_ResolutionIndex(0)
    , m_ReflectionQuality(1)
    , m_ShadowQuality(0)
    , m_PanelProgram(0)
    , m_TexProgram(0)
    , m_BlurProgram(0)
    , m_VAO(0)
    , m_VBO(0)
    , m_BgTexture(0)
    , m_PanelRectSizeLoc(-1)
    , m_PanelRadiusLoc(-1)
    , m_PanelFillLoc(-1)
    , m_PanelBorderLoc(-1)
    , m_PanelBorderWidthLoc(-1)
    , m_PanelAlphaLoc(-1)
    , m_TexSamplerLoc(-1)
    , m_TexTintLoc(-1)
    , m_TexVignetteLoc(-1)
    , m_TexLeftGradLoc(-1)
    , m_TexAlphaLoc(-1)
    , m_BlurTexLoc(-1)
    , m_BlurDirLoc(-1)
    , m_ItemCount(0)
    , m_ResDropdownOpen(false)
    , m_ResDropdownHover(0)
    , m_ResDropdownScroll(0)
    , m_DropdownVisibleCount(0)
    , m_VolumeTrackX0(0.0f)
    , m_VolumeTrackX1(0.0f)
    , m_VolumeDragging(false)
{
    m_BlurFbo[0] = m_BlurFbo[1] = 0;
    m_BlurTex[0] = m_BlurTex[1] = 0;
    m_DropdownBoxRect = ItemHitRect{ 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, false };
    for (int i = 0; i < 10; ++i)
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

    GLuint vs = CompileMenuShader(GL_VERTEX_SHADER, kQuadVertexShader);
    GLuint fsPanel = CompileMenuShader(GL_FRAGMENT_SHADER, kPanelFragmentShader);
    GLuint fsTex   = CompileMenuShader(GL_FRAGMENT_SHADER, kTexFragmentShader);
    GLuint fsBlur  = CompileMenuShader(GL_FRAGMENT_SHADER, kBlurFragmentShader);

    if (vs && fsPanel)
    {
        // CreateGpuProgram deleta os shader IDs recebidos, então compilamos um VS por programa
        GLuint vs1 = CompileMenuShader(GL_VERTEX_SHADER, kQuadVertexShader);
        m_PanelProgram = CreateGpuProgram(vs1, fsPanel);
        m_PanelRectSizeLoc    = glGetUniformLocation(m_PanelProgram, "uRectSize");
        m_PanelRadiusLoc      = glGetUniformLocation(m_PanelProgram, "uRadius");
        m_PanelFillLoc        = glGetUniformLocation(m_PanelProgram, "uFillColor");
        m_PanelBorderLoc      = glGetUniformLocation(m_PanelProgram, "uBorderColor");
        m_PanelBorderWidthLoc = glGetUniformLocation(m_PanelProgram, "uBorderWidth");
        m_PanelAlphaLoc       = glGetUniformLocation(m_PanelProgram, "uAlpha");
    }
    if (vs && fsTex)
    {
        GLuint vs2 = CompileMenuShader(GL_VERTEX_SHADER, kQuadVertexShader);
        m_TexProgram = CreateGpuProgram(vs2, fsTex);
        m_TexSamplerLoc  = glGetUniformLocation(m_TexProgram, "uTex");
        m_TexTintLoc     = glGetUniformLocation(m_TexProgram, "uTint");
        m_TexVignetteLoc = glGetUniformLocation(m_TexProgram, "uVignette");
        m_TexLeftGradLoc = glGetUniformLocation(m_TexProgram, "uLeftGradient");
        m_TexAlphaLoc    = glGetUniformLocation(m_TexProgram, "uAlpha");
    }
    if (vs && fsBlur)
    {
        m_BlurProgram = CreateGpuProgram(vs, fsBlur);
        m_BlurTexLoc  = glGetUniformLocation(m_BlurProgram, "uTex");
        m_BlurDirLoc  = glGetUniformLocation(m_BlurProgram, "uDir");
    }
    else if (vs)
    {
        glDeleteShader(vs);
    }

    glGenVertexArrays(1, &m_VAO);
    glGenBuffers(1, &m_VBO);
    glBindVertexArray(m_VAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    m_BgTexture = LoadMenuBackgroundTexture(
        "../../../data/splash/Vale.png",
        "data/splash/Vale.png"
    );

    CreateBlurFramebuffers(m_FbW, m_FbH);

    // Sincroniza estado inicial a partir de g_Config
    m_ReflectionQuality = std::max(0, std::min(2, g_Config.reflections));
    m_WaterQuality      = std::max(0, std::min(2, g_Config.water_quality));
    m_ShadowQuality     = g_Config.shadows;
    m_ResolutionIndex   = 0;
    for (int i = 0; i < static_cast<int>(g_AvailableResolutions.size()); ++i)
    {
        if (g_AvailableResolutions[i].width == g_Config.resolution_width &&
            g_AvailableResolutions[i].height == g_Config.resolution_height)
        {
            m_ResolutionIndex = i;
            break;
        }
    }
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

    glGenFramebuffers(2, m_BlurFbo);
    glGenTextures(2, m_BlurTex);

    for (int i = 0; i < 2; ++i)
    {
        glActiveTexture(GL_TEXTURE0 + kMenuTextureUnit);
        glBindSampler(kMenuTextureUnit, 0);
        glBindTexture(GL_TEXTURE_2D, m_BlurTex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_BlurW, m_BlurH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        glBindFramebuffer(GL_FRAMEBUFFER, m_BlurFbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_BlurTex[i], 0);
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void MenuSystem::DestroyBlurFramebuffers()
{
    if (m_BlurFbo[0] != 0 || m_BlurFbo[1] != 0)
    {
        glDeleteFramebuffers(2, m_BlurFbo);
        m_BlurFbo[0] = m_BlurFbo[1] = 0;
    }
    if (m_BlurTex[0] != 0 || m_BlurTex[1] != 0)
    {
        glDeleteTextures(2, m_BlurTex);
        m_BlurTex[0] = m_BlurTex[1] = 0;
    }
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

    if (m_BgTexture != 0)
    {
        glDeleteTextures(1, &m_BgTexture);
        m_BgTexture = 0;
    }
    if (m_VBO != 0)
    {
        glDeleteBuffers(1, &m_VBO);
        m_VBO = 0;
    }
    if (m_VAO != 0)
    {
        glDeleteVertexArrays(1, &m_VAO);
        m_VAO = 0;
    }
    if (m_PanelProgram != 0)
    {
        glDeleteProgram(m_PanelProgram);
        m_PanelProgram = 0;
    }
    if (m_TexProgram != 0)
    {
        glDeleteProgram(m_TexProgram);
        m_TexProgram = 0;
    }
    if (m_BlurProgram != 0)
    {
        glDeleteProgram(m_BlurProgram);
        m_BlurProgram = 0;
    }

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
    if (!m_Initialized || m_BlurProgram == 0 || m_BlurFbo[0] == 0 || m_BlurFbo[1] == 0)
        return;
    if (fbW <= 0 || fbH <= 0)
        return;

    if (fbW != m_FbW || fbH != m_FbH)
        Resize(fbW, fbH);

    // Copia o framebuffer principal para m_BlurFbo[0] em meia resolução
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_BlurFbo[0]);
    glBlitFramebuffer(0, 0, fbW, fbH, 0, 0, m_BlurW, m_BlurH, GL_COLOR_BUFFER_BIT, GL_LINEAR);

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);

    UploadQuad(m_VBO, -1.0f, -1.0f, 1.0f, 1.0f);

    glUseProgram(m_BlurProgram);
    glUniform1i(m_BlurTexLoc, static_cast<GLint>(kMenuTextureUnit));
    glBindVertexArray(m_VAO);
    glViewport(0, 0, m_BlurW, m_BlurH);

    const float invW = 1.0f / static_cast<float>(m_BlurW);
    const float invH = 1.0f / static_cast<float>(m_BlurH);

    // 2 passadas separáveis (H + V) para um desfoque suave e limpo
    for (int pass = 0; pass < 2; ++pass)
    {
        // Horizontal: BlurTex[0] -> BlurFbo[1]
        glBindFramebuffer(GL_FRAMEBUFFER, m_BlurFbo[1]);
        glActiveTexture(GL_TEXTURE0 + kMenuTextureUnit);
        glBindSampler(kMenuTextureUnit, 0);
        glBindTexture(GL_TEXTURE_2D, m_BlurTex[0]);
        glUniform2f(m_BlurDirLoc, invW, 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // Vertical: BlurTex[1] -> BlurFbo[0]
        glBindFramebuffer(GL_FRAMEBUFFER, m_BlurFbo[0]);
        glBindTexture(GL_TEXTURE_2D, m_BlurTex[1]);
        glUniform2f(m_BlurDirLoc, 0.0f, invH);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }

    glBindVertexArray(0);
    glUseProgram(0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, fbW, fbH);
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
        LogicalToNdcRect(0.0f, -246.0f, 220.0f, 40.0f, fbW, fbH, uiScale, bx0, by0, bx1, by1, bpxW, bpxH);
        m_HitRects[SET_BACK] = ItemHitRect{ bx0, by0, bx1, by1, bx0, bx1, true };

        // Layout do dropdown de resolução
        m_DropdownBoxRect.valid = false;
        m_DropdownVisibleCount  = 0;
        for (int k = 0; k < 10; ++k)
            m_DropdownItemRects[k].valid = false;

        if (m_ResDropdownOpen && !g_AvailableResolutions.empty())
        {
            const int total = static_cast<int>(g_AvailableResolutions.size());
            m_DropdownVisibleCount = std::min(total, 8);
            const int maxScroll = std::max(0, total - m_DropdownVisibleCount);
            m_ResDropdownScroll = std::max(0, std::min(m_ResDropdownScroll, maxScroll));

            const float dropW  = 236.0f;
            const float itemH  = 32.0f;
            const float padY   = 6.0f;
            const float dropH  = m_DropdownVisibleCount * itemH + padY * 2.0f;
            const float topY   = 161.0f;
            const float dropCx = 310.0f - dropW * 0.5f;
            const float dropCy = topY - dropH * 0.5f;

            float dx0, dy0, dx1, dy1, dpxW, dpxH;
            LogicalToNdcRect(dropCx, dropCy, dropW, dropH, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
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

void MenuSystem::Render(GLFWwindow* window)
{
    if (!m_Initialized || !IsOpen())
        return;

    int fbW = 0, fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0)
        return;

    ComputeLayout(fbW, fbH);

    const float uiScale = std::min(static_cast<float>(fbW) / 1280.0f,
                                   static_cast<float>(fbH) / 720.0f);

    glViewport(0, 0, fbW, fbH);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    // 1. Fundo: imagem placeholder (fluxo MainMenu) ou cena borrada (fluxo Pause)
    if (IsMainMenuFlow())
    {
        glClearColor(0.04f, 0.06f, 0.11f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        if (m_BgTexture != 0 && m_TexProgram != 0)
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

            UploadQuad(m_VBO, -quadW * 0.5f, -quadH * 0.5f, quadW * 0.5f, quadH * 0.5f);

            glUseProgram(m_TexProgram);
            glActiveTexture(GL_TEXTURE0 + kMenuTextureUnit);
            glBindSampler(kMenuTextureUnit, 0);
            glBindTexture(GL_TEXTURE_2D, m_BgTexture);
            glUniform1i(m_TexSamplerLoc, static_cast<GLint>(kMenuTextureUnit));
            glUniform4f(m_TexTintLoc, 0.88f, 0.90f, 0.94f, 1.0f);
            glUniform1f(m_TexVignetteLoc, 0.35f);
            glUniform1f(m_TexLeftGradLoc, m_Screen == MenuScreen::Settings ? 0.45f : 0.72f);
            glUniform1f(m_TexAlphaLoc, 1.0f);

            glBindVertexArray(m_VAO);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            glBindVertexArray(0);
            glUseProgram(0);
        }
    }
    else if (IsPauseFlow())
    {
        if (m_BlurTex[0] != 0 && m_TexProgram != 0)
        {
            UploadQuad(m_VBO, -1.0f, -1.0f, 1.0f, 1.0f);
            glUseProgram(m_TexProgram);
            glActiveTexture(GL_TEXTURE0 + kMenuTextureUnit);
            glBindSampler(kMenuTextureUnit, 0);
            glBindTexture(GL_TEXTURE_2D, m_BlurTex[0]);
            glUniform1i(m_TexSamplerLoc, static_cast<GLint>(kMenuTextureUnit));
            glUniform4f(m_TexTintLoc, 0.68f, 0.68f, 0.70f, 1.0f);
            glUniform1f(m_TexVignetteLoc, 0.45f);
            glUniform1f(m_TexLeftGradLoc, m_Screen == MenuScreen::Settings ? 0.25f : 0.55f);
            glUniform1f(m_TexAlphaLoc, 1.0f);

            glBindVertexArray(m_VAO);
            glDrawArrays(GL_TRIANGLES, 0, 6);
            glBindVertexArray(0);
            glUseProgram(0);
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
            DrawLeftPalatinoText(window, "BRANQUINHO: ROTA DO VALE", leftNdc, titleY, 0.42f * uiScale, 0.97f, 0.97f, 0.98f, alpha);
        }
        else
        {
            const float titleY    = (2.0f * 116.0f * uiScale) / static_cast<float>(fbH);
            const float subtitleY = (2.0f * 72.0f * uiScale) / static_cast<float>(fbH);
            DrawLeftText(window, "PAUSADO", leftNdc, titleY, 1.80f * uiScale, 0.97f, 0.97f, 0.98f, alpha);
            DrawLeftText(window, "BRANQUINHO: ROTA DO VALE", leftNdc, subtitleY, 1.0f * uiScale, 0.70f, 0.73f, 0.78f, alpha);
        }

        // Linha divisória fina
        float dx0, dy0, dx1, dy1, dpxW, dpxH;
        LogicalToNdcRect(-310.0f, 40.0f, 420.0f, 1.0f, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
        DrawRoundedRect(
            m_PanelProgram, m_VAO, m_VBO,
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

            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            if (h > 0.01f)
            {
                DrawRoundedRect(
                    m_PanelProgram, m_VAO, m_VBO,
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
                    m_PanelProgram, m_VAO, m_VBO,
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
                window, labels[i],
                leftNdc + textOffsetNdc, 0.5f * (r.y0 + r.y1),
                1.02f * uiScale,
                bright, bright, bright, alpha
            );
        }

        const float hintY = (2.0f * -290.0f * uiScale) / static_cast<float>(fbH);
        DrawLeftText(
            window,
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
            m_PanelProgram, m_VAO, m_VBO,
            m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
            cx0, cy0, cx1, cy1, cpxW, cpxH,
            10.0f * uiScale, 1.0f * uiScale,
            0.050f, 0.055f, 0.065f, 0.82f,
            1.0f, 1.0f, 1.0f, 0.14f,
            alpha
        );

        const float titleY = (2.0f * 250.0f * uiScale) / static_cast<float>(fbH);
        DrawCenteredText(window, "CONFIGURACOES", 0.0f, titleY, 1.18f * uiScale, 0.96f, 0.96f, 0.97f, alpha);

        // Divisória
        float dx0, dy0, dx1, dy1, dpxW, dpxH;
        LogicalToNdcRect(0.0f, 220.0f, 620.0f, 1.0f, fbW, fbH, uiScale, dx0, dy0, dx1, dy1, dpxW, dpxH);
        DrawRoundedRect(
            m_PanelProgram, m_VAO, m_VBO,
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

        char resBuf[32];
        snprintf(resBuf, sizeof(resBuf), "%d x %d", g_Config.resolution_width, g_Config.resolution_height);

        char hudBuf[16];
        snprintf(hudBuf, sizeof(hudBuf), "%.1fx", g_HudScale);

        const char* rowNames[SET_BACK] = {
            "Resolucao",
            "Tela Cheia",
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
            resBuf,
            g_IsFullscreen ? "Ativada" : "Desativada",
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

            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            if (h > 0.01f)
            {
                DrawRoundedRect(
                    m_PanelProgram, m_VAO, m_VBO,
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

            const float lblB = 0.76f + 0.24f * h;
            DrawLeftText(window, rowNames[i], r.x0 + padX, cy, 0.84f * uiScale, lblB, lblB, lblB, alpha);

            if (i == SET_VOLUME)
            {
                const float vol    = g_Audio.GetVolume();
                const bool  muted  = g_Audio.IsMuted();
                const float rowCy  = SettingsRowCy(i);

                // Encurta o trilho se o texto "100%" (que escala com a HUD) não couber à direita
                float maxTxtW = 0.0f, maxTxtH = 0.0f;
                TextRendering_MeasureString(window, "100%", 0.84f * uiScale, maxTxtW, maxTxtH);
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
                    m_PanelProgram, m_VAO, m_VBO,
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
                        m_PanelProgram, m_VAO, m_VBO,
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
                    m_PanelProgram, m_VAO, m_VBO,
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
                DrawRightText(window, volBuf, r.x1 - padX, cy, 0.84f * uiScale, valB, valB, valB, alpha);
                continue;
            }

            const std::string valStr = (i == SET_RESOLUTION)
                ? (rowValues[i] + (m_ResDropdownOpen ? "  ^" : "  v"))
                : ("<  " + rowValues[i] + "  >");
            const float valB = 0.80f + 0.20f * h;
            DrawRightText(window, valStr, r.x1 - padX, cy, 0.84f * uiScale, valB, valB, valB, alpha);
        }

        // Botão Voltar
        {
            const float h = m_HoverAnim[SET_BACK];
            const ItemHitRect& r = m_HitRects[SET_BACK];
            const float pxW = 220.0f * uiScale;
            const float pxH = 42.0f * uiScale;

            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            DrawRoundedRect(
                m_PanelProgram, m_VAO, m_VBO,
                m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                r.x0, r.y0, r.x1, r.y1, pxW, pxH,
                6.0f * uiScale, 1.0f * uiScale,
                1.0f, 1.0f, 1.0f, 0.06f + 0.10f * h,
                1.0f, 1.0f, 1.0f, 0.14f + 0.28f * h,
                alpha
            );

            const float tb = 0.80f + 0.20f * h;
            DrawCenteredText(window, "Voltar", 0.5f * (r.x0 + r.x1), 0.5f * (r.y0 + r.y1), 0.92f * uiScale, tb, tb, tb, alpha);
        }

        // Dropdown de resolução desenhado por cima das linhas
        if (m_ResDropdownOpen && m_DropdownBoxRect.valid && m_DropdownVisibleCount > 0)
        {
            const float dropW = 236.0f * uiScale;
            const float dropH = (m_DropdownVisibleCount * 32.0f + 12.0f) * uiScale;

            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

            DrawRoundedRect(
                m_PanelProgram, m_VAO, m_VBO,
                m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                m_DropdownBoxRect.x0, m_DropdownBoxRect.y0, m_DropdownBoxRect.x1, m_DropdownBoxRect.y1,
                dropW, dropH,
                8.0f * uiScale, 1.0f * uiScale,
                0.055f, 0.060f, 0.075f, 0.96f,
                1.0f, 1.0f, 1.0f, 0.22f,
                alpha
            );

            for (int k = 0; k < m_DropdownVisibleCount; ++k)
            {
                const int idx = m_ResDropdownScroll + k;
                if (idx < 0 || idx >= static_cast<int>(g_AvailableResolutions.size()))
                    continue;

                const ItemHitRect& ir = m_DropdownItemRects[k];
                const bool isHover  = (idx == m_ResDropdownHover);
                const bool isActive = (idx == m_ResolutionIndex);

                if (isHover)
                {
                    glEnable(GL_BLEND);
                    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                    DrawRoundedRect(
                        m_PanelProgram, m_VAO, m_VBO,
                        m_PanelRectSizeLoc, m_PanelRadiusLoc, m_PanelFillLoc, m_PanelBorderLoc, m_PanelBorderWidthLoc, m_PanelAlphaLoc,
                        ir.x0, ir.y0, ir.x1, ir.y1, (236.0f - 8.0f) * uiScale, 32.0f * uiScale,
                        5.0f * uiScale, 0.0f,
                        1.0f, 1.0f, 1.0f, 0.14f,
                        0.0f, 0.0f, 0.0f, 0.0f,
                        alpha
                    );
                }

                char optBuf[36];
                const ResolutionOption& opt = g_AvailableResolutions[idx];
                snprintf(optBuf, sizeof(optBuf), isActive ? "* %d x %d" : "  %d x %d", opt.width, opt.height);

                const float padX = (2.0f * 14.0f * uiScale) / static_cast<float>(fbW);
                const float tb = (isHover || isActive) ? 1.0f : 0.74f;
                DrawLeftText(window, optBuf, ir.x0 + padX, 0.5f * (ir.y0 + ir.y1), 0.80f * uiScale, tb, tb, tb, alpha);
            }
        }
    }

    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
}

void MenuSystem::ActivateItem(GLFWwindow* window, int index, int dir)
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
            glfwSetWindowShouldClose(window, GL_TRUE);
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
            glfwSetWindowShouldClose(window, GL_TRUE);
    }
    else if (m_Screen == MenuScreen::Settings)
    {
        bool changed = false;
        switch (index)
        {
            case SET_RESOLUTION:
                if (!g_AvailableResolutions.empty())
                {
                    m_ResDropdownOpen = !m_ResDropdownOpen;
                    if (m_ResDropdownOpen)
                    {
                        m_ResDropdownHover  = m_ResolutionIndex;
                        m_ResDropdownScroll = std::max(0, m_ResolutionIndex - 3);
                    }
                }
                break;

            case SET_FULLSCREEN:
                ToggleFullscreen(window);
                break;

            case SET_VSYNC:
                g_VsyncEnabled = !g_VsyncEnabled;
                g_Config.vsync = g_VsyncEnabled;
                glfwSwapInterval(g_VsyncEnabled ? 1 : 0);
                changed = true;
                break;

            case SET_HUD_SCALE:
            {
                const float scales[3] = { 1.0f, 1.5f, 2.0f };
                int cur = 0;
                if (g_HudScale >= 1.75f)      cur = 2;
                else if (g_HudScale >= 1.25f) cur = 1;
                const int next = (cur + dir + 3) % 3;
                g_HudScale         = scales[next];
                g_Config.hud_scale = g_HudScale;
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

void MenuSystem::OnKey(GLFWwindow* window, int key, int action)
{
    if (!IsOpen())
        return;

    // Segurar esquerda/direita no slider de volume repete o passo
    if (action == GLFW_REPEAT && m_Screen == MenuScreen::Settings && !m_ResDropdownOpen &&
        m_SelectedIndex == SET_VOLUME &&
        (key == GLFW_KEY_LEFT || key == GLFW_KEY_A || key == GLFW_KEY_RIGHT || key == GLFW_KEY_D))
    {
        action = GLFW_PRESS;
    }

    if (action != GLFW_PRESS)
        return;

    if (m_Screen == MenuScreen::Settings && m_ResDropdownOpen)
    {
        const int total = static_cast<int>(g_AvailableResolutions.size());
        if (key == GLFW_KEY_ESCAPE)
        {
            m_ResDropdownOpen = false;
        }
        else if (key == GLFW_KEY_UP || key == GLFW_KEY_W)
        {
            if (total > 0)
            {
                m_ResDropdownHover = (m_ResDropdownHover - 1 + total) % total;
                if (m_ResDropdownHover < m_ResDropdownScroll)
                    m_ResDropdownScroll = m_ResDropdownHover;
                else if (m_ResDropdownHover >= m_ResDropdownScroll + 8)
                    m_ResDropdownScroll = m_ResDropdownHover - 7;
            }
        }
        else if (key == GLFW_KEY_DOWN || key == GLFW_KEY_S)
        {
            if (total > 0)
            {
                m_ResDropdownHover = (m_ResDropdownHover + 1) % total;
                if (m_ResDropdownHover < m_ResDropdownScroll)
                    m_ResDropdownScroll = m_ResDropdownHover;
                else if (m_ResDropdownHover >= m_ResDropdownScroll + 8)
                    m_ResDropdownScroll = m_ResDropdownHover - 7;
            }
        }
        else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE)
        {
            if (m_ResDropdownHover >= 0 && m_ResDropdownHover < total)
            {
                m_ResolutionIndex = m_ResDropdownHover;
                const ResolutionOption& opt = g_AvailableResolutions[m_ResolutionIndex];
                ApplyVideoMode(window, opt.width, opt.height, g_IsFullscreen);
                Config_Save(g_Config);
            }
            m_ResDropdownOpen = false;
        }
        return;
    }

    if (key == GLFW_KEY_ESCAPE)
    {
        if (m_Screen == MenuScreen::Settings)
        {
            m_ResDropdownOpen = false;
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

    if (key == GLFW_KEY_UP || key == GLFW_KEY_W)
    {
        m_SelectedIndex = (m_SelectedIndex - 1 + m_ItemCount) % m_ItemCount;
    }
    else if (key == GLFW_KEY_DOWN || key == GLFW_KEY_S)
    {
        m_SelectedIndex = (m_SelectedIndex + 1) % m_ItemCount;
    }
    else if ((key == GLFW_KEY_LEFT || key == GLFW_KEY_A) && m_Screen == MenuScreen::Settings)
    {
        if (m_SelectedIndex != SET_BACK && m_SelectedIndex != SET_RESOLUTION)
            ActivateItem(window, m_SelectedIndex, -1);
    }
    else if ((key == GLFW_KEY_RIGHT || key == GLFW_KEY_D) && m_Screen == MenuScreen::Settings)
    {
        if (m_SelectedIndex != SET_BACK && m_SelectedIndex != SET_RESOLUTION)
            ActivateItem(window, m_SelectedIndex, 1);
    }
    else if (key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER || key == GLFW_KEY_SPACE)
    {
        // O slider de volume só responde a esquerda/direita, mouse e roda
        if (!(m_Screen == MenuScreen::Settings && m_SelectedIndex == SET_VOLUME))
            ActivateItem(window, m_SelectedIndex, 1);
    }
}

void MenuSystem::OnCursorPos(GLFWwindow* window, double xpos, double ypos)
{
    if (!IsOpen())
        return;

    int winW = 0, winH = 0;
    glfwGetWindowSize(window, &winW, &winH);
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
            if (!ir.valid)
                continue;
            if (ndcX >= ir.x0 && ndcX <= ir.x1 && ndcY >= ir.y0 && ndcY <= ir.y1)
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

void MenuSystem::OnMouseButton(GLFWwindow* window, int button, int action, double xpos, double ypos)
{
    if (button == GLFW_MOUSE_BUTTON_LEFT && action == GLFW_RELEASE && m_VolumeDragging)
    {
        // Fim do arraste do slider: salva uma única vez
        m_VolumeDragging = false;
        Config_Save(g_Config);
        return;
    }

    if (!IsOpen() || button != GLFW_MOUSE_BUTTON_LEFT || action != GLFW_PRESS)
        return;

    int winW = 0, winH = 0;
    glfwGetWindowSize(window, &winW, &winH);
    if (winW <= 0 || winH <= 0)
        return;

    const float ndcX = 2.0f * static_cast<float>(xpos / winW) - 1.0f;
    const float ndcY = 1.0f - 2.0f * static_cast<float>(ypos / winH);

    if (m_Screen == MenuScreen::Settings && m_ResDropdownOpen)
    {
        for (int k = 0; k < m_DropdownVisibleCount; ++k)
        {
            const ItemHitRect& ir = m_DropdownItemRects[k];
            if (!ir.valid)
                continue;
            if (ndcX >= ir.x0 && ndcX <= ir.x1 && ndcY >= ir.y0 && ndcY <= ir.y1)
            {
                const int idx = m_ResDropdownScroll + k;
                if (idx >= 0 && idx < static_cast<int>(g_AvailableResolutions.size()))
                {
                    m_ResolutionIndex = idx;
                    const ResolutionOption& opt = g_AvailableResolutions[m_ResolutionIndex];
                    ApplyVideoMode(window, opt.width, opt.height, g_IsFullscreen);
                    Config_Save(g_Config);
                }
                m_ResDropdownOpen = false;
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
            ActivateItem(window, i, dir);
            break;
        }
    }
}

void MenuSystem::OnScroll(double yoffset)
{
    if (!IsOpen() || m_Screen != MenuScreen::Settings)
        return;

    // Roda do mouse sobre a linha de volume ajusta em passos de 5%
    if (!m_ResDropdownOpen && m_SelectedIndex == SET_VOLUME && yoffset != 0.0)
    {
        const float steps = std::round(g_Audio.GetVolume() / kVolumeStep) + (yoffset > 0.0 ? 1.0f : -1.0f);
        ApplyVolume(steps * kVolumeStep, true);
        return;
    }

    if (!m_ResDropdownOpen)
        return;

    const int total = static_cast<int>(g_AvailableResolutions.size());
    if (total <= m_DropdownVisibleCount)
        return;

    const int maxScroll = total - m_DropdownVisibleCount;
    const int step = (yoffset > 0.0) ? -1 : 1;
    m_ResDropdownScroll = std::max(0, std::min(maxScroll, m_ResDropdownScroll + step));
}
