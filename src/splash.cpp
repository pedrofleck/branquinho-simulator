// ============================================================================
// splash.cpp - Tela de abertura (Splash Screen) escalável com a resolução
//
// Renderiza os logotipos do INF/UFRGS e da UFRGS lado a lado sobre fundo
// branco, acompanhados pelo título da disciplina abaixo, preservando a razão
// de aspecto e escalando proporcionalmente em qualquer resolução de janela.
// ============================================================================

#include "splash.h"

#include <algorithm>
#include <cstdio>
#include <string>

#include <stb_image.h>

#include "scene.h"
#include "gfx/render_state.h"

namespace
{

const GLuint kSplashTextureUnit = 30;

const GLchar* const kSplashVertexShaderSource =
    "#version 330 core\n"
    "layout (location = 0) in vec4 aPosUV;\n"
    "out vec2 vUV;\n"
    "void main()\n"
    "{\n"
    "    gl_Position = vec4(aPosUV.xy, 0.0, 1.0);\n"
    "    vUV = aPosUV.zw;\n"
    "}\n";

const GLchar* const kSplashFragmentShaderSource =
    "#version 330 core\n"
    "uniform sampler2D uTex;\n"
    "uniform float uAlpha;\n"
    "uniform int uUseTexture;\n"
    "uniform vec4 uColor;\n"
    "in vec2 vUV;\n"
    "out vec4 fragColor;\n"
    "void main()\n"
    "{\n"
    "    if (uUseTexture != 0)\n"
    "    {\n"
    "        fragColor = texture(uTex, vUV) * uAlpha;\n"
    "    }\n"
    "    else\n"
    "    {\n"
    "        float a = uColor.a * uAlpha;\n"
    "        fragColor = vec4(uColor.rgb * a, a);\n"
    "    }\n"
    "}\n";

GLuint CompileSplashShader(GLenum shaderType, const GLchar* source)
{
    GLuint shaderId = glCreateShader(shaderType);
    glShaderSource(shaderId, 1, &source, NULL);
    glCompileShader(shaderId);

    GLint compiledOk = GL_FALSE;
    glGetShaderiv(shaderId, GL_COMPILE_STATUS, &compiledOk);

    GLint logLength = 0;
    glGetShaderiv(shaderId, GL_INFO_LOG_LENGTH, &logLength);
    if (logLength > 1)
    {
        std::string log(static_cast<size_t>(logLength), '\0');
        glGetShaderInfoLog(shaderId, logLength, &logLength, &log[0]);
        fprintf(stderr, "Splash shader compile %s:\n%s\n",
                compiledOk ? "warning" : "ERROR", log.c_str());
    }

    if (!compiledOk)
    {
        glDeleteShader(shaderId);
        return 0;
    }

    return shaderId;
}

bool LoadPremultipliedRGBA(const char* primaryPath, const char* fallbackPath,
                           GLuint& outId, int& outWidth, int& outHeight)
{
    stbi_set_flip_vertically_on_load(true);

    int w = 0;
    int h = 0;
    int channels = 0;
    unsigned char* data = stbi_load(primaryPath, &w, &h, &channels, 4);
    if (!data && fallbackPath)
    {
        stbi_set_flip_vertically_on_load(true);
        data = stbi_load(fallbackPath, &w, &h, &channels, 4);
    }

    if (!data || w <= 0 || h <= 0)
    {
        fprintf(stderr, "WARNING: Failed to load splash texture \"%s\".\n", primaryPath);
        if (data)
            stbi_image_free(data);
        return false;
    }

    // Pré-multiplica RGB por Alpha na CPU para evitar halos escuros na filtragem bilinear sobre fundo branco
    const size_t numPixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < numPixels; ++i)
    {
        unsigned char* px = data + i * 4;
        unsigned int a = px[3];
        px[0] = static_cast<unsigned char>((px[0] * a + 127u) / 255u);
        px[1] = static_cast<unsigned char>((px[1] * a + 127u) / 255u);
        px[2] = static_cast<unsigned char>((px[2] * a + 127u) / 255u);
    }

