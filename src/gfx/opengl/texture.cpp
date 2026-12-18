// ============================================================================
// gfx/opengl/texture.cpp - Texturas, samplers e unidades de textura (backend OpenGL)
// ============================================================================

#include "gfx/texture.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>
#include <glad/glad.h>

namespace gfx
{

namespace
{
// Constantes de GL_EXT/ARB_texture_filter_anisotropic (ausentes do glad gerado).
constexpr GLenum kGlTextureMaxAnisotropy    = 0x84FE;
constexpr GLenum kGlMaxTextureMaxAnisotropy = 0x84FF;

struct TextureRecord
{
    GLuint      gl_id  = 0;
    GLenum      target = GL_TEXTURE_2D;
};

std::vector<TextureRecord> s_Textures(1); // índice 0 = handle nulo
std::vector<std::uint32_t> s_FreeTextures;
std::vector<GLuint>        s_Samplers(1);
std::vector<std::uint32_t> s_FreeSamplers;

TextureRecord* GetTexture(TextureHandle h)
{
    if (h.id == 0 || h.id >= s_Textures.size() || s_Textures[h.id].gl_id == 0)
        return nullptr;
    return &s_Textures[h.id];
}

GLuint GetSampler(SamplerHandle h)
{
    if (h.id == 0 || h.id >= s_Samplers.size())
        return 0;
    return s_Samplers[h.id];
}

GLenum ToGlInternalFormat(TextureFormat f)
{
    switch (f)
    {
        case TextureFormat::R8:           return GL_R8;
        case TextureFormat::RGB8:         return GL_RGB8;
        case TextureFormat::RGBA8:        return GL_RGBA8;
        case TextureFormat::SRGB8:        return GL_SRGB8;
        case TextureFormat::SRGB8_Alpha8: return GL_SRGB8_ALPHA8;
        case TextureFormat::RGB16F:       return GL_RGB16F;
        case TextureFormat::Depth24:         return GL_DEPTH_COMPONENT24;
        case TextureFormat::Depth24Stencil8: return GL_DEPTH24_STENCIL8;
    }
    return GL_RGBA8;
}

void ToGlPixelData(PixelData d, GLenum& format, GLenum& type)
{
    switch (d)
    {
        case PixelData::R_U8:    format = GL_RED;  type = GL_UNSIGNED_BYTE; return;
        case PixelData::RGB_U8:  format = GL_RGB;  type = GL_UNSIGNED_BYTE; return;
        case PixelData::RGBA_U8: format = GL_RGBA; type = GL_UNSIGNED_BYTE; return;
        case PixelData::RGB_F32: format = GL_RGB;  type = GL_FLOAT;         return;
        case PixelData::None:    format = GL_RGBA; type = GL_UNSIGNED_BYTE; return;
    }
    format = GL_RGBA;
    type   = GL_UNSIGNED_BYTE;
}

GLint ToGlFilter(Filter f)
{
    switch (f)
    {
        case Filter::Nearest:            return GL_NEAREST;
        case Filter::Linear:             return GL_LINEAR;
        case Filter::LinearMipmapLinear: return GL_LINEAR_MIPMAP_LINEAR;
    }
    return GL_LINEAR;
}

GLint ToGlWrap(Wrap w)
{
    return (w == Wrap::Repeat) ? GL_REPEAT : GL_CLAMP_TO_EDGE;
}

// Uploads com linhas compactas, independentemente do estado deixado por outro código.
void ResetUnpackState()
{
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
}

// Liga a textura na unidade reservada para criação/atualização.
void BindForEdit(const TextureRecord& rec)
{
    glActiveTexture(GL_TEXTURE0 + kScratchTextureUnit);
    glBindTexture(rec.target, rec.gl_id);
}

void ApplySampling(GLenum target, const SamplingDesc& s)
{
    glTexParameteri(target, GL_TEXTURE_MIN_FILTER, ToGlFilter(s.min_filter));
    glTexParameteri(target, GL_TEXTURE_MAG_FILTER, ToGlFilter(s.mag_filter == Filter::LinearMipmapLinear ? Filter::Linear : s.mag_filter));
    glTexParameteri(target, GL_TEXTURE_WRAP_S, ToGlWrap(s.wrap_u));
    glTexParameteri(target, GL_TEXTURE_WRAP_T, ToGlWrap(s.wrap_v));
    const float max_supported = GetMaxAnisotropy();
    if (s.max_anisotropy > 1.0f && max_supported > 1.0f)
        glTexParameterf(target, kGlTextureMaxAnisotropy, std::min(s.max_anisotropy, max_supported));
}
} // namespace

// ---------------------------------------------------------------- Texturas ---

TextureHandle CreateTexture(const TextureDesc& desc, PixelData data_format, const void* data)
{
    TextureRecord rec;
    rec.target = (desc.type == TextureType::Texture2DArray) ? GL_TEXTURE_2D_ARRAY : GL_TEXTURE_2D;
    glGenTextures(1, &rec.gl_id);
    BindForEdit(rec);
    ResetUnpackState();

    GLenum format = GL_RGBA, type = GL_UNSIGNED_BYTE;
    ToGlPixelData(data_format, format, type);
    if (desc.format == TextureFormat::Depth24)
    {
        format = GL_DEPTH_COMPONENT;
        type   = GL_UNSIGNED_INT;
    }
    else if (desc.format == TextureFormat::Depth24Stencil8)
    {
        format = GL_DEPTH_STENCIL;
        type   = GL_UNSIGNED_INT_24_8;
    }
    if (data_format == PixelData::None)
        data = nullptr;
    const GLint internal = static_cast<GLint>(ToGlInternalFormat(desc.format));
    if (rec.target == GL_TEXTURE_2D_ARRAY)
        glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, internal, desc.width, desc.height, desc.layers, 0, format, type, data);
    else
        glTexImage2D(GL_TEXTURE_2D, 0, internal, desc.width, desc.height, 0, format, type, data);

