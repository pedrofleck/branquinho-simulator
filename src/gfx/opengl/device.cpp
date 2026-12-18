// ============================================================================
// gfx/opengl/device.cpp - Contexto, apresentação e informações do dispositivo (backend OpenGL)
// ============================================================================

#include "gfx/device.h"

#include <cstdio>
#include <glad/glad.h>
#include <GLFW/glfw3.h>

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

Backend GetBackend()
{
    return Backend::OpenGL;
}

const char* GetBackendName()
{
    return "OpenGL";
}

void ConfigureWindowHints()
{
    // Contexto OpenGL 3.3 Core Profile
    glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_API);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
#ifdef __APPLE__
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
#endif
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
}

bool InitializeDevice(GLFWwindow* window)
{
    // O contexto da janela passa a ser o ativo nesta thread; as funções vêm via GLAD
    glfwMakeContextCurrent(window);
    if (gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress)) == 0)
    {
        fprintf(stderr, "ERROR: falha ao carregar as funções do OpenGL 3.3.\n");
        return false;
    }
    return true;
}

void ShutdownDevice()
{
}

void Present(GLFWwindow* window)
{
    glfwSwapBuffers(window);
}

void SetVsync(bool enabled)
{
    glfwSwapInterval(enabled ? 1 : 0);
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
