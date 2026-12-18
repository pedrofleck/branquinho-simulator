// ============================================================================
// textrendering.cpp - Renderização de texto na tela (overlay 2D)
//
// Fornecido pelo código base da disciplina. Responsável por inicializar um
// programa de GPU próprio e uma textura com a fonte DejaVu (dejavufont.h)
// para desenhar strings sobre a cena (ex.: FPS, informações de debug),
// além de utilitários para imprimir matrizes e vetores na tela.
// ============================================================================

// Based on http://hamelot.io/visualization/opengl-text-without-any-external-libraries/
//   and on https://github.com/rougier/freetype-gl
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <glm/mat4x4.hpp>
#include <glm/vec4.hpp>

#include "utils.h"
#include "dejavufont.h"
#include "palatinofont.h"
#include "gfx/render_state.h"

GLuint CreateGpuProgram(GLuint vertex_shader_id, GLuint fragment_shader_id); // Função definida em main.cpp

const GLchar* const textvertexshader_source = ""
"#version 330\n"
"layout (location = 0) in vec4 position;\n"
"out vec2 texCoords;\n"
"void main()\n"
"{\n"
    "gl_Position = vec4(position.xy, 0, 1);\n"
    "texCoords = position.zw;\n"
"}\n"
"\0";

const GLchar* const textfragmentshader_source = ""
"#version 330\n"
"uniform sampler2D tex;\n"
"uniform vec4 text_color;\n"
"in vec2 texCoords;\n"
"out vec4 fragColor;\n"
"void main()\n"
"{\n"
    "fragColor = vec4(text_color.rgb, text_color.a * texture(tex, texCoords).r);\n"
"}\n"
"\0";

const GLchar* const badgevertexshader_source = ""
"#version 330\n"
"layout (location = 0) in vec4 position;\n"
"out vec2 localUV;\n"
"void main()\n"
"{\n"
    "gl_Position = vec4(position.xy, 0.0, 1.0);\n"
    "localUV = position.zw;\n"
"}\n"
"\0";

const GLchar* const badgefragmentshader_source = ""
"#version 330\n"
"uniform vec4 fill_color;\n"
"uniform vec4 border_color;\n"
"in vec2 localUV;\n"
"out vec4 fragColor;\n"
"void main()\n"
"{\n"
    "float d = length(localUV);\n"
    "if (d > 1.0)\n"
        "discard;\n"
    "float aa = max(fwidth(d), 0.02);\n"
    "float outer_mask = 1.0 - smoothstep(1.0 - aa, 1.0, d);\n"
    "float border_t = smoothstep(0.82 - aa, 0.82 + aa, d);\n"
    "vec4 col = mix(fill_color, border_color, border_t);\n"
    "fragColor = vec4(col.rgb, col.a * outer_mask);\n"
"}\n"
"\0";

void TextRendering_LoadShader(const GLchar* const shader_string, GLuint shader_id)
{
    // Define o código do shader, contido na string "shader_string"
    glShaderSource(shader_id, 1, &shader_string, NULL);

    // Compila o código do shader (em tempo de execução)
    glCompileShader(shader_id);

    // Verificamos se ocorreu algum erro ou "warning" durante a compilação
    GLint compiled_ok;
    glGetShaderiv(shader_id, GL_COMPILE_STATUS, &compiled_ok);

    GLint log_length = 0;
    glGetShaderiv(shader_id, GL_INFO_LOG_LENGTH, &log_length);

    // Alocamos memória para guardar o log de compilação.
    // A chamada "new" em C++ é equivalente ao "malloc()" do C.
    GLchar* log = new GLchar[log_length];
    glGetShaderInfoLog(shader_id, log_length, &log_length, log);

    // Imprime no terminal qualquer erro ou "warning" de compilação
    if ( log_length != 0 )
    {
        std::string  output;

        if ( !compiled_ok )
        {
            output += "ERROR: OpenGL compilation failed.\n";
            output += "== Start of compilation log\n";
            output += log;
            output += "== End of compilation log\n";
        }
        else
        {
            output += "ERROR: OpenGL compilation failed.\n";
            output += "== Start of compilation log\n";
            output += log;
            output += "== End of compilation log\n";
        }

        fprintf(stderr, "%s", output.c_str());
    }

    // A chamada "delete" em C++ é equivalente ao "free()" do C
    delete [] log;
}

