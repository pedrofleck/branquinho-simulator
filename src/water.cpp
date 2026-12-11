// ============================================================================
// water.cpp - Sistema de renderização de água estilo Star Fox Adventures
//
// Implementa:
//   - Geração procedural de normal map + DuDv + cáusticas Worley + fBm tileáveis
//   - Extração automática da malha 1m x 1m a partir de splatmap_1.png (canal B)
//   - Transformada de distância euclidiana 2D (EDT) para profundidade sintética
//   - FBOs de reflexo planar (50% res) e refração screen-space (100% res)
//   - Cálculo da câmera espelhada usando exclusivamente matrices.h
//   - Até 32 ripples reativos (substitui o de menor energia restante)
// ============================================================================

#include "water.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

#include <glm/gtc/type_ptr.hpp>
#include <stb_image.h>

#include "bus.h"
#include "camera.h"
#include "lighting.h"
#include "matrices.h"
#include "scene.h"

Water g_Water;

namespace
{
// Unidades de textura dedicadas à água (0..8 = terreno/árvores, 14 = FXAA, 15 = material)
const GLuint kUnitNormalMap      = 9;
const GLuint kUnitDetailMap      = 10;
const GLuint kUnitReflectionTex  = 11;
const GLuint kUnitRefractColor   = 12;
const GLuint kUnitRefractDepth   = 13;

struct WaterVertex
{
    glm::vec3 position;
    glm::vec3 normal;
    glm::vec2 uv;
    glm::vec2 water_meta; // x = peso de água [0..1], y = distância até a margem (m)
};

inline float ClampF(float v, float lo, float hi)
{
    return std::max(lo, std::min(hi, v));
}

inline float SmoothstepF(float edge0, float edge1, float x)
{
    float t = ClampF((x - edge0) / std::max(1e-6f, edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float FadeQuintic(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline int PositiveMod(int a, int m)
{
    int r = a % m;
    return (r < 0) ? (r + m) : r;
}

inline unsigned int Hash2D(int x, int y, unsigned int seed)
{
    unsigned int h = static_cast<unsigned int>(x) * 374761393u
                   + static_cast<unsigned int>(y) * 668265263u
                   + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

inline float HashFloat01(int x, int y, unsigned int seed)
{
    return static_cast<float>(Hash2D(x, y, seed) & 0x00FFFFFFu) / 16777215.0f;
}

// Ruído periódico [0, 1] em grade inteira de período `period`
float PeriodicValueNoise(float u, float v, int period, unsigned int seed)
{
    float gx = u * static_cast<float>(period);
    float gy = v * static_cast<float>(period);
    int ix0 = static_cast<int>(std::floor(gx));
    int iy0 = static_cast<int>(std::floor(gy));
    float fx = gx - static_cast<float>(ix0);
    float fy = gy - static_cast<float>(iy0);

    int wx0 = PositiveMod(ix0, period);
    int wy0 = PositiveMod(iy0, period);
    int wx1 = PositiveMod(ix0 + 1, period);
    int wy1 = PositiveMod(iy0 + 1, period);

    float n00 = HashFloat01(wx0, wy0, seed);
    float n10 = HashFloat01(wx1, wy0, seed);
    float n01 = HashFloat01(wx0, wy1, seed);
    float n11 = HashFloat01(wx1, wy1, seed);

    float sx = FadeQuintic(fx);
    float sy = FadeQuintic(fy);
    float nx0 = n00 + sx * (n10 - n00);
    float nx1 = n01 + sx * (n11 - n01);
    return nx0 + sy * (nx1 - nx0);
}

float PeriodicFbm(float u, float v, int base_period, int octaves, unsigned int seed)
{
    float sum = 0.0f;
    float amp = 0.5f;
    float norm_acc = 0.0f;
    int period = base_period;
    for (int o = 0; o < octaves; ++o)
    {
        sum += amp * PeriodicValueNoise(u, v, period, seed + static_cast<unsigned int>(o * 97));
        norm_acc += amp;
        amp *= 0.5f;
        period *= 2;
    }
    return sum / std::max(1e-5f, norm_acc);
}

// Ruído celular Worley periódico para padrão de cáusticas (retorna [0, 1] alto nas bordas das células)
float PeriodicWorleyCaustic(float u, float v, int cells, unsigned int seed)
{
    float gx = u * static_cast<float>(cells);
    float gy = v * static_cast<float>(cells);
    int cx = static_cast<int>(std::floor(gx));
    int cy = static_cast<int>(std::floor(gy));

    float min_d1 = 1e9f;
    for (int dy = -1; dy <= 1; ++dy)
    {
        for (int dx = -1; dx <= 1; ++dx)
        {
            int nx = cx + dx;
            int ny = cy + dy;
            int wx = PositiveMod(nx, cells);
            int wy = PositiveMod(ny, cells);

            float jx = 0.15f + 0.70f * HashFloat01(wx, wy, seed);
            float jy = 0.15f + 0.70f * HashFloat01(wx, wy, seed + 7919u);
            float px = static_cast<float>(nx) + jx;
            float py = static_cast<float>(ny) + jy;

            float ddx = px - gx;
            float ddy = py - gy;
            float d = std::sqrt(ddx * ddx + ddy * ddy);
            if (d < min_d1)
                min_d1 = d;
        }
    }

    // F1 próximo das bordas entre células cria a malha luminosa das cáusticas
    float ridge = ClampF(min_d1 * 1.25f, 0.0f, 1.0f);
    return std::pow(ridge, 1.75f);
}

// Transformada de distância euclidiana 1D (Felzenszwalb & Huttenlocher)
void Edt1D(const std::vector<float>& f, std::vector<float>& d,
           std::vector<int>& v, std::vector<float>& z)
{
    const int n = static_cast<int>(f.size());
    int k = 0;
    v[0] = 0;
    z[0] = -1e18f;
    z[1] =  1e18f;

    for (int q = 1; q < n; ++q)
    {
        float s = 0.0f;
        while (true)
        {
            int r = v[k];
            s = ((f[q] + static_cast<float>(q) * static_cast<float>(q))
               - (f[r] + static_cast<float>(r) * static_cast<float>(r)))
              / static_cast<float>(2 * q - 2 * r);
            if (s <= z[k])
                --k;
            else
                break;
        }
        ++k;
        v[k] = q;
        z[k] = s;
        z[k + 1] = 1e18f;
    }

    k = 0;
    for (int q = 0; q < n; ++q)
    {
        while (z[k + 1] < static_cast<float>(q))
            ++k;
        int r = v[k];
        float diff = static_cast<float>(q - r);
        d[q] = diff * diff + f[r];
    }
}

void ComputeShoreDistance2D(const std::vector<float>& water_mask, int width, int height,
                            float threshold, std::vector<float>& out_dist)
{
    const size_t N = static_cast<size_t>(width) * static_cast<size_t>(height);
    const float kInf = 1e12f;
    std::vector<float> grid(N, kInf);
    for (size_t i = 0; i < N; ++i)
    {
        if (water_mask[i] < threshold)
            grid[i] = 0.0f;
    }

    // Passada nas colunas
    std::vector<float> f_col(height);
    std::vector<float> d_col(height);
    std::vector<int>   v_col(height);
    std::vector<float> z_col(height + 1);
    for (int x = 0; x < width; ++x)
    {
        for (int y = 0; y < height; ++y)
            f_col[y] = grid[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)];
        Edt1D(f_col, d_col, v_col, z_col);
        for (int y = 0; y < height; ++y)
            grid[static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x)] = d_col[y];
    }

    // Passada nas linhas
    std::vector<float> f_row(width);
    std::vector<float> d_row(width);
    std::vector<int>   v_row(width);
    std::vector<float> z_row(width + 1);
    out_dist.resize(N);
    for (int y = 0; y < height; ++y)
    {
        const size_t row_off = static_cast<size_t>(y) * static_cast<size_t>(width);
        for (int x = 0; x < width; ++x)
            f_row[x] = grid[row_off + static_cast<size_t>(x)];
        Edt1D(f_row, d_row, v_row, z_row);
        for (int x = 0; x < width; ++x)
            out_dist[row_off + static_cast<size_t>(x)] = std::sqrt(std::max(0.0f, d_row[x]));
    }
}
} // namespace

Water::Water()
    : m_Initialized(false)
    , m_HasWaterMesh(false)
    , m_Width(0)
    , m_Height(0)
    , m_ReflWidth(0)
    , m_ReflHeight(0)
    , m_Time(0.0f)
    , m_WaterPlaneY(44.17f)
    , m_WaterCenterXZ(0.0f)
    , m_WaterMaxDistSq(0.0f)
    , m_GridW(1930)
    , m_GridH(1703)
    , m_WorldW(1930.0f)
    , m_WorldH(1703.0f)
    , m_ProgramID(0)
    , m_ModelUniform(-1)
    , m_ViewUniform(-1)
    , m_ProjectionUniform(-1)
    , m_NormalMapUniform(-1)
    , m_DetailMapUniform(-1)
    , m_ReflectionTexUniform(-1)
    , m_RefractionColorUniform(-1)
    , m_RefractionDepthUniform(-1)
    , m_TimeUniform(-1)
    , m_CameraPosUniform(-1)
    , m_WaterPlaneYUniform(-1)
    , m_HasPlanarReflUniform(-1)
    , m_HasRefractionUniform(-1)
    , m_NearPlaneUniform(-1)
    , m_FarPlaneUniform(-1)
    , m_IsPerspectiveUniform(-1)
    , m_ShallowColorUniform(-1)
    , m_DeepColorUniform(-1)
    , m_ExtinctionUniform(-1)
    , m_FakeDepthSlopeUniform(-1)
    , m_FakeDepthMaxUniform(-1)
    , m_SoftEdgeDepthUniform(-1)
    , m_NormalStrengthUniform(-1)
    , m_RefractDistortUniform(-1)
    , m_ReflectDistortUniform(-1)
    , m_FlowTiling1Uniform(-1)
    , m_FlowTiling2Uniform(-1)
    , m_FlowSpeed1Uniform(-1)
    , m_FlowSpeed2Uniform(-1)
    , m_FresnelF0Uniform(-1)
    , m_FresnelPowerUniform(-1)
    , m_FresnelStrengthUniform(-1)
    , m_ReflectionDarkenUniform(-1)
    , m_SpecShininessUniform(-1)
    , m_SpecIntensityUniform(-1)
    , m_CausticIntensityUniform(-1)
    , m_CausticScaleUniform(-1)
    , m_CausticSpeedUniform(-1)
    , m_CausticFalloffUniform(-1)
    , m_FoamDepthUniform(-1)
    , m_FoamIntensityUniform(-1)
    , m_FoamScaleUniform(-1)
    , m_FoamColorUniform(-1)
    , m_WaveAmplitudeUniform(-1)
    , m_WaveFrequencyUniform(-1)
    , m_WaveSpeedUniform(-1)
    , m_RipplesUniform(-1)
    , m_WakePointsUniform(-1)
    , m_Vao(0)
    , m_Vbo(0)
    , m_Ebo(0)
    , m_IndexCount(0)
    , m_NormalMapTex(0)
    , m_DetailMapTex(0)
    , m_ReflectionFbo(0)
    , m_ReflectionColorTex(0)
    , m_ReflectionDepthRbo(0)
    , m_RefractionFbo(0)
    , m_RefractionColorTex(0)
    , m_RefractionDepthTex(0)
    , m_LastReflRenderTime(-1.0)
    , m_HasValidReflection(false)
{
    for (int i = 0; i < kMaxRipples; ++i)
        m_Ripples[i] = glm::vec4(0.0f, 0.0f, -100.0f, 0.0f);
    for (int i = 0; i < kMaxWakePoints; ++i)
        m_WakePoints[i] = glm::vec4(0.0f, 0.0f, -100.0f, 0.0f);
}

void Water::Init(int fb_width, int fb_height)
{
    m_Width  = std::max(1, fb_width);
    m_Height = std::max(1, fb_height);

    ReloadShaders();
    GenerateProceduralTextures();
    m_HasWaterMesh = BuildWaterMesh("../../data/terrain/splatmap_1.png");

    m_Initialized = true;
    RebuildFramebuffers();

    printf("Sistema de Agua: %s (plano medio Y=%.2fm, %d indices)\n",
           m_HasWaterMesh ? "ATIVO" : "INATIVO (sem pixels de agua)",
           m_WaterPlaneY,
           static_cast<int>(m_IndexCount));
    fflush(stdout);
}

void Water::ReloadShaders()
{
    GLuint vs = LoadShader_Vertex("../../src/shaders/shader_water_vertex.glsl");
    GLuint fs = LoadShader_Fragment("../../src/shaders/shader_water_fragment.glsl");

    if (m_ProgramID != 0)
        glDeleteProgram(m_ProgramID);

    m_ProgramID = CreateGpuProgram(vs, fs);

    m_ModelUniform            = glGetUniformLocation(m_ProgramID, "model");
    m_ViewUniform             = glGetUniformLocation(m_ProgramID, "view");
    m_ProjectionUniform       = glGetUniformLocation(m_ProgramID, "projection");
    m_NormalMapUniform        = glGetUniformLocation(m_ProgramID, "u_WaterNormalMap");
    m_DetailMapUniform        = glGetUniformLocation(m_ProgramID, "u_WaterDetailMap");
    m_ReflectionTexUniform    = glGetUniformLocation(m_ProgramID, "u_ReflectionTex");
    m_RefractionColorUniform  = glGetUniformLocation(m_ProgramID, "u_RefractionColorTex");
    m_RefractionDepthUniform  = glGetUniformLocation(m_ProgramID, "u_RefractionDepthTex");
    m_TimeUniform             = glGetUniformLocation(m_ProgramID, "u_Time");
    m_CameraPosUniform        = glGetUniformLocation(m_ProgramID, "u_CameraPos");
    m_WaterPlaneYUniform      = glGetUniformLocation(m_ProgramID, "u_WaterPlaneY");
    m_HasPlanarReflUniform    = glGetUniformLocation(m_ProgramID, "u_HasPlanarReflection");
    m_HasRefractionUniform    = glGetUniformLocation(m_ProgramID, "u_HasRefraction");
    m_NearPlaneUniform        = glGetUniformLocation(m_ProgramID, "u_NearPlane");
    m_FarPlaneUniform         = glGetUniformLocation(m_ProgramID, "u_FarPlane");
    m_IsPerspectiveUniform    = glGetUniformLocation(m_ProgramID, "u_IsPerspective");
    m_ShallowColorUniform     = glGetUniformLocation(m_ProgramID, "u_ShallowColor");
    m_DeepColorUniform        = glGetUniformLocation(m_ProgramID, "u_DeepColor");
    m_ExtinctionUniform       = glGetUniformLocation(m_ProgramID, "u_Extinction");
    m_FakeDepthSlopeUniform   = glGetUniformLocation(m_ProgramID, "u_FakeDepthSlope");
    m_FakeDepthMaxUniform     = glGetUniformLocation(m_ProgramID, "u_FakeDepthMax");
    m_SoftEdgeDepthUniform    = glGetUniformLocation(m_ProgramID, "u_SoftEdgeDepth");
    m_NormalStrengthUniform   = glGetUniformLocation(m_ProgramID, "u_NormalStrength");
    m_RefractDistortUniform   = glGetUniformLocation(m_ProgramID, "u_RefractionDistortion");
    m_ReflectDistortUniform   = glGetUniformLocation(m_ProgramID, "u_ReflectionDistortion");
    m_FlowTiling1Uniform      = glGetUniformLocation(m_ProgramID, "u_FlowTiling1");
    m_FlowTiling2Uniform      = glGetUniformLocation(m_ProgramID, "u_FlowTiling2");
    m_FlowSpeed1Uniform       = glGetUniformLocation(m_ProgramID, "u_FlowSpeed1");
    m_FlowSpeed2Uniform       = glGetUniformLocation(m_ProgramID, "u_FlowSpeed2");
    m_FresnelF0Uniform        = glGetUniformLocation(m_ProgramID, "u_FresnelF0");
    m_FresnelPowerUniform     = glGetUniformLocation(m_ProgramID, "u_FresnelPower");
    m_FresnelStrengthUniform  = glGetUniformLocation(m_ProgramID, "u_FresnelStrength");
    m_ReflectionDarkenUniform = glGetUniformLocation(m_ProgramID, "u_ReflectionDarken");
    m_SpecShininessUniform    = glGetUniformLocation(m_ProgramID, "u_SpecularShininess");
    m_SpecIntensityUniform    = glGetUniformLocation(m_ProgramID, "u_SpecularIntensity");
    m_CausticIntensityUniform = glGetUniformLocation(m_ProgramID, "u_CausticIntensity");
    m_CausticScaleUniform     = glGetUniformLocation(m_ProgramID, "u_CausticScale");
    m_CausticSpeedUniform     = glGetUniformLocation(m_ProgramID, "u_CausticSpeed");
    m_CausticFalloffUniform   = glGetUniformLocation(m_ProgramID, "u_CausticDepthFalloff");
    m_FoamDepthUniform        = glGetUniformLocation(m_ProgramID, "u_FoamDepth");
    m_FoamIntensityUniform    = glGetUniformLocation(m_ProgramID, "u_FoamIntensity");
    m_FoamScaleUniform        = glGetUniformLocation(m_ProgramID, "u_FoamScale");
    m_FoamColorUniform        = glGetUniformLocation(m_ProgramID, "u_FoamColor");
    m_WaveAmplitudeUniform    = glGetUniformLocation(m_ProgramID, "u_WaveAmplitude");
    m_WaveFrequencyUniform    = glGetUniformLocation(m_ProgramID, "u_WaveFrequency");
    m_WaveSpeedUniform        = glGetUniformLocation(m_ProgramID, "u_WaveSpeed");
    m_RipplesUniform          = glGetUniformLocation(m_ProgramID, "u_Ripples[0]");
    m_WakePointsUniform       = glGetUniformLocation(m_ProgramID, "u_WakePoints[0]");
}

void Water::Resize(int fb_width, int fb_height)
{
    if (fb_width <= 0 || fb_height <= 0)
        return;

    m_Width  = fb_width;
    m_Height = fb_height;

    if (m_Initialized)
        RebuildFramebuffers();
}

void Water::Update(double deltaT)
{
    float dt = std::max(0.0f, std::min(0.1f, static_cast<float>(deltaT)));
    m_Time += dt;
}

// Parâmetros dos ripples compartilhados com shader_water_vertex.glsl
static const float kRippleLifetime   = 4.5f;  // idade máxima (s) antes do ripple sumir
static const float kRippleSpeed      = 4.8f;  // velocidade de expansão do anel (m/s)
static const float kRippleBandFalloff = 0.85f; // largura da frente de onda
static const float kRippleAgeDecay   = 1.15f; // amortecimento temporal
static const float kRippleWaveNumber = 3.8f;  // número de onda (rad/m)
static const float kRippleAmplitude  = 0.035f; // amplitude vertical por unidade de força (m)

void Water::AddRipple(float world_x, float world_z, float strength)
{
    if (!m_Initialized || strength <= 0.0f)
        return;

    // Escolhe o slot livre/expirado ou, se todos estiverem ativos, o de menor energia restante
    int   best_slot   = 0;
    float best_energy = std::numeric_limits<float>::max();
    for (int i = 0; i < kMaxRipples; ++i)
    {
        const float age = m_Time - m_Ripples[i].z;
        float energy = 0.0f;
        if (m_Ripples[i].w > 0.001f && age >= 0.0f && age <= kRippleLifetime)
            energy = m_Ripples[i].w * std::exp(-age * kRippleAgeDecay);
        if (energy < best_energy)
        {
            best_energy = energy;
            best_slot   = i;
            if (energy <= 0.0f)
                break;
        }
    }

    m_Ripples[best_slot] = glm::vec4(world_x, world_z, m_Time, ClampF(strength, 0.05f, 2.5f));
}

static const float kWakeLifetime = 2.6f; // igual ao limite de idade em shader_water_fragment.glsl

void Water::AddWakePoint(float world_x, float world_z, float strength)
{
    if (!m_Initialized || strength <= 0.0f)
        return;

    int   best_slot = 0;
    float best_age  = -1.0f;
    for (int i = 0; i < kMaxWakePoints; ++i)
    {
        const float age = (m_WakePoints[i].w > 0.001f) ? (m_Time - m_WakePoints[i].z) : 1.0e9f;
        if (age > best_age)
        {
            best_age  = age;
            best_slot = i;
            if (age > kWakeLifetime)
                break;
        }
    }
    m_WakePoints[best_slot] = glm::vec4(world_x, world_z, m_Time, ClampF(strength, 0.0f, 1.0f));
}

float Water::VertexSurfaceY(int gx, int gz) const
{
    gx = std::max(0, std::min(m_GridW - 1, gx));
    gz = std::max(0, std::min(m_GridH - 1, gz));
    const size_t idx = static_cast<size_t>(gz) * static_cast<size_t>(m_GridW) + static_cast<size_t>(gx);
    const float  wm  = m_WaterMaskGrid[idx];
    const float  sd  = m_ShoreDistGrid[idx];
    const float  wx  = static_cast<float>(gx) - 0.5f * m_WorldW;
    const float  wz  = static_cast<float>(gz) - 0.5f * m_WorldH;

    // Elevação base do vértice (idêntica a surface_y() em BuildWaterMesh)
    float y = GetTerrainHeight(wx, wz)
            + 0.035f + 0.165f * ClampF(sd / 3.0f, 0.0f, 1.0f) * ClampF(wm * 2.0f, 0.0f, 1.0f);

    // Ondas suaves + ripples (idêntico a shader_water_vertex.glsl)
    const float shore_damp = SmoothstepF(0.15f, 2.8f, sd) * SmoothstepF(0.05f, 0.45f, wm);
    if (shore_damp <= 0.0f)
        return y;

    const float t = m_Time * config.wave_speed;
    const float f = config.wave_frequency;
    const float w1 = std::sin(( 0.82f * wx + 0.57f * wz) * f          + t * 1.15f);
    const float w2 = std::sin((-0.48f * wx + 0.88f * wz) * (f * 1.37f) - t * 0.92f);
    const float w3 = std::sin(( 0.31f * wx - 0.95f * wz) * (f * 2.05f) + t * 1.48f);
    float disp = (w1 * 0.50f + w2 * 0.32f + w3 * 0.18f) * config.wave_amplitude;

    for (int i = 0; i < kMaxRipples; ++i)
    {
        const float strength = m_Ripples[i].w;
        if (strength <= 0.001f)
            continue;
        const float age = m_Time - m_Ripples[i].z;
        if (age < 0.0f || age > kRippleLifetime)
            continue;
        const float dx = wx - m_Ripples[i].x;
        const float dz = wz - m_Ripples[i].y;
        const float d  = std::sqrt(dx * dx + dz * dz);
        const float radius = age * kRippleSpeed;
        const float band   = std::exp(-std::fabs(d - radius) * kRippleBandFalloff) * std::exp(-age * kRippleAgeDecay);
        disp += std::sin((d - radius) * kRippleWaveNumber) * band * strength * kRippleAmplitude;
    }

    return y + disp * shore_damp;
}

bool Water::SampleSurfaceHeight(float world_x, float world_z, float& out_y) const
{
    if (!IsReady() || m_ShoreDistGrid.size() != m_WaterMaskGrid.size() || m_WaterMaskGrid.empty())
        return false;

    const float fx = world_x + 0.5f * m_WorldW;
    const float fz = world_z + 0.5f * m_WorldH;
    if (fx < 0.0f || fx >= static_cast<float>(m_GridW - 1) ||
        fz < 0.0f || fz >= static_cast<float>(m_GridH - 1))
        return false;

    const int   x0 = static_cast<int>(std::floor(fx));
    const int   z0 = static_cast<int>(std::floor(fz));
    const float tx = fx - static_cast<float>(x0);
    const float tz = fz - static_cast<float>(z0);

    // Mesmo critério de BuildWaterMesh para a célula existir na malha
    const size_t i00 = static_cast<size_t>(z0) * static_cast<size_t>(m_GridW) + static_cast<size_t>(x0);
    const size_t i01 = i00 + static_cast<size_t>(m_GridW);
    const float  max_w = std::max(std::max(m_WaterMaskGrid[i00], m_WaterMaskGrid[i00 + 1]),
                                  std::max(m_WaterMaskGrid[i01], m_WaterMaskGrid[i01 + 1]));
    if (max_w <= 0.015f)
        return false;

    const float h00 = VertexSurfaceY(x0,     z0);
    const float h10 = VertexSurfaceY(x0 + 1, z0);
    const float h01 = VertexSurfaceY(x0,     z0 + 1);
    const float h11 = VertexSurfaceY(x0 + 1, z0 + 1);

    // Triângulos da malha: (v00, v01, v11) quando tz >= tx e (v00, v11, v10) caso contrário
    if (tz >= tx)
        out_y = h00 + tz * (h01 - h00) + tx * (h11 - h01);
    else
        out_y = h00 + tx * (h10 - h00) + tz * (h11 - h10);
    return true;
}

bool Water::IsPointInWater(float world_x, float world_z) const
{
    if (m_WaterMaskGrid.empty() || m_GridW < 2 || m_GridH < 2)
        return false;

    float fx = world_x + 0.5f * m_WorldW;
    float fz = world_z + 0.5f * m_WorldH;
    if (fx < 0.0f || fx >= static_cast<float>(m_GridW - 1) ||
        fz < 0.0f || fz >= static_cast<float>(m_GridH - 1))
    {
        return false;
    }

    int x0 = static_cast<int>(std::floor(fx));
    int z0 = static_cast<int>(std::floor(fz));
    float tx = fx - static_cast<float>(x0);
    float tz = fz - static_cast<float>(z0);

    size_t i00 = static_cast<size_t>(z0) * static_cast<size_t>(m_GridW) + static_cast<size_t>(x0);
    size_t i10 = i00 + 1;
    size_t i01 = i00 + static_cast<size_t>(m_GridW);
    size_t i11 = i01 + 1;

    float w0 = m_WaterMaskGrid[i00] * (1.0f - tx) + m_WaterMaskGrid[i10] * tx;
    float w1 = m_WaterMaskGrid[i01] * (1.0f - tx) + m_WaterMaskGrid[i11] * tx;
    float w  = w0 * (1.0f - tz) + w1 * tz;
    return w >= 0.30f;
}

void Water::SetQuality(int quality)
{
    if (quality < 0) quality = 0;
    if (quality > 2) quality = 2;

    if (quality == 2) // Alta: reflexo 50% a 60 FPS + refração completa
    {
        config.reflection_scale   = 0.50f;
        config.reflection_max_fps = 0.0f;
        config.enable_refraction  = true;
    }
    else if (quality == 1) // Média: reflexo 33% a 30 FPS + refração completa
    {
        config.reflection_scale   = 0.33f;
        config.reflection_max_fps = 30.0f;
        config.enable_refraction  = true;
    }
    else // Baixa: sem CaptureSceneRefraction (profundidade sintética), reflexo 33% a 30 FPS
    {
        config.reflection_scale   = 0.33f;
        config.reflection_max_fps = 30.0f;
        config.enable_refraction  = false;
    }

    if (m_Initialized && m_Width > 0 && m_Height > 0)
    {
        const float rscale = ClampF(config.reflection_scale, 0.25f, 1.0f);
        const int new_rw = std::max(1, static_cast<int>(static_cast<float>(m_Width)  * rscale));
        const int new_rh = std::max(1, static_cast<int>(static_cast<float>(m_Height) * rscale));
        if (new_rw != m_ReflWidth || new_rh != m_ReflHeight)
            RebuildFramebuffers();
    }
}

bool Water::ShouldRenderPlanarReflection(const glm::vec3& cam_pos, double cur_time) const
{
    if (!IsReady() || !config.enable_planar_reflection || m_ReflectionFbo == 0)
        return false;

    // Só evita a passada extra quando a câmera está muito distante do lago (> 850m além da borda)
    float dx = cam_pos.x - m_WaterCenterXZ.x;
    float dz = cam_pos.z - m_WaterCenterXZ.z;
    float max_r = std::sqrt(m_WaterMaxDistSq) + 850.0f;
    if ((dx * dx + dz * dz) > (max_r * max_r))
        return false;

    if (cur_time >= 0.0 && config.reflection_max_fps > 0.0f && m_HasValidReflection)
    {
        const double min_interval = 1.0 / static_cast<double>(config.reflection_max_fps);
        if ((cur_time - m_LastReflRenderTime) < min_interval)
            return false;
    }
    return true;
}

glm::mat4 Water::ComputeReflectionViewMatrix(const Camera& camera, const Bus& bus) const
{
    glm::vec4 cam_pos, cam_dir, cam_up;
    camera.GetCameraBasis(bus, cam_pos, cam_dir, cam_up);

    glm::vec4 refl_pos(cam_pos.x, 2.0f * m_WaterPlaneY - cam_pos.y, cam_pos.z, 1.0f);
    glm::vec4 refl_dir(cam_dir.x, -cam_dir.y, cam_dir.z, 0.0f);
    glm::vec4 refl_up(-cam_up.x, cam_up.y, -cam_up.z, 0.0f);

    return Matrix_Camera_View(refl_pos, refl_dir, refl_up);
}

void Water::BeginReflectionPass(double cur_time) const
{
    if (m_ReflectionFbo == 0)
        return;

    if (cur_time >= 0.0)
        m_LastReflRenderTime = cur_time;
    m_HasValidReflection = true;

    glDisable(GL_MULTISAMPLE);
    glBindFramebuffer(GL_FRAMEBUFFER, m_ReflectionFbo);
    glViewport(0, 0, m_ReflWidth, m_ReflHeight);
}

void Water::EndReflectionPass() const
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Water::CaptureSceneRefraction(GLuint src_fbo, int fb_width, int fb_height) const
{
    if (m_RefractionFbo == 0 || fb_width <= 0 || fb_height <= 0)
        return;

    const int copy_w = std::min(fb_width, m_Width);
    const int copy_h = std::min(fb_height, m_Height);

    // Se a fonte for o framebuffer padrão (AA = OFF), inicializa depth = 1.0 como fallback defensivo
    if (src_fbo == 0)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, m_RefractionFbo);
        glClearDepth(1.0);
        glClear(GL_DEPTH_BUFFER_BIT);
    }

    glBindFramebuffer(GL_READ_FRAMEBUFFER, src_fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_RefractionFbo);

    glBlitFramebuffer(0, 0, copy_w, copy_h, 0, 0, copy_w, copy_h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    glBlitFramebuffer(0, 0, copy_w, copy_h, 0, 0, copy_w, copy_h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);

    // Drena erro eventual caso o framebuffer padrão (AA=OFF) tenha formato de depth incompatível
    while (glGetError() != GL_NO_ERROR) {}

    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
}

void Water::Draw(
    const glm::mat4& view,
    const glm::mat4& projection,
    const glm::vec3& camera_pos,
    const Lighting&  lighting,
    bool             fog_enabled,
    const glm::vec3& focus_pos,
    bool             is_perspective,
    float            near_plane,
    float            far_plane
) const
{
    if (!IsReady())
        return;

    glUseProgram(m_ProgramID);

    glm::mat4 model = Matrix_Identity();
    glUniformMatrix4fv(m_ModelUniform,      1, GL_FALSE, glm::value_ptr(model));
    glUniformMatrix4fv(m_ViewUniform,       1, GL_FALSE, glm::value_ptr(view));
    glUniformMatrix4fv(m_ProjectionUniform, 1, GL_FALSE, glm::value_ptr(projection));

    lighting.ApplyUniforms(m_ProgramID, fog_enabled, focus_pos);

    glUniform1f(m_TimeUniform,          m_Time);
    glUniform3fv(m_CameraPosUniform,    1, glm::value_ptr(camera_pos));
    glUniform1f(m_WaterPlaneYUniform,   m_WaterPlaneY);
    glUniform1i(m_HasPlanarReflUniform, (config.enable_planar_reflection && m_HasValidReflection && m_ReflectionColorTex != 0) ? 1 : 0);
    if (m_HasRefractionUniform >= 0)
        glUniform1i(m_HasRefractionUniform, (config.enable_refraction && m_RefractionColorTex != 0 && m_RefractionDepthTex != 0) ? 1 : 0);
    glUniform1f(m_NearPlaneUniform,     std::fabs(near_plane));
    glUniform1f(m_FarPlaneUniform,      std::fabs(far_plane));
    glUniform1i(m_IsPerspectiveUniform, is_perspective ? 1 : 0);

    glUniform3fv(m_ShallowColorUniform,     1, glm::value_ptr(config.shallow_color));
    glUniform3fv(m_DeepColorUniform,        1, glm::value_ptr(config.deep_color));
    glUniform3fv(m_ExtinctionUniform,       1, glm::value_ptr(config.extinction));
    glUniform1f(m_FakeDepthSlopeUniform,    config.fake_depth_slope);
    glUniform1f(m_FakeDepthMaxUniform,      config.fake_depth_max);
    glUniform1f(m_SoftEdgeDepthUniform,     config.soft_edge_depth);

    glUniform1f(m_NormalStrengthUniform,    config.normal_strength);
    glUniform1f(m_RefractDistortUniform,    config.refraction_distortion);
    glUniform1f(m_ReflectDistortUniform,    config.reflection_distortion);
    glUniform1f(m_FlowTiling1Uniform,       config.flow_tiling_1);
    glUniform1f(m_FlowTiling2Uniform,       config.flow_tiling_2);
    glUniform2fv(m_FlowSpeed1Uniform,       1, glm::value_ptr(config.flow_speed_1));
    glUniform2fv(m_FlowSpeed2Uniform,       1, glm::value_ptr(config.flow_speed_2));

    glUniform1f(m_FresnelF0Uniform,         config.fresnel_f0);
    glUniform1f(m_FresnelPowerUniform,      config.fresnel_power);
    glUniform1f(m_FresnelStrengthUniform,   config.fresnel_strength);
    glUniform1f(m_ReflectionDarkenUniform,  config.reflection_darken);
    glUniform1f(m_SpecShininessUniform,     config.specular_shininess);
    glUniform1f(m_SpecIntensityUniform,     config.specular_intensity);

    glUniform1f(m_CausticIntensityUniform,  config.caustic_intensity);
    glUniform1f(m_CausticScaleUniform,      config.caustic_scale);
    glUniform1f(m_CausticSpeedUniform,      config.caustic_speed);
    glUniform1f(m_CausticFalloffUniform,    config.caustic_depth_falloff);

    glUniform1f(m_FoamDepthUniform,         config.foam_depth);
    glUniform1f(m_FoamIntensityUniform,     config.foam_intensity);
    glUniform1f(m_FoamScaleUniform,         config.foam_scale);
    glUniform3fv(m_FoamColorUniform,        1, glm::value_ptr(config.foam_color));

    glUniform1f(m_WaveAmplitudeUniform,     config.wave_amplitude);
    glUniform1f(m_WaveFrequencyUniform,     config.wave_frequency);
    glUniform1f(m_WaveSpeedUniform,         config.wave_speed);

    glUniform4fv(m_RipplesUniform, kMaxRipples, glm::value_ptr(m_Ripples[0]));
    glUniform4fv(m_WakePointsUniform, kMaxWakePoints, glm::value_ptr(m_WakePoints[0]));

    // Liga texturas nas unidades dedicadas 9..13
    glActiveTexture(GL_TEXTURE0 + kUnitNormalMap);
    glBindSampler(kUnitNormalMap, 0);
    glBindTexture(GL_TEXTURE_2D, m_NormalMapTex);
    glUniform1i(m_NormalMapUniform, static_cast<GLint>(kUnitNormalMap));

    glActiveTexture(GL_TEXTURE0 + kUnitDetailMap);
    glBindSampler(kUnitDetailMap, 0);
    glBindTexture(GL_TEXTURE_2D, m_DetailMapTex);
    glUniform1i(m_DetailMapUniform, static_cast<GLint>(kUnitDetailMap));

    glActiveTexture(GL_TEXTURE0 + kUnitReflectionTex);
    glBindSampler(kUnitReflectionTex, 0);
    glBindTexture(GL_TEXTURE_2D, m_ReflectionColorTex);
    glUniform1i(m_ReflectionTexUniform, static_cast<GLint>(kUnitReflectionTex));

    glActiveTexture(GL_TEXTURE0 + kUnitRefractColor);
    glBindSampler(kUnitRefractColor, 0);
    glBindTexture(GL_TEXTURE_2D, m_RefractionColorTex);
    glUniform1i(m_RefractionColorUniform, static_cast<GLint>(kUnitRefractColor));

    glActiveTexture(GL_TEXTURE0 + kUnitRefractDepth);
    glBindSampler(kUnitRefractDepth, 0);
    glBindTexture(GL_TEXTURE_2D, m_RefractionDepthTex);
    glUniform1i(m_RefractionDepthUniform, static_cast<GLint>(kUnitRefractDepth));

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-2.0f, -4.0f);

    glBindVertexArray(m_Vao);
    glDrawElements(GL_TRIANGLES, m_IndexCount, GL_UNSIGNED_INT, 0);
    glBindVertexArray(0);

    glDisable(GL_POLYGON_OFFSET_FILL);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glUseProgram(0);
}

void Water::GenerateProceduralTextures()
{
    const int kSize = 512;
    const size_t kPixels = static_cast<size_t>(kSize) * static_cast<size_t>(kSize);

    // 1. Campo de altura periódico para Normal Map tileável
    std::vector<float> height_field(kPixels, 0.0f);
    for (int y = 0; y < kSize; ++y)
    {
        float v = static_cast<float>(y) / static_cast<float>(kSize);
        for (int x = 0; x < kSize; ++x)
        {
            float u = static_cast<float>(x) / static_cast<float>(kSize);
            float h1 = PeriodicFbm(u, v, 6, 4, 1337u);
            float h2 = PeriodicFbm(u + 0.37f, v + 0.61f, 10, 3, 7331u);
            float ripple = 0.08f * std::sin((u * 6.0f + v * 4.0f) * 6.2831853f)
                         + 0.05f * std::cos((u * 8.0f - v * 10.0f) * 6.2831853f);
            height_field[static_cast<size_t>(y) * kSize + x] = h1 * 0.62f + h2 * 0.38f + ripple;
        }
    }

    std::vector<unsigned char> normal_rgba(kPixels * 4);
    const float kNormalScale = 4.2f;
    for (int y = 0; y < kSize; ++y)
    {
        int yU = (y - 1 + kSize) % kSize;
        int yD = (y + 1) % kSize;
        for (int x = 0; x < kSize; ++x)
        {
            int xL = (x - 1 + kSize) % kSize;
            int xR = (x + 1) % kSize;

            float hL = height_field[static_cast<size_t>(y)  * kSize + xL];
            float hR = height_field[static_cast<size_t>(y)  * kSize + xR];
            float hU = height_field[static_cast<size_t>(yU) * kSize + x];
            float hD = height_field[static_cast<size_t>(yD) * kSize + x];

            float dx = (hL - hR) * kNormalScale;
            float dy = (hU - hD) * kNormalScale;
            float dz = 1.0f;
            float inv_len = 1.0f / std::sqrt(dx * dx + dy * dy + dz * dz);

            size_t out_idx = (static_cast<size_t>(y) * kSize + x) * 4;
            normal_rgba[out_idx + 0] = static_cast<unsigned char>(ClampF((dx * inv_len * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal_rgba[out_idx + 1] = static_cast<unsigned char>(ClampF((dy * inv_len * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal_rgba[out_idx + 2] = static_cast<unsigned char>(ClampF((dz * inv_len * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            normal_rgba[out_idx + 3] = static_cast<unsigned char>(ClampF(height_field[static_cast<size_t>(y) * kSize + x] * 255.0f, 0.0f, 255.0f));
        }
    }

    if (m_NormalMapTex != 0)
        glDeleteTextures(1, &m_NormalMapTex);
    glGenTextures(1, &m_NormalMapTex);
    glActiveTexture(GL_TEXTURE0 + kUnitNormalMap);
    glBindSampler(kUnitNormalMap, 0);
    glBindTexture(GL_TEXTURE_2D, m_NormalMapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, normal_rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);

    // 2. Textura de detalhe combinada: RG = DuDv, B = Cáusticas Worley, A = Ruído fBm orgânico
    std::vector<unsigned char> detail_rgba(kPixels * 4);
    for (int y = 0; y < kSize; ++y)
    {
        float v = static_cast<float>(y) / static_cast<float>(kSize);
        int yU = (y - 2 + kSize) % kSize;
        int yD = (y + 2) % kSize;
        for (int x = 0; x < kSize; ++x)
        {
            float u = static_cast<float>(x) / static_cast<float>(kSize);
            int xL = (x - 2 + kSize) % kSize;
            int xR = (x + 2) % kSize;

            float dudv_x = (height_field[static_cast<size_t>(y)  * kSize + xL]
                          - height_field[static_cast<size_t>(y)  * kSize + xR]) * 3.0f;
            float dudv_y = (height_field[static_cast<size_t>(yU) * kSize + x]
                          - height_field[static_cast<size_t>(yD) * kSize + x]) * 3.0f;

            float c1 = PeriodicWorleyCaustic(u, v, 8,  4001u);
            float c2 = PeriodicWorleyCaustic(u + 0.25f, v + 0.45f, 12, 9007u);
            float caustic = ClampF(c1 * 0.65f + c2 * 0.35f, 0.0f, 1.0f);

            float foam_fbm = PeriodicFbm(u, v, 8, 4, 5555u);

            size_t out_idx = (static_cast<size_t>(y) * kSize + x) * 4;
            detail_rgba[out_idx + 0] = static_cast<unsigned char>(ClampF((dudv_x * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            detail_rgba[out_idx + 1] = static_cast<unsigned char>(ClampF((dudv_y * 0.5f + 0.5f) * 255.0f, 0.0f, 255.0f));
            detail_rgba[out_idx + 2] = static_cast<unsigned char>(ClampF(caustic * 255.0f, 0.0f, 255.0f));
            detail_rgba[out_idx + 3] = static_cast<unsigned char>(ClampF(foam_fbm * 255.0f, 0.0f, 255.0f));
        }
    }

    if (m_DetailMapTex != 0)
        glDeleteTextures(1, &m_DetailMapTex);
    glGenTextures(1, &m_DetailMapTex);
    glActiveTexture(GL_TEXTURE0 + kUnitDetailMap);
    glBindSampler(kUnitDetailMap, 0);
    glBindTexture(GL_TEXTURE_2D, m_DetailMapTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, kSize, kSize, 0, GL_RGBA, GL_UNSIGNED_BYTE, detail_rgba.data());
    glGenerateMipmap(GL_TEXTURE_2D);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
}

bool Water::BuildWaterMesh(const char* splat1_filename)
{
    int sw = 0, sh = 0, sc = 0;
    stbi_set_flip_vertically_on_load(false);
    unsigned char* splat1 = stbi_load(splat1_filename, &sw, &sh, &sc, 4);
    if (splat1 == NULL || sw < 2 || sh < 2)
    {
        fprintf(stderr, "AVISO (Water): nao foi possivel abrir \"%s\".\n", splat1_filename);
        if (splat1 != NULL)
            stbi_image_free(splat1);
        return false;
    }

    const int W = m_GridW;
    const int H = m_GridH;
    const size_t N = static_cast<size_t>(W) * static_cast<size_t>(H);
    const float half_w = 0.5f * m_WorldW;
    const float half_h = 0.5f * m_WorldH;

    // Amostra o canal B de splatmap_1.png na grade 1m x 1m do terreno
    m_WaterMaskGrid.assign(N, 0.0f);
    for (int z = 0; z < H; ++z)
    {
        float v  = static_cast<float>(z) / static_cast<float>(H - 1);
        float sy = ClampF(v * static_cast<float>(sh) - 0.5f, 0.0f, static_cast<float>(sh - 1));
        int y0 = static_cast<int>(sy);
        int y1 = std::min(sh - 1, y0 + 1);
        float ty = sy - static_cast<float>(y0);

        for (int x = 0; x < W; ++x)
        {
            float u  = static_cast<float>(x) / static_cast<float>(W - 1);
            float sx = ClampF(u * static_cast<float>(sw) - 0.5f, 0.0f, static_cast<float>(sw - 1));
            int x0 = static_cast<int>(sx);
            int x1 = std::min(sw - 1, x0 + 1);
            float tx = sx - static_cast<float>(x0);

            const unsigned char* p00 = &splat1[(static_cast<size_t>(y0) * sw + x0) * 4];
            const unsigned char* p10 = &splat1[(static_cast<size_t>(y0) * sw + x1) * 4];
            const unsigned char* p01 = &splat1[(static_cast<size_t>(y1) * sw + x0) * 4];
            const unsigned char* p11 = &splat1[(static_cast<size_t>(y1) * sw + x1) * 4];

            float b0 = p00[2] * (1.0f - tx) + p10[2] * tx;
            float b1 = p01[2] * (1.0f - tx) + p11[2] * tx;
            m_WaterMaskGrid[static_cast<size_t>(z) * W + x] = ClampF((b0 * (1.0f - ty) + b1 * ty) / 255.0f, 0.0f, 1.0f);
        }
    }
    stbi_image_free(splat1);

    // Distância euclidiana 2D até a margem (em metros, já que 1 px = 1 m)
    std::vector<float>& shore_dist = m_ShoreDistGrid;
    ComputeShoreDistance2D(m_WaterMaskGrid, W, H, 0.35f, shore_dist);

    // Identifica quads com presença de água
    std::vector<int> vertex_remap(N, -1);
    std::vector<glm::ivec2> active_coords;
    std::vector<float> interior_heights;
    std::vector<float> fallback_heights;

    float min_wx =  std::numeric_limits<float>::max();
    float max_wx = -std::numeric_limits<float>::max();
    float min_wz =  std::numeric_limits<float>::max();
    float max_wz = -std::numeric_limits<float>::max();

    auto mark_vertex = [&](int vx, int vz) -> GLuint {
        size_t idx = static_cast<size_t>(vz) * W + vx;
        if (vertex_remap[idx] >= 0)
            return static_cast<GLuint>(vertex_remap[idx]);

        int new_id = static_cast<int>(active_coords.size());
        vertex_remap[idx] = new_id;
        active_coords.push_back(glm::ivec2(vx, vz));

        float wx = static_cast<float>(vx) - half_w;
        float wz = static_cast<float>(vz) - half_h;
        float wy = GetTerrainHeight(wx, wz);
        float wm = m_WaterMaskGrid[idx];
        float sd = shore_dist[idx];

        if (wm >= 0.50f)
        {
            min_wx = std::min(min_wx, wx);
            max_wx = std::max(max_wx, wx);
            min_wz = std::min(min_wz, wz);
            max_wz = std::max(max_wz, wz);
            fallback_heights.push_back(wy);
            if (wm >= 0.75f && sd >= 3.0f)
                interior_heights.push_back(wy);
        }
        return static_cast<GLuint>(new_id);
    };

    std::vector<GLuint> indices;
    for (int z = 0; z < H - 1; ++z)
    {
        for (int x = 0; x < W - 1; ++x)
        {
            size_t i00 = static_cast<size_t>(z)     * W + x;
            size_t i10 = static_cast<size_t>(z)     * W + (x + 1);
            size_t i01 = static_cast<size_t>(z + 1) * W + x;
            size_t i11 = static_cast<size_t>(z + 1) * W + (x + 1);

            float max_w = std::max(std::max(m_WaterMaskGrid[i00], m_WaterMaskGrid[i10]),
                                   std::max(m_WaterMaskGrid[i01], m_WaterMaskGrid[i11]));
            if (max_w <= 0.015f)
                continue;

            GLuint v00 = mark_vertex(x,     z);
            GLuint v10 = mark_vertex(x + 1, z);
            GLuint v01 = mark_vertex(x,     z + 1);
            GLuint v11 = mark_vertex(x + 1, z + 1);

            // Winding CCW voltado para +Y (idêntico ao terreno em scene.cpp)
            indices.push_back(v00);
            indices.push_back(v01);
            indices.push_back(v11);

            indices.push_back(v00);
            indices.push_back(v11);
            indices.push_back(v10);
        }
    }

    if (indices.empty() || active_coords.empty())
        return false;

    // Calcula cota média do plano de água (mediana do lago principal) e círculo delimitador XZ
    std::vector<float>& ref_heights = interior_heights.empty() ? fallback_heights : interior_heights;
    if (!ref_heights.empty())
    {
        std::nth_element(ref_heights.begin(), ref_heights.begin() + ref_heights.size() / 2, ref_heights.end());
        m_WaterPlaneY = ref_heights[ref_heights.size() / 2] + 0.18f;
    }

    if (min_wx <= max_wx && min_wz <= max_wz)
    {
        m_WaterCenterXZ  = glm::vec3(0.5f * (min_wx + max_wx), m_WaterPlaneY, 0.5f * (min_wz + max_wz));
        float rx = 0.5f * (max_wx - min_wx);
        float rz = 0.5f * (max_wz - min_wz);
        m_WaterMaxDistSq = rx * rx + rz * rz;
    }

    // Monta atributos finais dos vértices (elevação sutil + normais por diferenças finitas)
    auto surface_y = [&](int gx, int gz) -> float {
        gx = std::max(0, std::min(W - 1, gx));
        gz = std::max(0, std::min(H - 1, gz));
        size_t idx = static_cast<size_t>(gz) * W + gx;
        float wx = static_cast<float>(gx) - half_w;
        float wz = static_cast<float>(gz) - half_h;
        float base_y = GetTerrainHeight(wx, wz);
        float lift = 0.035f + 0.165f * ClampF(shore_dist[idx] / 3.0f, 0.0f, 1.0f)
                                     * ClampF(m_WaterMaskGrid[idx] * 2.0f, 0.0f, 1.0f);
        return base_y + lift;
    };

    std::vector<WaterVertex> vertices(active_coords.size());
    for (size_t i = 0; i < active_coords.size(); ++i)
    {
        int gx = active_coords[i].x;
        int gz = active_coords[i].y;
        size_t idx = static_cast<size_t>(gz) * W + gx;

        float wx = static_cast<float>(gx) - half_w;
        float wz = static_cast<float>(gz) - half_h;
        float wy = surface_y(gx, gz);

        float hL = surface_y(gx - 1, gz);
        float hR = surface_y(gx + 1, gz);
        float hU = surface_y(gx, gz - 1);
        float hD = surface_y(gx, gz + 1);
        glm::vec4 n4(hL - hR, 2.0f, hU - hD, 0.0f);
        float nlen = norm(n4);
        glm::vec3 n3 = (nlen > 1e-6f) ? glm::vec3(n4.x / nlen, n4.y / nlen, n4.z / nlen) : glm::vec3(0.0f, 1.0f, 0.0f);

        vertices[i].position   = glm::vec3(wx, wy, wz);
        vertices[i].normal     = n3;
        vertices[i].uv         = glm::vec2(static_cast<float>(gx) / static_cast<float>(W - 1),
                                           static_cast<float>(gz) / static_cast<float>(H - 1));
        vertices[i].water_meta = glm::vec2(m_WaterMaskGrid[idx], shore_dist[idx]);
    }

    if (m_Vao == 0) glGenVertexArrays(1, &m_Vao);
    if (m_Vbo == 0) glGenBuffers(1, &m_Vbo);
    if (m_Ebo == 0) glGenBuffers(1, &m_Ebo);

    glBindVertexArray(m_Vao);

    glBindBuffer(GL_ARRAY_BUFFER, m_Vbo);
    glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(WaterVertex), vertices.data(), GL_STATIC_DRAW);

    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_Ebo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(WaterVertex), reinterpret_cast<void*>(offsetof(WaterVertex, position)));

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(WaterVertex), reinterpret_cast<void*>(offsetof(WaterVertex, normal)));

    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(WaterVertex), reinterpret_cast<void*>(offsetof(WaterVertex, uv)));

    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, sizeof(WaterVertex), reinterpret_cast<void*>(offsetof(WaterVertex, water_meta)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    m_IndexCount = static_cast<GLsizei>(indices.size());
    return true;
}

void Water::DestroyFramebuffers()
{
    if (m_ReflectionDepthRbo) { glDeleteRenderbuffers(1, &m_ReflectionDepthRbo); m_ReflectionDepthRbo = 0; }
    if (m_ReflectionColorTex) { glDeleteTextures(1, &m_ReflectionColorTex);      m_ReflectionColorTex = 0; }
    if (m_ReflectionFbo)      { glDeleteFramebuffers(1, &m_ReflectionFbo);        m_ReflectionFbo      = 0; }

    if (m_RefractionDepthTex) { glDeleteTextures(1, &m_RefractionDepthTex);       m_RefractionDepthTex = 0; }
    if (m_RefractionColorTex) { glDeleteTextures(1, &m_RefractionColorTex);       m_RefractionColorTex = 0; }
    if (m_RefractionFbo)      { glDeleteFramebuffers(1, &m_RefractionFbo);        m_RefractionFbo      = 0; }
}

void Water::RebuildFramebuffers()
{
    DestroyFramebuffers();
    m_HasValidReflection = false;
    m_LastReflRenderTime = -1.0;

    if (m_Width <= 0 || m_Height <= 0)
        return;

    float rscale = ClampF(config.reflection_scale, 0.25f, 1.0f);
    m_ReflWidth  = std::max(1, static_cast<int>(static_cast<float>(m_Width)  * rscale));
    m_ReflHeight = std::max(1, static_cast<int>(static_cast<float>(m_Height) * rscale));

    // 1. FBO de Reflexo Planar (50% res)
    glGenFramebuffers(1, &m_ReflectionFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_ReflectionFbo);

    glGenTextures(1, &m_ReflectionColorTex);
    glActiveTexture(GL_TEXTURE0 + kUnitReflectionTex);
    glBindSampler(kUnitReflectionTex, 0);
    glBindTexture(GL_TEXTURE_2D, m_ReflectionColorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_ReflWidth, m_ReflHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_ReflectionColorTex, 0);

    glGenRenderbuffers(1, &m_ReflectionDepthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, m_ReflectionDepthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, m_ReflWidth, m_ReflHeight);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_ReflectionDepthRbo);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        fprintf(stderr, "ERROR: Water reflection framebuffer incomplete.\n");
        glDeleteRenderbuffers(1, &m_ReflectionDepthRbo); m_ReflectionDepthRbo = 0;
        glDeleteTextures(1, &m_ReflectionColorTex);      m_ReflectionColorTex = 0;
        glDeleteFramebuffers(1, &m_ReflectionFbo);        m_ReflectionFbo      = 0;
    }

    // 2. FBO de Refração (100% res, Cor + Profundidade amostravel)
    glGenFramebuffers(1, &m_RefractionFbo);
    glBindFramebuffer(GL_FRAMEBUFFER, m_RefractionFbo);

    glGenTextures(1, &m_RefractionColorTex);
    glActiveTexture(GL_TEXTURE0 + kUnitRefractColor);
    glBindSampler(kUnitRefractColor, 0);
    glBindTexture(GL_TEXTURE_2D, m_RefractionColorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_Width, m_Height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_RefractionColorTex, 0);

    glGenTextures(1, &m_RefractionDepthTex);
    glActiveTexture(GL_TEXTURE0 + kUnitRefractDepth);
    glBindSampler(kUnitRefractDepth, 0);
    glBindTexture(GL_TEXTURE_2D, m_RefractionDepthTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, m_Width, m_Height, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, m_RefractionDepthTex, 0);

    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        fprintf(stderr, "ERROR: Water refraction framebuffer incomplete.\n");
        glDeleteTextures(1, &m_RefractionDepthTex); m_RefractionDepthTex = 0;
        glDeleteTextures(1, &m_RefractionColorTex); m_RefractionColorTex = 0;
        glDeleteFramebuffers(1, &m_RefractionFbo);  m_RefractionFbo      = 0;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Water::Destroy()
{
    DestroyFramebuffers();

    if (m_NormalMapTex != 0) { glDeleteTextures(1, &m_NormalMapTex); m_NormalMapTex = 0; }
    if (m_DetailMapTex != 0) { glDeleteTextures(1, &m_DetailMapTex); m_DetailMapTex = 0; }

    if (m_Ebo != 0) { glDeleteBuffers(1, &m_Ebo);           m_Ebo = 0; }
    if (m_Vbo != 0) { glDeleteBuffers(1, &m_Vbo);           m_Vbo = 0; }
    if (m_Vao != 0) { glDeleteVertexArrays(1, &m_Vao);      m_Vao = 0; }
    if (m_ProgramID != 0) { glDeleteProgram(m_ProgramID);   m_ProgramID = 0; }

    m_WaterMaskGrid.clear();
    m_IndexCount   = 0;
    m_HasWaterMesh = false;
    m_Initialized  = false;
}
