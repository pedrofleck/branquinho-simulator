// ============================================================================
// main.cpp - Ponto de Entrada do Simulador "Branquinho: Rota do Vale"
//
// Universidade Federal do Rio Grande do Sul - Instituto de Informática
// INF01047 Computação Gráfica e Visualização I - Prof. Eduardo Gastal
//
// Responsável por orquestrar a execução da aplicação gráfica:
//   1. Inicialização da SDL, da janela e do dispositivo Vulkan (platform::, gfx::InitializeDevice);
//   2. Entrada por ações (input::) e eventos da janela (platform::PumpEvents);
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

#include <glm/gtc/type_ptr.hpp>

// Headers locais do projeto
#include "matrices.h"
#include "scene.h"
#include "camera.h"
#include "bus.h"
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
#include "input/input.h"
#include "platform/platform.h"
#include "config.h"
#include "gfx/uniform_buffer.h"
#include "gfx/object_uniforms.h"
#include "gfx/render_state.h"
#include "gfx/render_target.h"
#include "gfx/device.h"
#include "gfx/program.h"
#include "gfx/texture.h"

extern float g_HudScale;

// Variáveis de controle de execução
bool g_VsyncEnabled = true;  // Sincronização vertical (V-Sync) ativa por padrão
bool g_ShowPoleIDs  = false; // Exibe rótulos "#ID" acima dos postes e props próximos (alternável com F9)
bool g_DebugMode    = true;  // Habilita teclas F de debug, editores, IDs e métricas de FPS/AA

// Movimento da câmera livre do quadro (preenchido por HandleGameplayInput)
static Camera::FreeMove s_FreeMove;

// Configuração inicial do ônibus na cena (coordenadas do mapa e orientação em graus)
constexpr float BUS_INITIAL_X       = -683.8f;
constexpr float BUS_INITIAL_Z       = 392.0f;
constexpr float BUS_INITIAL_YAW_DEG = 0.0f;

// ----------------------------------------------------------------------------
// Declarações de Funções Auxiliares de Renderização de Texto (textrendering.cpp)
// ----------------------------------------------------------------------------
void TextRendering_Init();
float TextRendering_LineHeight();
float TextRendering_CharWidth();
void TextRendering_PrintString(const std::string &str, float x, float y, float scale = 1.0f);
void TextRendering_ShowFramesPerSecond();
void TextRendering_ShowEngineInfo();

// ----------------------------------------------------------------------------
// Janela e entrada
// ----------------------------------------------------------------------------
void OnPixelSizeChanged(int width, int height);
void HandleSystemActions();
void HandleGameplayInput();
void HandleMouseEvents(bool menu_open);
void ToggleFullscreen();
platform::WindowMode ConfiguredWindowMode();
void ApplyWindowMode(platform::WindowMode mode);
void ApplyExclusiveResolution(platform::Resolution resolution);
void ApplyRenderScale(float scale);
void UpdateHudScale();
void ApplyReflectionQuality(int quality);
void ApplyWaterQuality(int quality);
void ApplyDebugMode(bool enabled);