GLuint textVAO;
GLuint textVBO;
GLuint textprogram_id;
GLuint texttexture_id;
GLuint palatino_texture_id = 0;
GLint  textcolor_uniform = -1;

GLuint badgeVAO = 0;
GLuint badgeVBO = 0;
GLuint badgeprogram_id = 0;
GLint  badge_fill_uniform = -1;
GLint  badge_border_uniform = -1;

void TextRendering_Init()
{
    GLuint sampler;

    glGenBuffers(1, &textVBO);
    glGenVertexArrays(1, &textVAO);
    glGenTextures(1, &texttexture_id);
    glGenSamplers(1, &sampler);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(sampler, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glSamplerParameteri(sampler, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glSamplerParameteri(sampler, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glCheckError();

    GLuint textvertexshader_id = glCreateShader(GL_VERTEX_SHADER);
    TextRendering_LoadShader(textvertexshader_source, textvertexshader_id);
    glCheckError();

    GLuint textfragmentshader_id = glCreateShader(GL_FRAGMENT_SHADER);
    TextRendering_LoadShader(textfragmentshader_source, textfragmentshader_id);
    glCheckError();

    textprogram_id = CreateGpuProgram(textvertexshader_id, textfragmentshader_id);
    glLinkProgram(textprogram_id);
    glCheckError();

    GLuint texttex_uniform;
    texttex_uniform = glGetUniformLocation(textprogram_id, "tex");
    textcolor_uniform = glGetUniformLocation(textprogram_id, "text_color");
    glCheckError();

    GLuint textureunit = 31;
    glActiveTexture(GL_TEXTURE0 + textureunit);
    glGenTextures(1, &palatino_texture_id);
    glBindTexture(GL_TEXTURE_2D, palatino_texture_id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, palatinofont.tex_width, palatinofont.tex_height, 0, GL_RED, GL_UNSIGNED_BYTE, palatinofont.tex_data);

    glBindTexture(GL_TEXTURE_2D, texttexture_id);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, dejavufont.tex_width, dejavufont.tex_height, 0, GL_RED, GL_UNSIGNED_BYTE, dejavufont.tex_data);
    glBindSampler(textureunit, sampler);
    glCheckError();

    glBindVertexArray(textVAO);

    glBindBuffer(GL_ARRAY_BUFFER, textVBO);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);
    glCheckError();

    glUseProgram(textprogram_id);
    glUniform1i(texttex_uniform, textureunit);
    if (textcolor_uniform >= 0)
        glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, 1.0f);
    glUseProgram(0);
    glCheckError();

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glCheckError();

    // Inicializa VAO/VBO e shaders para os ícones circulares (badges)
    glGenBuffers(1, &badgeVBO);
    glGenVertexArrays(1, &badgeVAO);
    glBindVertexArray(badgeVAO);
    glBindBuffer(GL_ARRAY_BUFFER, badgeVBO);
    glBufferData(GL_ARRAY_BUFFER, 24 * sizeof(float), NULL, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, 0);
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    GLuint badgevertexshader_id = glCreateShader(GL_VERTEX_SHADER);
    TextRendering_LoadShader(badgevertexshader_source, badgevertexshader_id);
    GLuint badgefragmentshader_id = glCreateShader(GL_FRAGMENT_SHADER);
    TextRendering_LoadShader(badgefragmentshader_source, badgefragmentshader_id);
    badgeprogram_id = CreateGpuProgram(badgevertexshader_id, badgefragmentshader_id);
    badge_fill_uniform = glGetUniformLocation(badgeprogram_id, "fill_color");
    badge_border_uniform = glGetUniformLocation(badgeprogram_id, "border_color");
    glCheckError();
}

