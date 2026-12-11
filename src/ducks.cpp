// ============================================================================
// ducks.cpp - Patos nadando em rotas de Bézier cúbica na represa
// (ver ducks.h para a descrição do sistema)
// ============================================================================

#include "ducks.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

#include <glad/glad.h>
#include <glm/gtc/type_ptr.hpp>

#include "matrices.h"
#include "scene.h"
#include "water.h"

DuckSystem g_Ducks;

namespace
{
const int   kArcSamplesPerSegment = 32;    // amostras por segmento na tabela de comprimento de arco
const float kAdultScale           = 0.50f; // duck.obj tem ~1.08 m de comprimento -> pato de ~0.54 m
const float kDucklingScale        = 0.22f;
const float kDraftFactor          = 0.13f; // calado: fração (em unidades do modelo) abaixo da linha d'água
const float kTwoPi                = 6.28318531f;

// Pseudo-aleatório determinístico em [0, 1) para variar cada pato sem depender de rand()
float Hash01(unsigned int n)
{
    n = (n << 13U) ^ n;
    n = n * (n * n * 15731U + 789221U) + 1376312589U;
    return static_cast<float>(n & 0x00FFFFFFU) / static_cast<float>(0x01000000U);
}

// Ponto da Bézier cúbica na forma de Bernstein
glm::vec4 CubicBezier(const glm::vec4& p0, const glm::vec4& p1, const glm::vec4& p2, const glm::vec4& p3, float t)
{
    const float u  = 1.0f - t;
    const float b0 = u * u * u;
    const float b1 = 3.0f * u * u * t;
    const float b2 = 3.0f * u * t * t;
    const float b3 = t * t * t;
    glm::vec4 p = p0 * b0 + p1 * b1 + p2 * b2 + p3 * b3;
    p.w = 1.0f;
    return p;
}

// Derivada B'(t) = 3[(1-t)^2 (P1-P0) + 2(1-t)t (P2-P1) + t^2 (P3-P2)]
glm::vec4 CubicBezierDerivative(const glm::vec4& p0, const glm::vec4& p1, const glm::vec4& p2, const glm::vec4& p3, float t)
{
    const float u = 1.0f - t;
    glm::vec4 d = (p1 - p0) * (3.0f * u * u) + (p2 - p1) * (6.0f * u * t) + (p3 - p2) * (3.0f * t * t);
    d.w = 0.0f;
    return d;
}

float WrapArc(float s, float length)
{
    if (length <= 0.0f)
        return 0.0f;
    s = std::fmod(s, length);
    return (s < 0.0f) ? (s + length) : s;
}

// Filtro passa-baixa exponencial dependente de dt (independente da taxa de quadros)
float SmoothToward(float current, float target, float rate, float dt)
{
    return current + (target - current) * (1.0f - std::exp(-rate * dt));
}
} // namespace

DuckSystem::DuckSystem()
    : m_ModelMin(0.0f)
    , m_ModelMax(0.0f)
    , m_Loaded(false)
    , m_Time(0.0f)
{
}

bool DuckSystem::Init(const char* obj_path, const char* routes_path)
{
    m_RoutesPath = routes_path ? routes_path : "";

    m_Loaded = LoadPropModelToVirtualScene(obj_path, "duck_", m_ShapeNames, m_ModelMin, m_ModelMax);
    if (!m_Loaded)
    {
        fprintf(stderr, "AVISO (Patos): nao foi possivel carregar \"%s\".\n", obj_path);
        return false;
    }

    if (!LoadRoutes(m_RoutesPath.c_str()))
        return false;

    SpawnDucks();
    printf("Patos: %d pato(s) em %d rota(s) de Bezier\n", static_cast<int>(m_Ducks.size()), static_cast<int>(m_Routes.size()));
    fflush(stdout);
    return true;
}

bool DuckSystem::ReloadRoutes()
{
    if (!m_Loaded || !LoadRoutes(m_RoutesPath.c_str()))
        return false;
    SpawnDucks();
    return true;
}

