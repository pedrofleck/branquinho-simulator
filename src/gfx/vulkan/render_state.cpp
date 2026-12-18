// ============================================================================
// gfx/vulkan/render_state.cpp - Estado de rasterização (backend Vulkan)
//
// O estado fica guardado na CPU: no Vulkan ele faz parte da chave do
// VkPipeline do próximo draw (junto com o layout de vértices, a topologia e
// os formatos do alvo), montado a partir do próximo passo da Fase 3.
// ============================================================================

#include "gfx/render_state.h"

namespace gfx
{

namespace
{
struct RenderState
{
    BlendMode blend         = BlendMode::Opaque;
    bool      depth_test    = false;
    bool      depth_write   = true;
    CompareOp depth_compare = CompareOp::Less;
    CullMode  cull          = CullMode::None;
    bool      color_write   = true;
    float     line_width    = 1.0f;
    bool      depth_bias    = false;
    float     bias_factor   = 0.0f;
    float     bias_units    = 0.0f;
    bool      clip_plane    = false;
};

RenderState s_State;
} // namespace

void InitRenderState()
{
    // Mesmo ponto de partida do OpenGL: frente CCW, descarte da face traseira
    s_State      = RenderState();
    s_State.cull = CullMode::Back;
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