float textscale = 1.5f;
float g_HudScale = 1.0f;

static void DrawGlyphQuad(float x0, float y0, float x1, float y1, float s0, float t0, float s1, float t1)
{
    struct {float x, y, s, t;} data[6] = {
        { x0, y0, s0, t0 },
        { x0, y1, s0, t1 },
        { x1, y1, s1, t1 },
        { x0, y0, s0, t0 },
        { x1, y1, s1, t1 },
        { x1, y0, s1, t0 }
    };

    gfx::SetBlendMode(gfx::BlendMode::Alpha);

    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gfx::SetDepthCompare(gfx::CompareOp::Always);
    glBindBuffer(GL_ARRAY_BUFFER, textVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, 24 * sizeof(float), data);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glUseProgram(textprogram_id);
    glBindVertexArray(textVAO);

    glDrawArrays(GL_TRIANGLES, 0, 6);

    glBindVertexArray(0);
    glUseProgram(0);
    gfx::SetDepthCompare(gfx::CompareOp::Less);

    gfx::SetBlendMode(gfx::BlendMode::Opaque);
}

static void PrintStringRaw(GLFWwindow* window, const std::string &str, float x, float y, float eff_scale)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0)
        return;
    float sx = eff_scale / width;
    float sy = eff_scale / height;

    for (size_t i = 0; i < str.size(); i++)
    {
        // Find the glyph for the character we are looking for
        texture_glyph_t *glyph = 0;
        for (size_t j = 0; j < dejavufont.glyphs_count; ++j)
        {
            if (dejavufont.glyphs[j].codepoint == (uint32_t)str[i])
            {
                glyph = &dejavufont.glyphs[j];
                break;
            }
        }
        if (!glyph) {
            continue;
        }
        x += glyph->kerning[0].kerning;
        float x0 = (float) (x + glyph->offset_x * sx);
        float y0 = (float) (y + glyph->offset_y * sy);
        float x1 = (float) (x0 + glyph->width * sx);
        float y1 = (float) (y0 - glyph->height * sy);

        float s0 = glyph->s0 - 0.5f/dejavufont.tex_width;
        float t0 = glyph->t0 - 0.5f/dejavufont.tex_height;
        float s1 = glyph->s1 - 0.5f/dejavufont.tex_width;
        float t1 = glyph->t1 - 0.5f/dejavufont.tex_height;

        DrawGlyphQuad(x0, y0, x1, y1, s0, t0, s1, t1);

        x += (glyph->advance_x * sx);
    }
}

static void PrintPalatinoRaw(GLFWwindow* window, const std::string &str, float x, float y, float scale)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0)
        return;
    float sx = (2.0f * scale) / static_cast<float>(width);
    float sy = (2.0f * scale) / static_cast<float>(height);

    glActiveTexture(GL_TEXTURE0 + 31);
    glBindTexture(GL_TEXTURE_2D, palatino_texture_id);

    for (size_t i = 0; i < str.size(); i++)
    {
        const palatino_glyph_t *glyph = 0;
        for (size_t j = 0; j < palatinofont.glyphs_count; ++j)
        {
            if (palatinofont.glyphs[j].codepoint == (uint32_t)str[i])
            {
                glyph = &palatinofont.glyphs[j];
                break;
            }
        }
        if (!glyph)
            continue;

        if (glyph->width > 0 && glyph->height > 0)
        {
            float x0 = x + glyph->offset_x * sx;
            float y0 = y + glyph->offset_y * sy;
            float x1 = x0 + glyph->width * sx;
            float y1 = y0 - glyph->height * sy;
            DrawGlyphQuad(x0, y0, x1, y1, glyph->s0, glyph->t0, glyph->s1, glyph->t1);
        }

        x += (glyph->advance_x * sx);
    }

    glActiveTexture(GL_TEXTURE0 + 31);
    glBindTexture(GL_TEXTURE_2D, texttexture_id);
}

