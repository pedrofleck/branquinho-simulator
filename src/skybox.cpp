// ============================================================================
// skybox.cpp - Implementação do Skybox equiretangular HDR dinâmico (24h)
// ============================================================================

#include "skybox.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <glm/gtc/type_ptr.hpp>
#include <glm/mat3x3.hpp>
#include <stb_image.h>

#include "lighting.h"
#include "matrices.h"
#include "scene.h"

Skybox g_Skybox;

namespace
{
const GLuint kSkyTexUnitBase = 20; // Unidades 20..23 livres (cena 0..8, água 9..13, AA 14, mat 15, sun 27..28, menu 29)
const float  kPi             = 3.14159265358979323846f;

inline float Clamp01(float v)
{
    return std::max(0.0f, std::min(1.0f, v));
}

inline float SmoothStep(float edge0, float edge1, float x)
{
    float t = Clamp01((x - edge0) / std::max(1e-6f, edge1 - edge0));
    return t * t * (3.0f - 2.0f * t);
}

const float kCubeVertices[] = {
    -1.0f,  1.0f, -1.0f,  -1.0f, -1.0f, -1.0f,   1.0f, -1.0f, -1.0f,
     1.0f, -1.0f, -1.0f,   1.0f,  1.0f, -1.0f,  -1.0f,  1.0f, -1.0f,

    -1.0f, -1.0f,  1.0f,  -1.0f, -1.0f, -1.0f,  -1.0f,  1.0f, -1.0f,
    -1.0f,  1.0f, -1.0f,  -1.0f,  1.0f,  1.0f,  -1.0f, -1.0f,  1.0f,

     1.0f, -1.0f, -1.0f,   1.0f, -1.0f,  1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,   1.0f,  1.0f, -1.0f,   1.0f, -1.0f, -1.0f,

    -1.0f, -1.0f,  1.0f,  -1.0f,  1.0f,  1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,   1.0f, -1.0f,  1.0f,  -1.0f, -1.0f,  1.0f,

    -1.0f,  1.0f, -1.0f,   1.0f,  1.0f, -1.0f,   1.0f,  1.0f,  1.0f,
     1.0f,  1.0f,  1.0f,  -1.0f,  1.0f,  1.0f,  -1.0f,  1.0f, -1.0f,

    -1.0f, -1.0f, -1.0f,  -1.0f, -1.0f,  1.0f,   1.0f, -1.0f, -1.0f,
     1.0f, -1.0f, -1.0f,  -1.0f, -1.0f,  1.0f,   1.0f, -1.0f,  1.0f
};
} // namespace

Skybox::Skybox()
    : m_Program(0)
    , m_Vao(0)
    , m_Vbo(0)
    , m_LocViewRot(-1)
    , m_LocProjection(-1)
    , m_LocWeights(-1)
    , m_LocExposures(-1)
    , m_LocLayerYaw(-1)
    , m_LocWorldSunYaw(-1)
    , m_LocSunDir(-1)
    , m_LocStarRot(-1)
    , m_LocStarVisibility(-1)
    , m_LocTime(-1)
    , m_LocFogColor(-1)
    , m_LocFogEnabled(-1)
{
    for (int i = 0; i < LAYER_COUNT; ++i)
    {
        m_Layers[i].tex            = 0;
        m_Layers[i].exposure_scale = 1.0f;
        m_Layers[i].sun_yaw        = 0.0f;
        m_Layers[i].loaded         = false;
        m_LocTex[i]                = -1;
    }
}

Skybox::~Skybox()
{
    Destroy();
}

bool Skybox::LoadShaders()
{
    GLuint vs = LoadShader_Vertex("../../src/shaders/shader_skybox_vertex.glsl");
    GLuint fs = LoadShader_Fragment("../../src/shaders/shader_skybox_fragment.glsl");
    GLuint prog = CreateGpuProgram(vs, fs);
    if (prog == 0)
        return false;

    if (m_Program != 0)
        glDeleteProgram(m_Program);
    m_Program = prog;
    CacheUniforms();
    return true;
}

