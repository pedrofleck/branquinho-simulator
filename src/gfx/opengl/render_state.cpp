// ============================================================================
// gfx/opengl/render_state.cpp - Estado fixo de rasterização (backend OpenGL)
// ============================================================================

#include "gfx/render_state.h"

#include <glad/glad.h>

namespace gfx
{

void InitRenderState()
{
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
}

void SetBlendMode(BlendMode mode)
{
    if (mode == BlendMode::Opaque)
    {
        glDisable(GL_BLEND);
        return;
    }

    glEnable(GL_BLEND);
    switch (mode)
    {
        case BlendMode::Alpha:
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case BlendMode::AlphaKeepDstAlpha:
            glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);
            break;
        case BlendMode::Additive:
            glBlendFunc(GL_ONE, GL_ONE);
            break;
        case BlendMode::AlphaAdditive:
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            break;
        case BlendMode::Premultiplied:
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
            break;
        case BlendMode::Opaque:
            break;
    }
}

void SetDepthTest(bool enabled)
{
    if (enabled) glEnable(GL_DEPTH_TEST);
    else         glDisable(GL_DEPTH_TEST);
}

void SetDepthWrite(bool enabled)
{
    glDepthMask(enabled ? GL_TRUE : GL_FALSE);
}

void SetDepthCompare(CompareOp op)
{
    switch (op)
    {
        case CompareOp::Less:      glDepthFunc(GL_LESS);   break;
        case CompareOp::LessEqual: glDepthFunc(GL_LEQUAL); break;
        case CompareOp::Always:    glDepthFunc(GL_ALWAYS); break;
    }
}

void SetCullMode(CullMode mode)
{
    if (mode == CullMode::Back)
    {
        glCullFace(GL_BACK);
        glEnable(GL_CULL_FACE);
    }
    else
    {
        glDisable(GL_CULL_FACE);
    }
}

void SetColorWrite(bool enabled)
{
    const GLboolean v = enabled ? GL_TRUE : GL_FALSE;
    glColorMask(v, v, v, v);
}

void SetLineWidth(float width)
{
    glLineWidth(width);
}

void SetDepthBias(bool enabled, float factor, float units)
{
    if (enabled)
    {
        glEnable(GL_POLYGON_OFFSET_FILL);
        glPolygonOffset(factor, units);
    }
    else
    {
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
}

void SetClipPlaneEnabled(bool enabled)
{
    if (enabled) glEnable(GL_CLIP_DISTANCE0);
    else         glDisable(GL_CLIP_DISTANCE0);
}

bool IsDepthTestEnabled()
{
    return glIsEnabled(GL_DEPTH_TEST) == GL_TRUE;
}

bool IsBlendEnabled()
{
    return glIsEnabled(GL_BLEND) == GL_TRUE;
}

} // namespace gfx
