// ============================================================================
// gfx/vulkan/uniform_buffer.cpp - Buffers de uniforms (backend Vulkan)
//
// Fase 3, passo 1: o conteúdo ainda não vai para a GPU. No próximo passo cada
// binding vira um buffer por quadro em voo, ligado ao set 0 dos shaders
// (UNIFORM_BLOCK(n) em src/shaders/include/backend.glsl).
// ============================================================================

#include "gfx/uniform_buffer.h"

namespace gfx
{

void UniformBuffer::Upload(const void* /*data*/, std::size_t /*size*/, unsigned int binding)
{
    m_Buffer = binding + 1; // Marca o bloco como enviado (0 = nunca enviado)
}

void UniformBuffer::Destroy()
{
    m_Buffer = 0;
}

} // namespace gfx