int main(int argc, char* argv[])
{
    // Todos os recursos (shaders, modelos, texturas, sons) são carregados com
    // caminhos relativos à pasta do executável ("../../src/shaders", "../../data").
    // Ajusta o diretório de trabalho para que o jogo rode de qualquer lugar.
    platform::SetWorkingDirectoryToExecutable();

    // ------------------------------------------------------------------------
    // 1. SDL, configurações, janela e dispositivo Vulkan
    // ------------------------------------------------------------------------
    if (!platform::Init())
        std::exit(EXIT_FAILURE);

    // Carrega configurações salvas (Windows: %LOCALAPPDATA%\Branquinho\settings.cfg)
    Config_Load(g_Config);
    g_VsyncEnabled      = g_Config.vsync;
    g_DebugMode         = g_Config.debug_mode;
    g_TerrainPbrEnabled = g_Config.terrain_pbr;
    if (g_Config.view_distance == 0)      g_TreeDrawRadius = kTreeRadiusLow;
    else if (g_Config.view_distance == 2) g_TreeDrawRadius = kTreeRadiusAll;
    else                                  g_TreeDrawRadius = kTreeRadiusMed;

    // Janela redimensionável que volta ao último tamanho e posição, ou tela cheia (sem borda ou exclusiva)
    platform::WindowPlacement placement;
    placement.width        = g_Config.window_width;
    placement.height       = g_Config.window_height;
    placement.x            = g_Config.window_x;
    placement.y            = g_Config.window_y;
    placement.has_position = g_Config.window_has_position;
    placement.maximized    = g_Config.window_maximized;
    if (!platform::CreateMainWindow("Branquinho: Rota do Vale", placement, ConfiguredWindowMode(),
                                    platform::Resolution{ g_Config.exclusive_width, g_Config.exclusive_height }))
    {
        platform::Shutdown();
        std::exit(EXIT_FAILURE);
    }
    platform::SetPixelSizeChangedHandler(OnPixelSizeChanged);
    UpdateHudScale();

    // Entrada por ações: teclado, mouse e controles (conexão a quente, mapeamentos extras opcionais)
    input::Init();

    // Cria o dispositivo Vulkan e a swapchain da janela
    if (!gfx::InitializeDevice(platform::GetNativeWindow()))
    {
        fprintf(stderr, "ERROR: falha ao inicializar o Vulkan (ver mensagens acima).\n");
        platform::Shutdown();
        std::exit(EXIT_FAILURE);
    }
    gfx::SetVsync(g_VsyncEnabled);

    // Sincroniza viewport, câmera e subsistemas com o tamanho real da janela
    int fbWidth = 0, fbHeight = 0;
    platform::GetWindowPixelSize(fbWidth, fbHeight);
    OnPixelSizeChanged(fbWidth, fbHeight);
    {
        const platform::WindowMode mode = platform::GetWindowMode();
        printf("Video: %s, %dx%d pixels (escala do monitor %.2f)\n",
               mode == platform::WindowMode::Exclusive  ? "tela cheia exclusiva" :
               mode == platform::WindowMode::Borderless ? "tela cheia sem borda" : "janela",
               fbWidth, fbHeight, platform::GetDisplayScale());
    }

    // Exibimos informações da GPU no terminal para diagnóstico
    const gfx::DeviceInfo gpu = gfx::GetDeviceInfo();
    printf("GPU: %s, %s, %s, %s\n", gpu.vendor.c_str(), gpu.renderer.c_str(), gpu.api.c_str(), gpu.shading_language.c_str());

    // ------------------------------------------------------------------------
    // 2. Splash Screens e Carregamento Assíncrono (Thread CPU + Upload Fatiado GPU)
    // ------------------------------------------------------------------------
    SplashScreen splash;
    splash.Init();

    // Compila e linka vertex e fragment shaders na thread principal antes do worker
    LoadShadersFromFiles();

    const int maxTexSize = gfx::GetMaxTextureSize();

    SceneAsyncLoader loader;
    loader.Start(static_cast<int>(maxTexSize));

    const double kSplash1Duration      = 5.0;
    const double kFadeDuration         = 0.35;
    const double kCompleteHoldDuration = 0.25;
    const float  kMaxBarSpeed          = 1.6f;

    // Fase 1: Splash inicial (logos INF e UFRGS em fundo branco, sem barra) por 5s enquanto carrega em segundo plano
    // Durante as telas de abertura só valem os atalhos do sistema (sair, tela cheia)
    auto pumpSplashInput = [&](double dt) {
        platform::PumpEvents();
        input::Update(dt);
        HandleSystemActions();
    };

    const double splash1Start = platform::Now();
    double splash1Last = 0.0;
    while (!platform::QuitRequested())
    {
        const double elapsed = platform::Now() - splash1Start;
        pumpSplashInput(elapsed - splash1Last);
        splash1Last = elapsed;
        if (elapsed >= kSplash1Duration || loader.HasError())
            break;

        float alpha = 1.0f;
        if (elapsed < kFadeDuration)
            alpha = static_cast<float>(elapsed / kFadeDuration);
        else if (elapsed > kSplash1Duration - kFadeDuration)
            alpha = static_cast<float>(std::max(0.0, (kSplash1Duration - elapsed) / kFadeDuration));

        if (!loader.IsDone())
            loader.PumpGpuUploadStep();

        splash.Present(alpha);
    }

    // Fase 2: Segunda splash com barra de carregamento centralizada na parte inferior
    // (0%..80% carregamento assíncrono da cena; 80%..100% inicialização síncrona de módulos + menu)
    const double splash2Start = platform::Now();
    double lastTime           = splash2Start;
    float  displayedProgress  = 0.0f;

    while (!platform::QuitRequested())
    {
        const double now = platform::Now();
        const double dt  = std::max(0.0, now - lastTime);
        lastTime = now;
        pumpSplashInput(dt);

        if (!loader.IsDone())
            loader.PumpGpuUploadStep();

        if (loader.HasError())
        {
            fprintf(stderr, "ERROR: %s\n", loader.GetError().c_str());
            loader.CancelAndJoin();
            splash.Destroy();
            gfx::ShutdownDevice();
            input::Shutdown();
            platform::Shutdown();
            return EXIT_FAILURE;
        }

        const float targetProgress = loader.GetProgress() * 0.80f;
        if (displayedProgress < targetProgress)
            displayedProgress = std::min(targetProgress, displayedProgress + kMaxBarSpeed * static_cast<float>(dt));

        const float alpha = static_cast<float>(std::min(1.0, (now - splash2Start) / kFadeDuration));
        splash.PresentLoading(displayedProgress, alpha);

        if (loader.IsDone() && displayedProgress >= 0.799f)
            break;
    }

    if (platform::QuitRequested())
    {
        loader.CancelAndJoin();
        splash.Destroy();
        gfx::ShutdownDevice();
        input::Shutdown();
        platform::Shutdown();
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
    splash.PresentLoading(0.83f, 1.0f);

    // Carrega catálogo e instâncias dos props 3D do cenário (paradas de ônibus, bancos, etc.)
    g_Props.Init("../../data/terrain/props_catalog.txt", "../../data/terrain/props.txt");
    g_Passengers.Init(g_Props, g_Lighting.GetTimeOfDayHours());
    splash.PresentLoading(0.88f, 1.0f);

    // Inicializamos o subsistema de rasterização de fontes para o HUD e o sistema de áudio
    TextRendering_Init();
    g_Audio.Init("../../data/branquinho/sound/");
    g_Audio.SetMuted(g_Config.audio_muted);
    g_Audio.SetVolume(g_Config.audio_volume);
    g_Audio.SetPaused(true);
    splash.PresentLoading(0.92f, 1.0f);

    int curFbW = 800, curFbH = 600;
    platform::GetWindowPixelSize(curFbW, curFbH);
    // Cena na resolução interna (janela x escala de renderização); água e Sol a acompanham
    int sceneW = curFbW, sceneH = curFbH;
    AntiAliasing::ComputeRenderSize(curFbW, curFbH, g_Config.render_scale, sceneW, sceneH);
    g_AntiAliasing.Init(curFbW, curFbH, g_Config.render_scale);
    {
        const AAMode modes[5] = {
            AAMode::Off, AAMode::FXAA, AAMode::MSAA2x, AAMode::MSAA4x, AAMode::MSAA8x
        };
        if (g_Config.aa_mode >= 0 && g_Config.aa_mode <= 4)
            g_AntiAliasing.SetMode(modes[g_Config.aa_mode]);
    }
    g_Water.Init(sceneW, sceneH);
    g_Lighting.Resize(sceneW, sceneH);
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
                                 const glm::vec4& pass_clip_plane) {
        // Câmera da passada (view, projection, posição e plano de recorte) para todos os shaders da cena
        gfx::UploadCameraBlock(pass_view, pass_projection, pass_cam_pos, pass_clip_plane);

        // Renderiza ônibus depois de atualizar a câmera (em Reflexos = Medio, pula o interior nas passadas de reflexo)
        const bool exterior_only = (reduced_detail || is_water_refl) && (g_Config.reflections == 1);
        g_Bus.Draw(*branquinhomodel, exterior_only);

        // Renderiza o terreno multi-material do Campus do Vale (chunks 64x64 + frustum culling + LOD)
        glm::mat4 model = Matrix_Translate(0.0f, 0.0f, 0.0f);
        gfx::SetModelMatrix(model);
        gfx::SetObjectId(PLANE);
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
            is_water_refl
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
    g_Lighting.WarmupGpu(sceneW, sceneH);
    splash.PresentLoading(0.96f, 1.0f);
    {
        gfx::SetBlendMode(gfx::BlendMode::Opaque);
        gfx::SetDepthTest(true);
        gfx::SetCullMode(gfx::CullMode::Back);
        gfx::InitRenderState();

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
                gfx::Clear(true, true, glm::vec4(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f));
                gfx::UseProgram(g_GpuProgramID);
                g_Lighting.UploadUniformBlock(true, w_focus_pos);
                gfx::SetSatelliteTerrain(false);
                gfx::SetWaterSystemActive(false);
                renderOpaqueScene(m_view, m_proj, m_cam_pos, g_Bus.position, w_focus_pos, false, false, true, false, glm::vec4(0.0f));
                g_Skybox.Draw(m_view, m_proj, g_Lighting, true, 0.0f);
                g_Lighting.DrawSunSkyDisc(m_view, m_proj);
                g_Mirrors.EndPass(i);
            }
        }

        const bool w_water_active = g_Water.IsReady();
        if (w_water_active && g_Water.config.enable_planar_reflection)
        {
            g_Water.BeginReflectionPass();
            gfx::Clear(true, true, glm::vec4(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f));
            gfx::UseProgram(g_GpuProgramID);
            g_Lighting.UploadUniformBlock(true, w_focus_pos);
            gfx::SetSatelliteTerrain(false);
            gfx::SetWaterSystemActive(true);
            const glm::vec4 w_refl_clip(0.0f, 1.0f, 0.0f, -g_Water.GetWaterPlaneY() + 0.12f);
            gfx::SetClipPlaneEnabled(true);
            const glm::mat4 refl_view = g_Water.ComputeReflectionViewMatrix(g_Camera, g_Bus);
            const glm::vec3 refl_cam_pos(w_cam_pos.x, 2.0f * g_Water.GetWaterPlaneY() - w_cam_pos.y, w_cam_pos.z);
            renderOpaqueScene(refl_view, w_projection, refl_cam_pos, g_Bus.position, w_focus_pos, false, false, false, true, w_refl_clip);
            gfx::SetClipPlaneEnabled(false);
            g_Skybox.Draw(refl_view, w_projection, g_Lighting, true, 0.0f);
            g_Lighting.DrawSunSkyDisc(refl_view, w_projection);
            g_Water.EndReflectionPass();
        }

        g_AntiAliasing.BeginScenePass();
        gfx::Clear(true, true, glm::vec4(w_sky_color.r, w_sky_color.g, w_sky_color.b, 1.0f));
        gfx::UseProgram(g_GpuProgramID);
        g_Lighting.UploadUniformBlock(true, w_focus_pos);
        gfx::SetSatelliteTerrain(false);
        gfx::SetWaterSystemActive(w_water_active);
        renderOpaqueScene(w_view, w_projection, w_cam_pos, g_Bus.position, w_focus_pos, false, false, false, false, glm::vec4(0.0f));
        g_Skybox.Draw(w_view, w_projection, g_Lighting, true, 0.0f);
        g_Lighting.DrawSunSkyDisc(w_view, w_projection);
        gfx::UseProgram(g_GpuProgramID);
        if (w_water_active)
        {
            if (g_Water.config.enable_refraction)
            {
                g_Water.CaptureSceneRefraction(g_AntiAliasing.GetActiveSceneTarget(), g_AntiAliasing.GetWidth(), g_AntiAliasing.GetHeight());
                g_AntiAliasing.RebindSceneFbo();
            }
            g_Water.Draw(w_view, w_projection, w_cam_pos, g_Lighting, true, w_focus_pos,
                         g_Camera.use_perspective, g_Camera.nearplane, g_Camera.farplane);
            gfx::UseProgram(g_GpuProgramID);
        }
        g_Bus.DrawGlass(*branquinhomodel);
        g_Smoke.Draw(w_view, w_projection, w_cam_pos, g_Lighting, g_Bus, true, w_focus_pos);
        g_Lighting.CaptureSunDepth(g_AntiAliasing.GetActiveSceneTarget(), g_AntiAliasing.GetWidth(), g_AntiAliasing.GetHeight(), w_view, w_projection);
        g_AntiAliasing.EndScenePass();
        g_Lighting.DrawSunPostEffects(w_view, w_projection);
        g_Lighting.DrawCameraLightGlare(w_view, w_projection, w_cam_pos);
        gfx::UseProgram(gfx::ProgramHandle());
        gfx::WaitIdle();
    }

    g_Menu.Init(curFbW, curFbH);
    splash.PresentLoading(1.0f, 1.0f);

    // Breve pausa com a barra em 100% mantendo a mesma imagem de fundo antes de exibir o menu inicial
    const double readyHoldStart = platform::Now();
    while (!platform::QuitRequested() && (platform::Now() - readyHoldStart) < 0.15)
    {
        pumpSplashInput(0.0);
        splash.PresentLoading(1.0f, 1.0f);
    }

    splash.Destroy();

    // ------------------------------------------------------------------------
    // 3. Configuração do estado global de renderização
    // ------------------------------------------------------------------------

    gfx::SetBlendMode(gfx::BlendMode::Opaque);

    // Habilitamos o teste de profundidade (Z-buffer) para visibilidade correta
    gfx::SetDepthTest(true);

    // Habilitamos o descarte de faces traseiras (Backface Culling) para ganho de desempenho
    gfx::SetCullMode(gfx::CullMode::Back);
    gfx::InitRenderState();

    // ------------------------------------------------------------------------
    // 4. Loop Principal de Renderização (Game Loop)
    // ------------------------------------------------------------------------
    double prevTime = platform::Now();

    while (!platform::QuitRequested())
    {
        // Eventos do sistema (teclado, mouse, controles, janela)
        platform::PumpEvents();

        // Minimizada: não há o que desenhar; espera sem consumir CPU nem acumular Δt
        if (platform::IsMinimized())
        {
            g_Audio.SetPaused(true);
            platform::Sleep(50);
            prevTime = platform::Now();
            continue;
        }

        // HUD automática acompanha a escala do monitor (a janela pode mudar de monitor)
        UpdateHudScale();

        // Atualização da cinemática baseada no tempo decorrido (Delta T)
        double curTime = platform::Now();
        double deltaT = curTime - prevTime;
        prevTime = curTime;

        // Entrada do quadro. Com o menu aberto só valem as ações de UI; fechado, as de jogo
        // (que podem abrir o menu).
        input::Update(deltaT);
        HandleSystemActions();
        g_Menu.Update(deltaT);
        const bool menu_was_open = g_Menu.IsOpen();
        HandleMouseEvents(menu_was_open);
        if (menu_was_open)
            g_Menu.HandleInput();
        else
            HandleGameplayInput();

        // Ao abrir ou fechar o menu, o que estava pressionado não vaza para o outro contexto
        const bool menu_open = g_Menu.IsOpen();
        static bool s_PrevMenuOpen = true;
        if (menu_open != s_PrevMenuOpen)
            input::SuppressHeldUntilRelease();
        s_PrevMenuOpen = menu_open;

        // Mouse relativo (cursor oculto e preso) nas câmeras Orbit, Bumper e Driver; cursor
        // visível nos menus e na câmera livre
        platform::SetRelativeMouseMode(!menu_open && g_Camera.WantsRelativeMouse());

        if (menu_open)
        {
            g_Camera.left_button_pressed = false;
            g_Audio.SetPaused(true);

            if (g_Menu.IsMainMenuFlow())
            {
                g_Menu.Render();
                gfx::Present();
                continue;
            }
        }
        else
        {
            g_Audio.SetPaused(false);

            // Atualiza a física/cinemática do ônibus e a câmera livre (se ativa) antes de calcular câmera e faróis.
            // O acelerador só age com o motor ligado (tecla E).
            g_Bus.engine_on       = g_Audio.IsEngineRunning();
            g_Bus.engine_cranking = (g_Audio.GetState() == BusAudio::Cranking);
            const bool electrical_on = (g_Audio.GetState() == BusAudio::Running || g_Audio.GetState() == BusAudio::Cranking);
            if (!electrical_on)
                g_Bus.main_headlight_on = false;
            g_Bus.headlight_state = electrical_on ? (g_Bus.main_headlight_on ? 2 : 1) : 0;
            g_Bus.UpdatePos(deltaT);
            g_Smoke.Update(deltaT, g_Bus);
            g_Camera.UpdateFreeCamera(deltaT, s_FreeMove);
            g_Camera.UpdateOrbitCamera(deltaT, g_Bus);
            g_Props.Update(deltaT, g_Camera, g_Bus);
            g_TerrainEditor.Update(deltaT, g_Camera);
            g_Water.Update(deltaT);
            if (!g_TerrainEditor.IsActive())
                g_Lighting.UpdateTime(deltaT);
            g_Passengers.Update(deltaT, g_Lighting.GetTimeOfDayHours(), g_Bus, g_Props);
            g_Bus.UpdateDoors(deltaT); // segue os alvos de porta definidos pelo embarque/desembarque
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

        // Atualiza o som do motor (RPM e carga do motor simulado) e sua posição relativa à câmera
        if (!menu_open)
        {
            g_Audio.Update(deltaT, g_Bus, view);

            // Ponteiros do painel: velocidade do ônibus e giro do motor simulado (0 parado)
            g_Bus.UpdateGauges(deltaT, g_Bus.engine_rpm);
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
                gfx::Clear(true, true, glm::vec4(sky_color.r, sky_color.g, sky_color.b, 1.0f));
                gfx::UseProgram(g_GpuProgramID);
                g_Lighting.UploadUniformBlock(!is_free_cam, active_focus_pos);
                gfx::SetSatelliteTerrain(false);
                gfx::SetWaterSystemActive(false);
                renderOpaqueScene(mirror_view, mirror_proj, mirror_cam_pos, tree_cull_source, active_focus_pos, is_free_cam, false, true, false, glm::vec4(0.0f));
                g_Skybox.Draw(mirror_view, mirror_proj, g_Lighting, !is_free_cam, static_cast<float>(curTime));
                g_Lighting.DrawSunSkyDisc(mirror_view, mirror_proj);
                g_Mirrors.EndPass(i);
            }
        }

        // 1. Passada opcional de reflexo planar em FBO (espelha a câmera no plano do lago)
        if (water_active && g_Water.ShouldRenderPlanarReflection(cam_pos, curTime))
        {
            g_Water.BeginReflectionPass(curTime);
            gfx::Clear(true, true, glm::vec4(sky_color.r, sky_color.g, sky_color.b, 1.0f));

            gfx::UseProgram(g_GpuProgramID);
            g_Lighting.UploadUniformBlock(!is_free_cam, active_focus_pos);
            gfx::SetSatelliteTerrain(false);
            gfx::SetWaterSystemActive(true);
            const glm::vec4 water_clip(0.0f, 1.0f, 0.0f, -g_Water.GetWaterPlaneY() + 0.12f);

            gfx::SetClipPlaneEnabled(true);
            glm::mat4 refl_view = g_Water.ComputeReflectionViewMatrix(g_Camera, g_Bus);
            glm::vec3 refl_cam_pos(cam_pos.x, 2.0f * g_Water.GetWaterPlaneY() - cam_pos.y, cam_pos.z);
            renderOpaqueScene(refl_view, projection, refl_cam_pos, tree_cull_source, active_focus_pos, is_free_cam, false, false, true, water_clip);
            gfx::SetClipPlaneEnabled(false);

            // Desenha o skybox e o disco solar no céu para aparecerem refletidos na superfície do lago
            g_Skybox.Draw(refl_view, projection, g_Lighting, !is_free_cam, static_cast<float>(curTime));
            g_Lighting.DrawSunSkyDisc(refl_view, projection);
            gfx::UseProgram(g_GpuProgramID);

            g_Water.EndReflectionPass();
        }

        // 2. Passada principal de cena opaca (para o FBO do modo de anti-aliasing ativo)
        g_AntiAliasing.BeginScenePass();

        gfx::Clear(true, true, glm::vec4(sky_color.r, sky_color.g, sky_color.b, 1.0f));

        gfx::UseProgram(g_GpuProgramID);
        g_Lighting.UploadUniformBlock(!is_free_cam && !is_satellite_mode, active_focus_pos);
        gfx::SetSatelliteTerrain(is_satellite_mode);
        gfx::SetWaterSystemActive(water_active);

        renderOpaqueScene(view, projection, cam_pos, tree_cull_source, active_focus_pos, is_free_cam, true, false, false, glm::vec4(0.0f));

        // Skybox HDR dinâmico + Sol visual no céu (z = 1.0, ocluídos por montanhas/prédios/árvores e visíveis através dos vidros/água)
        g_Skybox.Draw(view, projection, g_Lighting, !is_free_cam && !is_satellite_mode, static_cast<float>(curTime));
        g_Lighting.DrawSunSkyDisc(view, projection);
        gfx::UseProgram(g_GpuProgramID);

        // 3. Captura cor + profundidade da cena opaca (se refração ativa) e renderiza a superfície da água
        if (water_active)
        {
            if (g_Water.config.enable_refraction)
            {
                g_Water.CaptureSceneRefraction(
                    g_AntiAliasing.GetActiveSceneTarget(),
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
                !is_free_cam,
                active_focus_pos,
                g_Camera.use_perspective,
                g_Camera.nearplane,
                g_Camera.farplane
            );

            gfx::UseProgram(g_GpuProgramID);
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
            !is_free_cam && !is_satellite_mode,
            active_focus_pos
        );
        gfx::UseProgram(g_GpuProgramID);

        // Marcador 3D luminoso estilo GTA PS2 no centro da próxima parada da rota
        g_Passengers.DrawStopGroundMarker(view, projection, g_Bus);

        // Overlay 3D do editor de terreno (anel do pincel e faixa de rua)
        if (g_TerrainEditor.IsActive())
            g_TerrainEditor.DrawOverlay(view, projection);

        // Captura depth da cena completa (incluindo vidros/árvores/prédios) para oclusão dos God Rays
        g_Lighting.CaptureSunDepth(
            g_AntiAliasing.GetActiveSceneTarget(),
            g_AntiAliasing.GetWidth(),
            g_AntiAliasing.GetHeight(),
            view,
            projection
        );

        // Finaliza a passada de cena (aplica FXAA ou faz blit do MSAA para o framebuffer 0)
        g_AntiAliasing.EndScenePass();

        // God Rays volumétricos e Lens Flare solar (ocluídos pelo depth) + glare de faróis/postes
        g_Lighting.DrawSunPostEffects(view, projection);
        g_Lighting.DrawCameraLightGlare(view, projection, glm::vec3(cam_pos.x, cam_pos.y, cam_pos.z));

        if (menu_open)
        {
            int pauseFbW = 0, pauseFbH = 0;
            platform::GetWindowPixelSize(pauseFbW, pauseFbH);
            g_Menu.CaptureAndBlurBackground(pauseFbW, pauseFbH);
            g_Menu.Render();
            gfx::Present();
            continue;
        }

        // Ícones redondos semitransparentes de lotação/espera nas paradas e no ônibus
        g_Props.DrawStopPassengerBadges(view, projection, active_focus_pos, is_free_cam ? 140.0f : 80.0f);
        g_Bus.DrawPassengerBadge(view, projection, g_Camera.IsHudFixedCamera());
        g_Passengers.DrawNavArrowOverlay(view, g_Bus, g_Camera.IsHudFixedCamera());
        g_Passengers.DrawMissedStopWarning(g_Bus);

        // Exibe rótulos "#ID" flutuantes acima dos postes e props próximos quando Modo Debug estiver ativo (F9)
        if (g_DebugMode && g_ShowPoleIDs)
            g_Lighting.DrawLightPoleIDs(view, projection, active_focus_pos, is_free_cam ? 220.0f : 130.0f);

        if (g_DebugMode && (g_ShowPoleIDs || g_Props.IsEditorActive()))
            g_Props.DrawPropLabels(view, projection, active_focus_pos, is_free_cam ? 260.0f : 150.0f);

        if (g_DebugMode)
        {
            g_Props.DrawEditorHUD();
            g_TerrainEditor.DrawHUD();
            TextRendering_ShowFramesPerSecond();
        }

        TextRendering_ShowEngineInfo();

        // Termina o quadro e o exibe na janela
        gfx::Present();
    }

    // Sincroniza configurações que podem ter sido alteradas via atalhos e salva em disco
    g_Config.fullscreen  = platform::IsFullscreen();
    {
        const platform::WindowPlacement wp = platform::GetWindowedPlacement();
        g_Config.window_width        = wp.width;
        g_Config.window_height       = wp.height;
        g_Config.window_x            = wp.x;
        g_Config.window_y            = wp.y;
        g_Config.window_has_position = wp.has_position;
        g_Config.window_maximized    = wp.maximized;
    }
    g_Config.vsync       = g_VsyncEnabled;
    g_Config.debug_mode  = g_DebugMode;
    g_Config.audio_muted = g_Audio.IsMuted();
    g_Config.terrain_pbr = g_TerrainPbrEnabled;
    g_Config.aa_mode     = static_cast<int>(g_AntiAliasing.GetMode() == AAMode::Off ? 0 :
                           g_AntiAliasing.GetMode() == AAMode::FXAA ? 1 :
                           g_AntiAliasing.GetMode() == AAMode::MSAA2x ? 2 :
                           g_AntiAliasing.GetMode() == AAMode::MSAA4x ? 3 : 4);
    if (g_TreeDrawRadius <= 0.0f)                   g_Config.view_distance = 2;
    else if (g_TreeDrawRadius <= kTreeRadiusLow + 1.0f) g_Config.view_distance = 0;
    else                                            g_Config.view_distance = 1;
    Config_Save(g_Config);

    // Finalizamos e liberamos recursos de menu, iluminação, áudio, retrovisores, fumaça, água, AA e da janela
    g_Menu.Destroy();
    g_Props.Destroy();
    DestroyTreeImpostors();
    g_Skybox.Destroy();
    g_Lighting.Destroy();
    gfx::DestroySharedUniformBuffers();
    g_Audio.Shutdown();
    input::Shutdown();
    g_Mirrors.Destroy();
    g_Smoke.Destroy();
    g_Water.Destroy();
    g_AntiAliasing.Destroy();
    gfx::ShutdownDevice();
    platform::Shutdown();
    return 0;
}

