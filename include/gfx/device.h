// ============================================================================
// gfx/device.h - Dispositivo gráfico, janela e apresentação dos quadros
//
// Vulkan 1.3 (src/gfx/vulkan/device.cpp): instância, device, swapchain e
// quadros em voo, com validation layers no Debug.
//
// Ordem de uso:
//   glfwInit();
//   gfx::ConfigureWindowHints();          // antes de glfwCreateWindow
//   window = glfwCreateWindow(...);
//   gfx::InitializeDevice(window);
//   ... a cada quadro: draws, depois gfx::Present(window);
//   gfx::ShutdownDevice();                // antes de glfwTerminate
// ============================================================================

#ifndef _GFX_DEVICE_H
#define _GFX_DEVICE_H

#include <string>

struct GLFWwindow;

namespace gfx
{

struct DeviceInfo
{
    std::string vendor;
    std::string renderer;
    std::string api;              // Ex.: "Vulkan 1.4.351 (NVIDIA 616.92)"
    std::string shading_language; // Ex.: "SPIR-V 1.6"
};

// Hints da GLFW para a janela (GLFW_NO_API: sem contexto OpenGL).
void ConfigureWindowHints();

// Cria o dispositivo e a swapchain para a janela já criada. Retorna false (com a
// causa em stderr) se a API não estiver disponível.
bool InitializeDevice(GLFWwindow* window);

// Libera o dispositivo (chamar depois de destruir os recursos e antes de glfwTerminate).
void ShutdownDevice();

// Termina o quadro atual e o exibe na janela.
void Present(GLFWwindow* window);

// Sincronização vertical (V-Sync) dos próximos quadros.
void SetVsync(bool enabled);

// Grava o próximo quadro apresentado na janela em um arquivo PPM (RGB, 8 bits),
// para capturas de tela e comparações entre versões.
void SaveScreenshotOnNextPresent(const std::string& path);

DeviceInfo GetDeviceInfo();

// true quando a troca de modo de vídeo com a janela já em tela cheia precisa
// passar antes pelo modo janela: no Windows, sem VK_EXT_full_screen_exclusive,
// o "fullscreen exclusive" automático do driver restauraria o modo antigo.
bool FullscreenModeChangeNeedsWindowedStep();

// Bloqueia até a GPU terminar todo o trabalho enviado (pré-aquecimento, encerramento).
void WaitIdle();

// Depuração: imprime (e descarta) os erros pendentes da API gráfica, indicando 'where'.
// Retorna true se havia algum erro. (No Vulkan os erros chegam pelas validation layers.)
bool CheckErrors(const char* where);

} // namespace gfx

#endif // _GFX_DEVICE_H
