#ifndef _PLATFORM_PLATFORM_H
#define _PLATFORM_PLATFORM_H

// Camada de plataforma (src/platform/platform.cpp) sobre a SDL3.

namespace platform
{
// Tempo monotônico em segundos desde a primeira chamada (relógio de alta resolução da SDL).
// Base de todo Δt do jogo: Δt = Now() atual - Now() do quadro anterior.
double Now();
} // namespace platform

#endif // _PLATFORM_PLATFORM_H
