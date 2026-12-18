// ============================================================================
// gfx/opengl/render_target.cpp - Alvos de renderização (backend OpenGL)
// ============================================================================

#include "gfx/render_target.h"

#include <cstdio>
#include <vector>
#include <glad/glad.h>

namespace gfx
{

namespace
{
struct RenderTargetRecord
{
    bool          alive         = false;
    GLuint        fbo           = 0;
    int           samples       = 1;
    TextureHandle color_tex;
    TextureHandle depth_tex;
    GLuint        color_rbo     = 0;
    GLuint        depth_rbo     = 0;
};

std::vector<RenderTargetRecord> s_Targets(1); // índice 0 = janela
std::vector<std::uint32_t>      s_FreeTargets;
RenderTargetHandle              s_Bound;

RenderTargetRecord* GetTarget(RenderTargetHandle h)
{
    if (h.id == 0 || h.id >= s_Targets.size() || !s_Targets[h.id].alive)
        return nullptr;
    return &s_Targets[h.id];
}

GLuint NativeFbo(RenderTargetHandle h)
{
    const RenderTargetRecord* rt = GetTarget(h);
    return rt ? rt->fbo : 0;
}

GLenum DepthInternalFormat(DepthFormat f)
{
    return (f == DepthFormat::Depth24) ? GL_DEPTH_COMPONENT24 : GL_DEPTH24_STENCIL8;
}

GLenum DepthAttachmentPoint(DepthFormat f)
{
    return (f == DepthFormat::Depth24) ? GL_DEPTH_ATTACHMENT : GL_DEPTH_STENCIL_ATTACHMENT;
}

GLenum ColorRenderbufferFormat(TextureFormat f)
{
    switch (f)
    {
        case TextureFormat::RGBA8:        return GL_RGBA8;
        case TextureFormat::SRGB8_Alpha8: return GL_SRGB8_ALPHA8;
        case TextureFormat::RGB16F:       return GL_RGB16F;
        default:                          return GL_RGBA8;
    }
}

void ReleaseRecord(RenderTargetRecord& rec)
{
    if (rec.depth_rbo) glDeleteRenderbuffers(1, &rec.depth_rbo);
    if (rec.color_rbo) glDeleteRenderbuffers(1, &rec.color_rbo);
    DestroyTexture(rec.depth_tex);
    DestroyTexture(rec.color_tex);
    if (rec.fbo) glDeleteFramebuffers(1, &rec.fbo);
    rec = RenderTargetRecord();
}
} // namespace

RenderTargetHandle CreateRenderTarget(const RenderTargetDesc& desc)
{
    RenderTargetRecord rec;
    rec.alive   = true;
    rec.samples = (desc.samples > 1) ? desc.samples : 1;

    glGenFramebuffers(1, &rec.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, rec.fbo);

    // Cor: textura amostrável (1 amostra) ou renderbuffer multisample
    if (desc.color.enabled && desc.color.external)
    {
        // Anexo de cor ligado depois por SetColorLayer; o draw buffer padrão (COLOR_ATTACHMENT0) é mantido
    }
    else if (desc.color.enabled)
    {
        if (rec.samples > 1)
        {
            glGenRenderbuffers(1, &rec.color_rbo);
            glBindRenderbuffer(GL_RENDERBUFFER, rec.color_rbo);
            glRenderbufferStorageMultisample(GL_RENDERBUFFER, rec.samples, ColorRenderbufferFormat(desc.color.format),
                                             desc.width, desc.height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, rec.color_rbo);
        }
        else
        {
            TextureDesc td;
            td.format   = desc.color.format;
            td.width    = desc.width;
            td.height   = desc.height;
            td.mipmaps  = desc.color.mipmaps;
            td.sampling = desc.color.sampling;
            rec.color_tex = CreateTexture(td, PixelData::None, nullptr);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, GetNativeTexture(rec.color_tex), 0);
        }
    }
    else
    {
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
    }

    // Profundidade: textura amostrável (nearest, clamp) ou renderbuffer
    if (desc.depth.format != DepthFormat::None)
    {
        const GLenum attachment = DepthAttachmentPoint(desc.depth.format);
        if (desc.depth.sampled && rec.samples == 1)
        {
            TextureDesc td;
            td.format = (desc.depth.format == DepthFormat::Depth24) ? TextureFormat::Depth24 : TextureFormat::Depth24Stencil8;
            td.width  = desc.width;
            td.height = desc.height;
            td.sampling.min_filter = Filter::Nearest;
            td.sampling.mag_filter = Filter::Nearest;
            td.sampling.wrap_u     = Wrap::ClampToEdge;
            td.sampling.wrap_v     = Wrap::ClampToEdge;
            rec.depth_tex = CreateTexture(td, PixelData::None, nullptr);
            glFramebufferTexture2D(GL_FRAMEBUFFER, attachment, GL_TEXTURE_2D, GetNativeTexture(rec.depth_tex), 0);
        }
        else
        {
            glGenRenderbuffers(1, &rec.depth_rbo);
            glBindRenderbuffer(GL_RENDERBUFFER, rec.depth_rbo);
            if (rec.samples > 1)
                glRenderbufferStorageMultisample(GL_RENDERBUFFER, rec.samples, DepthInternalFormat(desc.depth.format),
                                                 desc.width, desc.height);
            else
                glRenderbufferStorage(GL_RENDERBUFFER, DepthInternalFormat(desc.depth.format), desc.width, desc.height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, rec.depth_rbo);
        }
    }
    glBindRenderbuffer(GL_RENDERBUFFER, 0);