// ----------------------------------------------------------------------------
// Janela e mouse
// ----------------------------------------------------------------------------

// Tamanho da janela em pixels mudou (redimensionar, tela cheia, mudança de monitor)
void OnPixelSizeChanged(int width, int height)
{
    if (width <= 0 || height <= 0)
        return;

    // Mapeamento das coordenadas normalizadas de dispositivo (NDC) para pixels da tela
    gfx::SetViewport(0, 0, width, height);

    // Razão de aspecto da câmera, alvo da cena, menu; água e Sol seguem a resolução interna da cena
    g_Camera.SetScreenRatio(width, height);
    g_AntiAliasing.Resize(width, height);
    int scene_w = width, scene_h = height;
    AntiAliasing::ComputeRenderSize(width, height, g_Config.render_scale, scene_w, scene_h);
    g_Water.Resize(scene_w, scene_h);
    g_Lighting.Resize(scene_w, scene_h);
    g_Menu.Resize(width, height);
}

// Eventos de mouse do quadro: menu aberto, ou editores e câmera em jogo
void HandleMouseEvents(bool menu_open)
{
    for (const input::MouseEvent& e : input::MouseEvents())
    {
        switch (e.type)
        {
        case input::MouseEvent::Type::Move:
            if (menu_open)
            {
                g_Menu.OnCursorPos(e.x, e.y);
                break;
            }
            g_Props.OnCursorPos(e.x, e.y);
            g_TerrainEditor.OnCursorPos(e.x, e.y);
            g_Camera.OnMouseMotion(e.dx, e.dy);
            break;

        case input::MouseEvent::Type::Button:
            if (menu_open)
            {
                g_Menu.OnMouseButton(e.button, e.down, e.x, e.y);
                break;
            }
            // Clique no painel do editor de terreno não gira a câmera
            if (g_TerrainEditor.IsActive() &&
                g_TerrainEditor.OnMouseButton(e.button, e.down, e.x, e.y, g_Camera))
                break;
            g_Camera.OnMouseButton(e.button, e.down);
            if (g_Props.IsEditorActive())
                g_Props.OnMouseButton(e.button, e.down, e.x, e.y, g_Camera, g_Bus);
            break;

        case input::MouseEvent::Type::Wheel:
            if (menu_open)
                g_Menu.OnScroll(e.wheel);
            else if (g_Props.IsEditorActive() && g_Camera.mode == Camera::Free)
                g_Props.OnScroll(e.wheel);
            else if (g_TerrainEditor.IsActive() && g_Camera.mode == Camera::Free)
                g_TerrainEditor.OnScroll(e.wheel);
            else
                g_Camera.OnScroll(0.0, e.wheel);
            break;
        }
    }
}