    GLuint texId = 0;
    glGenTextures(1, &texId);
    glActiveTexture(GL_TEXTURE0 + kSplashTextureUnit);
    glBindSampler(kSplashTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D, texId);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

    GLint prevUnpackAlignment = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevUnpackAlignment);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
    glGenerateMipmap(GL_TEXTURE_2D);

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevUnpackAlignment);
    stbi_image_free(data);

    outId = texId;
    outWidth = w;
    outHeight = h;
    return true;
}

void DrawQuadLogical(GLuint texId, GLuint vbo, float cx, float cy, float lw, float lh,
                     int fbW, int fbH, float scale)
{
    if (texId == 0 || fbW <= 0 || fbH <= 0)
        return;

    const float x0 = (2.0f * (cx - lw * 0.5f) * scale) / static_cast<float>(fbW);
    const float x1 = (2.0f * (cx + lw * 0.5f) * scale) / static_cast<float>(fbW);
    const float y0 = (2.0f * (cy - lh * 0.5f) * scale) / static_cast<float>(fbH);
    const float y1 = (2.0f * (cy + lh * 0.5f) * scale) / static_cast<float>(fbH);

    // Dois triângulos CCW em NDC (x, y, u, v)
    const float verts[24] = {
        x0, y0, 0.0f, 0.0f,
        x1, y0, 1.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,

        x0, y0, 0.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,
        x0, y1, 0.0f, 1.0f
    };

    glActiveTexture(GL_TEXTURE0 + kSplashTextureUnit);
    glBindSampler(kSplashTextureUnit, 0);
    glBindTexture(GL_TEXTURE_2D, texId);

    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glDrawArrays(GL_TRIANGLES, 0, 6);
}

void DrawColorQuadLogical(GLuint vbo, GLint useTexUniform, GLint colorUniform,
                          float cx, float cy, float lw, float lh,
                          int fbW, int fbH, float scale,
                          float r, float g, float b, float a)
{
    if (fbW <= 0 || fbH <= 0)
        return;

    const float x0 = (2.0f * (cx - lw * 0.5f) * scale) / static_cast<float>(fbW);
    const float x1 = (2.0f * (cx + lw * 0.5f) * scale) / static_cast<float>(fbW);
    const float y0 = (2.0f * (cy - lh * 0.5f) * scale) / static_cast<float>(fbH);
    const float y1 = (2.0f * (cy + lh * 0.5f) * scale) / static_cast<float>(fbH);

    const float verts[24] = {
        x0, y0, 0.0f, 0.0f,
        x1, y0, 1.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,

        x0, y0, 0.0f, 0.0f,
        x1, y1, 1.0f, 1.0f,
        x0, y1, 0.0f, 1.0f
    };

    glUniform1i(useTexUniform, 0);
    glUniform4f(colorUniform, r, g, b, a);

    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(verts), verts);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glDrawArrays(GL_TRIANGLES, 0, 6);
}

} // namespace

SplashScreen::~SplashScreen()
{
    Destroy();
}

