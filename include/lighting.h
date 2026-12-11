// ============================================================================
// lighting.h - Interface do módulo de iluminação solar, hora do dia e névoa
//
// Define a classe Lighting, responsável por:
//   - Controlar a posição orbital do Sol no céu em função da hora do dia;
//   - Calcular as cores dinâmicas da luz solar, luz ambiente e abóbada celeste;
//   - Configurar os parâmetros da névoa atmosférica exponencial (fog);
//   - Transmitir todos os uniforms de iluminação para o Fragment Shader.
//
// O sistema foi projetado de forma modular para servir de base direta para o
// futuro cálculo de sombras projetadas (Shadow Mapping).
// ============================================================================

#ifndef _LIGHTING_H
#define _LIGHTING_H

#include <string>
#include <vector>
#include <glad/glad.h>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>
#include <glm/mat4x4.hpp>

struct GLFWwindow;

// ----------------------------------------------------------------------------
// Instância individual de poste com ID estável para identificação visual
// ----------------------------------------------------------------------------
struct LightPoleInstance
{
    int       id;
    glm::vec3 ground_position;
    float     rotation_y_deg;
    float     scale;
    glm::mat4 model_matrix;
};

// ----------------------------------------------------------------------------
// Estrutura para fontes de luz locais direcionadas (Postes de Luz e Faróis)
// ----------------------------------------------------------------------------
struct PointLight
{
    glm::vec3 position;         // Posição da fonte de luz no espaço do mundo (XYZ)
    glm::vec3 direction;        // Direção principal do feixe (ex.: (0, -1, 0) apontando para baixo)
    glm::vec3 color;            // Cor pura RGB da lâmpada (valores normalizados de 0.0 a 1.0)
    float     intensity;        // Potência/intensidade multiplicadora do brilho da luz
    float     constant;         // Atenuação constante (kc = 1.0)
    float     linear;           // Atenuação linear (kl)
    float     quadratic;        // Atenuação quadrática (kq)
    float     inner_cutoff_cos; // Cosseno do ângulo interno do cone (iluminação plena)
    float     outer_cutoff_cos; // Cosseno do ângulo externo de corte (0 luz acima/fora dele)
};

class Lighting
{
public:
    enum TimeMode
    {
        TIME_MODE_NORMAL   = 0, // 5 minutos reais (300s) = 1 hora no jogo
        TIME_MODE_REALTIME = 1, // Hora atual do relógio do sistema
        TIME_MODE_FREE     = 2  // Controle livre manual (teclas J/K)
    };

    Lighting();

    // ------------------------------------------------------------------------
    // Parâmetros de Estado
    // ------------------------------------------------------------------------

    // Lista de luzes pontuais/direcionadas presentes na cena (ex.: postes de luz)
    std::vector<PointLight> point_lights;

    // Lista de postes de iluminação posicionados no mapa (com ID estável)
    std::vector<LightPoleInstance> light_poles;
    int                            selected_pole_index;
    std::string                    street_lamps_file_path;

    // Faróis frontais do ônibus controlados pela tecla L (0 = Esquerdo, 1 = Direito)
    PointLight bus_headlights[2];
    bool       bus_headlights_active;

    // Farol separado de Luz Alta controlado pela tecla P (0 = Esquerdo, 1 = Direito)
    PointLight bus_high_beams[2];
    bool       bus_high_beams_active;

    // Luzes traseiras (lanterna, freio, ré) e piscas/alerta iluminando o entorno
    PointLight bus_rear_lights[2];
    bool       bus_rear_lights_active;
    PointLight bus_blinker_lights[4];
    int        bus_blinker_light_count;

    // Ângulo de elevação do Sol no plano vertical em radianos:
    //   - sun_angle = 0.0          -> Alvorada / Nascer do Sol (horizonte leste)
    //   - sun_angle = PI/2 (~1.57) -> Meio-dia (Sol a pino no zênite)
    //   - sun_angle = PI   (~3.14) -> Ocaso / Pôr do Sol (horizonte oeste)
    //   - sun_angle > PI           -> Período noturno (Sol abaixo do horizonte)
    float sun_angle;

    // Estado do relógio / hora do dia (guardado para uso futuro por outros sistemas)
    TimeMode time_mode;
    double   time_of_day_hours; // [0.0, 24.0)
    int      day_count;         // Inicia no dia 1 e incrementa ao passar da meia-noite
    int      day_of_year;       // Dia do ano [1..365] para cálculo astronômico do Sol no Campus do Vale
    double   elapsed_sim_hours; // Total acumulado de horas simuladas

