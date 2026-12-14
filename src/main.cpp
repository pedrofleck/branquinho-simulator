// ============================================================================
// main.cpp - Ponto de Entrada do Simulador "Branquinho: Rota do Vale"
//
// Universidade Federal do Rio Grande do Sul - Instituto de Informática
// INF01047 Computação Gráfica e Visualização I - Prof. Eduardo Gastal
//
// Responsável por orquestrar a execução da aplicação gráfica:
//   1. Inicialização da janela com GLFW e carregamento de funções com GLAD;
//   2. Registro de callbacks do sistema operacional (teclado, mouse, redimensionamento);
//   3. Carregamento dos shaders de GPU, texturas e malhas poligonais dos objetos;
//   4. Loop principal de renderização:
//      - Limpeza do framebuffer com a cor do céu atual;
//      - Atualização e transmissão das matrizes de projeção e câmera (View);
//      - Aplicação de iluminação solar dinâmica (hora do dia) e névoa;
//      - Atualização da cinemática baseada em Delta T e desenho do ônibus;
//      - Renderização do terreno da cena virtual;
//      - Renderização da taxa de quadros por segundo (FPS).
// ============================================================================

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/gtc/type_ptr.hpp>

// Headers locais do projeto
#include "matrices.h"
#include "scene.h"
#include "camera.h"
#include "bus.h"
#include "bus_replay.h"
#include "lighting.h"
#include "skybox.h"
#include "props.h"
#include "passengers.h"
#include "terrain_editor.h"
#include "antialiasing.h"
#include "splash.h"
#include "audio.h"
#include "water.h"
#include "particles.h"
#include "mirrors.h"
#include "ducks.h"
#include "menu.h"
#include "config.h"

extern float g_HudScale;

// Variáveis de controle de execução
bool g_VsyncEnabled = true;  // Sincronização vertical (V-Sync) ativa por padrão
bool g_SplashActive = true;  // Bloqueia comandos de gameplay enquanto a splash screen está ativa
bool g_ShowPoleIDs  = false; // Exibe rótulos "#ID" acima dos postes e props próximos (alternável com F9)
bool g_DebugMode         = true;  // Habilita teclas F de debug, editores, IDs e métricas de FPS/AA
bool g_FreeCamAtmosphere = true;  // Mantém neblina e iluminação atmosférica na Câmera Livre (Shift+F11)
bool g_HideHud           = false; // Modo Cinema: oculta HUD e marcadores para gravação de trailer (H)

// Resoluções disponíveis detectadas do monitor primário
std::vector<ResolutionOption> g_AvailableResolutions;
int g_DesktopWidth  = 1280;
int g_DesktopHeight = 720;

// Configuração inicial do ônibus na cena (coordenadas do mapa e orientação em graus)
constexpr float BUS_INITIAL_X       = -683.8f;
constexpr float BUS_INITIAL_Z       = 392.0f;
constexpr float BUS_INITIAL_YAW_DEG = 0.0f;

// Variáveis globais de estado da janela e do modo de exibição
bool g_IsFullscreen   = true;
int  g_WindowedX      = 100;
int  g_WindowedY      = 100;
int  g_WindowedWidth  = 1280; // tamanho padrão ao sair do fullscreen pela 1ª vez
int  g_WindowedHeight = 720;

// ----------------------------------------------------------------------------
// Declarações de Funções Auxiliares de Renderização de Texto (textrendering.cpp)
// ----------------------------------------------------------------------------
void TextRendering_Init();
float TextRendering_LineHeight(GLFWwindow* window);
float TextRendering_CharWidth(GLFWwindow* window);
void TextRendering_PrintString(GLFWwindow* window, const std::string &str, float x, float y, float scale = 1.0f);
void TextRendering_ShowFramesPerSecond(GLFWwindow* window);
void TextRendering_ShowEngineInfo(GLFWwindow* window);

// ----------------------------------------------------------------------------
// Declarações de Callbacks GLFW
// ----------------------------------------------------------------------------
void FramebufferSizeCallback(GLFWwindow* window, int width, int height);
void ErrorCallback(int error, const char* description);
void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mode);
void MouseButtonCallback(GLFWwindow* window, int button, int action, int mods);
void CursorPosCallback(GLFWwindow* window, double xpos, double ypos);
void ScrollCallback(GLFWwindow* window, double xoffset, double yoffset);
void Correcao_KeyCallback(int key, int action, int mod);
void ToggleFullscreen(GLFWwindow* window);
void ApplyVideoMode(GLFWwindow* window, int width, int height, bool fullscreen);
void ApplyReflectionQuality(int quality);
void ApplyWaterQuality(int quality);
void ApplyDebugMode(bool enabled);
void ClearGameplayInputs();
void SetWorkingDirectoryToExecutable();

