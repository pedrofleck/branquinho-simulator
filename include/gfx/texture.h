// ============================================================================
// gfx/texture.h - Texturas, samplers e unidades de textura
//
//   gfx::TextureDesc desc;
//   desc.format  = gfx::TextureFormat::SRGB8_Alpha8;
//   desc.width   = w;  desc.height = h;
//   desc.mipmaps = true;                       // gera a cadeia completa após o upload
//   desc.sampling.wrap_u = desc.sampling.wrap_v = gfx::Wrap::Repeat;
//   gfx::TextureHandle tex = gfx::CreateTexture(desc, gfx::PixelData::RGBA_U8, pixels);
//   gfx::BindTexture(unit, tex);              // shader lê a unidade 'unit'
//
// A amostragem (filtro, wrap, anisotropia) vem da própria textura, a menos que
// um SamplerHandle seja passado em BindTexture.
//
// Backend OpenGL: as funções usam uma unidade reservada (kScratchTextureUnit)
// para criar/atualizar texturas e a deixam ativa ao final, de modo que nenhuma
// textura ligada a uma unidade da cena seja trocada por acidente.
// Backend Vulkan (futuro): TextureHandle = VkImage + VkImageView (VMA),
// SamplerHandle = VkSampler; as unidades viram bindings de descriptor set.
// ============================================================================

#ifndef _GFX_TEXTURE_H
#define _GFX_TEXTURE_H

#include <cstdint>

namespace gfx
{

struct TextureHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
    bool operator==(const TextureHandle& o) const { return id == o.id; }
    bool operator!=(const TextureHandle& o) const { return id != o.id; }
};

struct SamplerHandle
{
    std::uint32_t id = 0;
    explicit operator bool() const { return id != 0; }
};

// Unidade reservada para uploads (não use para amostragem).
constexpr std::uint32_t kScratchTextureUnit = 47;

enum class TextureType
{
    Texture2D,
    Texture2DArray,
};

// Formato armazenado na GPU.
enum class TextureFormat
{
    R8,
    RGB8,
    RGBA8,
    SRGB8,         // Cor (converte sRGB -> linear na leitura)
    SRGB8_Alpha8,
    RGB16F,        // HDR (céu)
    Depth24,       // Profundidade (render targets)
    Depth24Stencil8,
};

// Formato dos dados enviados pela CPU.
enum class PixelData
{
    R_U8,
    RGB_U8,
    RGBA_U8,
    RGB_F32,
    None,     // Sem dados iniciais (só reserva; obrigatório para formatos de profundidade)
};

enum class Filter
{
    Nearest,
    Linear,
    LinearMipmapLinear, // Só para minificação (trilinear)
};

enum class Wrap
{
    Repeat,
    ClampToEdge,
};

struct SamplingDesc
{
    Filter min_filter     = Filter::Linear;
    Filter mag_filter     = Filter::Linear;
    Wrap   wrap_u         = Wrap::ClampToEdge;
    Wrap   wrap_v         = Wrap::ClampToEdge;
    float  max_anisotropy = 1.0f; // > 1 liga a filtragem anisotrópica (limitada ao suporte da GPU)
};

struct TextureDesc
{
    TextureType   type    = TextureType::Texture2D;
    TextureFormat format  = TextureFormat::RGBA8;
    int           width   = 0;
    int           height  = 0;
    int           layers  = 1;     // Texture2DArray
    bool          mipmaps = false; // Gera a cadeia de mipmaps após o upload inicial
    SamplingDesc  sampling;
};

// ---------------------------------------------------------------- Texturas ---
// 'data' contém todas as camadas em sequência (ou nullptr para só reservar).
TextureHandle CreateTexture(const TextureDesc& desc, PixelData data_format, const void* data);
// Atualiza um retângulo (x, y, w, h) da camada 'layer' do nível 0. Linhas compactas (sem padding).
void          UpdateTexture(TextureHandle tex, int x, int y, int layer, int w, int h,
                            PixelData data_format, const void* data);
void          GenerateMipmaps(TextureHandle tex);
void          SetTextureSampling(TextureHandle tex, const SamplingDesc& sampling);
void          DestroyTexture(TextureHandle& tex);

// ---------------------------------------------------------------- Samplers ---
SamplerHandle CreateSampler(const SamplingDesc& sampling);
void          SetSamplerAnisotropy(SamplerHandle sampler, float max_anisotropy);
void          DestroySampler(SamplerHandle& sampler);

// Liga a textura à unidade (sampler nulo = usa a amostragem da própria textura).
// Textura nula desliga a unidade.
void          BindTexture(std::uint32_t unit, TextureHandle tex, SamplerHandle sampler = SamplerHandle());

// Maior anisotropia suportada (0 = sem suporte a filtragem anisotrópica).
float         GetMaxAnisotropy();
int           GetMaxTextureSize();

// Identificador nativo (GLuint), usado internamente por gfx/render_target.cpp.
std::uint32_t GetNativeTexture(TextureHandle tex);

} // namespace gfx

#endif // _GFX_TEXTURE_H