    // Sem cor nem profundidade "própria" (ex.: bake por camadas) o FBO só fica completo após SetColorLayer.
    const bool expect_complete = !desc.color.external && (desc.color.enabled || desc.depth.format != DepthFormat::None);
    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    glBindFramebuffer(GL_FRAMEBUFFER, NativeFbo(s_Bound));
    if (expect_complete && status != GL_FRAMEBUFFER_COMPLETE)
    {
        fprintf(stderr, "ERROR: gfx: framebuffer %dx%d (%d amostras) incompleto (0x%04X).\n",
                desc.width, desc.height, rec.samples, status);
        ReleaseRecord(rec);
        return RenderTargetHandle();
    }

    RenderTargetHandle h;
    if (!s_FreeTargets.empty())
    {
        h.id = s_FreeTargets.back();
        s_FreeTargets.pop_back();
        s_Targets[h.id] = rec;
    }
    else
    {
        h.id = static_cast<std::uint32_t>(s_Targets.size());
        s_Targets.push_back(rec);
    }
    return h;
}

void DestroyRenderTarget(RenderTargetHandle& rt)
{
    RenderTargetRecord* rec = GetTarget(rt);
    if (rec != nullptr)
    {
        if (s_Bound.id == rt.id)
        {
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            s_Bound = RenderTargetHandle();
        }
        ReleaseRecord(*rec);
        s_FreeTargets.push_back(rt.id);
    }
    rt = RenderTargetHandle();
}

TextureHandle GetColorTexture(RenderTargetHandle rt)
{
    const RenderTargetRecord* rec = GetTarget(rt);
    return rec ? rec->color_tex : TextureHandle();
}

TextureHandle GetDepthTexture(RenderTargetHandle rt)
{
    const RenderTargetRecord* rec = GetTarget(rt);
    return rec ? rec->depth_tex : TextureHandle();
}

void SetColorLayer(RenderTargetHandle rt, TextureHandle array_texture, int layer)
{
    const RenderTargetRecord* rec = GetTarget(rt);
    if (rec == nullptr)
        return;
    glBindFramebuffer(GL_FRAMEBUFFER, rec->fbo);
    glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GetNativeTexture(array_texture), 0, layer);
    glBindFramebuffer(GL_FRAMEBUFFER, NativeFbo(s_Bound));
}

void BindRenderTarget(RenderTargetHandle rt)
{
    const RenderTargetRecord* rec = GetTarget(rt);
    s_Bound = rec ? rt : RenderTargetHandle();
    // GL_MULTISAMPLE só tem efeito em alvos multisample: segue o alvo ligado
    if (rec != nullptr && rec->samples > 1)
        glEnable(GL_MULTISAMPLE);
    else
        glDisable(GL_MULTISAMPLE);
    glBindFramebuffer(GL_FRAMEBUFFER, rec ? rec->fbo : 0);
}

RenderTargetHandle GetBoundRenderTarget()
{
    return s_Bound;
}

int GetMaxSamples()
{
    GLint max_samples = 1;
    glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
    return (max_samples > 1) ? static_cast<int>(max_samples) : 1;
}

void SetViewport(int x, int y, int width, int height)
{
    glViewport(x, y, width, height);
}

void GetViewport(int out_xywh[4])
{
    GLint vp[4] = { 0, 0, 0, 0 };
    glGetIntegerv(GL_VIEWPORT, vp);
    for (int i = 0; i < 4; ++i)
        out_xywh[i] = vp[i];
}

void Clear(bool color, bool depth, const glm::vec4& clear_color, float clear_depth)
{
    GLbitfield mask = 0;
    if (color)
    {
        glClearColor(clear_color.r, clear_color.g, clear_color.b, clear_color.a);
        mask |= GL_COLOR_BUFFER_BIT;
    }
    if (depth)
    {
        glClearDepth(clear_depth);
        mask |= GL_DEPTH_BUFFER_BIT;
    }
    if (mask != 0)
        glClear(mask);
}

void BlitColor(RenderTargetHandle src, RenderTargetHandle dst, int src_w, int src_h, int dst_w, int dst_h, BlitFilter filter)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, NativeFbo(src));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, NativeFbo(dst));
    glBlitFramebuffer(0, 0, src_w, src_h, 0, 0, dst_w, dst_h, GL_COLOR_BUFFER_BIT,
                      (filter == BlitFilter::Linear) ? GL_LINEAR : GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, NativeFbo(s_Bound));
}

void BlitDepth(RenderTargetHandle src, RenderTargetHandle dst, int w, int h)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, NativeFbo(src));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, NativeFbo(dst));
    glBlitFramebuffer(0, 0, w, h, 0, 0, w, h, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    while (glGetError() != GL_NO_ERROR) {}
    glBindFramebuffer(GL_FRAMEBUFFER, NativeFbo(s_Bound));
}

} // namespace gfx
