// ============================================================================
// gfx/device.h - Informações do dispositivo gráfico e sincronização
//
// Backend OpenGL: glGetString e glFinish.
// Backend Vulkan (futuro): VkPhysicalDeviceProperties e vkDeviceWaitIdle.
// ============================================================================

#ifndef _GFX_DEVICE_H
#define _GFX_DEVICE_H

#include <string>

namespace gfx
{

struct DeviceInfo
{
    std::string vendor;
    std::string renderer;
    std::string api;              // Ex.: "OpenGL 3.3.0 NVIDIA ..."
    std::string shading_language; // Ex.: "GLSL 3.30"
};

// Carrega as funções da API gráfica a partir do contexto/janela já criados.
// 'get_proc' é o carregador de funções da janela (glfwGetProcAddress).
using ProcAddressLoader = void (*(*)(const char*))();
bool InitializeDevice(ProcAddressLoader get_proc);

DeviceInfo GetDeviceInfo();

// Bloqueia até a GPU terminar todo o trabalho enviado (pré-aquecimento, encerramento).
void WaitIdle();

// Depuração: imprime (e descarta) os erros pendentes da API gráfica, indicando 'where'.
// Retorna true se havia algum erro.
bool CheckErrors(const char* where);

} // namespace gfx

#endif // _GFX_DEVICE_H