void TextRendering_PrintString(GLFWwindow* window, const std::string &str, float x, float y, float scale = 1.0f)
{
    PrintStringRaw(window, str, x, y, scale * textscale * g_HudScale);
}

float TextRendering_LineHeight(GLFWwindow* window)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    return dejavufont.height / height * textscale * g_HudScale;
}

float TextRendering_CharWidth(GLFWwindow* window)
{
    int width, height;
    glfwGetWindowSize(window, &width, &height);
    return dejavufont.glyphs[32].advance_x / width * textscale * g_HudScale;
}

void TextRendering_PrintMatrix(GLFWwindow* window, glm::mat4 M, float x, float y, float scale = 1.0f)
{
    char buffer[40];
    float lineheight = TextRendering_LineHeight(window) * scale;

    snprintf(buffer, 40, "[%+0.2f %+0.2f %+0.2f %+0.2f]", M[0][0], M[1][0], M[2][0], M[3][0]);
    TextRendering_PrintString(window, buffer, x, y, scale);
    snprintf(buffer, 40, "[%+0.2f %+0.2f %+0.2f %+0.2f]", M[0][1], M[1][1], M[2][1], M[3][1]);
    TextRendering_PrintString(window, buffer, x, y - lineheight, scale);
    snprintf(buffer, 40, "[%+0.2f %+0.2f %+0.2f %+0.2f]", M[0][2], M[1][2], M[2][2], M[3][2]);
    TextRendering_PrintString(window, buffer, x, y - 2*lineheight, scale);
    snprintf(buffer, 40, "[%+0.2f %+0.2f %+0.2f %+0.2f]", M[0][3], M[1][3], M[2][3], M[3][3]);
    TextRendering_PrintString(window, buffer, x, y - 3*lineheight, scale);
}

void TextRendering_PrintVector(GLFWwindow* window, glm::vec4 v, float x, float y, float scale = 1.0f)
{
    char buffer[10];
    float lineheight = TextRendering_LineHeight(window) * scale;

    snprintf(buffer, 10, "[%+0.2f]", v.x);
    TextRendering_PrintString(window, buffer, x, y, scale);
    snprintf(buffer, 10, "[%+0.2f]", v.y);
    TextRendering_PrintString(window, buffer, x, y - lineheight, scale);
    snprintf(buffer, 10, "[%+0.2f]", v.z);
    TextRendering_PrintString(window, buffer, x, y - 2*lineheight, scale);
    snprintf(buffer, 10, "[%+0.2f]", v.w);
    TextRendering_PrintString(window, buffer, x, y - 3*lineheight, scale);
}

void TextRendering_PrintMatrixVectorProduct(GLFWwindow* window, glm::mat4 M, glm::vec4 v, float x, float y, float scale = 1.0f)
{
    char buffer[70];
    float lineheight = TextRendering_LineHeight(window) * scale;

    auto r = M*v;
    snprintf(buffer, 70, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f]\n", M[0][0], M[1][0], M[2][0], M[3][0], v[0], r[0]);
    TextRendering_PrintString(window, buffer, x, y, scale);
    snprintf(buffer, 70, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f]\n", M[0][1], M[1][1], M[2][1], M[3][1], v[1], r[1]);
    TextRendering_PrintString(window, buffer, x, y - lineheight, scale);
    snprintf(buffer, 70, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f] --> [%+0.2f]\n", M[0][2], M[1][2], M[2][2], M[3][2], v[2], r[2]);
    TextRendering_PrintString(window, buffer, x, y - 2*lineheight, scale);
    snprintf(buffer, 70, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f]\n", M[0][3], M[1][3], M[2][3], M[3][3], v[3], r[3]);
    TextRendering_PrintString(window, buffer, x, y - 3*lineheight, scale);
}

