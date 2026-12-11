#ifndef _DUCKS_H
#define _DUCKS_H

// ============================================================================
// ducks.h - Patos nadando em rotas pré-definidas na represa (curvas de Bézier)
//
// Cada rota é um laço fechado de N segmentos de Bézier cúbica lido de
// data/duck/duck_routes.txt (gerado por tools/generate_duck_routes.py):
//
//   B_k(t) = (1-t)^3 P0 + 3(1-t)^2 t P1 + 3(1-t) t^2 P2 + t^3 P3,  t em [0, 1]
//
// com (P0, P1, P2, P3) = (P[3k], P[3k+1], P[3k+2], P[3k+3 mod 3N]). Uma tabela
// de comprimento de arco converte a distância percorrida s (m) em (k, t), para
// que a velocidade seja constante em metros por segundo ao longo da curva, e a
// orientação vem da derivada analítica B_k'(t).
//
// Integração com a água (water.cpp):
//   - Altura, arfagem e rolagem seguem a superfície renderizada
//     (Water::SampleSurfaceHeight), incluindo as ondas e os ripples ativos;
//     assim os patos balançam com as ondas geradas pelo ônibus;
//   - Cada pato próximo da câmera emite pontos de esteira sutis (Water::AddWakePoint).
// ============================================================================

#include <string>
#include <vector>
#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

class Water;

struct DuckRoute
{
    int                    id        = 0;
    std::string            name;
    std::vector<glm::vec4> control_points;  // 3N pontos (x, 0, z, 1) de N segmentos cúbicos fechados
    int                    num_ducks = 1;
    float                  speed     = 0.4f; // m/s ao longo da curva
    float                  spacing   = 0.0f; // m entre patos consecutivos (<= 0: distribui pela rota)
    bool                   family    = false; // mãe à frente seguida de filhotes

    std::vector<float>     arc_table;        // comprimento acumulado nas amostras da curva
    float                  length    = 0.0f;
    float                  s         = 0.0f; // distância percorrida pelo líder (m, módulo length)
};

struct Duck
{
    int       route_index   = 0;
    float     arc_offset    = 0.0f; // distância (m) atrás do líder da rota
    float     scale         = 0.5f;
    bool      duckling      = false;
    float     phase         = 0.0f; // fase do balanço de nado
    float     ripple_timer  = 0.0f;
    glm::vec4 position      = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    float     yaw           = 0.0f;
    float     pitch         = 0.0f;
    float     roll          = 0.0f;
    bool      on_water      = false;
    glm::mat4 model_matrix  = glm::mat4(1.0f);
};

class DuckSystem
{
public:
    DuckSystem();

    // Carrega o modelo do pato e as rotas de Bézier.
    bool Init(const char* obj_path, const char* routes_path);
    bool ReloadRoutes();

    void Update(double deltaT, Water& water, const glm::vec3& camera_pos);

    // Desenha com o programa principal (g_GpuProgramID) já ativo e view/projection definidos.
    void Draw(const glm::vec3& camera_pos, float max_dist) const;

    size_t GetDuckCount() const { return m_Ducks.size(); }
    size_t GetRouteCount() const { return m_Routes.size(); }
    const std::vector<Duck>& GetDucks() const { return m_Ducks; }

private:
    bool LoadRoutes(const char* routes_path);
    void BuildArcTable(DuckRoute& route) const;
    void EvaluateRoute(const DuckRoute& route, float s, glm::vec4& out_pos, glm::vec4& out_tangent) const;
    void SpawnDucks();

    std::string              m_RoutesPath;
    std::vector<std::string> m_ShapeNames;
    glm::vec3                m_ModelMin;
    glm::vec3                m_ModelMax;
    bool                     m_Loaded;
    float                    m_Time;

    std::vector<DuckRoute>   m_Routes;
    std::vector<Duck>        m_Ducks;
};

extern DuckSystem g_Ducks;

#endif // _DUCKS_H
