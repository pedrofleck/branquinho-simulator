// ============================================================================
// gfx/vulkan/texture.cpp - Texturas e samplers (backend Vulkan)
//
// Fase 3, passo 1: registra as texturas e samplers (descrições) sem criar
// imagens na GPU. Os limites (tamanho máximo, anisotropia) já vêm do device.
// ============================================================================

#include "gfx/texture.h"

#include <algorithm>
#include <vector>

#include "context.h"

namespace gfx
{

namespace
{
struct TextureRecord
{
    bool        alive = false;
    TextureDesc desc;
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

TextureRecord* GetTexture(TextureHandle h)
{
    return (h.id != 0 && h.id < s_Textures.size() && s_Textures[h.id].alive) ? &s_Textures[h.id] : nullptr;
}

SamplerRecord* GetSampler(SamplerHandle h)
{
    return (h.id != 0 && h.id < s_Samplers.size() && s_Samplers[h.id].alive) ? &s_Samplers[h.id] : nullptr;
}
} // namespace

TextureHandle CreateTexture(const TextureDesc& desc, PixelData /*data_format*/, const void* /*data*/)
{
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
    s_Textures[h.id] = TextureRecord{ true, desc };
    return h;
}

void UpdateTexture(TextureHandle, int, int, int, int, int, PixelData, const void*)
{
}

void GenerateMipmaps(TextureHandle)
{
}

void SetTextureSampling(TextureHandle tex, const SamplingDesc& sampling)
{
    if (TextureRecord* t = GetTexture(tex))
        t->desc.sampling = sampling;
}

void DestroyTexture(TextureHandle& tex)
{
    if (TextureRecord* t = GetTexture(tex))
    {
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
    if (SamplerRecord* s = GetSampler(sampler))
        s->desc.max_anisotropy = max_anisotropy;
}

void DestroySampler(SamplerHandle& sampler)
{
    if (SamplerRecord* s = GetSampler(sampler))
    {
        *s = SamplerRecord();
        s_FreeSamplers.push_back(sampler.id);
    }
    sampler = SamplerHandle();
}

void BindTexture(std::uint32_t, TextureHandle, SamplerHandle)
{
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
