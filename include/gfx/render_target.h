// ============================================================================
// gfx/render_target.h - Alvos de renderização (framebuffers) e cópias entre eles
//
//   gfx::RenderTargetDesc desc;
//   desc.width = w;  desc.height = h;
//   desc.color.format = gfx::TextureFormat::RGBA8;      // textura amostrável
//   desc.depth.format = gfx::DepthFormat::Depth24Stencil8;
//   gfx::RenderTargetHandle rt = gfx::CreateRenderTarget(desc);
//   gfx::BindRenderTarget(rt);  gfx::SetViewport(0, 0, w, h);  gfx::Clear(...);
//   ... draws ...
//   gfx::BindRenderTarget(gfx::RenderTargetHandle());   // volta para a janela
//   gfx::BindTexture(unit, gfx::GetColorTexture(rt));
//
// O handle nulo representa a janela (swapchain).
// Anexos com samples > 1 não são amostráveis: use BlitColor/BlitDepth para
// resolvê-los num alvo de 1 amostra.
//
// Cada alvo vira uma passada de dynamic rendering (Vulkan 1.3), aberta no
// primeiro draw ou Clear; Blit = vkCmdBlitImage / resolve, com as barreiras de
// layout inseridas pela camada. As coordenadas (viewport, blits) seguem a
// convenção do jogo: origem no canto inferior esquerdo e profundidade NDC em
// [-1, 1] (VK_EXT_depth_clip_control), ver src/gfx/vulkan/context.h.
// ============================================================================

#ifndef _GFX_RENDER_TARGET_H
#define _GFX_RENDER_TARGET_H

#include <cstdint>
#include <glm/vec4.hpp>

#include "gfx/texture.h"

namespace gfx
{

struct RenderTargetHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
};

enum class DepthFormat
{
    None,
    Depth24,
    Depth24Stencil8,
};

struct ColorAttachmentDesc
{
    bool          enabled  = true;
    bool          external = false;  // Cor fornecida depois por SetColorLayer (sem textura própria)
    TextureFormat format   = TextureFormat::RGBA8;
    bool          mipmaps = false;   // Aloca a cadeia de mipmaps (gere com GenerateMipmaps após renderizar)
    SamplingDesc  sampling;          // Amostragem da textura de cor (ignorada com samples > 1)
};

struct DepthAttachmentDesc
{
    DepthFormat format  = DepthFormat::None;
    bool        sampled = false;     // true = textura amostrável (nearest, clamp); false = renderbuffer
};

struct RenderTargetDesc
{
    int                 width   = 0;
    int                 height  = 0;
    int                 samples = 1;  // > 1 = MSAA (anexos em renderbuffers multisample)
    ColorAttachmentDesc color;
    DepthAttachmentDesc depth;
};

// Retorna o handle nulo (e registra o erro) se o framebuffer ficar incompleto.
RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc);
void               DestroyRenderTarget(RenderTargetHandle& rt);

TextureHandle      GetColorTexture(RenderTargetHandle rt);
TextureHandle      GetDepthTexture(RenderTargetHandle rt);

// Troca o anexo de cor por uma camada de um Texture2DArray (bake do atlas de impostores).
void               SetColorLayer(RenderTargetHandle rt, TextureHandle array_texture, int layer);

// Liga o alvo para os próximos draws (nulo = janela). Liga o multisample
// apenas quando o alvo tem mais de uma amostra. Não altera o viewport.
void               BindRenderTarget(RenderTargetHandle rt);
RenderTargetHandle GetBoundRenderTarget();

int                GetMaxSamples(); // Maior número de amostras MSAA suportado

void               SetViewport(int x, int y, int width, int height);
void               GetViewport(int out_xywh[4]);

// Limpa os anexos do alvo ligado (cor e/ou profundidade).
void               Clear(bool color, bool depth, const glm::vec4& clear_color = glm::vec4(0.0f), float clear_depth = 1.0f);

// Copia retângulos entre alvos (nulo = janela). Com origem multisample, a cópia resolve as amostras.
enum class BlitFilter { Nearest, Linear };
void               BlitColor(RenderTargetHandle src, RenderTargetHandle dst,
                             int src_w, int src_h, int dst_w, int dst_h, BlitFilter filter);
// Cópia de profundidade (mesmo tamanho; sempre nearest). Erros de formato incompatível
// com o framebuffer padrão são descartados (a origem pode ser a janela com AA desligado).
void               BlitDepth(RenderTargetHandle src, RenderTargetHandle dst, int w, int h);

} // namespace gfx

#endif // _GFX_RENDER_TARGET_H
