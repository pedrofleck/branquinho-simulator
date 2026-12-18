#ifndef _SPLASH_H
#define _SPLASH_H

#include <GLFW/glfw3.h>

#include "gfx/mesh.h"
#include "gfx/program.h"
#include "gfx/texture.h"

// Tela de abertura (Splash Screen) escalável com a resolução:
// Fundo branco, logo do INF (centro-esquerda), logo da UFRGS (centro-direita)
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
        gfx::TextureHandle id;
        int                width  = 0;
        int                height = 0;
    };

    SplashTexture m_InfLogo;
    SplashTexture m_UfrgsLogo;
    SplashTexture m_TitleText;
    SplashTexture m_LoadingBg;

    gfx::ProgramHandle m_Program       ;
    gfx::DynamicQuad m_Quad; // Quad (x, y, u, v) dos logos, texto e barra de progresso
    gfx::UniformLocation  m_TexUniform    ;
    gfx::UniformLocation  m_AlphaUniform  ;
    gfx::UniformLocation  m_UseTexUniform ;
    gfx::UniformLocation  m_ColorUniform  ;
    bool   m_Initialized   = false;
};

#endif // _SPLASH_H