bool DuckSystem::LoadRoutes(const char* routes_path)
{
    std::ifstream in(routes_path);
    if (!in.is_open())
    {
        fprintf(stderr, "AVISO (Patos): arquivo de rotas \"%s\" nao encontrado.\n", routes_path);
        return false;
    }

    std::vector<DuckRoute> routes;
    DuckRoute current;
    bool      inside = false;
    std::string line;
    int line_no = 0;

    while (std::getline(in, line))
    {
        ++line_no;
        const size_t hash = line.find('#');
        if (hash != std::string::npos)
            line.erase(hash);

        std::istringstream ls(line);
        std::string tag;
        if (!(ls >> tag))
            continue;

        if (tag == "route")
        {
            current = DuckRoute();
            int family = 0;
            if (!(ls >> current.id >> current.name >> current.num_ducks >> current.speed >> current.spacing >> family))
            {
                fprintf(stderr, "AVISO (Patos): linha %d invalida em \"%s\".\n", line_no, routes_path);
                inside = false;
                continue;
            }
            current.family    = (family != 0);
            current.num_ducks = std::max(1, std::min(16, current.num_ducks));
            current.speed     = std::max(0.05f, current.speed);
            inside = true;
        }
        else if (tag == "cp" && inside)
        {
            float x = 0.0f, z = 0.0f;
            if (ls >> x >> z)
                current.control_points.push_back(glm::vec4(x, 0.0f, z, 1.0f));
        }
        else if (tag == "end" && inside)
        {
            inside = false;
            const size_t n = current.control_points.size();
            if (n < 6 || (n % 3) != 0)
            {
                fprintf(stderr, "AVISO (Patos): rota %d (%s) precisa de 3N >= 6 pontos de controle (tem %d).\n",
                        current.id, current.name.c_str(), static_cast<int>(n));
                continue;
            }
            BuildArcTable(current);
            if (current.length > 1.0f)
                routes.push_back(current);
        }
    }

    if (routes.empty())
    {
        fprintf(stderr, "AVISO (Patos): nenhuma rota valida em \"%s\".\n", routes_path);
        return false;
    }

    m_Routes.swap(routes);
    return true;
}

void DuckSystem::BuildArcTable(DuckRoute& route) const
{
    const std::vector<glm::vec4>& cp = route.control_points;
    const size_t n_cp  = cp.size();
    const int    n_seg = static_cast<int>(n_cp / 3);

    route.arc_table.assign(static_cast<size_t>(n_seg * kArcSamplesPerSegment + 1), 0.0f);
    glm::vec4 prev = cp[0];
    float     acc  = 0.0f;
    for (int k = 0; k < n_seg; ++k)
    {
        const glm::vec4& p0 = cp[3 * k];
        const glm::vec4& p1 = cp[3 * k + 1];
        const glm::vec4& p2 = cp[3 * k + 2];
        const glm::vec4& p3 = cp[(3 * k + 3) % n_cp];
        for (int j = 1; j <= kArcSamplesPerSegment; ++j)
        {
            const float t = static_cast<float>(j) / static_cast<float>(kArcSamplesPerSegment);
            const glm::vec4 p = CubicBezier(p0, p1, p2, p3, t);
            acc += norm(p - prev);
            prev = p;
            route.arc_table[static_cast<size_t>(k * kArcSamplesPerSegment + j)] = acc;
        }
    }
    route.length = acc;
}

void DuckSystem::EvaluateRoute(const DuckRoute& route, float s, glm::vec4& out_pos, glm::vec4& out_tangent) const
{
    const std::vector<float>& table = route.arc_table;
    s = WrapArc(s, route.length);

    // Busca binária: amostra j com table[j] <= s < table[j + 1]
    const auto it = std::upper_bound(table.begin(), table.end(), s);
    size_t j = static_cast<size_t>(std::max<std::ptrdiff_t>(1, it - table.begin())) - 1;
    j = std::min(j, table.size() - 2);
    const float seg_len = std::max(1e-6f, table[j + 1] - table[j]);
    const float frac    = std::max(0.0f, std::min(1.0f, (s - table[j]) / seg_len));

    // Parâmetro global -> (segmento k, t local)
    const float g = (static_cast<float>(j) + frac) / static_cast<float>(kArcSamplesPerSegment);
    const int   n_seg = static_cast<int>(route.control_points.size() / 3);
    int   k = std::min(n_seg - 1, static_cast<int>(g));
    float t = std::max(0.0f, std::min(1.0f, g - static_cast<float>(k)));

    const std::vector<glm::vec4>& cp = route.control_points;
    const size_t n_cp = cp.size();
    const glm::vec4& p0 = cp[3 * k];
    const glm::vec4& p1 = cp[3 * k + 1];
    const glm::vec4& p2 = cp[3 * k + 2];
    const glm::vec4& p3 = cp[(3 * k + 3) % n_cp];

    out_pos     = CubicBezier(p0, p1, p2, p3, t);
    out_tangent = CubicBezierDerivative(p0, p1, p2, p3, t);
    const float len = norm(out_tangent);
    out_tangent = (len > 1e-6f) ? (out_tangent / len) : glm::vec4(0.0f, 0.0f, -1.0f, 0.0f);
}

