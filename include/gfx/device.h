// ============================================================================
// gfx/device.h - Dispositivo gráfico, janela e apresentação dos quadros
//
// O backend é escolhido na compilação (BRANQUINHO_GFX_BACKEND no CMake):
//   - OpenGL 3.3 (src/gfx/opengl/): contexto da GLFW, GLAD e glfwSwapBuffers;
//   - Vulkan 1.3 (src/gfx/vulkan/): instância, device, swapchain e quadros em voo.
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

enum class Backend
{
    OpenGL,
    Vulkan,
};

Backend     GetBackend();
const char* GetBackendName(); // "OpenGL" ou "Vulkan"

struct DeviceInfo
{
    std::string vendor;
    std::string renderer;
    std::string api;              // Ex.: "OpenGL 3.3.0 NVIDIA ..." / "Vulkan 1.4.321"
    std::string shading_language; // Ex.: "GLSL 3.30" / "SPIR-V 1.6"
};

// Hints da GLFW para a janela (contexto OpenGL 3.3 core ou GLFW_NO_API no Vulkan).
void ConfigureWindowHints();

// Cria o contexto/dispositivo para a janela já criada. Retorna false (com a
// causa em stderr) se a API não estiver disponível.
bool InitializeDevice(GLFWwindow* window);

// Libera o dispositivo (chamar depois de destruir os recursos e antes de glfwTerminate).
void ShutdownDevice();

// Termina o quadro atual e o exibe na janela.
void Present(GLFWwindow* window);

// Sincronização vertical (V-Sync) dos próximos quadros.
void SetVsync(bool enabled);

// Grava o próximo quadro apresentado na janela em um arquivo PPM (RGB, 8 bits),
// para capturas de tela e comparações entre os backends.
void SaveScreenshotOnNextPresent(const std::string& path);

DeviceInfo GetDeviceInfo();

// Bloqueia até a GPU terminar todo o trabalho enviado (pré-aquecimento, encerramento).
void WaitIdle();

// Depuração: imprime (e descarta) os erros pendentes da API gráfica, indicando 'where'.
// Retorna true se havia algum erro. (No Vulkan os erros chegam pelas validation layers.)
bool CheckErrors(const char* where);

} // namespace gfx

#endif // _GFX_DEVICE_H
