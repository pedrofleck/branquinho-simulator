// ============================================================================
// gfx/device.h - Dispositivo gráfico, janela e apresentação dos quadros
//
// Vulkan 1.3 (src/gfx/vulkan/device.cpp): instância, device, swapchain e
// quadros em voo, com validation layers no Debug.
//
// Ordem de uso (a janela é criada pela camada de plataforma, com SDL_WINDOW_VULKAN):
//   gfx::InitializeDevice(platform::GetNativeWindow());
//   ... a cada quadro: draws, depois gfx::Present();
//   gfx::ShutdownDevice();                // antes de destruir a janela
// ============================================================================

#ifndef _GFX_DEVICE_H
#define _GFX_DEVICE_H

#include <string>

struct SDL_Window;

namespace gfx
{

struct DeviceInfo
{
    std::string vendor;
    std::string renderer;
    std::string api;              // Ex.: "Vulkan 1.4.351 (NVIDIA 616.92)"
    std::string shading_language; // Ex.: "SPIR-V 1.6"
};

// Cria o dispositivo e a swapchain para a janela já criada. Retorna false (com a
// causa em stderr) se a API não estiver disponível.
bool InitializeDevice(SDL_Window* window);

// Libera o dispositivo (chamar depois de destruir os recursos e antes de destruir a janela).
void ShutdownDevice();

// Termina o quadro atual e o exibe na janela.
void Present();

// Sincronização vertical (V-Sync) dos próximos quadros.
void SetVsync(bool enabled);

// Grava o próximo quadro apresentado na janela em um arquivo PPM (RGB, 8 bits),
// para capturas de tela e comparações entre versões.
void SaveScreenshotOnNextPresent(const std::string& path);

DeviceInfo GetDeviceInfo();

// Bloqueia até a GPU terminar todo o trabalho enviado (pré-aquecimento, encerramento).
void WaitIdle();

// Depuração: imprime (e descarta) os erros pendentes da API gráfica, indicando 'where'.
// Retorna true se havia algum erro. (No Vulkan os erros chegam pelas validation layers.)
bool CheckErrors(const char* where);

} // namespace gfx

#endif // _GFX_DEVICE_H