void DuckSystem::SpawnDucks()
{
    m_Ducks.clear();
    unsigned int seed = 1047U;

    for (size_t r = 0; r < m_Routes.size(); ++r)
    {
        DuckRoute& route = m_Routes[r];
        route.s = Hash01(seed++ + static_cast<unsigned int>(route.id) * 977U) * route.length;

        const float even_gap = route.length / static_cast<float>(route.num_ducks);
        for (int i = 0; i < route.num_ducks; ++i)
        {
            Duck duck;
            duck.route_index = static_cast<int>(r);
            duck.duckling    = route.family && (i > 0);
            duck.arc_offset  = (route.spacing > 0.0f)
                ? (static_cast<float>(i) * route.spacing + (duck.duckling ? 0.6f : 0.0f))
                : (static_cast<float>(i) * even_gap);
            const float jitter = 0.94f + 0.12f * Hash01(seed++);
            duck.scale        = (duck.duckling ? kDucklingScale : kAdultScale) * jitter;
            duck.phase        = Hash01(seed++) * kTwoPi;
            duck.ripple_timer = Hash01(seed++) * 1.2f;
            m_Ducks.push_back(duck);
        }
    }
}

void DuckSystem::Update(double deltaT, Water& water, const glm::vec3& camera_pos)
{
    if (!m_Loaded || m_Routes.empty() || !water.IsReady())
        return;

    const float dt = std::max(0.0f, std::min(0.1f, static_cast<float>(deltaT)));
    m_Time += dt;

    // 1. Avança cada rota (velocidade constante em m/s graças à tabela de comprimento de arco)
    for (size_t r = 0; r < m_Routes.size(); ++r)
    {
        DuckRoute& route = m_Routes[r];
        route.s = WrapArc(route.s + route.speed * dt, route.length);
    }

    // 2. Posição na curva, flutuação sobre a superfície e esteira de cada pato
    for (size_t i = 0; i < m_Ducks.size(); ++i)
    {
        Duck& duck = m_Ducks[i];
        const DuckRoute& route = m_Routes[static_cast<size_t>(duck.route_index)];

        glm::vec4 pos, tangent;
        EvaluateRoute(route, route.s - duck.arc_offset, pos, tangent);

        // Orientação pela tangente da Bézier: frente do modelo em -Z -> yaw = atan2(-tx, -tz)
        const float swim = std::sin(m_Time * kTwoPi * (duck.duckling ? 1.4f : 0.8f) + duck.phase);
        duck.yaw = std::atan2(-tangent.x, -tangent.z) + 0.05f * swim;

        // Flutuação: média da superfície renderizada sob o casco + arfagem/rolagem pela inclinação local
        float h_c = 0.0f;
        duck.on_water = water.SampleSurfaceHeight(pos.x, pos.z, h_c);
        if (!duck.on_water)
            continue;

        const float probe = std::max(0.08f, 0.42f * (m_ModelMax.z - m_ModelMin.z) * duck.scale);
        const glm::vec4 fwd(-std::sin(duck.yaw), 0.0f, -std::cos(duck.yaw), 0.0f);
        const glm::vec4 right(std::cos(duck.yaw), 0.0f, -std::sin(duck.yaw), 0.0f);
        float h_f = h_c, h_b = h_c, h_r = h_c, h_l = h_c;
        water.SampleSurfaceHeight(pos.x + fwd.x * probe,   pos.z + fwd.z * probe,   h_f);
        water.SampleSurfaceHeight(pos.x - fwd.x * probe,   pos.z - fwd.z * probe,   h_b);
        water.SampleSurfaceHeight(pos.x + right.x * probe, pos.z + right.z * probe, h_r);
        water.SampleSurfaceHeight(pos.x - right.x * probe, pos.z - right.z * probe, h_l);

        const float surface_y = (2.0f * h_c + h_f + h_b + h_r + h_l) / 6.0f;
        const float target_pitch = std::atan((h_f - h_b) / (2.0f * probe));
        const float target_roll  = std::atan((h_r - h_l) / (2.0f * probe)) + 0.025f * swim;
        duck.pitch = SmoothToward(duck.pitch, target_pitch, 9.0f, dt);
        duck.roll  = SmoothToward(duck.roll,  target_roll,  9.0f, dt);

        duck.position = glm::vec4(pos.x, surface_y - kDraftFactor * duck.scale, pos.z, 1.0f);
        duck.model_matrix = Matrix_Translate(duck.position.x, duck.position.y, duck.position.z)
                          * Matrix_Rotate_Y(duck.yaw)
                          * Matrix_Rotate_X(duck.pitch)
                          * Matrix_Rotate_Z(duck.roll)
                          * Matrix_Scale(duck.scale, duck.scale, duck.scale);

        // Esteira sutil: pontos emitidos por distância nadada, na traseira do pato, só perto da câmera
        const float cdx = duck.position.x - camera_pos.x;
        const float cdz = duck.position.z - camera_pos.z;
        const bool  near_camera = (cdx * cdx + cdz * cdz) < (90.0f * 90.0f);

        duck.ripple_timer -= dt;
        if (duck.ripple_timer <= 0.0f)
        {
            if (near_camera)
            {
                const float tail = 0.35f * (m_ModelMax.z - m_ModelMin.z) * duck.scale;
                water.AddWakePoint(pos.x - fwd.x * tail, pos.z - fwd.z * tail, duck.duckling ? 0.30f : 0.55f);
            }
            const float spacing  = duck.duckling ? 0.16f : 0.22f;
            const float interval = spacing / std::max(0.05f, route.speed);
            duck.ripple_timer = interval * (0.85f + 0.3f * Hash01(static_cast<unsigned int>(m_Time * 1000.0f) + static_cast<unsigned int>(i) * 131U));
        }
    }
}

