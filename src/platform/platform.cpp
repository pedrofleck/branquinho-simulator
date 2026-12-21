// ============================================================================
// platform.cpp - Camada de plataforma sobre a SDL3 (ver platform.h)
// ============================================================================

#include "platform/platform.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <SDL3/SDL.h>

#include "input/input.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace platform
{
namespace
{
SDL_Window*     g_Window          = nullptr;
bool            g_QuitRequested   = false;
bool            g_Minimized       = false;
WindowPlacement g_Windowed;                 // último tamanho/posição fora da tela cheia e sem maximizar
Resolution      g_ExclusiveResolution;      // tela cheia exclusiva (0 x 0 = a do desktop)
void          (*g_PixelSizeHandler)(int, int) = nullptr;

SDL_DisplayID WindowDisplay()
{
    const SDL_DisplayID display = g_Window ? SDL_GetDisplayForWindow(g_Window) : 0;
    return display ? display : SDL_GetPrimaryDisplay();
}

// Tamanho em pixels de um modo de vídeo (em alguns sistemas os modos vêm em pontos)
Resolution ModePixels(const SDL_DisplayMode& mode)
{
    const float density = (mode.pixel_density > 0.0f) ? mode.pixel_density : 1.0f;
    return Resolution{ static_cast<int>(std::lround(mode.w * density)),
                       static_cast<int>(std::lround(mode.h * density)) };
}

// Modo de vídeo da tela cheia exclusiva: a resolução pedida (ou a mais próxima oferecida) e,
// entre os modos com essa resolução, a frequência mais próxima da do desktop
bool FindExclusiveDisplayMode(SDL_DisplayMode& out)
{
    const SDL_DisplayID display = WindowDisplay();
    const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(display);
    if (!desktop)
        return false;
    Resolution want = g_ExclusiveResolution;
    if (want.width <= 0 || want.height <= 0)
        want = ModePixels(*desktop);

    int count = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &count);
    if (!modes)
        return false;
    int   best_index = -1;
    int   best_size  = 0;
    float best_hz    = 0.0f;
    for (int i = 0; i < count; ++i)
    {
        const Resolution px = ModePixels(*modes[i]);
        const int   size = std::abs(px.width - want.width) + std::abs(px.height - want.height);
        const float hz   = std::fabs(modes[i]->refresh_rate - desktop->refresh_rate);
        if (best_index < 0 || size < best_size || (size == best_size && hz < best_hz))
        {
            best_index = i;
            best_size  = size;
            best_hz    = hz;
        }
    }
    if (best_index >= 0)
        out = *modes[best_index];
    SDL_free(modes);
    return best_index >= 0;
}

// Define o modo de vídeo que a janela usa em tela cheia: o do desktop (sem borda) ou um modo
// próprio (exclusiva). Se a janela já estiver em tela cheia, a SDL aplica na hora.
void ApplyFullscreenDisplayMode(bool exclusive)
{
    if (exclusive)
    {
        SDL_DisplayMode mode;
        if (FindExclusiveDisplayMode(mode))
        {
            if (SDL_SetWindowFullscreenMode(g_Window, &mode))
                return;
            fprintf(stderr, "WARNING: tela cheia exclusiva %dx%d falhou (%s); usando tela cheia sem borda.\n",
                    mode.w, mode.h, SDL_GetError());
        }
        else
        {
            fprintf(stderr, "WARNING: o monitor nao oferece modos de video; usando tela cheia sem borda.\n");
        }
    }
    SDL_SetWindowFullscreenMode(g_Window, nullptr);
}

// Guarda o tamanho e a posição da janela quando ela está no modo janela "normal"
void RememberWindowedPlacement()
{
    if (!g_Window)
        return;
    const SDL_WindowFlags flags = SDL_GetWindowFlags(g_Window);
    if (flags & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED))
        return;
    int w = 0, h = 0, x = 0, y = 0;
    SDL_GetWindowSize(g_Window, &w, &h);
    SDL_GetWindowPosition(g_Window, &x, &y);
    if (w > 0 && h > 0)
    {
        g_Windowed.width  = w;
        g_Windowed.height = h;
        g_Windowed.x      = x;
        g_Windowed.y      = y;
        g_Windowed.has_position = true;
    }
}
} // namespace

