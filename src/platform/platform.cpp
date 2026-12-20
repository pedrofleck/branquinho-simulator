// ============================================================================
// platform.cpp - Camada de plataforma sobre a SDL3 (tempo)
// ============================================================================

#include "platform/platform.h"

#include <SDL3/SDL.h>

namespace platform
{
double Now()
{
    static const Uint64 s_Start     = SDL_GetPerformanceCounter();
    static const double s_Frequency = (double)SDL_GetPerformanceFrequency();
    return (double)(SDL_GetPerformanceCounter() - s_Start) / s_Frequency;
}
} // namespace platform
