#ifndef _MENU_H
#define _MENU_H

// ============================================================================
// menu.h - Menu Inicial, Menu em Jogo (Pause) e Tela de Configurações
//
// Recursos:
//   - Menu Inicial sobre a imagem placeholder de fundo (data/splash/splash_loading.png)
//   - Menu em Jogo (Pause) sobreposto à cena congelada com blur Gaussiano de fundo
//   - Tela de Configurações unificada:
//       * Modo de Tela: Tela Cheia sem Borda (padrao) / Tela Cheia Exclusiva / Janela
//       * Resolucao da tela cheia exclusiva: lista suspensa com os modos do monitor na proporcao do desktop
//       * Escala de Renderizacao: 100% / 85% / 75% / 67% / 50% da resolucao da janela
//       * V-Sync (funcional)
//       * Escala da HUD (Hi-DPI): Automatica (escala do monitor, padrao) / 1.0x / 1.5x / 2.0x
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
#include "platform/platform.h"

#include <vector>

namespace input { enum class MouseButton : unsigned char; }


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
    void Render();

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
    void HandleInput();
    void OnMouseButton(input::MouseButton button, bool down, double xpos, double ypos);
    void OnCursorPos(double xpos, double ypos);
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
    void ActivateItem(int index, int dir);
    void SetVolumeFromNdcX(float ndcX);
    void ApplyVolume(float v, bool save);
    void OpenResolutionDropdown();
    void ChooseResolution(int index);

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


    // Slider de volume (faixa do trilho em NDC, calculada em ComputeLayout)
    float       m_VolumeTrackX0;
    float       m_VolumeTrackX1;
    bool        m_VolumeDragging;

    // Lista suspensa de resolução da tela cheia exclusiva (até kDropdownVisible itens visíveis, com rolagem)
    static const int kDropdownVisible = 8;
    bool        m_ResDropdownOpen;
    int         m_ResDropdownHover;      // item destacado (índice em m_ResOptions)
    int         m_ResDropdownScroll;     // primeiro item visível
    int         m_ResCurrentIndex;       // resolução em uso
    int         m_DropdownVisibleCount;
    ItemHitRect m_DropdownBoxRect;
    ItemHitRect m_DropdownItemRects[kDropdownVisible];
    std::vector<platform::Resolution> m_ResOptions; // lida do monitor ao abrir a lista
};

extern MenuSystem g_Menu;

#endif // _MENU_H