int main(int argc, char* argv[])
{
    // Todos os recursos (shaders, modelos, texturas, sons) são carregados com
    // caminhos relativos à pasta do executável ("../../src/shaders", "../../data").
    // Ajusta o diretório de trabalho para que o jogo rode de qualquer lugar.
    SetWorkingDirectoryToExecutable();

    // ------------------------------------------------------------------------
    // 1. Inicialização da GLFW e Criação da Janela
    // ------------------------------------------------------------------------
    int success = glfwInit();
    if (!success)
    {
        fprintf(stderr, "ERROR: glfwInit() failed.\n");
        std::exit(EXIT_FAILURE);
    }

    glfwSetErrorCallback(ErrorCallback);

    // Solicitamos um contexto OpenGL versão 3.3 Core Profile
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);

    #ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    #endif

    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

    // Obtém o monitor primário e seu modo de vídeo atual (desktop)
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);
    g_DesktopWidth  = mode->width;
    g_DesktopHeight = mode->height;

    // Lista resoluções suportadas pelo monitor com o mesmo aspect ratio do desktop (>= 800x600 e <= desktop)
    {
        const double desktopAspect = static_cast<double>(g_DesktopWidth) / static_cast<double>(g_DesktopHeight);
        int vmCount = 0;
        const GLFWvidmode* modes = glfwGetVideoModes(monitor, &vmCount);
        for (int i = 0; i < vmCount; ++i)
        {
            const int w = modes[i].width;
            const int h = modes[i].height;
            if (w < 800 || h < 600 || w > g_DesktopWidth || h > g_DesktopHeight)
                continue;
            const double aspect = static_cast<double>(w) / static_cast<double>(h);
            if (std::fabs(aspect - desktopAspect) > 0.03)
                continue;
            bool dup = false;
            for (const ResolutionOption& r : g_AvailableResolutions)
            {
                if (r.width == w && r.height == h) { dup = true; break; }
            }
            if (!dup)
                g_AvailableResolutions.push_back(ResolutionOption{ w, h });
        }
        bool hasDesktop = false;
        for (const ResolutionOption& r : g_AvailableResolutions)
        {
            if (r.width == g_DesktopWidth && r.height == g_DesktopHeight) { hasDesktop = true; break; }
        }
        if (!hasDesktop)
            g_AvailableResolutions.push_back(ResolutionOption{ g_DesktopWidth, g_DesktopHeight });
        std::sort(g_AvailableResolutions.begin(), g_AvailableResolutions.end(),
            [](const ResolutionOption& a, const ResolutionOption& b) {
                return (a.width != b.width) ? (a.width > b.width) : (a.height > b.height);
            });
    }

    // Carrega configurações salvas em <Documentos>/Branquinho/settings.cfg (padrão = resolução do desktop)
    Config_Load(g_Config, g_DesktopWidth, g_DesktopHeight);
    g_IsFullscreen = g_Config.fullscreen;
    g_VsyncEnabled = g_Config.vsync;
    g_DebugMode         = g_Config.debug_mode;
    g_HudScale          = g_Config.hud_scale;
    g_TerrainPbrEnabled = g_Config.terrain_pbr;
    if (g_Config.view_distance == 0)      g_TreeDrawRadius = kTreeRadiusLow;
    else if (g_Config.view_distance == 2) g_TreeDrawRadius = kTreeRadiusAll;
    else                                  g_TreeDrawRadius = kTreeRadiusMed;

    g_Config.resolution_width  = std::max(800, std::min(g_Config.resolution_width, g_DesktopWidth));
    g_Config.resolution_height = std::max(600, std::min(g_Config.resolution_height, g_DesktopHeight));

    g_WindowedWidth  = g_Config.resolution_width;
    g_WindowedHeight = g_Config.resolution_height;
    g_WindowedX      = std::max(0, (g_DesktopWidth - g_WindowedWidth) / 2);
    g_WindowedY      = std::max(30, (g_DesktopHeight - g_WindowedHeight) / 2);

    // Mantém o mesmo formato de cor do desktop
    glfwWindowHint(GLFW_RED_BITS, mode->redBits);
    glfwWindowHint(GLFW_GREEN_BITS, mode->greenBits);
    glfwWindowHint(GLFW_BLUE_BITS, mode->blueBits);
    glfwWindowHint(GLFW_AUTO_ICONIFY, GLFW_FALSE);

    GLFWwindow* window = glfwCreateWindow(
        g_WindowedWidth, g_WindowedHeight,
        "INF01047 - Branquinho Simulator", NULL, NULL);
    if (!window)
    {
        glfwTerminate();
        fprintf(stderr, "ERROR: glfwCreateWindow() failed.\n");
        std::exit(EXIT_FAILURE);
    }

    // Registramos os tratadores de eventos de entrada e tamanho de framebuffer
    glfwSetKeyCallback(window, KeyCallback);
    glfwSetMouseButtonCallback(window, MouseButtonCallback);
    glfwSetCursorPosCallback(window, CursorPosCallback);
    glfwSetScrollCallback(window, ScrollCallback);
    glfwSetFramebufferSizeCallback(window, FramebufferSizeCallback);

    // Definimos o contexto OpenGL da janela criada como o ativo na thread atual
    glfwMakeContextCurrent(window);

    // Carregamos todos os ponteiros de funções OpenGL 3.3 via GLAD
    gladLoadGLLoader((GLADloadproc)glfwGetProcAddress);

    // Exibe e foca a janela antes de aplicar fullscreen (evita que o DWM/Windows reverta o modo ao exibir)
    if (!g_IsFullscreen)
        glfwSetWindowPos(window, g_WindowedX, g_WindowedY);
    glfwShowWindow(window);
    glfwFocusWindow(window);
    glfwPollEvents();

    if (g_IsFullscreen)
        ApplyVideoMode(window, g_Config.resolution_width, g_Config.resolution_height, true);
    else
        glfwSwapInterval(g_VsyncEnabled ? 1 : 0);

    glfwPollEvents();

    // Garante sincronização imediata de viewport, câmera e subsistemas com o framebuffer real
    int fbWidth = 0, fbHeight = 0;
    glfwGetFramebufferSize(window, &fbWidth, &fbHeight);
    FramebufferSizeCallback(window, fbWidth, fbHeight);
    printf("Video: configurado %dx%d (%s), framebuffer real %dx%d\n",
           g_Config.resolution_width, g_Config.resolution_height,
           g_IsFullscreen ? "fullscreen" : "janela", fbWidth, fbHeight);

    // Exibimos informações da GPU no terminal para diagnóstico
    const GLubyte *vendor      = glGetString(GL_VENDOR);
    const GLubyte *renderer    = glGetString(GL_RENDERER);
    const GLubyte *glversion   = glGetString(GL_VERSION);
    const GLubyte *glslversion = glGetString(GL_SHADING_LANGUAGE_VERSION);
    printf("GPU: %s, %s, OpenGL %s, GLSL %s\n", vendor, renderer, glversion, glslversion);

    // ------------------------------------------------------------------------
    // 2. Splash Screens e Carregamento Assíncrono (Thread CPU + Upload Fatiado GPU)
    // ------------------------------------------------------------------------
    SplashScreen splash;
    splash.Init();

    // Compila e linka vertex e fragment shaders na thread principal antes do worker
    LoadShadersFromFiles();

    GLint maxTexSize = 8192;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTexSize);

    SceneAsyncLoader loader;
    loader.Start(static_cast<int>(maxTexSize));

    const double kSplash1Duration      = 5.0;
    const double kFadeDuration         = 0.35;
    const double kCompleteHoldDuration = 0.25;
    const float  kMaxBarSpeed          = 1.6f;

    // Fase 1: Splash inicial (INF + OpenGL em fundo branco, sem barra) por 3s enquanto carrega em segundo plano
    const double splash1Start = glfwGetTime();
    while (!glfwWindowShouldClose(window))
    {
        const double elapsed = glfwGetTime() - splash1Start;
        if (elapsed >= kSplash1Duration || loader.HasError())
            break;

        float alpha = 1.0f;
        if (elapsed < kFadeDuration)
            alpha = static_cast<float>(elapsed / kFadeDuration);
        else if (elapsed > kSplash1Duration - kFadeDuration)
            alpha = static_cast<float>(std::max(0.0, (kSplash1Duration - elapsed) / kFadeDuration));

        if (!loader.IsDone())
            loader.PumpGpuUploadStep();

        splash.Present(window, alpha);
    }

    // Fase 2: Segunda splash com barra de carregamento centralizada na parte inferior
    // (0%..80% carregamento assíncrono da cena; 80%..100% inicialização síncrona de módulos + menu)
    const double splash2Start = glfwGetTime();
    double lastTime           = splash2Start;
    float  displayedProgress  = 0.0f;

    while (!glfwWindowShouldClose(window))
    {
        const double now = glfwGetTime();
        const double dt  = std::max(0.0, now - lastTime);
        lastTime = now;

        if (!loader.IsDone())
            loader.PumpGpuUploadStep();

        if (loader.HasError())
        {
            fprintf(stderr, "ERROR: %s\n", loader.GetError().c_str());
            loader.CancelAndJoin();
            splash.Destroy();
            glfwTerminate();
            return EXIT_FAILURE;
        }

        const float targetProgress = loader.GetProgress() * 0.80f;
        if (displayedProgress < targetProgress)
            displayedProgress = std::min(targetProgress, displayedProgress + kMaxBarSpeed * static_cast<float>(dt));

        const float alpha = static_cast<float>(std::min(1.0, (now - splash2Start) / kFadeDuration));
        splash.PresentLoading(window, displayedProgress, alpha);

        if (loader.IsDone() && displayedProgress >= 0.799f)
            break;
    }

    if (glfwWindowShouldClose(window))
    {
        loader.CancelAndJoin();
        splash.Destroy();
        glfwTerminate();
        return 0;
    }

    std::unique_ptr<ObjModel> branquinhomodel = loader.TakeBusModel();
    g_Bus.position.x = BUS_INITIAL_X;
    g_Bus.position.z = BUS_INITIAL_Z;
    g_Bus.position.y = GetTerrainHeight(g_Bus.position.x, g_Bus.position.z);
    g_Bus.yaw        = BUS_INITIAL_YAW_DEG * (3.14159265f / 180.0f);
    g_Camera.theta   = g_Bus.yaw;   // câmera Orbit inicia na traseira do ônibus

    // Carrega os postes de iluminação do mapa (ou usa poste de fallback caso o arquivo não exista)
    if (!g_Lighting.LoadStreetLampsFromFile("../../data/terrain/lightpoles.txt"))
        g_Lighting.AddStreetLamp(glm::vec3(-3.2f, 0.0f, -2.0f), 3.14159265f / 2.0f);
    splash.PresentLoading(window, 0.83f, 1.0f);

    // Carrega catálogo e instâncias dos props 3D do cenário (paradas de ônibus, bancos, etc.)
    g_Props.Init("../../data/terrain/props_catalog.txt", "../../data/terrain/props.txt");
    g_Passengers.Init(g_Props, g_Lighting.GetTimeOfDayHours());
    splash.PresentLoading(window, 0.88f, 1.0f);

    // Inicializamos o subsistema de rasterização de fontes para o HUD e o sistema de áudio
    TextRendering_Init();
    g_Audio.Init("../../data/branquinho_v2/sound/");
    g_Audio.SetMuted(g_Config.audio_muted);
    g_Audio.SetVolume(g_Config.audio_volume);
    g_Audio.SetPaused(true);
    splash.PresentLoading(window, 0.92f, 1.0f);

    int curFbW = 800, curFbH = 600;
    glfwGetFramebufferSize(window, &curFbW, &curFbH);
    if (g_IsFullscreen && (curFbW != g_Config.resolution_width || curFbH != g_Config.resolution_height))
    {
        ApplyVideoMode(window, g_Config.resolution_width, g_Config.resolution_height, true);
        glfwPollEvents();
        glfwGetFramebufferSize(window, &curFbW, &curFbH);
    }
    g_AntiAliasing.Init(curFbW, curFbH);
    {
        const AAMode modes[5] = {
            AAMode::Off, AAMode::FXAA, AAMode::MSAA2x, AAMode::MSAA4x, AAMode::MSAA8x
        };
        if (g_Config.aa_mode >= 0 && g_Config.aa_mode <= 4)
            g_AntiAliasing.SetMode(modes[g_Config.aa_mode]);
    }
    g_Water.Init(curFbW, curFbH);
    g_Lighting.Resize(curFbW, curFbH);
    g_Skybox.Init("../../data/sky/");
    g_Smoke.Init();
    {
        glm::vec3 body_min(-1.27f, 0.39f, -8.37f), body_max(1.25f, 3.21f, 3.67f);
        auto body_it = g_VirtualScene.find("Carroceria");
        if (body_it != g_VirtualScene.end())
        {
            body_min = body_it->second.bbox_min;
            body_max = body_it->second.bbox_max;
        }
        g_Mirrors.Init(*branquinhomodel, body_min, body_max);

        // Patos nadando em rotas de Bézier na represa (precisam da malha da água já construída)
        g_Ducks.Init("../../data/duck/duck.obj", "../../data/duck/duck_routes.txt");
    }
    ApplyReflectionQuality(g_Config.reflections);
    ApplyWaterQuality(g_Config.water_quality);

    auto renderOpaqueScene = [&](const glm::mat4& pass_view,
                                 const glm::mat4& pass_projection,
                                 const glm::vec3& pass_cam_pos,
                                 const glm::vec4& tree_cull_source,
                                 const glm::vec3& active_focus_pos,
                                 bool             is_free_cam,
                                 bool             include_ghost,
                                 bool             reduced_detail,
                                 bool             is_water_refl,
                                 bool             fog_enabled,
                                 const glm::vec4& pass_clip_plane) {
        glUniformMatrix4fv(g_view_uniform, 1, GL_FALSE, glm::value_ptr(pass_view));
        glUniformMatrix4fv(g_projection_uniform, 1, GL_FALSE, glm::value_ptr(pass_projection));
        if (g_camera_pos_uniform >= 0)
            glUniform4f(g_camera_pos_uniform, pass_cam_pos.x, pass_cam_pos.y, pass_cam_pos.z, 1.0f);

        // Renderiza ônibus depois de atualizar a câmera (em Reflexos = Medio, pula o interior nas passadas de reflexo)
        const bool exterior_only = (reduced_detail || is_water_refl) && (g_Config.reflections == 1);
        g_Bus.Draw(*branquinhomodel, exterior_only);

        // Renderiza o terreno multi-material do Campus do Vale (chunks 64x64 + frustum culling + LOD)
        glm::mat4 model = Matrix_Translate(0.0f, 0.0f, 0.0f);
        glUniformMatrix4fv(g_model_uniform, 1, GL_FALSE, glm::value_ptr(model));
        glUniform1i(g_object_id_uniform, PLANE);
        DrawTerrain(pass_view, pass_projection, pass_cam_pos, reduced_detail, is_water_refl);

        // Renderiza o meio-fio 3D geométrico apenas no modo jogável (não sobre a foto satélite F10)
        if (!g_SatelliteTerrainMode)
            DrawRoadCurbs();

        // Alcance de renderização unificado (árvores, postes e prédios/props)
        float tree_r = g_TreeDrawRadius;
        float pole_r = 450.0f;
        float prop_r = 550.0f;
        if (g_TreeDrawRadius <= 0.0f)
        {
            pole_r = 0.0f;
            prop_r = 0.0f;
        }
        else if (g_TreeDrawRadius <= kTreeRadiusLow + 1.0f)
        {
            pole_r = 260.0f;
            prop_r = 320.0f;
        }

        // Renderiza as árvores 3D conforme o raio configurado (F6/F7/F8 ou Menu); em câmera livre (F11), o círculo acompanha a câmera
        DrawTreeForest(
            pass_view,
            pass_projection,
            pass_cam_pos,
            glm::vec3(tree_cull_source.x, tree_cull_source.y, tree_cull_source.z),
            reduced_detail ? ((tree_r <= 0.0f) ? 120.0f : std::min(tree_r, 120.0f)) : tree_r,
            reduced_detail,
            is_water_refl,
            fog_enabled,
            pass_clip_plane
        );
        if (!g_SatelliteTerrainMode)
            DrawTreelines();

        // Renderiza os postes de iluminação e suas lâmpadas superiores (com frustum culling e distância)
        g_Lighting.DrawLightPoles(pass_view, pass_projection, active_focus_pos, reduced_detail ? 220.0f : (is_free_cam ? 0.0f : pole_r));

        // Renderiza os props genéricos do cenário (prédios, paradas, etc.) e o preview do editor 3D
        g_Props.Draw(pass_view, pass_projection, active_focus_pos, reduced_detail ? 260.0f : (is_free_cam ? 0.0f : prop_r));

        // Patos sobre a represa (somente quando a água é renderizada; aparecem também no reflexo planar)
        if (!(g_HasSatelliteTexture && g_SatelliteTerrainMode) && g_Water.IsReady())
            g_Ducks.Draw(pass_cam_pos, reduced_detail ? 120.0f : 350.0f);
        if (include_ghost)
            g_Props.DrawGhostPreview();
    };

    // Pré-aquecimento silencioso da GPU (shaders solares/glare, FBOs e pipeline states) antes do menu inicial
    g_Lighting.WarmupGpu(curFbW, curFbH);
    splash.PresentLoading(window, 0.96f, 1.0f);
    {
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
        glFrontFace(GL_CCW);

        g_Bus.UpdatePos(0.0);
        g_Camera.UpdateOrbitCamera(0.0, g_Bus);
        g_Lighting.UpdateBusHeadlights(g_Bus.GetModelMatrix(), g_Bus.yaw, g_Bus.headlight_state, g_Bus.IsHighBeamActive());
        g_Lighting.UpdateBusRearLights(
            g_Bus.GetModelMatrix(), g_Bus.yaw,
            false, false, false, false, false
        );

        glm::vec4 w_cam_pos4, w_cam_dir4, w_cam_up4;
        g_Camera.GetCameraBasis(g_Bus, w_cam_pos4, w_cam_dir4, w_cam_up4);
        const glm::vec3 w_cam_pos(w_cam_pos4.x, w_cam_pos4.y, w_cam_pos4.z);
        const glm::vec3 w_focus_pos(g_Bus.position.x, g_Bus.position.y, g_Bus.position.z);
        const glm::mat4 w_view       = g_Camera.ComputeViewMatrix(g_Bus);
        const glm::mat4 w_projection = g_Camera.ComputeProjectionMatrix();
        const glm::vec3 w_sky_color  = g_Lighting.GetSkyColor();

        if (g_Mirrors.IsReady())
        {
            const glm::mat4 bus_M = g_Bus.GetModelMatrix();
            for (int i = 0; i < g_Mirrors.Count(); ++i)
            {
                glm::mat4 m_view, m_proj;
                glm::vec3 m_cam_pos;
                g_Mirrors.BeginPass(i, bus_M, m_view, m_proj, m_cam_pos, 0.0);
                glClearColor(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                glUseProgram(g_GpuProgramID);
                g_Lighting.ApplyUniforms(g_GpuProgramID, true, w_focus_pos);
                if (g_has_satellite_texture_uniform >= 0) glUniform1i(g_has_satellite_texture_uniform, 0);
                if (g_has_water_system_uniform >= 0)      glUniform1i(g_has_water_system_uniform, 0);
                if (g_clip_plane_uniform >= 0)            glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
                renderOpaqueScene(m_view, m_proj, m_cam_pos, g_Bus.position, w_focus_pos, false, false, true, false, true, glm::vec4(0.0f));
                g_Skybox.Draw(m_view, m_proj, g_Lighting, true, 0.0f);
                g_Lighting.DrawSunSkyDisc(m_view, m_proj);
                g_Mirrors.EndPass(i);
            }
        }

        const bool w_water_active = g_Water.IsReady();
        if (w_water_active && g_Water.config.enable_planar_reflection)
        {
            g_Water.BeginReflectionPass();
            glClearColor(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            glUseProgram(g_GpuProgramID);
            g_Lighting.ApplyUniforms(g_GpuProgramID, true, w_focus_pos);
            if (g_has_satellite_texture_uniform >= 0) glUniform1i(g_has_satellite_texture_uniform, 0);
            if (g_has_water_system_uniform >= 0)      glUniform1i(g_has_water_system_uniform, 1);
            const glm::vec4 w_refl_clip(0.0f, 1.0f, 0.0f, -g_Water.GetWaterPlaneY() + 0.12f);
            if (g_clip_plane_uniform >= 0)            glUniform4fv(g_clip_plane_uniform, 1, glm::value_ptr(w_refl_clip));
            glEnable(GL_CLIP_DISTANCE0);
            const glm::mat4 refl_view = g_Water.ComputeReflectionViewMatrix(g_Camera, g_Bus);
            const glm::vec3 refl_cam_pos(w_cam_pos.x, 2.0f * g_Water.GetWaterPlaneY() - w_cam_pos.y, w_cam_pos.z);
            renderOpaqueScene(refl_view, w_projection, refl_cam_pos, g_Bus.position, w_focus_pos, false, false, false, true, true, w_refl_clip);
            glDisable(GL_CLIP_DISTANCE0);
            g_Skybox.Draw(refl_view, w_projection, g_Lighting, true, 0.0f);
            g_Lighting.DrawSunSkyDisc(refl_view, w_projection);
            if (g_clip_plane_uniform >= 0) glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
            g_Water.EndReflectionPass();
        }

        g_AntiAliasing.BeginScenePass();
        glClearColor(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glUseProgram(g_GpuProgramID);
        g_Lighting.ApplyUniforms(g_GpuProgramID, true, w_focus_pos);
        if (g_has_satellite_texture_uniform >= 0) glUniform1i(g_has_satellite_texture_uniform, 0);
        if (g_has_water_system_uniform >= 0)      glUniform1i(g_has_water_system_uniform, w_water_active ? 1 : 0);
        if (g_clip_plane_uniform >= 0)            glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
        renderOpaqueScene(w_view, w_projection, w_cam_pos, g_Bus.position, w_focus_pos, false, false, false, false, true, glm::vec4(0.0f));
        g_Skybox.Draw(w_view, w_projection, g_Lighting, true, 0.0f);
        g_Lighting.DrawSunSkyDisc(w_view, w_projection);
        glUseProgram(g_GpuProgramID);
        if (w_water_active)
        {
            if (g_Water.config.enable_refraction)
            {
                g_Water.CaptureSceneRefraction(g_AntiAliasing.GetActiveSceneFbo(), g_AntiAliasing.GetWidth(), g_AntiAliasing.GetHeight());
                g_AntiAliasing.RebindSceneFbo();
            }
            g_Water.Draw(w_view, w_projection, w_cam_pos, g_Lighting, true, w_focus_pos,
                         g_Camera.use_perspective, g_Camera.nearplane, g_Camera.farplane);
            glUseProgram(g_GpuProgramID);
        }
        g_Bus.DrawGlass(*branquinhomodel);
        g_Smoke.Draw(w_view, w_projection, w_cam_pos, g_Lighting, g_Bus, true, w_focus_pos);
        g_Lighting.CaptureSunDepth(g_AntiAliasing.GetActiveSceneFbo(), g_AntiAliasing.GetWidth(), g_AntiAliasing.GetHeight(), w_view, w_projection);
        g_AntiAliasing.EndScenePass();
        g_Lighting.DrawSunPostEffects(window, w_view, w_projection);
        g_Lighting.DrawCameraLightGlare(window, w_view, w_projection, w_cam_pos);
        glUseProgram(0);
        glFinish();
    }

    g_Menu.Init(curFbW, curFbH);
    splash.PresentLoading(window, 1.0f, 1.0f);

    // Breve pausa com a barra em 100% mantendo a mesma imagem de fundo antes de exibir o menu inicial
    const double readyHoldStart = glfwGetTime();
    while (!glfwWindowShouldClose(window) && (glfwGetTime() - readyHoldStart) < 0.15)
        splash.PresentLoading(window, 1.0f, 1.0f);

    splash.Destroy();
    g_SplashActive = false;
    glfwSetWindowAttrib(window, GLFW_AUTO_ICONIFY, GLFW_TRUE);

    // ------------------------------------------------------------------------
    // 3. Configuração de Estado Global do OpenGL
    // ------------------------------------------------------------------------

    glDisable(GL_BLEND);

    // Habilitamos o teste de profundidade (Z-buffer) para visibilidade correta
    glEnable(GL_DEPTH_TEST);

    // Habilitamos o descarte de faces traseiras (Backface Culling) para ganho de desempenho
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    // ------------------------------------------------------------------------
    // 4. Loop Principal de Renderização (Game Loop)
    // ------------------------------------------------------------------------
    double prevTime = glfwGetTime();

    while (!glfwWindowShouldClose(window))
    {
        // Atualização da cinemática baseada no tempo decorrido (Delta T)
        double curTime = glfwGetTime();
        double deltaT = curTime - prevTime;
        prevTime = curTime;

        g_Menu.Update(deltaT);

        const bool menu_open = g_Menu.IsOpen();
        if (menu_open)
        {
            if (g_Camera.cursor_captured)
            {
                glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
                g_Camera.cursor_captured      = false;
                g_Camera.cursor_reset_pending = true;
                g_Camera.left_button_pressed  = false;
            }
            g_Audio.SetPaused(true);

            if (g_Menu.IsMainMenuFlow())
            {
                g_Menu.Render(window);
                glfwSwapBuffers(window);
                glfwPollEvents();
                continue;
            }
        }
        else
        {
            g_Audio.SetPaused(false);

            // Atualiza a física/cinemática do ônibus (ou reproduz rota gravada) e a câmera livre antes de calcular câmera e faróis.
            if (g_BusReplay.IsPlaying())
            {
                g_BusReplay.UpdatePlayback(deltaT, g_Bus, g_Audio);
            }
            else
            {
                // O acelerador só age com o motor ligado (tecla E).
                g_Bus.engine_on = g_Audio.IsEngineRunning();
                const bool electrical_on = (g_Audio.GetState() == BusAudio::Running || g_Audio.GetState() == BusAudio::Cranking);
                if (!electrical_on)
                    g_Bus.main_headlight_on = false;
                g_Bus.headlight_state = electrical_on ? (g_Bus.main_headlight_on ? 2 : 1) : 0;
                g_Bus.UpdatePos(deltaT);
            }
            g_Smoke.Update(deltaT, g_Bus);
            g_Camera.UpdateFreeCamera(deltaT);
            g_Camera.UpdateOrbitCamera(deltaT, g_Bus);
            g_Props.Update(window, deltaT, g_Camera, g_Bus);
            g_TerrainEditor.Update(window, deltaT, g_Camera);
            g_Water.Update(deltaT);
            if (!g_TerrainEditor.IsActive())
                g_Lighting.UpdateTime(deltaT);
            if (!g_BusReplay.IsPlaying())
            {
                g_Passengers.Update(deltaT, g_Lighting.GetTimeOfDayHours(), g_Bus, g_Props);
                g_Bus.UpdateDoors(deltaT); // segue os alvos de porta definidos pelo embarque/desembarque
                if (g_BusReplay.IsRecording())
                    g_BusReplay.UpdateRecording(deltaT, g_Bus);
            }

            // Oculta/captura o cursor nas câmeras Orbit, Bumper e Driver e o libera na câmera Livre
            g_Camera.ApplyCursorMode(window);
        }

        // Atualiza a posição e direção dos faróis frontais e luzes traseiras do ônibus
        g_Lighting.UpdateBusHeadlights(g_Bus.GetModelMatrix(), g_Bus.yaw, g_Bus.headlight_state, g_Bus.IsHighBeamActive());
        g_Lighting.UpdateBusRearLights(
            g_Bus.GetModelMatrix(),
            g_Bus.yaw,
            g_Bus.headlight_state == 2,
            g_Bus.IsBrakeLightActive(),
            g_Bus.IsReverseLightActive(),
            g_Bus.IsLeftBlinkerLit(),
            g_Bus.IsRightBlinkerLit()
        );

        // Parâmetros compartilhados de câmera, foco, iluminação e som
        bool is_free_cam       = (g_Camera.mode == Camera::Free);
        bool is_satellite_mode = (g_HasSatelliteTexture && g_SatelliteTerrainMode);
        bool water_active      = (!is_satellite_mode && g_Water.IsReady());
        const bool atmosphere_enabled = !is_satellite_mode && (!is_free_cam || g_FreeCamAtmosphere);
        glm::vec3 active_focus_pos = is_free_cam
            ? glm::vec3(g_Camera.free_position.x, g_Camera.free_position.y, g_Camera.free_position.z)
            : glm::vec3(g_Bus.position.x, g_Bus.position.y, g_Bus.position.z);

        glm::vec4 cam_pos4, cam_dir4, cam_up4;
        g_Camera.GetCameraBasis(g_Bus, cam_pos4, cam_dir4, cam_up4);
        glm::vec3 cam_pos(cam_pos4.x, cam_pos4.y, cam_pos4.z);

        // Dispara ripples reativos caso o ônibus toque a lâmina d'água
        static float s_BusRippleCooldown = 0.0f;
        s_BusRippleCooldown = std::max(0.0f, s_BusRippleCooldown - static_cast<float>(deltaT));
        // Só reage se o ônibus estiver na altura da lâmina d'água (não sobre a ponte)
        float bus_water_y = 0.0f;
        const bool bus_touches_water =
            g_Water.SampleSurfaceHeight(g_Bus.position.x, g_Bus.position.z, bus_water_y) &&
            g_Bus.position.y < bus_water_y + 0.5f;
        if (water_active && s_BusRippleCooldown <= 0.0f &&
            std::fabs(g_Bus.speed) > 0.25f && bus_touches_water)
        {
            float strength = std::min(1.6f, 0.45f + std::fabs(g_Bus.speed) * 0.12f);
            g_Water.AddRipple(g_Bus.position.x, g_Bus.position.z, strength);
            s_BusRippleCooldown = 0.18f;
        }

        // Patos: avançam nas rotas de Bézier, flutuam nas ondas/ripples (inclusive as do ônibus) e deixam esteira sutil (pontos de wake)
        if (!menu_open && water_active)
            g_Ducks.Update(deltaT, g_Water, cam_pos);

        glm::mat4 view       = g_Camera.ComputeViewMatrix(g_Bus);
        glm::mat4 projection = g_Camera.ComputeProjectionMatrix();

        // Atualiza o som do motor (RPM, carga, câmbio virtual) e sua posição relativa à câmera
        if (!menu_open)
        {
            g_Audio.Update(deltaT, g_Bus, view);

            // Ponteiros do painel: velocidade do ônibus e giro do motor (0 com o motor desligado)
            const float gauge_rpm = (g_Audio.GetState() == BusAudio::Off) ? 0.0f : g_Audio.GetRpm();
            g_Bus.UpdateGauges(deltaT, gauge_rpm);
        }

        glm::vec3 sky_color = g_Lighting.GetSkyColor();
        const glm::vec4& tree_cull_source = is_free_cam ? g_Camera.free_position : g_Bus.position;

        // 0. Passada dos retrovisores externos em FBO (atualiza alternadamente quando visíveis)
        static unsigned int s_MirrorFrame = 0;
        ++s_MirrorFrame;
        if (g_Mirrors.IsReady() && !is_satellite_mode)
        {
            const glm::mat4 bus_M = g_Bus.GetModelMatrix();
            for (int i = 0; i < g_Mirrors.Count(); ++i)
            {
                if (!g_Mirrors.ShouldRender(i, bus_M, cam_pos, s_MirrorFrame, curTime))
                    continue;
                glm::mat4 mirror_view, mirror_proj;
                glm::vec3 mirror_cam_pos;
                g_Mirrors.BeginPass(i, bus_M, mirror_view, mirror_proj, mirror_cam_pos, curTime);
                glClearColor(sky_color.r, sky_color.g, sky_color.b, 1.0f);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                glUseProgram(g_GpuProgramID);
                g_Lighting.ApplyUniforms(g_GpuProgramID, atmosphere_enabled, active_focus_pos);
                if (g_has_satellite_texture_uniform >= 0)
                    glUniform1i(g_has_satellite_texture_uniform, 0);
                if (g_has_water_system_uniform >= 0)
                    glUniform1i(g_has_water_system_uniform, 0);
                if (g_clip_plane_uniform >= 0)
                    glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
                renderOpaqueScene(mirror_view, mirror_proj, mirror_cam_pos, tree_cull_source, active_focus_pos, is_free_cam, false, true, false, atmosphere_enabled, glm::vec4(0.0f));
                g_Skybox.Draw(mirror_view, mirror_proj, g_Lighting, atmosphere_enabled, static_cast<float>(curTime));
                g_Lighting.DrawSunSkyDisc(mirror_view, mirror_proj);
                g_Mirrors.EndPass(i);
            }
        }

        // 1. Passada opcional de reflexo planar em FBO (espelha a câmera no plano do lago)
        if (water_active && g_Water.ShouldRenderPlanarReflection(cam_pos, curTime))
        {
            g_Water.BeginReflectionPass(curTime);
            glClearColor(sky_color.r, sky_color.g, sky_color.b, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            glUseProgram(g_GpuProgramID);
            g_Lighting.ApplyUniforms(g_GpuProgramID, atmosphere_enabled, active_focus_pos);
            if (g_has_satellite_texture_uniform >= 0)
                glUniform1i(g_has_satellite_texture_uniform, 0);
            if (g_has_water_system_uniform >= 0)
                glUniform1i(g_has_water_system_uniform, 1);
            const glm::vec4 water_clip(0.0f, 1.0f, 0.0f, -g_Water.GetWaterPlaneY() + 0.12f);
            if (g_clip_plane_uniform >= 0)
                glUniform4fv(g_clip_plane_uniform, 1, glm::value_ptr(water_clip));

            glEnable(GL_CLIP_DISTANCE0);
            glm::mat4 refl_view = g_Water.ComputeReflectionViewMatrix(g_Camera, g_Bus);
            glm::vec3 refl_cam_pos(cam_pos.x, 2.0f * g_Water.GetWaterPlaneY() - cam_pos.y, cam_pos.z);
            renderOpaqueScene(refl_view, projection, refl_cam_pos, tree_cull_source, active_focus_pos, is_free_cam, false, false, true, atmosphere_enabled, water_clip);
            glDisable(GL_CLIP_DISTANCE0);

            // Desenha o skybox e o disco solar no céu para aparecerem refletidos na superfície do lago
            g_Skybox.Draw(refl_view, projection, g_Lighting, atmosphere_enabled, static_cast<float>(curTime));
            g_Lighting.DrawSunSkyDisc(refl_view, projection);
            glUseProgram(g_GpuProgramID);

            if (g_clip_plane_uniform >= 0)
                glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);
            g_Water.EndReflectionPass();
        }

        // 2. Passada principal de cena opaca (para o FBO do modo de anti-aliasing ativo)
        g_AntiAliasing.BeginScenePass();

        glClearColor(sky_color.r, sky_color.g, sky_color.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glUseProgram(g_GpuProgramID);
        g_Lighting.ApplyUniforms(g_GpuProgramID, atmosphere_enabled, active_focus_pos);
        if (g_has_satellite_texture_uniform >= 0)
            glUniform1i(g_has_satellite_texture_uniform, is_satellite_mode ? 1 : 0);
        if (g_has_water_system_uniform >= 0)
            glUniform1i(g_has_water_system_uniform, water_active ? 1 : 0);
        if (g_clip_plane_uniform >= 0)
            glUniform4f(g_clip_plane_uniform, 0.0f, 0.0f, 0.0f, 0.0f);

        renderOpaqueScene(view, projection, cam_pos, tree_cull_source, active_focus_pos, is_free_cam, true, false, false, atmosphere_enabled, glm::vec4(0.0f));

        // Skybox HDR dinâmico + Sol visual no céu (z = 1.0, ocluídos por montanhas/prédios/árvores e visíveis através dos vidros/água)
        g_Skybox.Draw(view, projection, g_Lighting, atmosphere_enabled, static_cast<float>(curTime));
        g_Lighting.DrawSunSkyDisc(view, projection);
        glUseProgram(g_GpuProgramID);

        // 3. Captura cor + profundidade da cena opaca (se refração ativa) e renderiza a superfície da água
        if (water_active)
        {
            if (g_Water.config.enable_refraction)
            {
                g_Water.CaptureSceneRefraction(
                    g_AntiAliasing.GetActiveSceneFbo(),
                    g_AntiAliasing.GetWidth(),
                    g_AntiAliasing.GetHeight()
                );
                g_AntiAliasing.RebindSceneFbo();
            }

            g_Water.Draw(
                view,
                projection,
                cam_pos,
                g_Lighting,
                atmosphere_enabled,
                active_focus_pos,
                g_Camera.use_perspective,
                g_Camera.nearplane,
                g_Camera.farplane
            );

            glUseProgram(g_GpuProgramID);
        }

        // Vidros do ônibus por último: são translúcidos e precisam do resto da cena (incluindo água) já desenhado atrás deles
        g_Bus.DrawGlass(*branquinhomodel);

        // Partículas de fumaça dos pneus e escapamento (Option A + C)
        g_Smoke.Draw(
            view,
            projection,
            glm::vec3(cam_pos.x, cam_pos.y, cam_pos.z),
            g_Lighting,
            g_Bus,
            atmosphere_enabled,
            active_focus_pos
        );
        glUseProgram(g_GpuProgramID);

        // Marcador 3D luminoso estilo GTA PS2 no centro da próxima parada da rota
        if (!g_HideHud)
            g_Passengers.DrawStopGroundMarker(view, projection, g_Bus);

        // Overlay 3D do editor de terreno (anel do pincel e faixa de rua)
        if (g_TerrainEditor.IsActive())
            g_TerrainEditor.DrawOverlay(view, projection);

        // Captura depth da cena completa (incluindo vidros/árvores/prédios) para oclusão dos God Rays
        g_Lighting.CaptureSunDepth(
            g_AntiAliasing.GetActiveSceneFbo(),
            g_AntiAliasing.GetWidth(),
            g_AntiAliasing.GetHeight(),
            view,
            projection
        );

        // Finaliza a passada de cena (aplica FXAA ou faz blit do MSAA para o framebuffer 0)
        g_AntiAliasing.EndScenePass();

        // God Rays volumétricos e Lens Flare solar (ocluídos pelo depth) + glare de faróis/postes
        g_Lighting.DrawSunPostEffects(window, view, projection);
        g_Lighting.DrawCameraLightGlare(window, view, projection, glm::vec3(cam_pos.x, cam_pos.y, cam_pos.z));

        if (menu_open)
        {
            int pauseFbW = 0, pauseFbH = 0;
            glfwGetFramebufferSize(window, &pauseFbW, &pauseFbH);
            g_Menu.CaptureAndBlurBackground(pauseFbW, pauseFbH);
            g_Menu.Render(window);
            glfwSwapBuffers(window);
            glfwPollEvents();
            continue;
        }

        if (!g_HideHud)
        {
            // Ícones redondos semitransparentes de lotação/espera nas paradas e no ônibus
            g_Props.DrawStopPassengerBadges(window, view, projection, active_focus_pos, is_free_cam ? 140.0f : 80.0f);
            g_Bus.DrawPassengerBadge(window, view, projection, g_Camera.IsHudFixedCamera());
            g_Passengers.DrawNavArrowOverlay(window, view, g_Bus, g_Camera.IsHudFixedCamera());
            g_Passengers.DrawMissedStopWarning(window, g_Bus);

            // Exibe rótulos "#ID" flutuantes acima dos postes e props próximos quando Modo Debug estiver ativo (F9)
            if (g_DebugMode && g_ShowPoleIDs)
                g_Lighting.DrawLightPoleIDs(window, view, projection, active_focus_pos, is_free_cam ? 220.0f : 130.0f);

            if (g_DebugMode && (g_ShowPoleIDs || g_Props.IsEditorActive()))
                g_Props.DrawPropLabels(window, view, projection, active_focus_pos, is_free_cam ? 260.0f : 150.0f);

            if (g_DebugMode)
            {
                g_Props.DrawEditorHUD(window);
                g_TerrainEditor.DrawHUD(window);
                TextRendering_ShowFramesPerSecond(window);
            }

            TextRendering_ShowEngineInfo(window);
        }

        // Troca os buffers de tela (Double Buffering) para exibir o quadro renderizado
        glfwSwapBuffers(window);

        // Processa eventos da fila do sistema operacional (teclado, mouse, fechar janela)
        glfwPollEvents();
    }

    // Sincroniza configurações que podem ter sido alteradas via atalhos e salva em disco
    g_Config.fullscreen  = g_IsFullscreen;
    g_Config.vsync       = g_VsyncEnabled;
    g_Config.debug_mode  = g_DebugMode;
    g_Config.audio_muted = g_Audio.IsMuted();
    g_Config.hud_scale   = g_HudScale;
    g_Config.terrain_pbr = g_TerrainPbrEnabled;
    g_Config.aa_mode     = static_cast<int>(g_AntiAliasing.GetMode() == AAMode::Off ? 0 :
                           g_AntiAliasing.GetMode() == AAMode::FXAA ? 1 :
                           g_AntiAliasing.GetMode() == AAMode::MSAA2x ? 2 :
                           g_AntiAliasing.GetMode() == AAMode::MSAA4x ? 3 : 4);
    if (g_TreeDrawRadius <= 0.0f)                   g_Config.view_distance = 2;
    else if (g_TreeDrawRadius <= kTreeRadiusLow + 1.0f) g_Config.view_distance = 0;
    else                                            g_Config.view_distance = 1;
    Config_Save(g_Config);

    // Finalizamos e liberamos recursos de menu, iluminação, áudio, retrovisores, fumaça, água, AA e da GLFW
    g_Menu.Destroy();
    g_Props.Destroy();
    DestroyTreeImpostors();
    g_Skybox.Destroy();
    g_Lighting.Destroy();
    g_Audio.Shutdown();
    g_Mirrors.Destroy();
    g_Smoke.Destroy();
    g_Water.Destroy();
    g_AntiAliasing.Destroy();
    glfwTerminate();
    return 0;
}

// ----------------------------------------------------------------------------
// Implementações dos Callbacks GLFW
// ----------------------------------------------------------------------------

void FramebufferSizeCallback(GLFWwindow* window, int width, int height)
{
    if (width <= 0 || height <= 0)
        return;

    // Mapeamento das coordenadas normalizadas de dispositivo (NDC) para pixels da tela
    glViewport(0, 0, width, height);

    // Atualiza a razão de aspecto da câmera, os FBOs de anti-aliasing, água e menu
    g_Camera.SetScreenRatio(width, height);
    g_AntiAliasing.Resize(width, height);
    g_Water.Resize(width, height);
    g_Lighting.Resize(width, height);
    g_Menu.Resize(width, height);
}

void MouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
{
    if (g_SplashActive)
        return;

    double xpos, ypos;
    glfwGetCursorPos(window, &xpos, &ypos);

    if (g_Menu.IsOpen())
    {
        g_Menu.OnMouseButton(window, button, action, xpos, ypos);
        return;
    }

    // Encaminha cliques de mouse para o menu/editor de terreno primeiro; se clicou no menu UI, não gira a câmera
    if (g_TerrainEditor.IsActive())
    {
        if (g_TerrainEditor.OnMouseButton(window, button, action, mods, xpos, ypos, g_Camera))
            return;
    }
    g_Camera.OnMouseButton(button, action, mods, xpos, ypos);
    if (g_Props.IsEditorActive())
        g_Props.OnMouseButton(window, button, action, mods, xpos, ypos, g_Camera, g_Bus);
}

void CursorPosCallback(GLFWwindow* window, double xpos, double ypos)
{
    if (g_SplashActive)
        return;

    if (g_Menu.IsOpen())
    {
        g_Menu.OnCursorPos(window, xpos, ypos);
        return;
    }

    // Encaminha a movimentação do cursor para atualizar ângulos theta/phi da câmera Look-At e raycast do editor
    g_Props.OnCursorPos(xpos, ypos);
    g_TerrainEditor.OnCursorPos(xpos, ypos);
    g_Camera.OnCursorPos(xpos, ypos);
}

void ScrollCallback(GLFWwindow* window, double xoffset, double yoffset)
{
    if (g_SplashActive)
        return;

    if (g_Menu.IsOpen())
    {
        g_Menu.OnScroll(yoffset);
        return;
    }

    if (g_Props.IsEditorActive() && g_Camera.mode == Camera::Free)
        g_Props.OnScroll(window, yoffset);
    else if (g_TerrainEditor.IsActive() && g_Camera.mode == Camera::Free)
        g_TerrainEditor.OnScroll(yoffset);
    else
        g_Camera.OnScroll(xoffset, yoffset);
}

void ClearGameplayInputs()
{
    g_Bus.keyW = g_Bus.keyA = g_Bus.keyS = g_Bus.keyD = g_Bus.keySpace = false;
    g_Camera.keyW = g_Camera.keyA = g_Camera.keyS = g_Camera.keyD = false;
    g_Camera.keySpace = g_Camera.keyX = g_Camera.keyShift = false;
    g_Camera.left_button_pressed = false;
}

void ApplyReflectionQuality(int quality)
{
    if (quality < 0) quality = 0;
    if (quality > 2) quality = 2;
    g_Config.reflections = quality;

    if (quality == 0)
    {
        g_Mirrors.SetEnabled(false);
        g_Water.config.enable_planar_reflection = false;
    }
    else if (quality == 1)
    {
        g_Mirrors.SetEnabled(true);
        g_Mirrors.SetMaxFps(30.0f);
        g_Water.config.enable_planar_reflection = true;
    }
    else
    {
        g_Mirrors.SetEnabled(true);
        g_Mirrors.SetMaxFps(0.0f);
        g_Water.config.enable_planar_reflection = true;
    }
}

void ApplyWaterQuality(int quality)
{
    if (quality < 0) quality = 0;
    if (quality > 2) quality = 2;
    g_Config.water_quality = quality;
    g_Water.SetQuality(quality);
    g_Water.config.enable_planar_reflection = (g_Config.reflections > 0);
}

void ApplyDebugMode(bool enabled)
{
    g_DebugMode = enabled;
    if (!enabled)
    {
        if (g_Props.IsEditorActive())
            g_Props.ToggleEditor();
        if (g_TerrainEditor.IsActive())
            g_TerrainEditor.CloseEditor();
        if (g_Camera.mode == Camera::Free)
            g_Camera.ToggleFreeCamera(g_Bus.GetCenterGlobal());
        g_ShowPoleIDs            = false;
        g_SatelliteTerrainMode   = false;
        g_Camera.use_perspective = true;
    }
    printf("Modo Debug: %s\n", g_DebugMode ? "ATIVADO" : "DESATIVADO");
}

static int FindBestRefreshRate(GLFWmonitor* monitor, int width, int height, int preferredRefresh)
{
    if (!monitor)
        return GLFW_DONT_CARE;

    int vmCount = 0;
    const GLFWvidmode* modes = glfwGetVideoModes(monitor, &vmCount);
    int bestRefresh = -1;
    for (int i = 0; i < vmCount; ++i)
    {
        if (modes[i].width == width && modes[i].height == height)
        {
            if (modes[i].refreshRate == preferredRefresh)
                return preferredRefresh;
            if (modes[i].refreshRate > bestRefresh)
                bestRefresh = modes[i].refreshRate;
        }
    }
    return (bestRefresh > 0) ? bestRefresh : GLFW_DONT_CARE;
}

void ApplyVideoMode(GLFWwindow* window, int width, int height, bool fullscreen)
{
    width  = std::max(800, std::min(width, g_DesktopWidth));
    height = std::max(600, std::min(height, g_DesktopHeight));

    g_Config.resolution_width  = width;
    g_Config.resolution_height = height;
    g_Config.fullscreen        = fullscreen;
    g_IsFullscreen             = fullscreen;

    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* mode = glfwGetVideoMode(monitor);

    if (fullscreen)
    {
        int targetRefresh = FindBestRefreshRate(monitor, width, height, mode ? mode->refreshRate : GLFW_DONT_CARE);
        glfwSetWindowMonitor(window, monitor, 0, 0, width, height, targetRefresh);
    }
    else
    {
        g_WindowedWidth  = width;
        g_WindowedHeight = height;
        g_WindowedX      = std::max(0, (g_DesktopWidth - width) / 2);
        g_WindowedY      = std::max(30, (g_DesktopHeight - height) / 2);
        glfwSetWindowMonitor(window, nullptr, g_WindowedX, g_WindowedY, width, height, 0);
    }

    // Reaplica V-Sync, pois alguns drivers resetam ao trocar de modo
    glfwSwapInterval(g_VsyncEnabled ? 1 : 0);

    int fbW = 0, fbH = 0;
    glfwGetFramebufferSize(window, &fbW, &fbH);
    FramebufferSizeCallback(window, fbW, fbH);
}

void ToggleFullscreen(GLFWwindow* window)
{
    ApplyVideoMode(window, g_Config.resolution_width, g_Config.resolution_height, !g_IsFullscreen);
    Config_Save(g_Config);
}

void KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mod)
{
    // ========================================================================
    // Não modifique esta chamada! Utilizada para correção automatizada do laboratório.
    Correcao_KeyCallback(key, action, mod);
    // ========================================================================

    // Shift + ESC fecha a janela da aplicação a qualquer momento (inclusive durante a splash screen); Alt + F4 também fecha pelo sistema
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS && (mod & GLFW_MOD_SHIFT))
        glfwSetWindowShouldClose(window, GL_TRUE);

    // Alt + Enter alterna entre modo tela cheia e modo janela a qualquer momento (inclusive na splash screen)
    if ((key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER) &&
        action == GLFW_PRESS &&
        (mod & GLFW_MOD_ALT))
    {
        ToggleFullscreen(window);
        return;
    }

    if (g_SplashActive)
        return;

    if (g_Menu.IsOpen())
    {
        g_Menu.OnKey(window, key, action);
        return;
    }

    // ESC em jogo abre o menu de pausa
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
    {
        ClearGameplayInputs();
        g_Menu.OpenPauseMenu();
        g_Audio.SetPaused(true);
        return;
    }

    // Encaminha teclas J e K para o controle da posição do Sol (desativado durante o Editor de Terreno F5)
    if (!g_TerrainEditor.IsActive())
        g_Lighting.OnKey(key, action);

    // Tecla E liga/desliga o motor do ônibus; tecla M liga/desliga o som
    if (!g_TerrainEditor.IsActive() || key != GLFW_KEY_E)
        g_Audio.OnKey(key, action);

    // Ctrl+S salva props ou terreno quando o respectivo editor 3D está ativo
    if (g_Props.IsEditorActive() && key == GLFW_KEY_S && (mod & GLFW_MOD_CONTROL))
    {
        g_Props.OnKey(window, key, action, mod, g_Camera, g_Bus);
        return;
    }
    if (g_TerrainEditor.IsActive() && key == GLFW_KEY_S && (mod & GLFW_MOD_CONTROL))
    {
        g_TerrainEditor.OnKey(window, key, action, mod);
        return;
    }

    // No modo de câmera livre, WASD + Space/X/Shift movimentam a câmera; demais teclas (L, P) continuam controlando o ônibus
    if (g_Camera.mode == Camera::Free &&
        (key == GLFW_KEY_W || key == GLFW_KEY_A || key == GLFW_KEY_S || key == GLFW_KEY_D ||
         key == GLFW_KEY_SPACE || key == GLFW_KEY_X ||
         key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT))
    {
        g_Camera.OnKey(key, action);
    }
    else
    {
        // Encaminha teclas de movimentação (W, A, S, D), freio de mão (Espaço), piscas (1, 2, 3) e faróis (L, P)
        const bool editor_num_key = (g_TerrainEditor.IsActive() || g_Props.IsEditorActive()) &&
                                    (key == GLFW_KEY_1 || key == GLFW_KEY_2 || key == GLFW_KEY_3);
        if (!editor_num_key && !g_BusReplay.IsPlaying())
            g_Bus.OnKey(key, action);
    }

    if (g_Props.IsEditorActive())
        g_Props.OnKey(window, key, action, mod, g_Camera, g_Bus);
    if (g_TerrainEditor.IsActive())
        g_TerrainEditor.OnKey(window, key, action, mod);

    if (g_DebugMode)
    {
        // Tecla F3 recarrega props.txt, lightpoles.txt e trees.txt do disco em tempo real
        if (key == GLFW_KEY_F3 && action == GLFW_PRESS)
        {
            g_Props.ReloadAllEditable();
            g_Passengers.SyncStopsWithProps(g_Props, g_Lighting.GetTimeOfDayHours());
        }

        // Tecla F4 alterna o Editor 3D de Props no simulador
        if (key == GLFW_KEY_F4 && action == GLFW_PRESS)
        {
            if (g_TerrainEditor.IsActive())
                g_TerrainEditor.CloseEditor();
            g_Props.ToggleEditor();
        }

        // Tecla F5 alterna o Editor de Terreno e Ruas in-game
        if (key == GLFW_KEY_F5 && action == GLFW_PRESS)
        {
            if (g_Props.IsEditorActive())
                g_Props.ToggleEditor();
            g_TerrainEditor.ToggleEditor();
        }

        // Teclas F6 / F7 / F8 alternam o alcance de renderização das árvores 3D
        if (key == GLFW_KEY_F6 && action == GLFW_PRESS)
        {
            g_TreeDrawRadius = kTreeRadiusLow;
            printf("Arvores (F6): Circulo reduzido (raio %.0fm - maior performance).\n", g_TreeDrawRadius);
        }
        if (key == GLFW_KEY_F7 && action == GLFW_PRESS)
        {
            g_TreeDrawRadius = kTreeRadiusMed;
            printf("Arvores (F7): Circulo padrao (raio %.0fm).\n", g_TreeDrawRadius);
        }
        if (key == GLFW_KEY_F8 && action == GLFW_PRESS)
        {
            g_TreeDrawRadius = kTreeRadiusAll;
            printf("Arvores (F8): 100%% das arvores (%zu instancias, sem culling de raio).\n", GetTotalTreeCount());
        }

        // Tecla F9 alterna exibição dos IDs flutuantes dos postes e props
        if (key == GLFW_KEY_F9 && action == GLFW_PRESS)
        {
            g_ShowPoleIDs = !g_ShowPoleIDs;
            printf("IDs dos postes (F9): %s\n", g_ShowPoleIDs ? "ATIVADOS" : "OCULTOS");
        }

        // Tecla F10 alterna o terreno entre o modo jogável (multi-material) e a imagem de satélite
        if (key == GLFW_KEY_F10 && action == GLFW_PRESS)
        {
            if (g_HasSatelliteTexture)
            {
                g_SatelliteTerrainMode = !g_SatelliteTerrainMode;
                printf("Terreno: %s\n", g_SatelliteTerrainMode ? "Imagem de satelite (F10)" : "Modo jogavel (F10)");
            }
            else
            {
                printf("Terreno: satelite_2012_low.png nao encontrada.\n");
            }
        }

        // Tecla F11 ativa/desativa apenas a câmera livre, sem alterar o terreno (Shift+F11 alterna neblina/atmosfera)
        if (key == GLFW_KEY_F11 && action == GLFW_PRESS)
        {
            if (mod & GLFW_MOD_SHIFT)
            {
                g_FreeCamAtmosphere = !g_FreeCamAtmosphere;
                printf("Atmosfera na Camera Livre (Shift+F11): %s\n", g_FreeCamAtmosphere ? "ATIVADA" : "DESATIVADA");
            }
            else
            {
                g_Bus.keyW = g_Bus.keyA = g_Bus.keyS = g_Bus.keyD = false;
                g_Camera.ToggleFreeCamera(g_Bus.GetCenterGlobal());
            }
        }

        // Tecla F12 alterna o modo de Anti-Aliasing (FXAA -> MSAA 2x -> MSAA 4x -> MSAA 8x -> OFF)
        if (key == GLFW_KEY_F12 && action == GLFW_PRESS)
            g_AntiAliasing.CycleMode();

        // Tecla O alterna entre Projeção Perspectiva e Projeção Ortográfica (tecla P reservada para Luz Alta)
        if (key == GLFW_KEY_O && action == GLFW_PRESS)
            g_Camera.use_perspective = !g_Camera.use_perspective;

        // Tecla R recarrega os arquivos de shader em tempo de execução (Hot-Reload)
        if (key == GLFW_KEY_R && action == GLFW_PRESS)
        {
            LoadShadersFromFiles();
            g_Lighting.InvalidateUniformCache();
            g_AntiAliasing.ReloadShaders();
            g_Water.ReloadShaders();
            g_Smoke.ReloadShaders();
            g_Skybox.ReloadShaders();
            ReloadTreeImpostorShader();
            g_Ducks.ReloadRoutes(); // recarrega data/duck/duck_routes.txt (edição das curvas de Bézier)
            fprintf(stdout, "Shaders recarregados com sucesso!\n");
            fflush(stdout);
        }
    }

    // Controles de gravação/replay de rota (F1, F2, Shift+F2) e Modo Cinema (H)
    if (!g_Props.IsEditorActive() && !g_TerrainEditor.IsActive())
    {
        if (key == GLFW_KEY_F1 && action == GLFW_PRESS)
        {
            if (g_BusReplay.IsPlaying())
                g_BusReplay.StopPlayback(g_Bus);
            g_BusReplay.ToggleRecording(g_Bus);
        }
        if (key == GLFW_KEY_F2 && action == GLFW_PRESS)
        {
            if (mod & GLFW_MOD_SHIFT)
                g_BusReplay.ToggleLoop();
            else
                g_BusReplay.TogglePlayback(g_Bus, g_Audio);
        }
        if (key == GLFW_KEY_H && action == GLFW_PRESS)
        {
            g_HideHud = !g_HideHud;
            printf("Modo Cinema / Ocultar HUD (H): %s\n", g_HideHud ? "ATIVADO" : "DESATIVADO");
        }
    }

    // Tecla V alterna V-Sync (Sincronização Vertical com o monitor)
    if (key == GLFW_KEY_V && action == GLFW_PRESS)
    {
        g_VsyncEnabled = !g_VsyncEnabled;
        glfwSwapInterval(g_VsyncEnabled ? 1 : 0);
        printf("V-Sync: %s\n", g_VsyncEnabled ? "ATIVADO" : "DESATIVADO");
    }

    // Tecla C alterna as câmeras orbit -> bumper -> driver (motorista)
    if (key == GLFW_KEY_C && action == GLFW_PRESS){
        g_Camera.ToggleCameraMode();
    }

    // Tecla / alterna exibição da flecha 3D verde de navegação para a próxima parada
    const char* key_name = glfwGetKeyName(key, scancode);
    if (action == GLFW_PRESS &&
        (key == GLFW_KEY_SLASH || key == GLFW_KEY_KP_DIVIDE ||
         (key_name != nullptr && key_name[0] == '/' && key_name[1] == '\0')))
    {
        g_Passengers.ToggleNavArrow();
    }
}

void ErrorCallback(int error, const char* description)
{
    fprintf(stderr, "ERROR: GLFW: %s\n", description);
}

// ----------------------------------------------------------------------------
// Medição e Exibição da Taxa de Quadros por Segundo (Frames Per Second - FPS)
// ----------------------------------------------------------------------------
void TextRendering_ShowFramesPerSecond(GLFWwindow* window)
{
    static float old_seconds = (float)glfwGetTime();
    static int   ellapsed_frames = 0;
    static float current_fps = 0.0f;
    static char  buffer[50] = "?? fps [VSync ON]";
    static int   numchars = 17;

    ellapsed_frames += 1;

    float seconds = (float)glfwGetTime();
    float ellapsed_seconds = seconds - old_seconds;

    // Atualiza a medição de FPS uma vez a cada segundo
    if (ellapsed_seconds > 1.0f)
    {
        current_fps = ellapsed_frames / ellapsed_seconds;
        old_seconds = seconds;
        ellapsed_frames = 0;
    }

    numchars = snprintf(buffer, sizeof(buffer), "%.1f fps [VSync %s]", current_fps, g_VsyncEnabled ? "ON" : "OFF");

    float lineheight = TextRendering_LineHeight(window);
    float charwidth = TextRendering_CharWidth(window);

    TextRendering_PrintString(window, buffer, 1.0f - (numchars + 1) * charwidth, 1.0f - lineheight, 1.0f);

    char aa_buf[48];
    int  aa_len = snprintf(aa_buf, sizeof(aa_buf), "AA: %s (F12)", g_AntiAliasing.GetModeLabel());
    TextRendering_PrintString(window, aa_buf, 1.0f - (aa_len + 1) * charwidth, 1.0f - 2.0f * lineheight, 1.0f);
}

// ----------------------------------------------------------------------------
// Exibição do estado do motor (RPM, marcha do câmbio automático e som)
// ----------------------------------------------------------------------------
void TextRendering_ShowEngineInfo(GLFWwindow* window)
{
    float lineheight = TextRendering_LineHeight(window);
    float charwidth  = TextRendering_CharWidth(window);

    float next_hud_row = g_DebugMode ? 3.0f : 1.0f;

    char buf[64];
    int  len = 0;
    switch (g_Audio.GetState())
    {
        case BusAudio::Running:
            len = snprintf(buf, sizeof(buf), "Motor: %4.0f rpm %c%d (E)",
                           g_Audio.GetRpm(), g_Bus.gear > 0 ? 'D' : 'R', g_Bus.gear > 0 ? g_Audio.GetGear() : 1);
            break;
        case BusAudio::Cranking: len = snprintf(buf, sizeof(buf), "Motor: partida (E)");    break;
        case BusAudio::Stopping:
        case BusAudio::Off:      len = snprintf(buf, sizeof(buf), "Motor: desligado (E)");  break;
    }
    TextRendering_PrintString(window, buf, 1.0f - (len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    const char* sound = !g_Audio.HasDevice() ? "Som: indisponivel" : (g_Audio.IsMuted() ? "Som: MUDO (M)" : "Som: ON (M)");
    len = (int)strlen(sound);
    TextRendering_PrintString(window, sound, 1.0f - (len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    char time_buf[64];
    std::string time_str = g_Lighting.GetFormattedTime();
    int time_len = snprintf(time_buf, sizeof(time_buf), "Hora: %s [%s] (T)",
                            time_str.c_str(), g_Lighting.GetTimeModeLabel());
    TextRendering_PrintString(window, time_buf, 1.0f - (time_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    if (g_Bus.handbrake_engaged)
    {
        const char* hb = "Freio de mao: ON (Espaco)";
        int hb_len = (int)strlen(hb);
        TextRendering_PrintString(window, hb, 1.0f - (hb_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
        next_hud_row += 1.0f;
    }

    if (g_Bus.is_at_bus_stop)
    {
        char stop_buf[80];
        const int parada_id = g_Passengers.GetActiveStopParadaId();
        int stop_len = 0;
        if (parada_id >= 0)
        {
            if (g_Passengers.IsDoorDelayActive())
                stop_len = snprintf(stop_buf, sizeof(stop_buf), "Parada #%d | Aguardando...", parada_id);
            else if (g_Passengers.IsServicingStop())
                stop_len = snprintf(stop_buf, sizeof(stop_buf), "Parada #%d | Sub:%d Desc:%d",
                                    parada_id, g_Passengers.GetActiveStopWaitingCount(), g_Passengers.GetActiveStopAlightingCount());
            else
                stop_len = snprintf(stop_buf, sizeof(stop_buf), "Na parada: #%d", parada_id);
        }
        else
        {
            stop_len = snprintf(stop_buf, sizeof(stop_buf), "Na parada: #%d", g_Bus.stop_status.stop_id);
        }
        TextRendering_PrintString(window, stop_buf, 1.0f - (stop_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
        next_hud_row += 1.0f;
    }

    if (g_BusReplay.IsRecording())
    {
        char rec_buf[64];
        int rec_len = snprintf(rec_buf, sizeof(rec_buf), "REC %.1fs (F1: Parar)", g_BusReplay.GetElapsedTime());
        TextRendering_PrintString(window, rec_buf, 1.0f - (rec_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    }
    else if (g_BusReplay.IsPlaying())
    {
        char rep_buf[80];
        int rep_len = snprintf(
            rep_buf, sizeof(rep_buf),
            "REPLAY %.1f/%.1fs%s (F2: Parar)",
            g_BusReplay.GetElapsedTime(),
            g_BusReplay.GetDuration(),
            g_BusReplay.IsLoopEnabled() ? " [LOOP]" : ""
        );
        TextRendering_PrintString(window, rep_buf, 1.0f - (rep_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    }
}

// ----------------------------------------------------------------------------
// Ajusta o diretório de trabalho para a pasta onde está o executável.
// Os headers do sistema ficam no fim do arquivo para que suas macros
// (ex.: min/max, near/far, PlaySound) não interfiram no restante do código.
// ----------------------------------------------------------------------------
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

void SetWorkingDirectoryToExecutable()
{
    wchar_t path[MAX_PATH];
    DWORD len = GetModuleFileNameW(NULL, path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH)
        return;
    while (len > 0 && path[len - 1] != L'\\' && path[len - 1] != L'/')
        --len;
    if (len == 0)
        return;
    path[len] = L'\0';
    if (!SetCurrentDirectoryW(path))
        fprintf(stderr, "WARNING: nao foi possivel mudar o diretorio de trabalho para a pasta do executavel.\n");
}
#elif defined(__linux__)
#include <unistd.h>
#include <climits>

void SetWorkingDirectoryToExecutable()
{
    char path[PATH_MAX];
    ssize_t len = readlink("/proc/self/exe", path, sizeof(path) - 1);
    if (len <= 0)
        return;
    path[len] = '\0';
    char* slash = strrchr(path, '/');
    if (slash == NULL)
        return;
    *slash = '\0';
    if (chdir(path) != 0)
        fprintf(stderr, "WARNING: nao foi possivel mudar o diretorio de trabalho para a pasta do executavel.\n");
}
#else
void SetWorkingDirectoryToExecutable() {}
#endif
