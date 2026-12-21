#ifndef _PLATFORM_PLATFORM_H
#define _PLATFORM_PLATFORM_H

// ============================================================================
// platform.h - Camada de plataforma sobre a SDL3 (src/platform/platform.cpp)
//
// Único lugar que inicializa a SDL e cria/destrói a janela. Entrega os eventos
// do sistema à camada de entrada (input.h) e trata os eventos da janela
// (tamanho, minimizar, fechar, escala do monitor).
//
// Coordenadas: tudo em pixels do framebuffer (GetWindowPixelSize), inclusive a
// posição do mouse entregue à entrada; a janela pode ter densidade > 1 (HiDPI).
//
// Ordem de uso:
//   platform::SetWorkingDirectoryToExecutable();
//   platform::Init();                       // SDL (vídeo + controles)
//   platform::CreateMainWindow(settings);   // janela Vulkan
//   ... a cada quadro: platform::PumpEvents(); input::Update(dt); ...
//   platform::Shutdown();                   // depois de gfx::ShutdownDevice
// ============================================================================

#include <vector>

struct SDL_Window;

namespace platform
{

// Modo da janela principal
enum class WindowMode
{
    Windowed,    // janela com borda, redimensionável
    Borderless,  // tela cheia sem borda: ocupa o monitor sem trocar o modo de vídeo
    Exclusive    // tela cheia exclusiva: troca o modo de vídeo do monitor (escala do driver/monitor)
};

// Resolução de tela cheia exclusiva, em pixels
struct Resolution
{
    int width  = 0;
    int height = 0;
};

// Tamanho e posição da janela fora da tela cheia, em coordenadas de janela do sistema
// (as mesmas do settings.cfg). width/height <= 0 usam um padrão proporcional ao monitor;
// has_position = false centraliza.
struct WindowPlacement
{
    int  width        = 0;
    int  height       = 0;
    int  x            = 0;
    int  y            = 0;
    bool has_position = false;
    bool maximized    = false;
};

// Ajusta o diretório de trabalho para a pasta do executável (recursos em "../../data").
void SetWorkingDirectoryToExecutable();

// Inicializa a SDL. Retorna false (com a causa em stderr) se falhar.
bool Init();
// Cria a janela principal (Vulkan, redimensionável, HiDPI) no modo pedido. exclusive é a
// resolução da tela cheia exclusiva (0 x 0 = a do desktop), usada também quando o modo
// exclusivo for escolhido depois.
bool CreateMainWindow(const char* title, const WindowPlacement& placement, WindowMode mode, Resolution exclusive);
// Destrói a janela e encerra a SDL.
void Shutdown();

// Tempo monotônico em segundos desde a primeira chamada (relógio de alta resolução da SDL).
// Base de todo Δt do jogo: Δt = Now() atual - Now() do quadro anterior.
double Now();
// Suspende a thread por alguns milissegundos (janela minimizada)
void Sleep(unsigned int milliseconds);

// Processa os eventos pendentes: inicia o quadro de entrada (input::BeginFrame), entrega
// teclado, mouse e controles à entrada e trata os eventos da janela.
void PumpEvents();

// Pedido para fechar o jogo (botão da janela, Alt+F4, RequestQuit)
bool QuitRequested();
void RequestQuit();

// Chamado quando o tamanho em pixels da janela muda (recriar alvos de renderização, aspecto)
void SetPixelSizeChangedHandler(void (*handler)(int width, int height));

// ----- Janela -----
SDL_Window* GetNativeWindow();
void  GetWindowPixelSize(int& width, int& height);
float GetDisplayScale();           // escala de conteúdo do monitor (1.0 = 100%, 1.5 = 150%...)
bool  IsMinimized();
bool  IsFullscreen();          // sem borda ou exclusiva
WindowMode GetWindowMode();
// Muda o modo da janela. Na tela cheia exclusiva, troca o modo de vídeo para a resolução de
// SetExclusiveResolution (a mais próxima oferecida pelo monitor, com a frequência mais
// próxima da do desktop). Sem modo de vídeo disponível, cai para a tela cheia sem borda.
void  SetWindowMode(WindowMode mode);
// Resolução da tela cheia exclusiva (0 x 0 = a do desktop); se a janela já estiver no modo
// exclusivo, troca o modo de vídeo na hora.
void  SetExclusiveResolution(Resolution resolution);
Resolution GetExclusiveResolution();      // a pedida (0 x 0 = a do desktop)
// Resoluções oferecidas na tela cheia exclusiva, no monitor da janela: mesma proporção do
// desktop, de 800 x 600 até a do desktop, da maior para a menor
std::vector<Resolution> GetExclusiveResolutions();
Resolution GetDesktopResolution();        // modo de vídeo do desktop no monitor da janela
// Tamanho e posição atuais fora da tela cheia (para salvar no settings.cfg)
WindowPlacement GetWindowedPlacement();

// Mouse relativo: cursor oculto, preso à janela, e só os deslocamentos valem (câmera)
void SetRelativeMouseMode(bool enabled);

} // namespace platform

#endif // _PLATFORM_PLATFORM_H
