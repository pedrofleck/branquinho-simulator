#ifndef _SPLASH_H
#define _SPLASH_H

#include <glad/glad.h>
#include <GLFW/glfw3.h>

// Tela de abertura (Splash Screen) escalável com a resolução:
// Fundo branco, logo do INF (centro-esquerda), logo do OpenGL (centro-direita)
// e título da disciplina abaixo.
class SplashScreen
{
public:
    SplashScreen() = default;
    ~SplashScreen();

    bool Init();
    void Render(GLFWwindow* window, float alpha = 1.0f);
    void Present(GLFWwindow* window, float alpha = 1.0f);
    void RenderLoading(GLFWwindow* window, float progress, float alpha = 1.0f);
    void PresentLoading(GLFWwindow* window, float progress, float alpha = 1.0f);
    void Destroy();
    bool IsInitialized() const { return m_Initialized; }

private:
    struct SplashTexture
    {
        GLuint id     = 0;
        int    width  = 0;
        int    height = 0;
    };

    SplashTexture m_InfLogo;
    SplashTexture m_OpenGLLogo;
    SplashTexture m_TitleText;
    SplashTexture m_LoadingBg;

    GLuint m_Program       = 0;
    GLuint m_VAO           = 0;
    GLuint m_VBO           = 0;
    GLint  m_TexUniform    = -1;
    GLint  m_AlphaUniform  = -1;
    GLint  m_UseTexUniform = -1;
    GLint  m_ColorUniform  = -1;
    bool   m_Initialized   = false;
};

#endif // _SPLASH_H
