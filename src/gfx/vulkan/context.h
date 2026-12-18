// ============================================================================
// gfx/vulkan/context.h - Estado interno do backend Vulkan (uso só em src/gfx/vulkan/)
//
// O device.cpp cria a instância, o device e a swapchain e conduz os quadros.
// Os demais arquivos do backend acessam o contexto por gfx::vk::Ctx().
// ============================================================================

#ifndef _GFX_VULKAN_CONTEXT_H
#define _GFX_VULKAN_CONTEXT_H

#include <cstdint>
#include <volk.h>
#include <glm/vec4.hpp>

namespace gfx::vk
{

constexpr std::uint32_t kFramesInFlight = 2;

// Exigido do dispositivo: o bloco ObjectConstants (src/shaders/include/object_constants.glsl)
// tem 180 bytes; o mínimo garantido pelo Vulkan é 128.
constexpr std::uint32_t kRequiredPushConstantBytes = 256;

struct Context
{
    VkInstance                 instance        = VK_NULL_HANDLE;
    VkPhysicalDevice           physical_device = VK_NULL_HANDLE;
    VkDevice                   device          = VK_NULL_HANDLE;
    VkQueue                    queue           = VK_NULL_HANDLE; // Gráficos + apresentação
    std::uint32_t              queue_family    = 0;
    VkPhysicalDeviceProperties properties      = {};
    VkPhysicalDeviceFeatures   features        = {};             // Recursos habilitados no device
    bool                       validation      = false;          // Validation layers ativas
};

// Válido entre gfx::InitializeDevice e gfx::ShutdownDevice.
const Context& Ctx();
bool           IsInitialized();

// Cor usada ao limpar a janela no início do quadro (gfx::Clear com a janela ligada).
void SetWindowClearColor(const glm::vec4& color);

// Para mensagens de erro: nome do VkResult.
const char* ResultName(VkResult result);

} // namespace gfx::vk

#endif // _GFX_VULKAN_CONTEXT_H
