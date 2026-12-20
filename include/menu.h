#ifndef _MENU_H
#define _MENU_H

// ============================================================================
// menu.h - Menu Inicial, Menu em Jogo (Pause) e Tela de Configurações
//
// Recursos:
//   - Menu Inicial sobre a imagem placeholder de fundo (data/splash/splash_loading.png)
//   - Menu em Jogo (Pause) sobreposto à cena congelada com blur Gaussiano de fundo
//   - Tela de Configurações unificada:
//       * Resolucao (funcional - detectada do monitor)
//       * Tela Cheia (funcional)
//       * V-Sync (funcional)
//       * Escala da HUD (Hi-DPI): 1.0x (padrao) / 1.5x / 2.0x (funcional)
//       * Anti-Aliasing: Desligado / FXAA (padrao) / MSAA 2x / 4x / 8x (funcional)
//       * Reflexos: Desativados / Medio (padrao) / Alto (agua planar + retrovisores)
//       * Sombras: Desligado (padrao) / Baixo / Alto (placeholder)
//       * Distancia de Visao (arvores, postes e predios): Baixa / Media / Todas (funcional)
//       * Volume: slider 0..100% (setas / clique / arrastar / roda do mouse); M continua mutando
//       * Modo Debug: Ativado (padrao) / Desativado (funcional - controla teclas F e HUD debug)
// ============================================================================


#include "gfx/mesh.h"
#include "gfx/program.h"
#include "gfx/texture.h"
#include "gfx/render_target.h"

struct GLFWwindow;

enum class MenuScreen
{
    None = 0,
    MainMenu,
    InGamePause,
    Settings
};

class MenuSystem
{
public:
    static const int kMaxItems = 16;

    MenuSystem();
    ~MenuSystem();

    void Init(int fbW, int fbH);
    void Resize(int fbW, int fbH);
    void Destroy();

    void Update(double deltaT);
    void CaptureAndBlurBackground(int fbW, int fbH);
    void Render(GLFWwindow* window);

    void OpenMainMenu();
    void OpenPauseMenu();
    void CloseMenu();

    bool IsOpen() const { return m_Screen != MenuScreen::None; }
    MenuScreen GetScreen() const { return m_Screen; }

    bool IsMainMenuFlow() const
    {
        return m_Screen == MenuScreen::MainMenu ||
               (m_Screen == MenuScreen::Settings && m_ReturnScreen == MenuScreen::MainMenu);
    }

    bool IsPauseFlow() const
    {
        return m_Screen == MenuScreen::InGamePause ||
               (m_Screen == MenuScreen::Settings && m_ReturnScreen == MenuScreen::InGamePause);
    }

    // Navegação pelas ações de UI (input::Action::Ui*): chamar uma vez por quadro com o menu aberto
    void HandleInput(GLFWwindow* window);
    void OnMouseButton(GLFWwindow* window, int button, int action, double xpos, double ypos);
    void OnCursorPos(GLFWwindow* window, double xpos, double ypos);
    void OnScroll(double yoffset);

private:
    struct ItemHitRect
    {
        float x0, y0, x1, y1;       // NDC do item completo
        float valX0, valX1;         // Sub-faixa do controle de valor em Settings
        bool  valid;
    };

    void CreateBlurFramebuffers(int fbW, int fbH);
    void DestroyBlurFramebuffers();
    void ComputeLayout(int fbW, int fbH);
    void ActivateItem(GLFWwindow* window, int index, int dir);
    void SetVolumeFromNdcX(float ndcX);
    void ApplyVolume(float v, bool save);

    MenuScreen m_Screen;
    MenuScreen m_ReturnScreen;

    bool m_Initialized;
    int  m_FbW;
    int  m_FbH;
    int  m_BlurW;
    int  m_BlurH;

    int   m_SelectedIndex;
    float m_HoverAnim[kMaxItems];
    float m_OpenAlpha;

    // Configurações mantidas pelo menu
    int  m_ResolutionIndex;      // índice em g_AvailableResolutions
    int  m_ReflectionQuality;    // 0 = Desativados, 1 = Medio (padrão), 2 = Alto
    int  m_WaterQuality;         // 0 = Baixa, 1 = Media (padrão), 2 = Alta
    int  m_ShadowQuality;        // 0 = Desligado (padrão), 1 = Baixo, 2 = Alto (placeholder)

    // Recursos de GPU
    gfx::ProgramHandle m_PanelProgram;
    gfx::ProgramHandle m_TexProgram;
    gfx::ProgramHandle m_BlurProgram;
    gfx::DynamicQuad m_Quad; // Quad (x, y, u, v) dos painéis, fundo e blur
    gfx::TextureHandle m_BgTexture;

    gfx::RenderTargetHandle m_BlurTarget[2]; // Meia resolução: [0] recebe a cena e o resultado final, [1] é intermediário

    // Uniforms do PanelProgram
    gfx::UniformLocation m_PanelRectSizeLoc;
    gfx::UniformLocation m_PanelRadiusLoc;
    gfx::UniformLocation m_PanelFillLoc;
    gfx::UniformLocation m_PanelBorderLoc;
    gfx::UniformLocation m_PanelBorderWidthLoc;
    gfx::UniformLocation m_PanelAlphaLoc;

    // Uniforms do TexProgram
    gfx::UniformLocation m_TexSamplerLoc;
    gfx::UniformLocation m_TexTintLoc;
    gfx::UniformLocation m_TexVignetteLoc;
    gfx::UniformLocation m_TexLeftGradLoc;
    gfx::UniformLocation m_TexAlphaLoc;

    // Uniforms do BlurProgram
    gfx::UniformLocation m_BlurTexLoc;
    gfx::UniformLocation m_BlurDirLoc;

    ItemHitRect m_HitRects[kMaxItems];
    int         m_ItemCount;

    bool        m_ResDropdownOpen;
    int         m_ResDropdownHover;
    int         m_ResDropdownScroll;
    ItemHitRect m_DropdownBoxRect;
    ItemHitRect m_DropdownItemRects[10];
    int         m_DropdownVisibleCount;

    // Slider de volume (faixa do trilho em NDC, calculada em ComputeLayout)
    float       m_VolumeTrackX0;
    float       m_VolumeTrackX1;
    bool        m_VolumeDragging;
};

extern MenuSystem g_Menu;

#endif // _MENU_H