// Escala da HUD: a do monitor no modo automático (hud_scale = 0) ou a escolhida no menu
void UpdateHudScale()
{
    g_HudScale = (g_Config.hud_scale <= 0.0f)
        ? std::max(1.0f, std::min(3.0f, platform::GetDisplayScale()))
        : g_Config.hud_scale;
}

// Escala da resolução interna da cena (menu de configurações)
void ApplyRenderScale(float scale)
{
    g_Config.render_scale = SnapRenderScale(scale);
    g_AntiAliasing.SetRenderScale(g_Config.render_scale);

    int width = 0, height = 0;
    platform::GetWindowPixelSize(width, height);
    int scene_w = width, scene_h = height;
    AntiAliasing::ComputeRenderSize(width, height, g_Config.render_scale, scene_w, scene_h);
    g_Water.Resize(scene_w, scene_h);
    g_Lighting.Resize(scene_w, scene_h);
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

// Modo de tela guardado nas configurações (tela cheia sem borda ou exclusiva, ou janela)
platform::WindowMode ConfiguredWindowMode()
{
    if (!g_Config.fullscreen)
        return platform::WindowMode::Windowed;
    return g_Config.fullscreen_exclusive ? platform::WindowMode::Exclusive : platform::WindowMode::Borderless;
}

// Modo de tela escolhido no menu. O tipo de tela cheia fica guardado mesmo na janela, para o Alt+Enter.
void ApplyWindowMode(platform::WindowMode mode)
{
    g_Config.fullscreen = (mode != platform::WindowMode::Windowed);
    if (g_Config.fullscreen)
        g_Config.fullscreen_exclusive = (mode == platform::WindowMode::Exclusive);
    platform::SetWindowMode(mode);
    Config_Save(g_Config);
}

// Resolução da tela cheia exclusiva (menu); troca o modo de vídeo na hora se ela estiver ativa
void ApplyExclusiveResolution(platform::Resolution resolution)
{
    g_Config.exclusive_width  = resolution.width;
    g_Config.exclusive_height = resolution.height;
    platform::SetExclusiveResolution(resolution);
    Config_Save(g_Config);
}

// Janela <-> tela cheia do tipo escolhido no menu (Alt+Enter)
void ToggleFullscreen()
{
    g_Config.fullscreen = !platform::IsFullscreen();
    platform::SetWindowMode(ConfiguredWindowMode());
    g_Config.fullscreen = platform::IsFullscreen();
    Config_Save(g_Config);
}

// Atalhos do sistema, válidos em qualquer tela (inclusive na abertura): Shift+Esc fecha o jogo
// (Alt+F4 também, pelo sistema) e Alt+Enter alterna entre tela cheia e janela
void HandleSystemActions()
{
    using input::Action;
    if (input::Pressed(Action::Quit))
        platform::RequestQuit();
    if (input::Pressed(Action::ToggleFullscreen))
        ToggleFullscreen();
}

// Comandos de jogo (menu fechado)
void HandleGameplayInput()
{
    using input::Action;
    using input::Key;

    // Esc / Start abrem o menu de pausa
    if (input::Pressed(Action::Pause))
    {
        g_Menu.OpenPauseMenu();
        g_Audio.SetPaused(true);
        return;
    }

    const bool terrain_editor = g_TerrainEditor.IsActive();
    const bool any_editor     = terrain_editor || g_Props.IsEditorActive();

    // Atalhos dos editores 3D (eventos de tecla do quadro)
    for (const input::KeyEvent& e : input::KeyEvents())
    {
        if (g_Props.IsEditorActive())
            g_Props.OnKeyEvent(e, g_Camera, g_Bus);
        if (g_TerrainEditor.IsActive())
            g_TerrainEditor.OnKeyEvent(e);
    }

    // Hora do dia (T, J, K) e motor (E): o editor de terreno usa essas teclas
    if (!terrain_editor)
    {
        if (input::Pressed(Action::TimeMode))      g_Lighting.CycleTimeMode();
        if (input::Triggered(Action::TimeBack))    g_Lighting.StepFreeTime(-1);
        if (input::Triggered(Action::TimeForward)) g_Lighting.StepFreeTime(+1);
        if (input::Pressed(Action::EngineToggle))  g_Audio.ToggleEngine();
    }
    if (input::Pressed(Action::Mute))
        g_Audio.SetMuted(!g_Audio.IsMuted());

    // Pedais, direção e freio de mão; na câmera livre as mesmas teclas movem a câmera
    Bus::Controls controls;
    s_FreeMove = Camera::FreeMove();
    if (g_Camera.mode == Camera::Free)
    {
        s_FreeMove.forward = input::Value(Action::FreeForward) - input::Value(Action::FreeBackward);
        s_FreeMove.right   = input::Value(Action::FreeRight) - input::Value(Action::FreeLeft);
        s_FreeMove.up      = input::Value(Action::FreeUp) - input::Value(Action::FreeDown);
        s_FreeMove.slow    = input::Held(Action::FreeSlow);
    }
    else
    {
        controls.throttle       = input::Value(Action::Throttle);
        controls.brake_reverse  = input::Value(Action::BrakeReverse);
        controls.steer          = input::Value(Action::Steer);
        controls.handbrake_held = input::Held(Action::Handbrake);
        if (input::Pressed(Action::Handbrake))
            g_Bus.ToggleHandbrake();
    }
    g_Bus.controls = controls;

    // Faróis e piscas (1-9 são atalhos dos editores)
    if (input::Pressed(Action::Headlights)) g_Bus.ToggleMainHeadlight();
    if (input::Pressed(Action::HighBeam))   g_Bus.HighBeamPress();
    if (input::Released(Action::HighBeam))  g_Bus.HighBeamRelease();
    if (!any_editor)
    {
        if (input::Pressed(Action::BlinkerLeft))  g_Bus.ToggleBlinker(Bus::BLINKER_LEFT);
        if (input::Pressed(Action::BlinkerRight)) g_Bus.ToggleBlinker(Bus::BLINKER_RIGHT);
        if (input::Pressed(Action::Hazard))       g_Bus.ToggleBlinker(Bus::BLINKER_HAZARD);
    }

    // Câmera: troca de modo, olhar e zoom pelo controle
    if (input::Pressed(Action::CameraNext))  g_Camera.ToggleCameraMode();
    if (input::Pressed(Action::CameraReset)) g_Camera.ResetLook(g_Bus);
    const glm::vec2 look = input::LookDelta();
    if (look.x != 0.0f || look.y != 0.0f)
        g_Camera.ApplyLookInput(look.x, look.y);
    if (input::ZoomDelta() != 0.0f)
        g_Camera.OnScroll(0.0, input::ZoomDelta());

    if (input::Pressed(Action::NavArrow))
        g_Passengers.ToggleNavArrow();

    if (input::Pressed(Action::ToggleVsync))
    {
        g_VsyncEnabled = !g_VsyncEnabled;
        gfx::SetVsync(g_VsyncEnabled);
        printf("V-Sync: %s\n", g_VsyncEnabled ? "ATIVADO" : "DESATIVADO");
    }

    if (!g_DebugMode)
        return;

    // ----- Teclas de debug (só teclado) -----
    // F3 recarrega props.txt, lightpoles.txt e trees.txt do disco em tempo real
    if (input::KeyPressed(Key::F3))
    {
        g_Props.ReloadAllEditable();
        g_Passengers.SyncStopsWithProps(g_Props, g_Lighting.GetTimeOfDayHours());
    }

    // F4 alterna o Editor 3D de Props
    if (input::KeyPressed(Key::F4))
    {
        if (g_TerrainEditor.IsActive())
            g_TerrainEditor.CloseEditor();
        g_Props.ToggleEditor();
    }

    // F5 alterna o Editor de Terreno e Ruas
    if (input::KeyPressed(Key::F5))
    {
        if (g_Props.IsEditorActive())
            g_Props.ToggleEditor();
        g_TerrainEditor.ToggleEditor();
    }

    // F6 / F7 / F8 alternam o alcance de renderização das árvores 3D
    if (input::KeyPressed(Key::F6))
    {
        g_TreeDrawRadius = kTreeRadiusLow;
        printf("Arvores (F6): Circulo reduzido (raio %.0fm - maior performance).\n", g_TreeDrawRadius);
    }
    if (input::KeyPressed(Key::F7))
    {
        g_TreeDrawRadius = kTreeRadiusMed;
        printf("Arvores (F7): Circulo padrao (raio %.0fm).\n", g_TreeDrawRadius);
    }
    if (input::KeyPressed(Key::F8))
    {
        g_TreeDrawRadius = kTreeRadiusAll;
        printf("Arvores (F8): 100%% das arvores (%zu instancias, sem culling de raio).\n", GetTotalTreeCount());
    }

    // F9 alterna os IDs flutuantes dos postes e props
    if (input::KeyPressed(Key::F9))
    {
        g_ShowPoleIDs = !g_ShowPoleIDs;
        printf("IDs dos postes (F9): %s\n", g_ShowPoleIDs ? "ATIVADOS" : "OCULTOS");
    }

    // F10 alterna o terreno entre o modo jogável (multi-material) e a imagem de satélite
    if (input::KeyPressed(Key::F10))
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

    // F11 ativa/desativa a câmera livre (o que estava pressionado não passa de um modo ao outro)
    if (input::KeyPressed(Key::F11))
    {
        input::SuppressHeldUntilRelease();
        g_Camera.ToggleFreeCamera(g_Bus.GetCenterGlobal());
    }

    // F12 alterna o Anti-Aliasing (FXAA -> MSAA 2x -> MSAA 4x -> MSAA 8x -> OFF)
    if (input::KeyPressed(Key::F12))
        g_AntiAliasing.CycleMode();

    // O alterna entre projeção perspectiva e ortográfica
    if (input::KeyPressed(Key::O))
        g_Camera.use_perspective = !g_Camera.use_perspective;

    // R recarrega os shaders em tempo de execução (hot-reload) e as rotas dos patos
    if (input::KeyPressed(Key::R))
    {
        LoadShadersFromFiles();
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

// ----------------------------------------------------------------------------
// Medição e Exibição da Taxa de Quadros por Segundo (Frames Per Second - FPS)
// ----------------------------------------------------------------------------
void TextRendering_ShowFramesPerSecond()
{
    static float old_seconds = (float)platform::Now();
    static int   ellapsed_frames = 0;
    static float current_fps = 0.0f;
    static char  buffer[50] = "?? fps [VSync ON]";
    static int   numchars = 17;

    ellapsed_frames += 1;

    float seconds = (float)platform::Now();
    float ellapsed_seconds = seconds - old_seconds;

    // Atualiza a medição de FPS uma vez a cada segundo
    if (ellapsed_seconds > 1.0f)
    {
        current_fps = ellapsed_frames / ellapsed_seconds;
        old_seconds = seconds;
        ellapsed_frames = 0;
    }

    numchars = snprintf(buffer, sizeof(buffer), "%.1f fps [VSync %s]", current_fps, g_VsyncEnabled ? "ON" : "OFF");

    float lineheight = TextRendering_LineHeight();
    float charwidth = TextRendering_CharWidth();

    TextRendering_PrintString(buffer, 1.0f - (numchars + 1) * charwidth, 1.0f - lineheight, 1.0f);

    char aa_buf[48];
    int  aa_len = snprintf(aa_buf, sizeof(aa_buf), "AA: %s (F12)", g_AntiAliasing.GetModeLabel());
    TextRendering_PrintString(aa_buf, 1.0f - (aa_len + 1) * charwidth, 1.0f - 2.0f * lineheight, 1.0f);
}

// ----------------------------------------------------------------------------
// Exibição do estado do motor (RPM, marcha do câmbio automático e som)
// ----------------------------------------------------------------------------
void TextRendering_ShowEngineInfo()
{
    float lineheight = TextRendering_LineHeight();
    float charwidth  = TextRendering_CharWidth();

    float next_hud_row = g_DebugMode ? 3.0f : 1.0f;

    char buf[64];
    int  len = 0;
    switch (g_Audio.GetState())
    {
        case BusAudio::Running:
            // Marcha engatada (R = ré) e "N" com a embreagem aberta ou durante a troca
            if (g_Bus.gear < 0)
                len = snprintf(buf, sizeof(buf), "Motor: %4.0f rpm R%s (E)",
                               g_Bus.engine_rpm, g_Bus.transmission_neutral ? " N" : "");
            else
                len = snprintf(buf, sizeof(buf), "Motor: %4.0f rpm %da%s (E)",
                               g_Bus.engine_rpm, g_Bus.transmission_gear,
                               g_Bus.transmission_neutral ? " N" : "");
            break;
        case BusAudio::Cranking: len = snprintf(buf, sizeof(buf), "Motor: partida (E)");    break;
        case BusAudio::Stopping:
        case BusAudio::Off:      len = snprintf(buf, sizeof(buf), "Motor: desligado (E)");  break;
    }
    TextRendering_PrintString(buf, 1.0f - (len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    const char* sound = !g_Audio.HasDevice() ? "Som: indisponivel" : (g_Audio.IsMuted() ? "Som: MUDO (M)" : "Som: ON (M)");
    len = (int)strlen(sound);
    TextRendering_PrintString(sound, 1.0f - (len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    char time_buf[64];
    std::string time_str = g_Lighting.GetFormattedTime();
    int time_len = snprintf(time_buf, sizeof(time_buf), "Hora: %s [%s] (T)",
                            time_str.c_str(), g_Lighting.GetTimeModeLabel());
    TextRendering_PrintString(time_buf, 1.0f - (time_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    next_hud_row += 1.0f;

    if (g_Bus.handbrake_engaged)
    {
        const char* hb = "Freio de mao: ON (Espaco)";
        int hb_len = (int)strlen(hb);
        TextRendering_PrintString(hb, 1.0f - (hb_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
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
        TextRendering_PrintString(stop_buf, 1.0f - (stop_len + 1) * charwidth, 1.0f - next_hud_row * lineheight, 1.0f);
    }
}