void TextRendering_PrintMatrixVectorProductMoreDigits(GLFWwindow* window, glm::mat4 M, glm::vec4 v, float x, float y, float scale = 1.0f)
{
    char buffer[70];
    float lineheight = TextRendering_LineHeight(window) * scale;

    auto r = M*v;
    snprintf(buffer, 70, "[%5.1f %5.1f %5.1f %5.1f][%5.2f]     [%+6.1f]\n", M[0][0], M[1][0], M[2][0], M[3][0], v[0], r[0]);
    TextRendering_PrintString(window, buffer, x, y, scale);
    snprintf(buffer, 70, "[%5.1f %5.1f %5.1f %5.1f][%5.2f]     [%+6.1f]\n", M[0][1], M[1][1], M[2][1], M[3][1], v[1], r[1]);
    TextRendering_PrintString(window, buffer, x, y - lineheight, scale);
    snprintf(buffer, 70, "[%5.1f %5.1f %5.1f %5.1f][%5.2f] --> [%+6.1f]\n", M[0][2], M[1][2], M[2][2], M[3][2], v[2], r[2]);
    TextRendering_PrintString(window, buffer, x, y - 2*lineheight, scale);
    snprintf(buffer, 70, "[%5.1f %5.1f %5.1f %5.1f][%5.2f]     [%+6.1f]\n", M[0][3], M[1][3], M[2][3], M[3][3], v[3], r[3]);
    TextRendering_PrintString(window, buffer, x, y - 3*lineheight, scale);
}

void TextRendering_PrintMatrixVectorProductDivW(GLFWwindow* window, glm::mat4 M, glm::vec4 v, float x, float y, float scale = 1.0f)
{
    auto r = M*v;
    auto w = r[3];

    char buffer[90];
    float lineheight = TextRendering_LineHeight(window) * scale;

    snprintf(buffer, 90, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f]        [%+0.2f]\n", M[0][0], M[1][0], M[2][0], M[3][0], v[0], r[0], r[0]/w);
    TextRendering_PrintString(window, buffer, x, y, scale);
    snprintf(buffer, 90, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f] div. w [%+0.2f]\n", M[0][1], M[1][1], M[2][1], M[3][1], v[1], r[1], r[1]/w);
    TextRendering_PrintString(window, buffer, x, y - lineheight, scale);
    snprintf(buffer, 90, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f] --> [%+0.2f] -----> [%+0.2f]\n", M[0][2], M[1][2], M[2][2], M[3][2], v[2], r[2], r[2]/w);
    TextRendering_PrintString(window, buffer, x, y - 2*lineheight, scale);
    snprintf(buffer, 90, "[%+0.2f %+0.2f %+0.2f %+0.2f][%+0.2f]     [%+0.2f]        [%+0.2f]\n", M[0][3], M[1][3], M[2][3], M[3][3], v[3], r[3], r[3]/w);
    TextRendering_PrintString(window, buffer, x, y - 3*lineheight, scale);
}

void TextRendering_DrawCircleIndicator(
    GLFWwindow* window,
    float       ndc_x,
    float       ndc_y,
    float       radius_px,
    float       r,
    float       g,
    float       b,
    float       alpha
)
{
    int width = 0, height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0 || badgeprogram_id == 0)
        return;

    const float eff_r = radius_px * g_HudScale;
    float rx = (2.0f * eff_r) / static_cast<float>(width);
    float ry = (2.0f * eff_r) / static_cast<float>(height);
    float x0 = ndc_x - rx;
    float x1 = ndc_x + rx;
    float y0 = ndc_y - ry;
    float y1 = ndc_y + ry;

    struct { float x, y, u, v; } quad[6] = {
        { x0, y1, -1.0f,  1.0f },
        { x0, y0, -1.0f, -1.0f },
        { x1, y0,  1.0f, -1.0f },
        { x0, y1, -1.0f,  1.0f },
        { x1, y0,  1.0f, -1.0f },
        { x1, y1,  1.0f,  1.0f }
    };

    gfx::SetCullMode(gfx::CullMode::None);
    gfx::SetBlendMode(gfx::BlendMode::Alpha);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gfx::SetDepthCompare(gfx::CompareOp::Always);
    gfx::SetDepthWrite(false);

    glBindBuffer(GL_ARRAY_BUFFER, badgeVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), quad);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glUseProgram(badgeprogram_id);
    if (badge_fill_uniform >= 0)
        glUniform4f(badge_fill_uniform, r, g, b, alpha);
    if (badge_border_uniform >= 0)
        glUniform4f(badge_border_uniform, 1.0f, 1.0f, 1.0f, std::min(1.0f, alpha + 0.25f));
    glBindVertexArray(badgeVAO);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);

    gfx::SetDepthWrite(true);
    gfx::SetDepthCompare(gfx::CompareOp::Less);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
    gfx::SetCullMode(gfx::CullMode::Back);
}

