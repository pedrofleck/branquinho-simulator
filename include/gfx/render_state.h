// ============================================================================
// gfx/render_state.h - Estado fixo de rasterização (blend, depth, cull, cor)
//
// Todo o código do jogo altera esse estado por estas funções, e não por
// glEnable/glBlendFunc/glDepthMask direto. Cada setter vale para os draws
// seguintes até ser trocado, como no OpenGL.
//
// Backend OpenGL: cada setter emite a chamada GL correspondente na hora.
// Backend Vulkan (futuro): o estado atual compõe a chave do VkPipeline usado
// no próximo draw (com cache de pipelines), ou vira dynamic state do 1.3.
//
// Convenções fixas do projeto (InitRenderState): frente das faces em sentido
// anti-horário (CCW) e descarte das faces traseiras quando o cull está ligado.
// ============================================================================

#ifndef _GFX_RENDER_STATE_H
#define _GFX_RENDER_STATE_H

namespace gfx
{

enum class BlendMode
{
    Opaque,            // Blend desligado
    Alpha,             // src*a + dst*(1-a)                 (transparência comum)
    AlphaKeepDstAlpha, // como Alpha na cor, mas preserva o alfa do destino
    Additive,          // src + dst
    AlphaAdditive,     // src*a + dst                       (brilhos)
    Premultiplied,     // src + dst*(1-a)                   (cor já multiplicada pelo alfa)
};

enum class CompareOp
{
    Less,
    LessEqual,
    Always,
};

enum class CullMode
{
    None,
    Back,
};

// Aplica as convenções fixas (frente CCW, descarte da face traseira).
void InitRenderState();

void SetBlendMode(BlendMode mode);
void SetDepthTest(bool enabled);
void SetDepthWrite(bool enabled);
void SetDepthCompare(CompareOp op);
void SetCullMode(CullMode mode);
void SetColorWrite(bool enabled);
void SetLineWidth(float width); // Largura de linhas (Topology::Lines); 1.0 = padrão

// Consultas usadas para salvar/restaurar estado em overlays.
bool IsDepthTestEnabled();
bool IsBlendEnabled();

} // namespace gfx

#endif // _GFX_RENDER_STATE_H