bool SplashScreen::Init()
{
    if (m_Initialized)
        return true;

    GLuint vs = CompileSplashShader(GL_VERTEX_SHADER, kSplashVertexShaderSource);
    GLuint fs = CompileSplashShader(GL_FRAGMENT_SHADER, kSplashFragmentShaderSource);
    if (vs == 0 || fs == 0)
    {
        if (vs != 0) glDeleteShader(vs);
        if (fs != 0) glDeleteShader(fs);
        return false;
    }

    m_Program = CreateGpuProgram(vs, fs);
    m_TexUniform = glGetUniformLocation(m_Program, "uTex");
    m_AlphaUniform = glGetUniformLocation(m_Program, "uAlpha");
    m_UseTexUniform = glGetUniformLocation(m_Program, "uUseTexture");
    m_ColorUniform = glGetUniformLocation(m_Program, "uColor");

    glGenVertexArrays(1, &m_VAO);
    glGenBuffers(1, &m_VBO);

    glBindVertexArray(m_VAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_VBO);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    bool okInf = LoadPremultipliedRGBA(
        "../../data/splash/inf_logo.png",
        "data/splash/inf_logo.png",
        m_InfLogo.id, m_InfLogo.width, m_InfLogo.height);

    bool okUfrgs = LoadPremultipliedRGBA(
        "../../data/splash/ufrgs_logo.png",
        "data/splash/ufrgs_logo.png",
        m_UfrgsLogo.id, m_UfrgsLogo.width, m_UfrgsLogo.height);

    bool okTitle = LoadPremultipliedRGBA(
        "../../data/splash/splash_title.png",
        "data/splash/splash_title.png",
        m_TitleText.id, m_TitleText.width, m_TitleText.height);

    bool okLoadingBg = LoadPremultipliedRGBA(
        "../../data/splash/Vale.png",
        "data/splash/Vale.png",
        m_LoadingBg.id, m_LoadingBg.width, m_LoadingBg.height);

    if (!okInf || !okUfrgs || !okTitle || !okLoadingBg)
    {
        Destroy();
        return false;
    }

    glUseProgram(m_Program);
    glUniform1i(m_TexUniform, static_cast<GLint>(kSplashTextureUnit));
    glUseProgram(0);

    m_Initialized = true;
    return true;
}

void SplashScreen::Render(GLFWwindow* window, float alpha)
{
    int fbW = 0;
    int fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0)
        return;

    glViewport(0, 0, fbW, fbH);
    glClearColor(1.0f, 1.0f, 1.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_Initialized)
        return;

    alpha = std::max(0.0f, std::min(1.0f, alpha));

    gfx::SetDepthTest(false);
    gfx::SetCullMode(gfx::CullMode::None);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gfx::SetBlendMode(gfx::BlendMode::Premultiplied);

    glUseProgram(m_Program);
    glUniform1i(m_TexUniform, static_cast<GLint>(kSplashTextureUnit));
    glUniform1f(m_AlphaUniform, alpha);
    glUniform1i(m_UseTexUniform, 1);
    glBindVertexArray(m_VAO);

    // Canvas lógico de referência 1280x720 centrado em (0, 0)
    const float scale = std::min(static_cast<float>(fbW) / 1280.0f,
                                 static_cast<float>(fbH) / 720.0f);

    const float infAspect   = static_cast<float>(m_InfLogo.width) / static_cast<float>(m_InfLogo.height);
    const float ufrgsAspect = static_cast<float>(m_UfrgsLogo.width) / static_cast<float>(m_UfrgsLogo.height);

    const float infH   = 122.0f;
    const float infW   = infH * infAspect;
    const float ufrgsH = 148.0f;
    const float ufrgsW = ufrgsH * ufrgsAspect;
    const float gap    = 92.0f;
    const float totalW = infW + gap + ufrgsW;
    const float logosY = 42.0f;

    const float infCx   = -totalW * 0.5f + infW * 0.5f;
    const float ufrgsCx =  totalW * 0.5f - ufrgsW * 0.5f;

    DrawQuadLogical(m_InfLogo.id,   m_VBO, infCx,   logosY, infW,   infH,   fbW, fbH, scale);
    DrawQuadLogical(m_UfrgsLogo.id, m_VBO, ufrgsCx, logosY, ufrgsW, ufrgsH, fbW, fbH, scale);

    const float titleAspect = static_cast<float>(m_TitleText.width) / static_cast<float>(m_TitleText.height);
    float titleH = 34.0f;
    float titleW = titleH * titleAspect;
    if (titleW > 960.0f)
    {
        const float k = 960.0f / titleW;
        titleW *= k;
        titleH *= k;
    }

    DrawQuadLogical(m_TitleText.id, m_VBO, 0.0f, -86.0f, titleW, titleH, fbW, fbH, scale);

    glBindVertexArray(0);
    glUseProgram(0);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
}

void SplashScreen::Present(GLFWwindow* window, float alpha)
{
    Render(window, alpha);
    glfwSwapBuffers(window);
    glfwPollEvents();
}

