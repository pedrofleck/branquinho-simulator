// ============================================================================
// gfx/vulkan/render_state.cpp - Estado de rasterização (backend Vulkan)
//
// O estado fica guardado na CPU e é aplicado em cada draw (pipeline.cpp):
// blend e máscara de cor entram na chave do VkPipeline; cull, profundidade,
// depth bias e largura de linha são estados dinâmicos.
// ============================================================================

#include "gfx/render_state.h"

#include "context.h"

namespace gfx
{

namespace
{
vk::RenderStateDesc s_State;
} // namespace

namespace vk
{
const RenderStateDesc& CurrentRenderState()
{
    return s_State;
}
} // namespace vk

void InitRenderState()
{
    // Como o OpenGL: tudo desligado; quando o cull for ligado, descarta a face traseira (frente CCW)
    s_State = vk::RenderStateDesc();
}

void SetBlendMode(BlendMode mode)          { s_State.blend = mode; }
void SetDepthTest(bool enabled)            { s_State.depth_test = enabled; }
void SetDepthWrite(bool enabled)           { s_State.depth_write = enabled; }
void SetDepthCompare(CompareOp op)         { s_State.depth_compare = op; }
void SetCullMode(CullMode mode)            { s_State.cull = mode; }
void SetColorWrite(bool enabled)           { s_State.color_write = enabled; }
void SetLineWidth(float width)             { s_State.line_width = width; }
void SetClipPlaneEnabled(bool enabled)     { s_State.clip_plane = enabled; }

void SetDepthBias(bool enabled, float factor, float units)
{
    s_State.depth_bias  = enabled;
    s_State.bias_factor = factor;
    s_State.bias_units  = units;
}

bool IsDepthTestEnabled()
{
    return s_State.depth_test;
}

bool IsBlendEnabled()
{
    return s_State.blend != BlendMode::Opaque;
}

} // namespace gfx
