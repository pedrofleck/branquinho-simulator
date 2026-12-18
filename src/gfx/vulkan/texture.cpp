// ============================================================================
// gfx/vulkan/texture.cpp - Imagens, texturas e samplers (backend Vulkan)
//
// - Formatos: R8 -> R8_UNORM; RGB8/RGBA8 -> R8G8B8A8_UNORM; SRGB8(_Alpha8) ->
//   R8G8B8A8_SRGB; RGB16F -> R16G16B16A16_SFLOAT; profundidade -> D32_SFLOAT
//   (sem stencil: o jogo não usa). Os pixels são convertidos na CPU quando o
//   formato enviado difere (RGB -> RGBA, float -> half).
// - As linhas ficam na mesma ordem do OpenGL (linha 0 = primeira enviada).
// - Envio de pixels: no command buffer de uploads (antes do quadro) enquanto a
//   imagem só é amostrada; imagens que já mudaram de layout no quadro (alvos,
//   mipmaps gerados em jogo) recebem a cópia no próprio quadro, na ordem dos
//   comandos, como no OpenGL.
// - Samplers: um VkSampler por combinação de filtro/wrap/anisotropia (cache).
// ============================================================================

#include "gfx/texture.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

#include <glm/gtc/packing.hpp>

#include "context.h"