void SplashScreen::RenderLoading(GLFWwindow* window, float progress, float alpha)
{
    int fbW = 0;
    int fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    if (fbW <= 0 || fbH <= 0)
        return;

    glViewport(0, 0, fbW, fbH);
    glClearColor(0.059f, 0.090f, 0.165f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    if (!m_Initialized)
        return;

    alpha    = std::max(0.0f, std::min(1.0f, alpha));
    progress = std::max(0.0f, std::min(1.0f, progress));

    gfx::SetDepthTest(false);
    gfx::SetCullMode(gfx::CullMode::None);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gfx::SetBlendMode(gfx::BlendMode::Premultiplied);

    glUseProgram(m_Program);
    glUniform1i(m_TexUniform, static_cast<GLint>(kSplashTextureUnit));
    glUniform1f(m_AlphaUniform, alpha);
    glBindVertexArray(m_VAO);

    // Imagem de fundo escalada preservando proporção (cover)
    const float bgScale = std::max(static_cast<float>(fbW) / static_cast<float>(m_LoadingBg.width),
                                   static_cast<float>(fbH) / static_cast<float>(m_LoadingBg.height));
    glUniform1i(m_UseTexUniform, 1);
    DrawQuadLogical(m_LoadingBg.id, m_VBO, 0.0f, 0.0f,
                    static_cast<float>(m_LoadingBg.width),
                    static_cast<float>(m_LoadingBg.height),
                    fbW, fbH, bgScale);

    // Barra de carregamento centralizada na parte inferior (canvas lógico 1280x720)
    const float uiScale = std::min(static_cast<float>(fbW) / 1280.0f,
                                   static_cast<float>(fbH) / 720.0f);
    const float barW  = 520.0f;
    const float barH  = 14.0f;
    const float barCy = -268.0f;

    // Borda externa sutil
    DrawColorQuadLogical(m_VBO, m_UseTexUniform, m_ColorUniform,
                         0.0f, barCy, barW + 4.0f, barH + 4.0f,
                         fbW, fbH, uiScale, 1.0f, 1.0f, 1.0f, 0.30f);

    // Trilho de fundo
    DrawColorQuadLogical(m_VBO, m_UseTexUniform, m_ColorUniform,
                         0.0f, barCy, barW, barH,
                         fbW, fbH, uiScale, 0.06f, 0.09f, 0.15f, 0.82f);

    // Preenchimento do progresso
    if (progress > 0.001f)
    {
        const float fillW  = barW * progress;
        const float fillCx = -barW * 0.5f + fillW * 0.5f;
        DrawColorQuadLogical(m_VBO, m_UseTexUniform, m_ColorUniform,
                             fillCx, barCy, fillW, barH,
                             fbW, fbH, uiScale, 0.97f, 0.98f, 0.99f, 1.0f);
    }

    glBindVertexArray(0);
    glUseProgram(0);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
}

void SplashScreen::PresentLoading(GLFWwindow* window, float progress, float alpha)
{
    RenderLoading(window, progress, alpha);
    glfwSwapBuffers(window);
    glfwPollEvents();
}

void SplashScreen::Destroy()
{
    if (m_InfLogo.id != 0)
    {
        glDeleteTextures(1, &m_InfLogo.id);
        m_InfLogo = SplashTexture{};
    }
    if (m_UfrgsLogo.id != 0)
    {
        glDeleteTextures(1, &m_UfrgsLogo.id);
        m_UfrgsLogo = SplashTexture{};
    }
    if (m_TitleText.id != 0)
    {
        glDeleteTextures(1, &m_TitleText.id);
        m_TitleText = SplashTexture{};
    }
    if (m_LoadingBg.id != 0)
    {
        glDeleteTextures(1, &m_LoadingBg.id);
        m_LoadingBg = SplashTexture{};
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
    if (m_Program != 0)
    {
        glDeleteProgram(m_Program);
        m_Program = 0;
    }
    m_TexUniform = -1;
    m_AlphaUniform = -1;
    m_UseTexUniform = -1;
    m_ColorUniform = -1;
    m_Initialized = false;
}