void Skybox::CacheUniforms()
{
    m_LocViewRot        = glGetUniformLocation(m_Program, "u_view_rot");
    m_LocProjection     = glGetUniformLocation(m_Program, "u_projection");
    m_LocTex[0]         = glGetUniformLocation(m_Program, "u_tex_day");
    m_LocTex[1]         = glGetUniformLocation(m_Program, "u_tex_sunset");
    m_LocTex[2]         = glGetUniformLocation(m_Program, "u_tex_dusk");
    m_LocTex[3]         = glGetUniformLocation(m_Program, "u_tex_stars");
    m_LocWeights        = glGetUniformLocation(m_Program, "u_weights");
    m_LocExposures      = glGetUniformLocation(m_Program, "u_exposures");
    m_LocLayerYaw       = glGetUniformLocation(m_Program, "u_layer_yaw");
    m_LocWorldSunYaw    = glGetUniformLocation(m_Program, "u_world_sun_yaw");
    m_LocSunDir         = glGetUniformLocation(m_Program, "u_sun_dir");
    m_LocStarRot        = glGetUniformLocation(m_Program, "u_star_rot");
    m_LocStarVisibility = glGetUniformLocation(m_Program, "u_star_visibility");
    m_LocTime           = glGetUniformLocation(m_Program, "u_time");
    m_LocFogColor       = glGetUniformLocation(m_Program, "u_fog_color");
    m_LocFogEnabled     = glGetUniformLocation(m_Program, "u_fog_enabled");
}

bool Skybox::LoadHdrLayer(int index, const char* filepath, float target_median_lum)
{
    stbi_set_flip_vertically_on_load(false);
    int w = 0, h = 0, comp = 0;
    float* data = stbi_loadf(filepath, &w, &h, &comp, 3);
    if (!data || w <= 0 || h <= 0)
    {
        if (data)
            stbi_image_free(data);
        fprintf(stderr, "AVISO Skybox: nao foi possivel carregar '%s'.\n", filepath);
        return false;
    }

    // Analisa luminância mediana e azimute da região mais brilhante no hemisfério superior
    std::vector<float> lums;
    lums.reserve(static_cast<size_t>((w / 4) * (h / 8)));
    double sum_x = 0.0;
    double sum_z = 0.0;

    const int y_start = std::max(0, static_cast<int>(h * 0.04f));
    const int y_end   = std::min(h - 1, static_cast<int>(h * 0.48f));
    for (int y = y_start; y <= y_end; y += 2)
    {
        const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
        const float sin_theta = std::sin(v * kPi);
        for (int x = 0; x < w; x += 4)
        {
            const size_t idx = (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 3u;
            const float r = std::max(0.0f, data[idx + 0]);
            const float g = std::max(0.0f, data[idx + 1]);
            const float b = std::max(0.0f, data[idx + 2]);
            const float lum = 0.2126f * r + 0.7152f * g + 0.0722f * b;
            lums.push_back(lum);

            const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
            const float az = (u - 0.5f) * 2.0f * kPi;
            const double w_az = static_cast<double>(std::min(lum, 12.0f) * sin_theta);
            sum_x += std::cos(az) * w_az;
            sum_z += std::sin(az) * w_az;
        }
    }

    float exposure_scale = 1.0f;
    if (!lums.empty() && target_median_lum > 0.0f)
    {
        std::nth_element(lums.begin(), lums.begin() + lums.size() / 2, lums.end());
        const float p50 = std::max(0.01f, lums[lums.size() / 2]);
        exposure_scale = target_median_lum / p50;
    }

    const float sun_yaw = (sum_x * sum_x + sum_z * sum_z > 1e-8)
        ? static_cast<float>(std::atan2(sum_z, sum_x))
        : 0.0f;

    GLuint tex = 0;
    glGenTextures(1, &tex);
    glActiveTexture(GL_TEXTURE0 + kSkyTexUnitBase + static_cast<GLuint>(index));
    glBindSampler(kSkyTexUnitBase + static_cast<GLuint>(index), 0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F, w, h, 0, GL_RGB, GL_FLOAT, data);
    glGenerateMipmap(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, 0);
    glActiveTexture(GL_TEXTURE0);

    stbi_image_free(data);

    m_Layers[index].tex            = tex;
    m_Layers[index].exposure_scale = exposure_scale;
    m_Layers[index].sun_yaw        = sun_yaw;
    m_Layers[index].loaded         = true;

    printf("Skybox: carregado '%s' (%dx%d, exp=%.3f, yaw=%.2frad)\n",
           filepath, w, h, exposure_scale, sun_yaw);
    return true;
}

bool Skybox::Init(const char* sky_dir)
{
    Destroy();

    if (!LoadShaders())
    {
        fprintf(stderr, "AVISO Skybox: falha ao compilar shaders do skybox.\n");
        return false;
    }

    glGenVertexArrays(1, &m_Vao);
    glGenBuffers(1, &m_Vbo);
    glBindVertexArray(m_Vao);
    glBindBuffer(GL_ARRAY_BUFFER, m_Vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kCubeVertices), kCubeVertices, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 3 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);

    const std::string dir = sky_dir ? std::string(sky_dir) : std::string("../../data/sky/");
    LoadHdrLayer(LAYER_DAY,    (dir + "day_partialy_clouded.hdr").c_str(), 0.45f);
    LoadHdrLayer(LAYER_SUNSET, (dir + "sunset.hdr").c_str(),               0.42f);
    LoadHdrLayer(LAYER_DUSK,   (dir + "dusk.hdr").c_str(),                 0.22f);
    LoadHdrLayer(LAYER_STARS,  (dir + "starmap_nasa.hdr").c_str(),         0.0f);

    return IsReady();
}