namespace gfx
{

namespace
{
struct TextureRecord
{
    bool        alive = false;
    TextureDesc desc;
    vk::Image   image;
    bool        frame_transitions = false; // Já mudou de layout no command buffer do quadro
    bool        mips_ready        = false; // Cadeia de mips gerada (senão a amostragem fica na mip 0)
};

struct SamplerRecord
{
    bool         alive = false;
    SamplingDesc desc;
};

std::vector<TextureRecord> s_Textures(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreeTextures;
std::vector<SamplerRecord> s_Samplers(1);
std::vector<std::uint32_t> s_FreeSamplers;
vk::TextureUnit            s_Units[vk::kMaxTextureUnits];
vk::Image                  s_Neutral2D;
vk::Image                  s_NeutralArray;

using SamplerKey = std::tuple<int, int, int, int, float, bool>;
std::map<SamplerKey, VkSampler> s_SamplerCache;

TextureRecord* GetTexture(TextureHandle h)
{
    return (h.id != 0 && h.id < s_Textures.size() && s_Textures[h.id].alive) ? &s_Textures[h.id] : nullptr;
}

SamplerRecord* GetSamplerRecord(SamplerHandle h)
{
    return (h.id != 0 && h.id < s_Samplers.size() && s_Samplers[h.id].alive) ? &s_Samplers[h.id] : nullptr;
}

VkFormat FormatOf(TextureFormat f)
{
    switch (f)
    {
        case TextureFormat::R8:              return VK_FORMAT_R8_UNORM;
        case TextureFormat::RGB8:
        case TextureFormat::RGBA8:           return VK_FORMAT_R8G8B8A8_UNORM;
        case TextureFormat::SRGB8:
        case TextureFormat::SRGB8_Alpha8:    return VK_FORMAT_R8G8B8A8_SRGB;
        case TextureFormat::RGB16F:          return VK_FORMAT_R16G16B16A16_SFLOAT;
        case TextureFormat::Depth24:
        case TextureFormat::Depth24Stencil8: return vk::Ctx().depth_format;
    }
    return VK_FORMAT_R8G8B8A8_UNORM;
}

std::uint32_t TexelSize(VkFormat f)
{
    switch (f)
    {
        case VK_FORMAT_R8_UNORM:            return 1;
        case VK_FORMAT_R16G16B16A16_SFLOAT: return 8;
        default:                            return 4;
    }
}

// Converte 'count' pixels do formato enviado para o formato da imagem.
void ConvertPixels(PixelData src_format, const void* src, VkFormat dst_format, std::size_t count, std::uint8_t* dst)
{
    int channels = 4;
    switch (src_format)
    {
        case PixelData::R_U8:    channels = 1; break;
        case PixelData::RGB_U8:  channels = 3; break;
        case PixelData::RGBA_U8: channels = 4; break;
        case PixelData::RGB_F32: channels = 3; break;
        case PixelData::None:    return;
    }
    const bool  is_float = (src_format == PixelData::RGB_F32);
    const auto* bytes    = static_cast<const std::uint8_t*>(src);
    const auto* floats   = static_cast<const float*>(src);

    // Canal c do pixel i como float [0, 1] (ou HDR); canais ausentes = (0, 0, 0, 1) como no OpenGL.
    auto channel = [&](std::size_t i, int c) -> float {
        if (c >= channels)
            return (c == 3) ? 1.0f : 0.0f;
        return is_float ? floats[i * channels + c] : bytes[i * channels + c] / 255.0f;
    };
    auto channel_u8 = [&](std::size_t i, int c) -> std::uint8_t {
        if (!is_float)
            return (c < channels) ? bytes[i * channels + c] : static_cast<std::uint8_t>(c == 3 ? 255 : 0);
        return static_cast<std::uint8_t>(std::clamp(channel(i, c), 0.0f, 1.0f) * 255.0f + 0.5f);
    };

    if (dst_format == VK_FORMAT_R8_UNORM)
    {
        for (std::size_t i = 0; i < count; ++i)
            dst[i] = channel_u8(i, 0);
    }
    else if (dst_format == VK_FORMAT_R16G16B16A16_SFLOAT)
    {
        auto* out = reinterpret_cast<std::uint16_t*>(dst);
        for (std::size_t i = 0; i < count; ++i)
            for (int c = 0; c < 4; ++c)
                out[i * 4 + c] = glm::packHalf1x16(channel(i, c));
    }
    else if (src_format == PixelData::RGBA_U8)
    {
        std::memcpy(dst, src, count * 4);
    }
    else
    {
        for (std::size_t i = 0; i < count; ++i)
            for (int c = 0; c < 4; ++c)
                dst[i * 4 + c] = channel_u8(i, c);
    }
}

std::uint32_t MipCount(int width, int height)
{
    const int largest = std::max(1, std::max(width, height));
    return static_cast<std::uint32_t>(std::floor(std::log2(static_cast<float>(largest)))) + 1;
}

VkFormatFeatureFlags OptimalFeatures(VkFormat format)
{
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(vk::Ctx().physical_device, format, &props);
    return props.optimalTilingFeatures;
}

// Copia pixels (já no formato da imagem) do staging para (x, y, camada) da mip 0.
void RecordCopy(VkCommandBuffer cmd, vk::Image& image, const vk::TransientAllocation& staging,
                int x, int y, int first_layer, int layer_count, int w, int h)
{
    vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkBufferImageCopy region{};
    region.bufferOffset     = staging.offset;
    region.imageSubresource = { image.aspect, 0, static_cast<std::uint32_t>(first_layer),
                                static_cast<std::uint32_t>(layer_count) };
    region.imageOffset      = { x, y, 0 };
    region.imageExtent      = { static_cast<std::uint32_t>(w), static_cast<std::uint32_t>(h), 1 };
    vkCmdCopyBufferToImage(cmd, staging.buffer, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
}

// Gera as mips 1..N por blits sucessivos. Termina com a imagem em TRANSFER_SRC.
void RecordMipmaps(VkCommandBuffer cmd, vk::Image& image)
{
    if (image.mip_levels <= 1)
        return;
    vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);

    auto mip_barrier = [&](std::uint32_t mip) {
        VkImageMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
        barrier.srcStageMask        = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        barrier.srcAccessMask       = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask        = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
        barrier.dstAccessMask       = VK_ACCESS_2_TRANSFER_READ_BIT;
        barrier.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.image               = image.image;
        barrier.subresourceRange    = { image.aspect, mip, 1, 0, image.layers };
        VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
        dep.imageMemoryBarrierCount = 1;
        dep.pImageMemoryBarriers    = &barrier;
        vkCmdPipelineBarrier2(cmd, &dep);
    };

    std::int32_t w = static_cast<std::int32_t>(image.extent.width);
    std::int32_t h = static_cast<std::int32_t>(image.extent.height);
    for (std::uint32_t mip = 1; mip < image.mip_levels; ++mip)
    {
        mip_barrier(mip - 1);
        const std::int32_t nw = std::max(1, w / 2);
        const std::int32_t nh = std::max(1, h / 2);
        VkImageBlit blit{};
        blit.srcSubresource = { image.aspect, mip - 1, 0, image.layers };
        blit.srcOffsets[1]  = { w, h, 1 };
        blit.dstSubresource = { image.aspect, mip, 0, image.layers };
        blit.dstOffsets[1]  = { nw, nh, 1 };
        vkCmdBlitImage(cmd, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, image.image,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
        w = nw;
        h = nh;
    }
    mip_barrier(image.mip_levels - 1);
    image.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
}

// base_only: força a mip 0 (cadeia de mips ainda não gerada, como textura incompleta no OpenGL).
VkSampler SamplerFor(const SamplingDesc& desc, bool base_only = false)
{
    const float max_supported = vk::Ctx().properties.limits.maxSamplerAnisotropy;
    const float anisotropy    = (desc.max_anisotropy > 1.0f && max_supported > 1.0f)
                                    ? std::min(desc.max_anisotropy, max_supported) : 1.0f;
    const SamplerKey key{ static_cast<int>(desc.min_filter), static_cast<int>(desc.mag_filter),
                          static_cast<int>(desc.wrap_u), static_cast<int>(desc.wrap_v), anisotropy, base_only };
    const auto it = s_SamplerCache.find(key);
    if (it != s_SamplerCache.end())
        return it->second;

    auto to_filter = [](Filter f) { return (f == Filter::Nearest) ? VK_FILTER_NEAREST : VK_FILTER_LINEAR; };
    auto to_wrap   = [](Wrap w) { return (w == Wrap::Repeat) ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                                             : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; };
    VkSamplerCreateInfo info{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    info.magFilter    = to_filter(desc.mag_filter);
    info.minFilter    = to_filter(desc.min_filter);
    info.addressModeU = to_wrap(desc.wrap_u);
    info.addressModeV = to_wrap(desc.wrap_v);
    info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    // Como no OpenGL: só LinearMipmapLinear usa as mips; os demais filtros leem a mip 0.
    if (desc.min_filter == Filter::LinearMipmapLinear && !base_only)
    {
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        info.maxLod     = VK_LOD_CLAMP_NONE;
    }
    else
    {
        info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        info.maxLod     = 0.0f;
    }
    info.anisotropyEnable = anisotropy > 1.0f ? VK_TRUE : VK_FALSE;
    info.maxAnisotropy    = anisotropy;
    info.borderColor      = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

    VkSampler sampler = VK_NULL_HANDLE;
    vk::Check(vkCreateSampler(vk::Ctx().device, &info, nullptr, &sampler), "vkCreateSampler");
    s_SamplerCache[key] = sampler;
    return sampler;
}

bool CreateNeutral(vk::Image& image, bool is_array)
{
    vk::ImageCreateInfo info;
    info.format   = VK_FORMAT_R8G8B8A8_UNORM;
    info.is_array = is_array;
    info.usage    = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!vk::CreateImage(info, image))
        return false;
    const std::uint8_t black[4] = { 0, 0, 0, 255 }; // Textura não ligada no OpenGL: (0, 0, 0, 1)
    vk::TransientAllocation staging = vk::AllocateStaging(4);
    std::memcpy(staging.ptr, black, 4);
    VkCommandBuffer cmd = vk::UploadCmd();
    RecordCopy(cmd, image, staging, 0, 0, 0, 1, 1, 1);
    vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return true;
}
} // namespace

// ============================================================ gfx::vk:: ===

namespace vk
{

VkFormat ToVkFormat(TextureFormat format)
{
    return FormatOf(format);
}

bool IsDepthFormat(VkFormat format)
{
    return format == VK_FORMAT_D32_SFLOAT || format == VK_FORMAT_D24_UNORM_S8_UINT ||
           format == VK_FORMAT_D32_SFLOAT_S8_UINT || format == VK_FORMAT_D16_UNORM;
}

bool CreateImage(const ImageCreateInfo& info, Image& out)
{
    out = Image();
    const bool is_attachment = (info.usage & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) != 0;
    const VkFormat target_format = (is_attachment && info.format == VK_FORMAT_R8G8B8A8_SRGB) ? VK_FORMAT_R8G8B8A8_UNORM
                                                                                             : info.format;
    VkImageCreateInfo image_info{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    if (target_format != info.format)
        image_info.flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT;
    image_info.imageType     = VK_IMAGE_TYPE_2D;
    image_info.format        = info.format;
    image_info.extent        = { std::max(1u, info.width), std::max(1u, info.height), 1 };
    image_info.mipLevels     = std::max(1u, info.mips);
    image_info.arrayLayers   = std::max(1u, info.layers);
    image_info.samples       = info.samples;
    image_info.tiling        = VK_IMAGE_TILING_OPTIMAL;
    image_info.usage         = info.usage;
    image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo alloc{};
    alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (!Check(vmaCreateImage(Ctx().allocator, &image_info, &alloc, &out.image, &out.allocation, nullptr), "vmaCreateImage"))
        return false;

    out.format        = info.format;
    out.target_format = target_format;
    out.aspect     = IsDepthFormat(info.format) ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    out.extent     = { image_info.extent.width, image_info.extent.height };
    out.mip_levels = image_info.mipLevels;
    out.layers     = image_info.arrayLayers;
    out.samples    = info.samples;
    out.is_array   = info.is_array;

    VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    view.image            = out.image;
    view.viewType         = info.is_array ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    view.format           = info.format;
    view.subresourceRange = { out.aspect, 0, out.mip_levels, 0, out.layers };
    if (!Check(vkCreateImageView(Ctx().device, &view, nullptr, &out.view), "vkCreateImageView"))
        return false;

    if (info.usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))
    {
        if (out.mip_levels == 1 && out.layers == 1 && !info.is_array && target_format == info.format)
        {
            out.target_view = out.view;
        }
        else
        {
            view.format           = target_format;
            view.viewType         = VK_IMAGE_VIEW_TYPE_2D;
            view.subresourceRange = { out.aspect, 0, 1, 0, 1 };
            if (!Check(vkCreateImageView(Ctx().device, &view, nullptr, &out.target_view), "vkCreateImageView"))
                return false;
        }
    }
    return true;
}

void DestroyImageNow(Image& image)
{
    if (image.allocation == VK_NULL_HANDLE)
    {
        image = Image(); // Imagem da swapchain: não é nossa
        return;
    }
    VkDevice device = Ctx().device;
    for (VkImageView v : image.layer_views)
        vkDestroyImageView(device, v, nullptr);
    if (image.target_view && image.target_view != image.view)
        vkDestroyImageView(device, image.target_view, nullptr);
    if (image.view)
        vkDestroyImageView(device, image.view, nullptr);
    vmaDestroyImage(Ctx().allocator, image.image, image.allocation);
    image = Image();
}

void DestroyImage(Image& image)
{
    if (image.image == VK_NULL_HANDLE)
        return;
    if (image.last_use == 0 || (IsInitialized() && image.last_use <= CompletedFrame()))
    {
        DestroyImageNow(image);
        return;
    }
    Image copy = image;
    image = Image();
    DeferDestroy([copy]() mutable { DestroyImageNow(copy); });
}

void TransitionImage(VkCommandBuffer cmd, Image& image, VkImageLayout new_layout, bool always)
{
    image.last_use = FrameNumber();
    if (image.layout == new_layout && !always)
        return;
    VkImageMemoryBarrier2 barrier{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 };
    barrier.srcStageMask        = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask       = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask        = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask       = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout           = image.layout;
    barrier.newLayout           = new_layout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image               = image.image;
    barrier.subresourceRange    = { image.aspect, 0, image.mip_levels, 0, image.layers };
    VkDependencyInfo dep{ VK_STRUCTURE_TYPE_DEPENDENCY_INFO };
    dep.imageMemoryBarrierCount = 1;
    dep.pImageMemoryBarriers    = &barrier;
    vkCmdPipelineBarrier2(cmd, &dep);
    image.layout = new_layout;
}

VkImageView LayerView(Image& image, std::uint32_t layer)
{
    if (layer >= image.layers)
        return VK_NULL_HANDLE;
    if (image.layer_views.size() != image.layers)
        image.layer_views.assign(image.layers, VK_NULL_HANDLE);
    if (image.layer_views[layer] == VK_NULL_HANDLE)
    {
        VkImageViewCreateInfo view{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        view.image            = image.image;
        view.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        view.format           = image.target_format;
        view.subresourceRange = { image.aspect, 0, 1, layer, 1 };
        Check(vkCreateImageView(Ctx().device, &view, nullptr, &image.layer_views[layer]), "vkCreateImageView");
    }
    return image.layer_views[layer];
}

Image* GetTextureImage(TextureHandle texture)
{
    TextureRecord* t = GetTexture(texture);
    return t ? &t->image : nullptr;
}

const TextureUnit& GetTextureUnit(std::uint32_t unit)
{
    static const TextureUnit empty;
    return (unit < kMaxTextureUnits) ? s_Units[unit] : empty;
}

VkSampler GetTextureSampler(TextureHandle texture, SamplerHandle override_sampler)
{
    const TextureRecord* t = GetTexture(texture);
    const bool base_only = (t == nullptr) || !t->mips_ready;
    if (const SamplerRecord* s = GetSamplerRecord(override_sampler))
        return SamplerFor(s->desc, base_only);
    return SamplerFor(t ? t->desc.sampling : SamplingDesc(), base_only);
}

Image& NeutralTexture(bool is_array)
{
    return is_array ? s_NeutralArray : s_Neutral2D;
}

VkSampler NeutralSampler()
{
    return SamplerFor(SamplingDesc());
}

void InitTextures()
{
    CreateNeutral(s_Neutral2D, false);
    CreateNeutral(s_NeutralArray, true);
}

void ShutdownTextures()
{
    for (TextureRecord& t : s_Textures)
        if (t.alive)
            DestroyImage(t.image);
    s_Textures.assign(1, TextureRecord());
    s_FreeTextures.clear();
    s_Samplers.assign(1, SamplerRecord());
    s_FreeSamplers.clear();
    for (TextureUnit& u : s_Units)
        u = TextureUnit();
    DestroyImage(s_Neutral2D);
    DestroyImage(s_NeutralArray);
    for (auto& [key, sampler] : s_SamplerCache)
        vkDestroySampler(Ctx().device, sampler, nullptr);
    s_SamplerCache.clear();
}

// Marca imagens cujo layout passou a ser controlado pelo quadro (ver UpdateTexture).
void MarkFrameTransitions(TextureHandle texture)
{
    if (TextureRecord* t = GetTexture(texture))
        t->frame_transitions = true;
}

} // namespace vk

// =============================================================== gfx:: ===

TextureHandle CreateTexture(const TextureDesc& desc, PixelData data_format, const void* data)
{
    if (!vk::IsInitialized())
        return TextureHandle();

    TextureRecord rec;
    rec.alive = true;
    rec.desc  = desc;

    const VkFormat format = FormatOf(desc.format);
    const bool     depth  = vk::IsDepthFormat(format);
    vk::ImageCreateInfo info;
    info.format   = format;
    info.width    = static_cast<std::uint32_t>(std::max(1, desc.width));
    info.height   = static_cast<std::uint32_t>(std::max(1, desc.height));
    info.is_array = (desc.type == TextureType::Texture2DArray);
    info.layers   = info.is_array ? static_cast<std::uint32_t>(std::max(1, desc.layers)) : 1u;
    // Como o glGenerateMipmap cria a cadeia depois, ela já é alocada quando o filtro usa mips
    const bool wants_mips = desc.mipmaps || desc.sampling.min_filter == Filter::LinearMipmapLinear;
    info.mips     = (wants_mips && !depth) ? MipCount(desc.width, desc.height) : 1u;
    info.usage    = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    // Qualquer textura de cor pode virar anexo (ex.: atlas dos impostores via SetColorLayer)
    if (depth)
        info.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    else if (OptimalFeatures(format) & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)
        info.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (!vk::CreateImage(info, rec.image))
        return TextureHandle();

    if (data != nullptr && data_format != PixelData::None && !depth)
    {
        const std::size_t count = static_cast<std::size_t>(info.width) * info.height * info.layers;
        vk::TransientAllocation staging = vk::AllocateStaging(count * TexelSize(format));
        ConvertPixels(data_format, data, format, count, static_cast<std::uint8_t*>(staging.ptr));
        VkCommandBuffer cmd = vk::UploadCmd();
        RecordCopy(cmd, rec.image, staging, 0, 0, 0, static_cast<int>(info.layers),
                   static_cast<int>(info.width), static_cast<int>(info.height));
        if (desc.mipmaps)
        {
            RecordMipmaps(cmd, rec.image);
            rec.mips_ready = true;
        }
        vk::TransitionImage(cmd, rec.image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }

    TextureHandle h;
    if (!s_FreeTextures.empty())
    {
        h.id = s_FreeTextures.back();
        s_FreeTextures.pop_back();
    }
    else
    {
        s_Textures.emplace_back();
        h.id = static_cast<std::uint32_t>(s_Textures.size() - 1);
    }
    s_Textures[h.id] = std::move(rec);
    return h;
}

void UpdateTexture(TextureHandle tex, int x, int y, int layer, int w, int h, PixelData data_format, const void* data)
{
    TextureRecord* t = GetTexture(tex);
    if (t == nullptr || w <= 0 || h <= 0 || data == nullptr || data_format == PixelData::None)
        return;
    vk::Image& image = t->image;
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    vk::TransientAllocation staging = vk::AllocateStaging(count * TexelSize(image.format));
    ConvertPixels(data_format, data, image.format, count, static_cast<std::uint8_t*>(staging.ptr));

    const bool sampled_only = !t->frame_transitions &&
                              (image.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL ||
                               image.layout == VK_IMAGE_LAYOUT_UNDEFINED);
    if (sampled_only)
    {
        VkCommandBuffer cmd = vk::UploadCmd();
        RecordCopy(cmd, image, staging, x, y, layer, 1, w, h);
        vk::TransitionImage(cmd, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
    else
    {
        vk::EndPass();
        RecordCopy(vk::FrameCmd(), image, staging, x, y, layer, 1, w, h);
    }
}

void GenerateMipmaps(TextureHandle tex)
{
    TextureRecord* t = GetTexture(tex);
    if (t == nullptr || t->image.mip_levels <= 1)
        return;
    vk::EndPass();
    t->frame_transitions = true;
    t->mips_ready        = true;
    RecordMipmaps(vk::FrameCmd(), t->image);
}

void SetTextureSampling(TextureHandle tex, const SamplingDesc& sampling)
{
    if (TextureRecord* t = GetTexture(tex))
    {
        if (sampling.min_filter == Filter::LinearMipmapLinear && t->image.mip_levels <= 1)
            vk::WarnOnce("SetTextureSampling pediu mipmaps numa textura criada sem a cadeia de mips");
        t->desc.sampling = sampling;
    }
}

void DestroyTexture(TextureHandle& tex)
{
    if (TextureRecord* t = GetTexture(tex))
    {
        for (vk::TextureUnit& u : s_Units)
            if (u.texture == tex)
                u = vk::TextureUnit();
        vk::DestroyImage(t->image);
        *t = TextureRecord();
        s_FreeTextures.push_back(tex.id);
    }
    tex = TextureHandle();
}

SamplerHandle CreateSampler(const SamplingDesc& sampling)
{
    SamplerHandle h;
    if (!s_FreeSamplers.empty())
    {
        h.id = s_FreeSamplers.back();
        s_FreeSamplers.pop_back();
    }
    else
    {
        s_Samplers.emplace_back();
        h.id = static_cast<std::uint32_t>(s_Samplers.size() - 1);
    }
    s_Samplers[h.id] = SamplerRecord{ true, sampling };
    return h;
}

void SetSamplerAnisotropy(SamplerHandle sampler, float max_anisotropy)
{
    if (SamplerRecord* s = GetSamplerRecord(sampler))
        s->desc.max_anisotropy = max_anisotropy;
}

void DestroySampler(SamplerHandle& sampler)
{
    if (SamplerRecord* s = GetSamplerRecord(sampler))
    {
        *s = SamplerRecord();
        s_FreeSamplers.push_back(sampler.id);
    }
    sampler = SamplerHandle();
}

void BindTexture(std::uint32_t unit, TextureHandle tex, SamplerHandle sampler)
{
    if (unit < vk::kMaxTextureUnits)
        s_Units[unit] = vk::TextureUnit{ tex, sampler };
}

float GetMaxAnisotropy()
{
    return vk::IsInitialized() ? vk::Ctx().properties.limits.maxSamplerAnisotropy : 1.0f;
}

int GetMaxTextureSize()
{
    return vk::IsInitialized() ? static_cast<int>(vk::Ctx().properties.limits.maxImageDimension2D) : 4096;
}

std::uint32_t GetNativeTexture(TextureHandle)
{
    return 0; // Só existe no backend OpenGL
}

} // namespace gfx
