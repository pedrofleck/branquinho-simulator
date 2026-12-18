// ============================================================================
// gfx/vulkan/uniform_buffer.cpp - Blocos de uniforms (backend Vulkan)
//
// Como no OpenGL, o conteúdo enviado vale para o binding point até o próximo
// envio. Cada binding guarda uma cópia na CPU; no primeiro draw depois de um
// envio (ou de um quadro novo) ela vai para a memória temporária do quadro,
// então envios no meio do quadro (uma câmera por passada) não afetam os draws
// anteriores.
// ============================================================================

#include "gfx/uniform_buffer.h"

#include <cstring>
#include <vector>

#include "context.h"

namespace gfx
{

namespace
{
constexpr std::uint32_t kMaxBindings = 16;

struct BindingState
{
    std::vector<std::uint8_t> data;
    bool                      dirty = false;
    VkDescriptorBufferInfo    current{ VK_NULL_HANDLE, 0, 0 };
    std::uint64_t             frame = 0;
};

BindingState s_Bindings[kMaxBindings];
} // namespace

namespace vk
{

bool ResolveUniformBinding(std::uint32_t binding, VkDescriptorBufferInfo& out)
{
    if (binding >= kMaxBindings || s_Bindings[binding].data.empty())
        return false;
    BindingState& b = s_Bindings[binding];
    if (b.dirty || b.frame != FrameNumber() || b.current.buffer == VK_NULL_HANDLE)
    {
        TransientAllocation t = AllocateTransient(b.data.size(), Ctx().properties.limits.minUniformBufferOffsetAlignment);
        if (t.buffer == VK_NULL_HANDLE)
            return false;
        std::memcpy(t.ptr, b.data.data(), b.data.size());
        b.current = { t.buffer, t.offset, b.data.size() };
        b.frame   = FrameNumber();
        b.dirty   = false;
    }
    out = b.current;
    return true;
}

void ShutdownUniformBuffers()
{
    for (BindingState& b : s_Bindings)
        b = BindingState();
}

} // namespace vk

void UniformBuffer::Upload(const void* data, std::size_t size, unsigned int binding)
{
    m_Buffer = binding + 1; // Marca o bloco como enviado (0 = nunca enviado)
    if (binding >= kMaxBindings || data == nullptr || size == 0)
        return;
    BindingState& b = s_Bindings[binding];
    b.data.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + size);
    b.dirty = true;
}

void UniformBuffer::Destroy()
{
    m_Buffer = 0;
}

} // namespace gfx