    // Coeficiente de densidade da névoa exponencial (Beer-Lambert):
    //   fator = exp(-fog_density * distancia_camera)
    //   - 0.00: Sem névoa (visibilidade infinita)
    //   - 0.04: Névoa suave de profundidade (valor padrão)
    //   - 0.10+: Neblina densa
    float fog_density;

    // ------------------------------------------------------------------------
    // Cálculos de Iluminação e Geometria da Luz
    // ------------------------------------------------------------------------

    // Calcula o vetor diretor normalizado (w = 0.0) que aponta na direção do Sol.
    // Utilizado no cálculo difuso/especular do shader e, futuramente, como
    // vetor de visão da câmera ortográfica do Shadow Mapping.
    glm::vec4 GetSunDirection() const;

    // Retorna a cor da luz solar direta (RGB em intensidade linear), variando de
    // branca/amarelada ao meio-dia, alaranjada no crepúsculo e azul escuro tênue à noite.
    glm::vec3 GetSunColor() const;

    // Retorna a luz ambiente refletida pela atmosfera (Sky/Ambient Light),
    // impedindo que faces não iluminadas diretamente fiquem totalmente pretas.
    glm::vec3 GetAmbientColor() const;

    // Retorna a cor da abóbada celeste no horizonte, utilizada para limpar a tela
    // (glClearColor) e como cor de saturação da névoa distante.
    glm::vec3 GetSkyColor() const;

    // Retorna a densidade efetiva da névoa modulada sutilmente pela hora do dia
    // (leve neblina no começo da manhã por volta das 06:45, dissipando à noite).
    float GetEffectiveFogDensity() const;

    // Retorna [0..1] indicando intensidade dos postes (acesos à noite e meia-luz; apagados de dia).
    float GetStreetLampFactor() const;

    // ------------------------------------------------------------------------
    // Controle e Envio para a GPU
    // ------------------------------------------------------------------------

    // Processa teclas de atalho para controle dinâmico da hora do dia:
    //   - Tecla T: alterna modo (Normal 5min=1h -> Hora Atual -> Controle Livre J/K)
    //   - Tecla J: retrocede o horário (no modo Livre)
    //   - Tecla K: avança o horário (no modo Livre)
    void OnKey(int key, int action);

    // Atualiza o relógio do jogo conforme o modo ativo e sincroniza sun_angle
    void UpdateTime(double deltaT);
    void CycleTimeMode();
    void SetTimeMode(TimeMode mode);
    void SetTimeOfDayHours(double hours);
    TimeMode    GetTimeMode() const { return time_mode; }
    const char* GetTimeModeLabel() const;
    double      GetTimeOfDayHours() const { return time_of_day_hours; }
    int         GetHour() const;
    int         GetMinute() const;
    int         GetSecond() const;
    int         GetDayCount() const { return day_count; }
    double      GetElapsedSimHours() const { return elapsed_sim_hours; }
    bool        IsNight() const;
    std::string GetFormattedTime(bool include_seconds = false) const;

    // Localiza e envia todos os uniforms de luz e névoa para o programa de shaders
    // ativo na GPU (sun_direction, sun_color, ambient_color, fog_color, fog_density,
    // além dos faróis ativos e dos postes mais próximos de focus_pos).
    void ApplyUniforms(GLuint gpu_program_id, bool fog_enabled = true, glm::vec3 focus_pos = glm::vec3(0.0f)) const;
    void InvalidateUniformCache() const;

    // Adiciona um poste de luz (lightpole.obj) na posição de chão especificada (X, Y, Z),
    // calculando sua matriz Model e registrando automaticamente o ponto de luz no topo.
    void AddStreetLamp(glm::vec3 ground_position, float rotation_y = 0.0f, float scale = 0.5f, int id = -1);

    // Carrega lista de postes de um arquivo texto (# comentarios, "id world_x world_z rot_deg scale").
    bool LoadStreetLampsFromFile(const char* filename);
    bool ReloadStreetLampsFromFile();
    bool SaveStreetLampsToFile(const char* filename = nullptr) const;
    void RebuildStreetLamp(size_t index);
    bool DeleteStreetLamp(size_t index);
    void RestoreStreetLamps(const std::vector<LightPoleInstance>& snapshot);
    void SetSelectedPoleIndex(int index) { selected_pole_index = index; }
    int  GetSelectedPoleIndex() const { return selected_pole_index; }