void DuckSystem::Draw(const glm::vec3& camera_pos, float max_dist) const
{
    if (!m_Loaded || m_Ducks.empty())
        return;

    const float max_dist2 = max_dist * max_dist;
    bool state_set = false;

    for (size_t i = 0; i < m_Ducks.size(); ++i)
    {
        const Duck& duck = m_Ducks[i];
        if (!duck.on_water)
            continue;
        const float dx = duck.position.x - camera_pos.x;
        const float dy = duck.position.y - camera_pos.y;
        const float dz = duck.position.z - camera_pos.z;
        if (max_dist > 0.0f && (dx * dx + dy * dy + dz * dz) > max_dist2)
            continue;

        if (!state_set)
        {
            glUniform1i(g_object_id_uniform, PROP);
            glUniform1f(g_prop_alpha_uniform, 1.0f);
            if (g_material_metallic_uniform >= 0)        glUniform1f(g_material_metallic_uniform, 0.0f);
            if (g_material_roughness_uniform >= 0)       glUniform1f(g_material_roughness_uniform, 0.62f);
            if (g_material_clearcoat_uniform >= 0)       glUniform1f(g_material_clearcoat_uniform, 0.15f);
            if (g_material_clearcoat_gloss_uniform >= 0) glUniform1f(g_material_clearcoat_gloss_uniform, 0.6f);
            state_set = true;
        }

        // Filhotes: penugem mais clara e amarelada (mesma textura da mãe com tint)
        const glm::vec3 tint = duck.duckling ? glm::vec3(1.25f, 1.10f, 0.62f) : glm::vec3(1.0f);
        glUniform3f(g_prop_tint_uniform, tint.x, tint.y, tint.z);
        glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(duck.model_matrix));

        for (size_t s = 0; s < m_ShapeNames.size(); ++s)
        {
            auto it = g_VirtualScene.find(m_ShapeNames[s]);
            if (it == g_VirtualScene.end())
                continue;
            const SceneObject& obj = it->second;
            for (size_t k = 0; k < obj.submeshes.size(); ++k)
            {
                const SceneSubMesh&  sub = obj.submeshes[k];
                const SceneMaterial* mat = GetSceneMaterial(sub.material_index);
                const glm::vec3 kd = mat ? mat->Kd : glm::vec3(0.85f);
                glUniform3f(g_material_kd_uniform, kd.x, kd.y, kd.z);
                BindSceneMaterialTexture(mat);
                DrawVirtualSubMesh(obj, sub);
            }
        }
    }

    if (state_set)
    {
        glUniform3f(g_prop_tint_uniform, 1.0f, 1.0f, 1.0f);
        BindSceneMaterialTexture(nullptr);
    }
}
