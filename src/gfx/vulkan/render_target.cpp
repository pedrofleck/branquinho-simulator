// ============================================================================
// gfx/vulkan/render_target.cpp - Alvos de renderização e passadas (backend Vulkan)
//
// Cada alvo vira uma passada de dynamic rendering, aberta no primeiro draw ou
// Clear depois de BindRenderTarget e fechada antes de qualquer cópia, blit,
// troca de layout ou troca de alvo. Clear com a passada fechada abre a passada
// com loadOp CLEAR; com ela aberta usa vkCmdClearAttachments.
//
// Orientação (ver context.h): os alvos offscreen guardam as linhas como o
// OpenGL; a janela (swapchain) guarda de cima para baixo. As regiões dos
// blits são dadas em coordenadas do OpenGL (origem embaixo) e convertidas.
// ============================================================================

#include "gfx/render_target.h"

#include <algorithm>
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
    TextureHandle    color;          // Cor amostrável (samples == 1, não externa)
    TextureHandle    depth;          // Profundidade amostrável
    vk::Image        color_msaa;     // Cor multisample (samples > 1)
    vk::Image        depth_owned;    // Profundidade não amostrável
    vk::Image        resolve;        // Cópia single-sample da cor MSAA (para blits)
    vk::Image        depth_resolve;  // Cópia single-sample da profundidade MSAA (para BlitDepth)
    TextureHandle    external;       // SetColorLayer
    int              external_layer = 0;
};

std::vector<RenderTargetRecord> s_Targets(1); // índice 0 = janela
std::vector<std::uint32_t>      s_FreeTargets;
RenderTargetHandle              s_Bound;
int                             s_Viewport[4] = { 0, 0, 0, 0 };

struct ActivePass
{
    bool               active = false;
    RenderTargetHandle target;
    vk::PassInfo       info;
    vk::Image*         color = nullptr;
    vk::Image*         depth = nullptr;
};
ActivePass s_Pass;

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

VkSampleCountFlagBits ToSampleCount(int samples)
{
    const int max = GetMaxSamples();
    samples = std::clamp(samples, 1, max);
    int bit = 1;
    while (bit * 2 <= samples)
        bit *= 2;
    return static_cast<VkSampleCountFlagBits>(bit);
}

struct Attachments
{
    vk::Image*  color      = nullptr;
    VkImageView color_view = VK_NULL_HANDLE;
    vk::Image*  depth      = nullptr;
    bool        window     = false;
};

// Anexos do alvo (nulo = janela). Retorna false se o alvo não estiver disponível.
bool GetAttachments(RenderTargetHandle rt, Attachments& out)
{
    out = Attachments();
    if (!rt)
    {
        out.window     = true;
        out.color      = vk::WindowColorImage();
        out.depth      = vk::WindowDepthImage();
        out.color_view = out.color ? out.color->target_view : VK_NULL_HANDLE;
        return out.color != nullptr;
    }
    RenderTargetRecord* r = GetTarget(rt);
    if (!r)
        return false;
    if (r->color_msaa.image)
    {
        out.color      = &r->color_msaa;
        out.color_view = r->color_msaa.target_view;
    }
    else if (r->external)
    {
        out.color = vk::GetTextureImage(r->external);
        if (out.color)
        {
            out.color_view = vk::LayerView(*out.color, static_cast<std::uint32_t>(std::max(0, r->external_layer)));
            vk::MarkFrameTransitions(r->external);
        }
    }
    else if (r->color)
    {
        out.color = vk::GetTextureImage(r->color);
        if (out.color)
        {
            out.color_view = out.color->target_view;
            vk::MarkFrameTransitions(r->color);
        }
    }
    if (r->depth)
    {
        out.depth = vk::GetTextureImage(r->depth);
        vk::MarkFrameTransitions(r->depth);
    }
    else if (r->depth_owned.image)
    {
        out.depth = &r->depth_owned;
    }
    return out.color != nullptr || out.depth != nullptr;
}