    // Atualiza a posição e orientação dos faróis frontais do ônibus a cada frame
    // conforme o estágio da tecla L (0=off, 1=luz menor do meio, 2=farol principal maior)
    // e o estado do farol separado de Luz Alta (tecla P).
    void UpdateBusHeadlights(const glm::mat4& bus_model_matrix, float bus_yaw, int headlight_state, bool high_beam_active);
    void UpdateBusRearLights(
        const glm::mat4& bus_model_matrix,
        float            bus_yaw,
        bool             tail_on,
        bool             brake_on,
        bool             reverse_on,
        bool             left_blinker_lit,
        bool             right_blinker_lit
    );

    // Renderiza os postes de luz dentro de max_dist (<= 0 desativa culling) de cull_pos.
    void DrawLightPoles(const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cull_pos = glm::vec3(0.0f), float max_dist = 450.0f) const;

    // Renderiza rótulos "#ID" flutuantes acima dos postes próximos a focus_pos.
    void DrawLightPoleIDs(GLFWwindow* window, const glm::mat4& view, const glm::mat4& projection, const glm::vec3& focus_pos, float max_dist = 130.0f) const;

    // Renderiza efeitos ópticos na câmera (flare, starburst, reflexo de lente e ofuscamento)
    // quando a câmera passa na frente de faróis, lanternas, piscas ou postes acesos.
    void DrawCameraLightGlare(GLFWwindow* window, const glm::mat4& view, const glm::mat4& projection, const glm::vec3& cam_pos);

    // Sol real no céu + God Rays volumétricos + Lens Flare solar ocluídos pelo depth buffer
    void Resize(int fb_width, int fb_height);
    void WarmupGpu(int fb_width, int fb_height);
    void Destroy();
    void DrawSunSkyDisc(const glm::mat4& view, const glm::mat4& projection);
    void CaptureSunDepth(GLuint src_fbo, int fb_width, int fb_height, const glm::mat4& view, const glm::mat4& projection);
    void DrawSunPostEffects(GLFWwindow* window, const glm::mat4& view, const glm::mat4& projection);

private:
    static const int kMaxPointLightsCache = 24;
    static const int kMaxCachedPrograms   = 8;

    struct PointLightUniformLocs
    {
        GLint position;
        GLint direction;
        GLint color;
        GLint intensity;
        GLint constant;
        GLint linear;
        GLint quadratic;
        GLint inner_cutoff_cos;
        GLint outer_cutoff_cos;
    };

    struct ProgramUniformCache
    {
        GLuint                program_id;
        GLint                 sun_direction;
        GLint                 sun_color;
        GLint                 ambient_color;
        GLint                 fog_color;
        GLint                 fog_density;
        GLint                 street_lamp_factor;
        GLint                 num_point_lights;
        PointLightUniformLocs point_lights[kMaxPointLightsCache];
    };

    mutable ProgramUniformCache uniform_cache[kMaxCachedPrograms];
    mutable int                 uniform_cache_count;

    bool   glare_gl_initialized;
    GLuint glare_program_id;
    GLuint glare_vao;
    GLuint glare_vbo;
    GLint  glare_loc_col;
    GLint  glare_loc_str;
    GLint  glare_loc_star;
    GLint  glare_loc_strk;
    GLint  glare_loc_mode;

    // Recursos do Sol no céu, God Rays e Lens Flare solar
    bool   sun_gl_initialized;
    GLuint sun_disc_program_id;
    GLuint sun_occ_program_id;
    GLuint sun_post_program_id;
    GLuint sun_vao;
    GLuint sun_vbo;
    GLuint sun_depth_fbo;
    GLuint sun_depth_tex;
    GLuint sun_occ_fbo;
    GLuint sun_occ_tex;
    int    sun_fb_w;
    int    sun_fb_h;
    int    sun_occ_w;
    int    sun_occ_h;
    bool   sun_depth_captured;

    const ProgramUniformCache& GetOrBuildUniformCache(GLuint program_id) const;
    void InitGlareResources();
    void InitSunResources();
    void RebuildSunFramebuffers(int fb_width, int fb_height);
    void DestroySunFramebuffers();
    bool ProjectSunToScreen(const glm::mat4& view, const glm::mat4& projection, float& out_ndc_x, float& out_ndc_y) const;
    void SyncSunAngleFromTime();
    void AdvanceTimeHours(double delta_hours);
};

// Instância global do sistema de iluminação
extern Lighting g_Lighting;

#endif // _LIGHTING_H