    if (desc.mipmaps)
        glGenerateMipmap(rec.target);
    ApplySampling(rec.target, desc.sampling);

    TextureHandle h;
    if (!s_FreeTextures.empty())
    {
        h.id = s_FreeTextures.back();
        s_FreeTextures.pop_back();
        s_Textures[h.id] = rec;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Textures.size());
        s_Textures.push_back(rec);
    }
    return h;
}

void UpdateTexture(TextureHandle tex, int x, int y, int layer, int w, int h, PixelData data_format, const void* data)
{
    const TextureRecord* rec = GetTexture(tex);
    if (rec == nullptr || w <= 0 || h <= 0)
        return;
    BindForEdit(*rec);
    ResetUnpackState();
    GLenum format = GL_RGBA, type = GL_UNSIGNED_BYTE;
    ToGlPixelData(data_format, format, type);
    if (rec->target == GL_TEXTURE_2D_ARRAY)
        glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, x, y, layer, w, h, 1, format, type, data);
    else
        glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, w, h, format, type, data);
}

void GenerateMipmaps(TextureHandle tex)
{
    const TextureRecord* rec = GetTexture(tex);
    if (rec == nullptr)
        return;
    BindForEdit(*rec);
    glGenerateMipmap(rec->target);
}

void SetTextureSampling(TextureHandle tex, const SamplingDesc& sampling)
{
    const TextureRecord* rec = GetTexture(tex);
    if (rec == nullptr)
        return;
    BindForEdit(*rec);
    ApplySampling(rec->target, sampling);
}

void DestroyTexture(TextureHandle& tex)
{
    TextureRecord* rec = GetTexture(tex);
    if (rec != nullptr)
    {
        glDeleteTextures(1, &rec->gl_id);
        *rec = TextureRecord();
        s_FreeTextures.push_back(tex.id);
    }
    tex = TextureHandle();
}

// ---------------------------------------------------------------- Samplers ---

SamplerHandle CreateSampler(const SamplingDesc& s)
{
    GLuint id = 0;
    glGenSamplers(1, &id);
    glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER, ToGlFilter(s.min_filter));
    glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, ToGlFilter(s.mag_filter == Filter::LinearMipmapLinear ? Filter::Linear : s.mag_filter));
    glSamplerParameteri(id, GL_TEXTURE_WRAP_S, ToGlWrap(s.wrap_u));
    glSamplerParameteri(id, GL_TEXTURE_WRAP_T, ToGlWrap(s.wrap_v));

    SamplerHandle h;
    if (!s_FreeSamplers.empty())
    {
        h.id = s_FreeSamplers.back();
        s_FreeSamplers.pop_back();
        s_Samplers[h.id] = id;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Samplers.size());
        s_Samplers.push_back(id);
    }
    if (s.max_anisotropy > 1.0f)
        SetSamplerAnisotropy(h, s.max_anisotropy);
    return h;
}

void SetSamplerAnisotropy(SamplerHandle sampler, float max_anisotropy)
{
    const GLuint id = GetSampler(sampler);
    const float max_supported = GetMaxAnisotropy();
    if (id == 0 || max_supported <= 1.0f)
        return;
    glSamplerParameterf(id, kGlTextureMaxAnisotropy, std::max(1.0f, std::min(max_anisotropy, max_supported)));
}

void DestroySampler(SamplerHandle& sampler)
{
    const GLuint id = GetSampler(sampler);
    if (id != 0)
    {
        glDeleteSamplers(1, &id);
        s_Samplers[sampler.id] = 0;
        s_FreeSamplers.push_back(sampler.id);
    }
    sampler = SamplerHandle();
}

// --------------------------------------------------------------- Unidades ---

void BindTexture(std::uint32_t unit, TextureHandle tex, SamplerHandle sampler)
{
    const TextureRecord* rec = GetTexture(tex);
    glActiveTexture(GL_TEXTURE0 + unit);
    if (rec != nullptr)
        glBindTexture(rec->target, rec->gl_id);
    else
        glBindTexture(GL_TEXTURE_2D, 0);
    glBindSampler(unit, GetSampler(sampler));
    glActiveTexture(GL_TEXTURE0 + kScratchTextureUnit);
}

float GetMaxAnisotropy()
{
    static float cached = -1.0f;
    if (cached >= 0.0f)
        return cached;

    cached = 0.0f;
    GLint num_ext = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &num_ext);
    for (GLint i = 0; i < num_ext; ++i)
    {
        const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
        if (ext && (std::strcmp(ext, "GL_EXT_texture_filter_anisotropic") == 0 ||
                    std::strcmp(ext, "GL_ARB_texture_filter_anisotropic") == 0))
        {
            glGetFloatv(kGlMaxTextureMaxAnisotropy, &cached);
            break;
        }
    }
    return cached;
}

int GetMaxTextureSize()
{
    GLint size = 8192;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &size);
    return size;
}

std::uint32_t GetNativeTexture(TextureHandle tex)
{
    const TextureRecord* rec = GetTexture(tex);
    return rec ? rec->gl_id : 0;
}

} // namespace gfx
