#ifndef _CONFIG_H
#define _CONFIG_H

// ============================================================================
// config.h - Persistência de configurações do simulador
//
// Salva e carrega as preferências do usuário em:
//   Windows: %LOCALAPPDATA%\Branquinho\settings.cfg
//   Linux:   ~/Documents/Branquinho/settings.cfg
// ============================================================================

#include <string>

struct GameConfig
{
    // Janela fora da tela cheia, em coordenadas de janela do sistema (0 = padrão pelo monitor)
    int   window_width      = 0;
    int   window_height     = 0;
    int   window_x          = 0;
    int   window_y          = 0;
    bool  window_has_position = false; // false = centralizada
    bool  window_maximized  = false;
    bool  fullscreen        = true;    // tela cheia (false = janela)
    bool  fullscreen_exclusive = false; // tipo de tela cheia: false = sem borda (resolução do monitor), true = exclusiva
    int   exclusive_width   = 0;       // resolução da tela cheia exclusiva (0 = a do desktop)
    int   exclusive_height  = 0;
    float render_scale      = 1.0f;    // escala da resolução interna da cena: 1.0, 0.85, 0.75, 0.67 ou 0.5
    bool  vsync             = true;
    float hud_scale         = 0.0f;  // 0 = automática (escala do monitor); manual: 1.0f, 1.5f ou 2.0f
    int   aa_mode           = 1;     // 0=Off, 1=FXAA, 2=MSAA2x, 3=MSAA4x, 4=MSAA8x
    int   reflections       = 1;     // 0=Desativados, 1=Medio (padrao), 2=Alto
    int   water_quality     = 1;     // 0=Baixa, 1=Media (padrao: 33% 30fps), 2=Alta (50% 60fps)
    int   shadows           = 0;     // placeholder: 0=Desligado, 1=Baixo, 2=Alto
    int   view_distance     = 1;     // 0=Baixa, 1=Media, 2=Todas
    bool  terrain_pbr       = true;  // true=Detalhado (PBR), false=Simples
    bool  audio_muted       = false;
    float audio_volume      = 1.0f;  // 0.0 .. 1.0 (slider "Volume" do menu)
    bool  debug_mode        = true;
};

extern GameConfig g_Config;

std::string Config_GetFilePath();
bool        Config_Load(GameConfig& cfg);

// Escalas de renderização oferecidas (da maior para a menor) e a mais próxima de um valor
constexpr int kRenderScaleCount = 5;
extern const float kRenderScales[kRenderScaleCount];
float SnapRenderScale(float v);
bool        Config_Save(const GameConfig& cfg);

#endif // _CONFIG_H