void SetWorkingDirectoryToExecutable()
{
    // SDL_GetBasePath funciona antes de SDL_Init e já termina com o separador
    const char* base = SDL_GetBasePath();
    if (!base)
        return;
#if defined(_WIN32)
    const int len = MultiByteToWideChar(CP_UTF8, 0, base, -1, nullptr, 0);
    std::wstring wide(len > 0 ? len : 0, L'\0');
    if (len > 0)
        MultiByteToWideChar(CP_UTF8, 0, base, -1, &wide[0], len);
    const bool ok = (len > 0) && SetCurrentDirectoryW(wide.c_str());
#else
    const bool ok = chdir(base) == 0;
#endif
    if (!ok)
        fprintf(stderr, "WARNING: nao foi possivel mudar o diretorio de trabalho para a pasta do executavel.\n");
}

bool Init()
{
    SDL_SetAppMetadata("Branquinho: Rota do Vale", nullptr, "br.ufrgs.inf.branquinho");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
    {
        fprintf(stderr, "ERROR: SDL_Init falhou: %s\n", SDL_GetError());
        return false;
    }
    return true;
}

bool CreateMainWindow(const char* title, const WindowPlacement& placement, WindowMode mode, Resolution exclusive)
{
    g_ExclusiveResolution = exclusive;
    // Tamanho padrão: 75% da área útil do monitor principal
    SDL_Rect usable{ 0, 0, 1280, 720 };
    SDL_GetDisplayUsableBounds(SDL_GetPrimaryDisplay(), &usable);
    g_Windowed = placement;
    if (g_Windowed.width <= 0 || g_Windowed.height <= 0)
    {
        g_Windowed.width  = std::max(800, usable.w * 3 / 4);
        g_Windowed.height = std::max(450, usable.h * 3 / 4);
        g_Windowed.has_position = false;
    }
    g_Windowed.width  = std::min(g_Windowed.width, std::max(800, usable.w));
    g_Windowed.height = std::min(g_Windowed.height, std::max(450, usable.h));

    const SDL_WindowFlags flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                  SDL_WINDOW_HIDDEN;
    g_Window = SDL_CreateWindow(title, g_Windowed.width, g_Windowed.height, flags);
    if (!g_Window)
    {
        fprintf(stderr, "ERROR: criacao da janela falhou: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetWindowMinimumSize(g_Window, 640, 360);
    if (g_Windowed.has_position)
        SDL_SetWindowPosition(g_Window, g_Windowed.x, g_Windowed.y);
    else
        SDL_SetWindowPosition(g_Window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    if (g_Windowed.maximized)
        SDL_MaximizeWindow(g_Window);

    // Sem borda (modo de vídeo nullptr): ocupa o monitor sem trocar o modo de vídeo.
    // Exclusiva: a SDL troca o modo de vídeo ao entrar e o restaura ao sair ou ao perder o foco
    // (Alt+Tab minimiza a janela).
    ApplyFullscreenDisplayMode(mode == WindowMode::Exclusive);
    SDL_SetWindowFullscreen(g_Window, mode != WindowMode::Windowed);
    SDL_ShowWindow(g_Window);
    SDL_SyncWindow(g_Window);
    return true;
}

void Shutdown()
{
    if (g_Window)
        SDL_DestroyWindow(g_Window);
    g_Window = nullptr;
    SDL_Quit();
}

double Now()
{
    static const Uint64 s_Start     = SDL_GetPerformanceCounter();
    static const double s_Frequency = (double)SDL_GetPerformanceFrequency();
    return (double)(SDL_GetPerformanceCounter() - s_Start) / s_Frequency;
}

void Sleep(unsigned int milliseconds)
{
    SDL_Delay(milliseconds);
}

void PumpEvents()
{
    input::BeginFrame();
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        input::HandleEvent(event);
        switch (event.type)
        {
        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            g_QuitRequested = true;
            break;
        case SDL_EVENT_WINDOW_MINIMIZED:
            g_Minimized = true;
            break;
        case SDL_EVENT_WINDOW_RESTORED:
        case SDL_EVENT_WINDOW_MAXIMIZED:
            g_Minimized = false;
            break;
        case SDL_EVENT_WINDOW_MOVED:
        case SDL_EVENT_WINDOW_RESIZED:
            RememberWindowedPlacement();
            break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            if (g_PixelSizeHandler && event.window.data1 > 0 && event.window.data2 > 0)
                g_PixelSizeHandler(event.window.data1, event.window.data2);
            break;
        default:
            break;
        }
    }
}

bool QuitRequested() { return g_QuitRequested; }
void RequestQuit()   { g_QuitRequested = true; }

void SetPixelSizeChangedHandler(void (*handler)(int width, int height))
{
    g_PixelSizeHandler = handler;
}

SDL_Window* GetNativeWindow() { return g_Window; }

void GetWindowPixelSize(int& width, int& height)
{
    width = height = 0;
    if (g_Window)
        SDL_GetWindowSizeInPixels(g_Window, &width, &height);
}

float GetDisplayScale()
{
    const float scale = g_Window ? SDL_GetWindowDisplayScale(g_Window) : 1.0f;
    return (scale > 0.0f) ? scale : 1.0f;
}

bool IsMinimized() { return g_Minimized; }

bool IsFullscreen()
{
    return g_Window && (SDL_GetWindowFlags(g_Window) & SDL_WINDOW_FULLSCREEN) != 0;
}

WindowMode GetWindowMode()
{
    if (!IsFullscreen())
        return WindowMode::Windowed;
    return SDL_GetWindowFullscreenMode(g_Window) ? WindowMode::Exclusive : WindowMode::Borderless;
}

void SetWindowMode(WindowMode mode)
{
    if (!g_Window || mode == GetWindowMode())
        return;
    if (mode != WindowMode::Windowed)
    {
        if (!IsFullscreen())
            RememberWindowedPlacement();
        ApplyFullscreenDisplayMode(mode == WindowMode::Exclusive);
    }
    SDL_SetWindowFullscreen(g_Window, mode != WindowMode::Windowed);
    SDL_SyncWindow(g_Window);
}

void SetExclusiveResolution(Resolution resolution)
{
    g_ExclusiveResolution = resolution;
    if (g_Window && GetWindowMode() == WindowMode::Exclusive)
    {
        ApplyFullscreenDisplayMode(true);
        SDL_SyncWindow(g_Window);
    }
}

Resolution GetExclusiveResolution()
{
    return g_ExclusiveResolution;
}

Resolution GetDesktopResolution()
{
    const SDL_DisplayMode* desktop = SDL_GetDesktopDisplayMode(WindowDisplay());
    return desktop ? ModePixels(*desktop) : Resolution{};
}

std::vector<Resolution> GetExclusiveResolutions()
{
    std::vector<Resolution> list;
    const Resolution desktop = GetDesktopResolution();
    if (desktop.width <= 0 || desktop.height <= 0)
        return list;
    const double desktop_aspect = static_cast<double>(desktop.width) / desktop.height;

    int count = 0;
    SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(WindowDisplay(), &count);
    for (int i = 0; modes && i < count; ++i)
    {
        const Resolution px = ModePixels(*modes[i]);
        if (px.width < 800 || px.height < 600 || px.width > desktop.width || px.height > desktop.height)
            continue;
        if (std::fabs(static_cast<double>(px.width) / px.height - desktop_aspect) > 0.03)
            continue;
        const bool dup = std::any_of(list.begin(), list.end(), [&](const Resolution& r) {
            return r.width == px.width && r.height == px.height;
        });
        if (!dup)
            list.push_back(px);
    }
    SDL_free(modes);

    const bool has_desktop = std::any_of(list.begin(), list.end(), [&](const Resolution& r) {
        return r.width == desktop.width && r.height == desktop.height;
    });
    if (!has_desktop)
        list.push_back(desktop);
    std::sort(list.begin(), list.end(), [](const Resolution& a, const Resolution& b) {
        return (a.width != b.width) ? (a.width > b.width) : (a.height > b.height);
    });
    return list;
}

WindowPlacement GetWindowedPlacement()
{
    RememberWindowedPlacement();
    WindowPlacement p = g_Windowed;
    p.maximized = g_Window && (SDL_GetWindowFlags(g_Window) & SDL_WINDOW_MAXIMIZED) != 0;
    return p;
}

void SetRelativeMouseMode(bool enabled)
{
    if (g_Window && SDL_GetWindowRelativeMouseMode(g_Window) != enabled)
        SDL_SetWindowRelativeMouseMode(g_Window, enabled);
}

} // namespace platform
