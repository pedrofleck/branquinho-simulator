// ============================================================================
// gfx/vulkan/vma.cpp - Implementação do Vulkan Memory Allocator (VMA, MIT)
//
// As funções do Vulkan vêm do volk (vmaImportVulkanFunctionsFromVolk em
// device.cpp), por isso o VMA não usa protótipos estáticos.
// ============================================================================

#include <volk.h>

#define VMA_STATIC_VULKAN_FUNCTIONS  0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 0
#define VMA_IMPLEMENTATION
#include <vk_mem_alloc.h>