void TextRendering_DrawPassengerBadge(
    GLFWwindow* window,
    float       ndc_x,
    float       ndc_y,
    float       radius_px,
    int         count,
    float       r,
    float       g,
    float       b,
    float       alpha
)
{
    int width = 0, height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0 || badgeprogram_id == 0)
        return;

    const float eff_r = radius_px * g_HudScale;
    float rx = (2.0f * eff_r) / static_cast<float>(width);
    float ry = (2.0f * eff_r) / static_cast<float>(height);
    float x0 = ndc_x - rx;
    float x1 = ndc_x + rx;
    float y0 = ndc_y - ry;
    float y1 = ndc_y + ry;

    struct { float x, y, u, v; } quad[6] = {
        { x0, y1, -1.0f,  1.0f },
        { x0, y0, -1.0f, -1.0f },
        { x1, y0,  1.0f, -1.0f },
        { x0, y1, -1.0f,  1.0f },
        { x1, y0,  1.0f, -1.0f },
        { x1, y1,  1.0f,  1.0f }
    };

    gfx::SetCullMode(gfx::CullMode::None);
    gfx::SetBlendMode(gfx::BlendMode::Alpha);
    glPolygonMode(GL_FRONT_AND_BACK, GL_FILL);
    gfx::SetDepthCompare(gfx::CompareOp::Always);
    gfx::SetDepthWrite(false);

    glBindBuffer(GL_ARRAY_BUFFER, badgeVBO);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), quad);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    glUseProgram(badgeprogram_id);
    if (badge_fill_uniform >= 0)
        glUniform4f(badge_fill_uniform, r, g, b, alpha);
    if (badge_border_uniform >= 0)
        glUniform4f(badge_border_uniform, 1.0f, 1.0f, 1.0f, std::min(1.0f, alpha + 0.25f));
    glBindVertexArray(badgeVAO);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);

    // Mede a bounding box exata dos glifos para centralizar o número dentro do círculo
    std::string num_str = std::to_string(count);
    float pen_x = 0.0f;
    float min_gx = 1e9f, max_gx = -1e9f;
    float min_gy = 1e9f, max_gy = -1e9f;
    bool  has_glyph = false;

    for (size_t i = 0; i < num_str.size(); ++i)
    {
        texture_glyph_t* glyph = 0;
        for (size_t j = 0; j < dejavufont.glyphs_count; ++j)
        {
            if (dejavufont.glyphs[j].codepoint == (uint32_t)num_str[i])
            {
                glyph = &dejavufont.glyphs[j];
                break;
            }
        }
        if (!glyph)
            continue;

        pen_x += glyph->kerning[0].kerning;
        float gx0 = pen_x + glyph->offset_x;
        float gy0 = (float)glyph->offset_y;
        float gx1 = gx0 + glyph->width;
        float gy1 = gy0 - glyph->height;

        min_gx = std::min(min_gx, gx0);
        max_gx = std::max(max_gx, gx1);
        min_gy = std::min(min_gy, gy1);
        max_gy = std::max(max_gy, gy0);
        has_glyph = true;

        pen_x += glyph->advance_x;
    }

    if (has_glyph)
    {
        float gw = std::max(1.0f, max_gx - min_gx);
        float gh = std::max(1.0f, max_gy - min_gy);

        // No TextRendering_PrintString: px = ndc * (width/2), e 1 unidade de glifo = 0.5 * textscale * g_HudScale * font_scale pixels
        float target_h_px = eff_r * 1.05f;
        float target_w_px = eff_r * 1.35f;
        float scale_h = (2.0f * target_h_px) / (gh * textscale * g_HudScale);
        float scale_w = (2.0f * target_w_px) / (gw * textscale * g_HudScale);
        float font_scale = std::min(scale_h, scale_w);

        float eff_scale = font_scale * textscale * g_HudScale;
        float sx = eff_scale / static_cast<float>(width);
        float sy = eff_scale / static_cast<float>(height);
        float center_gx = 0.5f * (min_gx + max_gx);
        float center_gy = 0.5f * (min_gy + max_gy);
        float draw_x = ndc_x - center_gx * sx;
        float draw_y = ndc_y - center_gy * sy;

        if (textcolor_uniform >= 0)
        {
            glUseProgram(textprogram_id);
            glUniform4f(textcolor_uniform, 1.0f, 1.0f, 1.0f, std::min(1.0f, alpha + 0.30f));
            glUseProgram(0);
        }

        TextRendering_PrintString(window, num_str, draw_x, draw_y, font_scale);

        if (textcolor_uniform >= 0)
        {
            glUseProgram(textprogram_id);
            glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, 1.0f);
            glUseProgram(0);
        }
    }

    gfx::SetDepthWrite(true);
    gfx::SetDepthCompare(gfx::CompareOp::Less);
    gfx::SetBlendMode(gfx::BlendMode::Opaque);
    gfx::SetCullMode(gfx::CullMode::Back);
}