bool BeginPass(RenderTargetHandle rt, bool clear_color, const glm::vec4& color_value,
               bool clear_depth, float depth_value)
{
    vk::EndPass();
    Attachments att;
    if (!GetAttachments(rt, att))
        return false;
    VkCommandBuffer cmd = vk::FrameCmd();

    VkRenderingAttachmentInfo color{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingAttachmentInfo depth{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingInfo rendering{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.layerCount = 1;

    VkExtent2D extent = { 0, 0 };
    if (att.color)
    {
        const bool was_undefined = att.color->layout == VK_IMAGE_LAYOUT_UNDEFINED;
        vk::TransitionImage(cmd, *att.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, true);
        color.imageView   = att.color_view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp      = clear_color ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                        : (was_undefined ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD);
        color.storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = { { color_value.r, color_value.g, color_value.b, color_value.a } };
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments    = &color;
        extent = att.color->extent;
    }
    if (att.depth)
    {
        const bool was_undefined = att.depth->layout == VK_IMAGE_LAYOUT_UNDEFINED;
        vk::TransitionImage(cmd, *att.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);
        depth.imageView   = att.depth->target_view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp      = clear_depth ? VK_ATTACHMENT_LOAD_OP_CLEAR
                                        : (was_undefined ? VK_ATTACHMENT_LOAD_OP_DONT_CARE : VK_ATTACHMENT_LOAD_OP_LOAD);
        depth.storeOp     = VK_ATTACHMENT_STORE_OP_STORE;
        depth.clearValue.depthStencil = { depth_value, 0 };
        rendering.pDepthAttachment = &depth;
        if (!att.color)
            extent = att.depth->extent;
        else
        {
            extent.width  = std::min(extent.width, att.depth->extent.width);
            extent.height = std::min(extent.height, att.depth->extent.height);
        }
    }
    rendering.renderArea = { { 0, 0 }, extent };
    vkCmdBeginRendering(cmd, &rendering);
    vk::ResetBoundPipelineState();

    s_Pass.active             = true;
    s_Pass.target             = rt;
    s_Pass.color              = att.color;
    s_Pass.depth              = att.depth;
    s_Pass.info.color_format  = att.color ? att.color->target_format : VK_FORMAT_UNDEFINED;
    s_Pass.info.depth_format  = att.depth ? att.depth->format : VK_FORMAT_UNDEFINED;
    s_Pass.info.samples       = att.color ? att.color->samples : (att.depth ? att.depth->samples : VK_SAMPLE_COUNT_1_BIT);
    s_Pass.info.top_down      = att.window;
    s_Pass.info.extent        = extent;
    return true;
}

// Retângulo do OpenGL (origem embaixo) -> offsets da imagem.
void ToImageRect(const vk::Image& image, int x0, int y0, int x1, int y1, VkOffset3D out[2])
{
    const int h = static_cast<int>(image.extent.height);
    const int w = static_cast<int>(image.extent.width);
    x0 = std::clamp(x0, 0, w);
    x1 = std::clamp(x1, 0, w);
    y0 = std::clamp(y0, 0, h);
    y1 = std::clamp(y1, 0, h);
    if (image.top_down)
    {
        y0 = h - y0;
        y1 = h - y1;
    }
    out[0] = { x0, y0, 0 };
    out[1] = { x1, y1, 1 };
}

bool SupportsBlit(VkFormat format)
{
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(vk::Ctx().physical_device, format, &props);
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
    return (props.optimalTilingFeatures & need) == need;
}

// Cor single-sample do alvo para leitura (resolve do MSAA quando preciso).
vk::Image* ColorSource(VkCommandBuffer cmd, RenderTargetHandle rt, std::uint32_t& layer)
{
    layer = 0;
    if (!rt)
        return vk::WindowColorImage();
    RenderTargetRecord* r = GetTarget(rt);
    if (!r)
        return nullptr;
    if (r->color_msaa.image)
    {
        if (!r->resolve.image)
        {
            vk::ImageCreateInfo info;
            info.format = r->color_msaa.format;
            info.width  = r->color_msaa.extent.width;
            info.height = r->color_msaa.extent.height;
            info.usage  = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            if (!vk::CreateImage(info, r->resolve))
                return nullptr;
        }
        vk::TransitionImage(cmd, r->color_msaa, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        vk::TransitionImage(cmd, r->resolve, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkImageResolve region{};
        region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        region.extent         = { r->resolve.extent.width, r->resolve.extent.height, 1 };
        vkCmdResolveImage(cmd, r->color_msaa.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, r->resolve.image,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        return &r->resolve;
    }
    if (r->external)
    {
        layer = static_cast<std::uint32_t>(std::max(0, r->external_layer));
        vk::MarkFrameTransitions(r->external);
        return vk::GetTextureImage(r->external);
    }
    vk::MarkFrameTransitions(r->color);
    return vk::GetTextureImage(r->color);
}

// Profundidade single-sample de um alvo MSAA: resolve da amostra 0 por uma passada vazia
// (VK_RESOLVE_MODE_SAMPLE_ZERO_BIT, garantido desde o Vulkan 1.2). O glBlitFramebuffer de
// profundidade a partir de um alvo multisample também escolhe uma única amostra.
vk::Image* ResolvedDepth(VkCommandBuffer cmd, RenderTargetHandle rt, vk::Image& msaa)
{
    RenderTargetRecord* r = GetTarget(rt);
    if (!r)
        return nullptr;
    if (!r->depth_resolve.image)
    {
        vk::ImageCreateInfo info;
        info.format = msaa.format;
        info.width  = msaa.extent.width;
        info.height = msaa.extent.height;
        info.usage  = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        if (!vk::CreateImage(info, r->depth_resolve))
            return nullptr;
    }
    vk::TransitionImage(cmd, msaa, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);
    vk::TransitionImage(cmd, r->depth_resolve, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, true);

    VkRenderingAttachmentInfo depth{ VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    depth.imageView          = msaa.target_view;
    depth.imageLayout        = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.resolveMode        = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
    depth.resolveImageView   = r->depth_resolve.target_view;
    depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    depth.loadOp             = VK_ATTACHMENT_LOAD_OP_LOAD;
    depth.storeOp            = VK_ATTACHMENT_STORE_OP_STORE;
    VkRenderingInfo rendering{ VK_STRUCTURE_TYPE_RENDERING_INFO };
    rendering.renderArea       = { { 0, 0 }, msaa.extent };
    rendering.layerCount       = 1;
    rendering.pDepthAttachment = &depth;
    vkCmdBeginRendering(cmd, &rendering);
    vkCmdEndRendering(cmd);
    return &r->depth_resolve;
}

vk::Image* DepthImage(RenderTargetHandle rt)
{
    if (!rt)
        return vk::WindowDepthImage();
    RenderTargetRecord* r = GetTarget(rt);
    if (!r)
        return nullptr;
    if (r->depth)
    {
        vk::MarkFrameTransitions(r->depth);
        return vk::GetTextureImage(r->depth);
    }
    return r->depth_owned.image ? &r->depth_owned : nullptr;
}
} // namespace

// ============================================================ gfx::vk:: ===

namespace vk
{

bool BeginPassForDraw(VkCommandBuffer /*cmd*/, PassInfo& out)
{
    if (s_Pass.active && s_Pass.target.id == s_Bound.id)
    {
        out = s_Pass.info;
        return true;
    }
    if (!BeginPass(s_Bound, false, glm::vec4(0.0f), false, 1.0f))
        return false;
    out = s_Pass.info;
    return true;
}

void EndPass()
{
    if (!s_Pass.active)
        return;
    vkCmdEndRendering(FrameCmd());
    s_Pass = ActivePass();
}

bool IsPassActive()
{
    return s_Pass.active;
}

VkViewport CurrentViewport(const PassInfo& pass)
{
    float x = static_cast<float>(s_Viewport[0]);
    float y = static_cast<float>(s_Viewport[1]);
    float w = static_cast<float>(s_Viewport[2]);
    float h = static_cast<float>(s_Viewport[3]);
    if (w <= 0.0f || h <= 0.0f)
    {
        x = 0.0f;
        y = 0.0f;
        w = static_cast<float>(pass.extent.width);
        h = static_cast<float>(pass.extent.height);
    }
    VkViewport vp{};
    vp.x        = x;
    vp.width    = w;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    if (pass.top_down)
    {
        // Janela: altura negativa mantém o NDC do OpenGL com a linha 0 no topo
        vp.y      = static_cast<float>(pass.extent.height) - y;
        vp.height = -h;
    }
    else
    {
        vp.y      = y;
        vp.height = h;
    }
    return vp;
}

void ShutdownRenderTargets()
{
    s_Pass = ActivePass();
    for (std::uint32_t id = 1; id < s_Targets.size(); ++id)
    {
        if (s_Targets[id].alive)
        {
            RenderTargetHandle h;
            h.id = id;
            DestroyRenderTarget(h);
        }
    }
    s_Targets.assign(1, RenderTargetRecord());
    s_FreeTargets.clear();
    s_Bound = RenderTargetHandle();
}

} // namespace vk

// =============================================================== gfx:: ===

RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc)
{
    if (!vk::IsInitialized())
        return RenderTargetHandle();

    RenderTargetRecord rec;
    rec.alive = true;
    rec.desc  = desc;
    const VkSampleCountFlagBits samples = ToSampleCount(desc.samples);

    if (desc.color.enabled && !desc.color.external)
    {
        if (samples != VK_SAMPLE_COUNT_1_BIT)
        {
            vk::ImageCreateInfo info;
            info.format  = vk::ToVkFormat(desc.color.format);
            info.width   = static_cast<std::uint32_t>(std::max(1, desc.width));
            info.height  = static_cast<std::uint32_t>(std::max(1, desc.height));
            info.samples = samples;
            info.usage   = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
            vk::CreateImage(info, rec.color_msaa);
        }
        else
        {
            TextureDesc tex;
            tex.format   = desc.color.format;
            tex.width    = desc.width;
            tex.height   = desc.height;
            tex.mipmaps  = desc.color.mipmaps;
            tex.sampling = desc.color.sampling;
            rec.color = CreateTexture(tex, PixelData::None, nullptr);
        }
    }

    if (desc.depth.format != DepthFormat::None)
    {
        if (desc.depth.sampled && samples == VK_SAMPLE_COUNT_1_BIT)
        {
            TextureDesc tex;
            tex.format = TextureFormat::Depth24;
            tex.width  = desc.width;
            tex.height = desc.height;
            tex.sampling.min_filter = Filter::Nearest;
            tex.sampling.mag_filter = Filter::Nearest;
            rec.depth = CreateTexture(tex, PixelData::None, nullptr);
        }
        else
        {
            vk::ImageCreateInfo info;
            info.format  = vk::Ctx().depth_format;
            info.width   = static_cast<std::uint32_t>(std::max(1, desc.width));
            info.height  = static_cast<std::uint32_t>(std::max(1, desc.height));
            info.samples = samples;
            info.usage   = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                           VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            vk::CreateImage(info, rec.depth_owned);
        }
    }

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
    s_Targets[h.id] = std::move(rec);
    return h;
}

void DestroyRenderTarget(RenderTargetHandle& rt)
{
    if (RenderTargetRecord* r = GetTarget(rt))
    {
        if (s_Pass.active && s_Pass.target.id == rt.id)
            vk::EndPass();
        DestroyTexture(r->color);
        DestroyTexture(r->depth);
        vk::DestroyImage(r->color_msaa);
        vk::DestroyImage(r->depth_owned);
        vk::DestroyImage(r->resolve);
        vk::DestroyImage(r->depth_resolve);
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

void SetColorLayer(RenderTargetHandle rt, TextureHandle array_texture, int layer)
{
    if (RenderTargetRecord* r = GetTarget(rt))
    {
        if (s_Pass.active && s_Pass.target.id == rt.id)
            vk::EndPass();
        r->external       = array_texture;
        r->external_layer = layer;
    }
}

void BindRenderTarget(RenderTargetHandle rt)
{
    s_Bound = GetTarget(rt) ? rt : RenderTargetHandle();
    if (s_Pass.active && s_Pass.target.id != s_Bound.id)
        vk::EndPass();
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

void Clear(bool color, bool depth, const glm::vec4& clear_color, float clear_depth)
{
    if (!vk::IsInitialized() || (!color && !depth))
        return;
    if (!s_Bound && color)
        vk::SetWindowClearColor(clear_color);

    if (s_Pass.active && s_Pass.target.id == s_Bound.id)
    {
        // Passada aberta: limpa os anexos inteiros (glClear ignora o viewport)
        VkClearAttachment attachments[2] = {};
        std::uint32_t count = 0;
        if (color && s_Pass.color)
        {
            attachments[count].aspectMask      = VK_IMAGE_ASPECT_COLOR_BIT;
            attachments[count].colorAttachment = 0;
            attachments[count].clearValue.color = { { clear_color.r, clear_color.g, clear_color.b, clear_color.a } };
            ++count;
        }
        if (depth && s_Pass.depth)
        {
            attachments[count].aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            attachments[count].clearValue.depthStencil = { clear_depth, 0 };
            ++count;
        }
        if (count == 0)
            return;
        VkClearRect rect{};
        rect.rect       = { { 0, 0 }, s_Pass.info.extent };
        rect.layerCount = 1;
        vkCmdClearAttachments(vk::FrameCmd(), count, attachments, 1, &rect);
        return;
    }
    BeginPass(s_Bound, color, clear_color, depth, clear_depth);
}

void BlitColor(RenderTargetHandle src, RenderTargetHandle dst, int src_w, int src_h, int dst_w, int dst_h, BlitFilter filter)
{
    if (!vk::IsInitialized())
        return;
    vk::EndPass();
    VkCommandBuffer cmd = vk::FrameCmd();

    std::uint32_t src_layer = 0;
    vk::Image* src_image = ColorSource(cmd, src, src_layer);
    vk::Image* dst_image = nullptr;
    std::uint32_t dst_layer = 0;
    if (!dst)
    {
        dst_image = vk::WindowColorImage();
    }
    else if (RenderTargetRecord* r = GetTarget(dst))
    {
        if (r->color_msaa.image)
        {
            vk::WarnOnce("BlitColor para um alvo multisample não é suportado");
            return;
        }
        if (r->external)
        {
            dst_layer = static_cast<std::uint32_t>(std::max(0, r->external_layer));
            dst_image = vk::GetTextureImage(r->external);
            vk::MarkFrameTransitions(r->external);
        }
        else
        {
            dst_image = vk::GetTextureImage(r->color);
            vk::MarkFrameTransitions(r->color);
        }
    }
    if (!src_image || !dst_image || src_image == dst_image)
        return;

    vk::TransitionImage(cmd, *src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk::TransitionImage(cmd, *dst_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageBlit blit{};
    blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, src_layer, 1 };
    blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, dst_layer, 1 };
    ToImageRect(*src_image, 0, 0, src_w, src_h, blit.srcOffsets);
    ToImageRect(*dst_image, 0, 0, dst_w, dst_h, blit.dstOffsets);
    vkCmdBlitImage(cmd, src_image->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image->image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit,
                   filter == BlitFilter::Linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

void BlitDepth(RenderTargetHandle src, RenderTargetHandle dst, int w, int h)
{
    if (!vk::IsInitialized())
        return;
    vk::EndPass();
    VkCommandBuffer cmd = vk::FrameCmd();
    vk::Image* src_image = DepthImage(src);
    vk::Image* dst_image = DepthImage(dst);
    if (!src_image || !dst_image || src_image == dst_image)
        return;
    if (dst_image->samples != VK_SAMPLE_COUNT_1_BIT)
    {
        vk::WarnOnce("BlitDepth para um alvo multisample não é suportado");
        return;
    }
    if (src_image->samples != VK_SAMPLE_COUNT_1_BIT)
    {
        src_image = ResolvedDepth(cmd, src, *src_image);
        if (!src_image)
            return;
    }

    vk::TransitionImage(cmd, *src_image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vk::TransitionImage(cmd, *dst_image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    const bool same_layout = src_image->top_down == dst_image->top_down &&
                             src_image->extent.width == dst_image->extent.width &&
                             src_image->extent.height == dst_image->extent.height;
    if (same_layout)
    {
        VkImageCopy region{};
        region.srcSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 };
        region.dstSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 };
        region.extent = { std::min<std::uint32_t>(static_cast<std::uint32_t>(w), src_image->extent.width),
                          std::min<std::uint32_t>(static_cast<std::uint32_t>(h), src_image->extent.height), 1 };
        if (src_image->top_down)
            region.srcOffset.y = region.dstOffset.y =
                static_cast<std::int32_t>(src_image->extent.height - region.extent.height);
        vkCmdCopyImage(cmd, src_image->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image->image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        return;
    }
    if (!SupportsBlit(src_image->format))
    {
        vk::WarnOnce("BlitDepth entre alvos de orientação/tamanho diferentes sem suporte a blit de profundidade");
        return;
    }
    VkImageBlit blit{};
    blit.srcSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 };
    blit.dstSubresource = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1 };
    ToImageRect(*src_image, 0, 0, w, h, blit.srcOffsets);
    ToImageRect(*dst_image, 0, 0, w, h, blit.dstOffsets);
    vkCmdBlitImage(cmd, src_image->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst_image->image,
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_NEAREST);
}

} // namespace gfx
