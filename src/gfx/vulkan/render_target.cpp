// ============================================================================
// gfx/vulkan/render_target.cpp - Alvos de renderização (backend Vulkan)
//
// Fase 3, passo 1: registra os alvos (com texturas de cor/profundidade
// registradas em gfx::texture), o viewport e o alvo ligado. Clear na janela
// define a cor com que o quadro começa; os demais clears e cópias são ignorados.
// ============================================================================

#include "gfx/render_target.h"

#include <vector>

#include "context.h"

namespace gfx
{

namespace
{
struct RenderTargetRecord
{
    bool             alive = false;
    RenderTargetDesc desc;
    TextureHandle    color;
    TextureHandle    depth;
};

std::vector<RenderTargetRecord> s_Targets(1); // índice 0 = janela
std::vector<std::uint32_t>      s_FreeTargets;
RenderTargetHandle              s_Bound;
int                             s_Viewport[4] = { 0, 0, 0, 0 };

RenderTargetRecord* GetTarget(RenderTargetHandle h)
{
    return (h.id != 0 && h.id < s_Targets.size() && s_Targets[h.id].alive) ? &s_Targets[h.id] : nullptr;
}

int HighestBit(VkSampleCountFlags flags)
{
    for (int samples = 64; samples > 1; samples >>= 1)
        if (flags & static_cast<VkSampleCountFlags>(samples))
            return samples;
    return 1;
}
} // namespace

RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc)
{
    RenderTargetHandle h;
    if (!s_FreeTargets.empty())
    {
        h.id = s_FreeTargets.back();
        s_FreeTargets.pop_back();
    }
    else
    {
        s_Targets.emplace_back();
        h.id = static_cast<std::uint32_t>(s_Targets.size() - 1);
    }

    RenderTargetRecord rec;
    rec.alive = true;
    rec.desc  = desc;
    if (desc.color.enabled && !desc.color.external && desc.samples <= 1)
    {
        TextureDesc tex;
        tex.format   = desc.color.format;
        tex.width    = desc.width;
        tex.height   = desc.height;
        tex.mipmaps  = desc.color.mipmaps;
        tex.sampling = desc.color.sampling;
        rec.color = CreateTexture(tex, PixelData::None, nullptr);
    }
    if (desc.depth.format != DepthFormat::None && desc.depth.sampled && desc.samples <= 1)
    {
        TextureDesc tex;
        tex.format = TextureFormat::Depth24;
        tex.width  = desc.width;
        tex.height = desc.height;
        rec.depth = CreateTexture(tex, PixelData::None, nullptr);
    }
    s_Targets[h.id] = rec;
    return h;
}

void DestroyRenderTarget(RenderTargetHandle& rt)
{
    if (RenderTargetRecord* r = GetTarget(rt))
    {
        DestroyTexture(r->color);
        DestroyTexture(r->depth);
        *r = RenderTargetRecord();
        s_FreeTargets.push_back(rt.id);
        if (s_Bound.id == rt.id)
            s_Bound = RenderTargetHandle();
    }
    rt = RenderTargetHandle();
}

TextureHandle GetColorTexture(RenderTargetHandle rt)
{
    const RenderTargetRecord* r = GetTarget(rt);
    return r ? r->color : TextureHandle();
}

TextureHandle GetDepthTexture(RenderTargetHandle rt)
{
    const RenderTargetRecord* r = GetTarget(rt);
    return r ? r->depth : TextureHandle();
}

void SetColorLayer(RenderTargetHandle, TextureHandle, int)
{
}

void BindRenderTarget(RenderTargetHandle rt)
{
    s_Bound = GetTarget(rt) ? rt : RenderTargetHandle();
}

RenderTargetHandle GetBoundRenderTarget()
{
    return s_Bound;
}

int GetMaxSamples()
{
    if (!vk::IsInitialized())
        return 1;
    const VkPhysicalDeviceLimits& limits = vk::Ctx().properties.limits;
    return HighestBit(limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts);
}

void SetViewport(int x, int y, int width, int height)
{
    s_Viewport[0] = x;
    s_Viewport[1] = y;
    s_Viewport[2] = width;
    s_Viewport[3] = height;
}

void GetViewport(int out_xywh[4])
{
    for (int i = 0; i < 4; ++i)
        out_xywh[i] = s_Viewport[i];
}

void Clear(bool color, bool /*depth*/, const glm::vec4& clear_color, float /*clear_depth*/)
{
    if (color && !s_Bound)
        vk::SetWindowClearColor(clear_color);
}

void BlitColor(RenderTargetHandle, RenderTargetHandle, int, int, int, int, BlitFilter)
{
}

void BlitDepth(RenderTargetHandle, RenderTargetHandle, int, int)
{
}

} // namespace gfx