void TextRendering_PrintStringOutlinedCentered(
    GLFWwindow*        window,
    const std::string& str,
    float              ndc_x,
    float              ndc_y,
    float              scale,
    float              outline_px,
    float              alpha
)
{
    int width = 0, height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0 || str.empty())
        return;

    float pen_x = 0.0f;
    float min_gx = 1e9f, max_gx = -1e9f;
    float min_gy = 1e9f, max_gy = -1e9f;
    bool  has_glyph = false;

    for (size_t i = 0; i < str.size(); ++i)
    {
        texture_glyph_t* glyph = 0;
        for (size_t j = 0; j < dejavufont.glyphs_count; ++j)
        {
            if (dejavufont.glyphs[j].codepoint == (uint32_t)str[i])
            {
                glyph = &dejavufont.glyphs[j];
                break;
            }
        }
        if (!glyph)
            continue;

        pen_x += glyph->kerning[0].kerning;
        float gx0 = pen_x + glyph->offset_x;
        float gy0 = (float)glyph->offset_y;
        float gx1 = gx0 + glyph->width;
        float gy1 = gy0 - glyph->height;

        min_gx = std::min(min_gx, gx0);
        max_gx = std::max(max_gx, gx1);
        min_gy = std::min(min_gy, gy1);
        max_gy = std::max(max_gy, gy0);
        has_glyph = true;

        pen_x += glyph->advance_x;
    }

    if (!has_glyph)
        return;

    float eff_scale = scale * textscale * g_HudScale;
    float sx = eff_scale / static_cast<float>(width);
    float sy = eff_scale / static_cast<float>(height);
    float center_gx = 0.5f * (min_gx + max_gx);
    float center_gy = 0.5f * (min_gy + max_gy);
    float draw_x = ndc_x - center_gx * sx;
    float draw_y = ndc_y - center_gy * sy;

    float dx = (2.0f * outline_px * g_HudScale) / static_cast<float>(width);
    float dy = (2.0f * outline_px * g_HudScale) / static_cast<float>(height);
    const float offsets[8][2] = {
        { -dx,  0.0f }, {  dx,  0.0f },
        { 0.0f, -dy  }, { 0.0f,  dy  },
        { -0.707f * dx, -0.707f * dy }, {  0.707f * dx, -0.707f * dy },
        { -0.707f * dx,  0.707f * dy }, {  0.707f * dx,  0.707f * dy }
    };

    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, alpha);
        glUseProgram(0);
    }
    for (int i = 0; i < 8; ++i)
        TextRendering_PrintString(window, str, draw_x + offsets[i][0], draw_y + offsets[i][1], scale);

    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, 1.0f, 1.0f, 1.0f, alpha);
        glUseProgram(0);
    }
    TextRendering_PrintString(window, str, draw_x, draw_y, scale);

    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, 1.0f);
        glUseProgram(0);
    }
}

