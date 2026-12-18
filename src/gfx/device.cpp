// ============================================================================
// gfx/device.cpp - Informações do dispositivo gráfico (backend OpenGL)
// ============================================================================

#include "gfx/device.h"

#include <cstdio>
#include <glad/glad.h>

namespace gfx
{

namespace
{
std::string GlString(GLenum name)
{
    const GLubyte* s = glGetString(name);
    return s ? reinterpret_cast<const char*>(s) : "";
}
} // namespace

bool InitializeDevice(ProcAddressLoader get_proc)
{
    return gladLoadGLLoader(reinterpret_cast<GLADloadproc>(get_proc)) != 0;
}

DeviceInfo GetDeviceInfo()
{
    DeviceInfo info;
    info.vendor           = GlString(GL_VENDOR);
    info.renderer         = GlString(GL_RENDERER);
    info.api              = "OpenGL " + GlString(GL_VERSION);
    info.shading_language = "GLSL " + GlString(GL_SHADING_LANGUAGE_VERSION);
    return info;
}

void WaitIdle()
{
    glFinish();
}

bool CheckErrors(const char* where)
{
    bool any = false;
    GLenum code;
    while ((code = glGetError()) != GL_NO_ERROR)
    {
        const char* name = "UNKNOWN";
        switch (code)
        {
            case GL_INVALID_ENUM:                  name = "INVALID_ENUM"; break;
            case GL_INVALID_VALUE:                 name = "INVALID_VALUE"; break;
            case GL_INVALID_OPERATION:             name = "INVALID_OPERATION"; break;
            case GL_OUT_OF_MEMORY:                 name = "OUT_OF_MEMORY"; break;
            case GL_INVALID_FRAMEBUFFER_OPERATION: name = "INVALID_FRAMEBUFFER_OPERATION"; break;
            default: break;
        }
        fprintf(stderr, "ERROR: OpenGL \"%s\" em %s\n", name, where);
        any = true;
    }
    return any;
}

} // namespace gfx