void Skybox::Destroy()
{
    for (int i = 0; i < LAYER_COUNT; ++i)
    {
        if (m_Layers[i].tex != 0)
        {
            glDeleteTextures(1, &m_Layers[i].tex);
            m_Layers[i].tex = 0;
        }
        m_Layers[i].loaded = false;
    }
    if (m_Vbo != 0)     { glDeleteBuffers(1, &m_Vbo);         m_Vbo = 0; }
    if (m_Vao != 0)     { glDeleteVertexArrays(1, &m_Vao);    m_Vao = 0; }
    if (m_Program != 0) { glDeleteProgram(m_Program);         m_Program = 0; }
}

bool Skybox::ReloadShaders()
{
    return LoadShaders();
}

bool Skybox::IsReady() const
{
    return m_Program != 0 && m_Vao != 0;
}

void Skybox::Draw(
    const glm::mat4& view,
    const glm::mat4& projection,
    const Lighting&  lighting,
    bool             fog_enabled,
    float            time_sec
) const
{
    if (!IsReady())
        return;

    // Remove translação manualmente sem usar helpers proibidos do GLM
    glm::mat4 view_rot = view;
    view_rot[3] = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);

    // Se a câmera estiver em projeção ortográfica (tecla O), usa perspectiva de fallback para o céu
    glm::mat4 sky_proj = projection;
    if (std::fabs(projection[3][3]) > 0.5f)
    {
        const float aspect = (std::fabs(projection[0][0]) > 1e-5f)
            ? std::fabs(projection[1][1] / projection[0][0])
            : (16.0f / 9.0f);
        sky_proj = Matrix_Perspective(kPi / 3.0f, aspect, -0.1f, -10.0f);
    }

    const glm::vec4 sun_dir = lighting.GetSunDirection();
    const float sun_y = sun_dir.y;
    const float world_sun_yaw = std::atan2(sun_dir.z, sun_dir.x);

    // Pesos contínuos dos 4 regimes ao longo das 24h (noite procedural sempre disponível)
    float w_day    = m_Layers[LAYER_DAY].loaded    ? SmoothStep(0.06f, 0.36f, sun_y) : 0.0f;
    float w_sunset = m_Layers[LAYER_SUNSET].loaded ? (SmoothStep(-0.08f, 0.06f, sun_y) * (1.0f - SmoothStep(0.06f, 0.36f, sun_y))) : 0.0f;
    float w_dusk   = m_Layers[LAYER_DUSK].loaded   ? (SmoothStep(-0.22f, -0.07f, sun_y) * (1.0f - SmoothStep(-0.07f, 0.08f, sun_y))) : 0.0f;
    float w_night  = 1.0f - SmoothStep(-0.22f, -0.04f, sun_y);

    const float w_sum = w_day + w_sunset + w_dusk + w_night;
    if (w_sum > 1e-5f)
    {
        const float inv = 1.0f / w_sum;
        w_day    *= inv;
        w_sunset *= inv;
        w_dusk   *= inv;
        w_night  *= inv;
    }

    const float star_vis = 1.0f - SmoothStep(-0.18f, 0.04f, sun_y);

    // Rotação sideral do céu estrelado na latitude do Campus do Vale (-30.073 deg) usando matrices.h
    const float lat_tilt = -30.073f * (kPi / 180.0f);
    const float sidereal = static_cast<float>(lighting.GetTimeOfDayHours() / 24.0) * 2.0f * kPi;
    const glm::mat4 star_rot4 = Matrix_Rotate_X(lat_tilt) * Matrix_Rotate_Y(sidereal);
    const glm::mat3 star_rot3(star_rot4);

    const glm::vec3 fog_color = lighting.GetSkyColor();

    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_FALSE);
    glDisable(GL_BLEND);

    glUseProgram(m_Program);
    if (m_LocViewRot >= 0)        glUniformMatrix4fv(m_LocViewRot, 1, GL_FALSE, glm::value_ptr(view_rot));
    if (m_LocProjection >= 0)     glUniformMatrix4fv(m_LocProjection, 1, GL_FALSE, glm::value_ptr(sky_proj));
    if (m_LocWeights >= 0)        glUniform4f(m_LocWeights, w_day, w_sunset, w_dusk, w_night);
    if (m_LocExposures >= 0)      glUniform3f(m_LocExposures,
                                            m_Layers[0].exposure_scale,
                                            m_Layers[1].exposure_scale,
                                            m_Layers[2].exposure_scale);
    if (m_LocLayerYaw >= 0)       glUniform3f(m_LocLayerYaw,
                                            m_Layers[0].sun_yaw,
                                            m_Layers[1].sun_yaw,
                                            m_Layers[2].sun_yaw);
    if (m_LocWorldSunYaw >= 0)    glUniform1f(m_LocWorldSunYaw, world_sun_yaw);
    if (m_LocSunDir >= 0)         glUniform3f(m_LocSunDir, sun_dir.x, sun_dir.y, sun_dir.z);
    if (m_LocStarRot >= 0)        glUniformMatrix3fv(m_LocStarRot, 1, GL_FALSE, glm::value_ptr(star_rot3));
    if (m_LocStarVisibility >= 0) glUniform1f(m_LocStarVisibility, star_vis);
    if (m_LocTime >= 0)           glUniform1f(m_LocTime, time_sec);
    if (m_LocFogColor >= 0)       glUniform3fv(m_LocFogColor, 1, glm::value_ptr(fog_color));
    if (m_LocFogEnabled >= 0)     glUniform1i(m_LocFogEnabled, fog_enabled ? 1 : 0);

    for (int i = 0; i < LAYER_COUNT; ++i)
    {
        if (m_Layers[i].loaded && m_LocTex[i] >= 0)
        {
            const GLuint unit = kSkyTexUnitBase + static_cast<GLuint>(i);
            glActiveTexture(GL_TEXTURE0 + unit);
            glBindSampler(unit, 0);
            glBindTexture(GL_TEXTURE_2D, m_Layers[i].tex);
            glUniform1i(m_LocTex[i], static_cast<GLint>(unit));
        }
    }

    glBindVertexArray(m_Vao);
    glDrawArrays(GL_TRIANGLES, 0, 36);
    glBindVertexArray(0);
    glUseProgram(0);
    glActiveTexture(GL_TEXTURE0);

    glDepthMask(GL_TRUE);
    glDepthFunc(GL_LESS);
    glEnable(GL_CULL_FACE);
}