void TextRendering_MeasureString(
    GLFWwindow*        window,
    const std::string& str,
    float              scale,
    float&             out_width_ndc,
    float&             out_height_ndc
)
{
    int width = 0, height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0)
    {
        out_width_ndc  = 0.0f;
        out_height_ndc = 0.0f;
        return;
    }

    const float eff_scale = scale * textscale;
    const float sx        = eff_scale / static_cast<float>(width);

    float pen_x = 0.0f;
    for (size_t i = 0; i < str.size(); ++i)
    {
        texture_glyph_t* glyph = 0;
        for (size_t j = 0; j < dejavufont.glyphs_count; ++j)
        {
            if (dejavufont.glyphs[j].codepoint == (uint32_t)str[i])
            {
                glyph = &dejavufont.glyphs[j];
                break;
            }
        }
        if (!glyph)
            continue;
        pen_x += glyph->kerning[0].kerning;
        pen_x += glyph->advance_x;
    }

    out_width_ndc  = pen_x * sx;
    out_height_ndc = (dejavufont.height / static_cast<float>(height)) * eff_scale;
}

void TextRendering_PrintStringColored(
    GLFWwindow*        window,
    const std::string& str,
    float              x,
    float              y,
    float              scale,
    float              r,
    float              g,
    float              b,
    float              a
)
{
    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, r, g, b, a);
        glUseProgram(0);
    }

    PrintStringRaw(window, str, x, y, scale * textscale);

    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, 1.0f);
        glUseProgram(0);
    }
}

void TextRendering_MeasurePalatino(
    GLFWwindow*        window,
    const std::string& str,
    float              scale,
    float&             out_width_ndc,
    float&             out_height_ndc
)
{
    int width = 0, height = 0;
    glfwGetWindowSize(window, &width, &height);
    if (width <= 0 || height <= 0)
    {
        out_width_ndc  = 0.0f;
        out_height_ndc = 0.0f;
        return;
    }

    const float sx = (2.0f * scale) / static_cast<float>(width);
    const float sy = (2.0f * scale) / static_cast<float>(height);

    float pen_x = 0.0f;
    for (size_t i = 0; i < str.size(); ++i)
    {
        const palatino_glyph_t* glyph = 0;
        for (size_t j = 0; j < palatinofont.glyphs_count; ++j)
        {
            if (palatinofont.glyphs[j].codepoint == (uint32_t)str[i])
            {
                glyph = &palatinofont.glyphs[j];
                break;
            }
        }
        if (!glyph)
            continue;
        pen_x += glyph->advance_x;
    }

    out_width_ndc  = pen_x * sx;
    out_height_ndc = palatinofont.height * sy;
}

void TextRendering_PrintPalatinoColored(
    GLFWwindow*        window,
    const std::string& str,
    float              x,
    float              y,
    float              scale,
    float              r,
    float              g,
    float              b,
    float              a
)
{
    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, r, g, b, a);
        glUseProgram(0);
    }

    PrintPalatinoRaw(window, str, x, y, scale);

    if (textcolor_uniform >= 0)
    {
        glUseProgram(textprogram_id);
        glUniform4f(textcolor_uniform, 0.0f, 0.0f, 0.0f, 1.0f);
        glUseProgram(0);
    }
}
