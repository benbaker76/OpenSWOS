/*
 * net_clock.h -- the milliseconds, and the wait, the shared netplay files ask for (p2p_link.c,
 * netplay_lobby.c, netplay.c): SDL's own on SDL builds; on the Amiga timer.device's clock
 * (amiga_bsd.c). docs/AMIGA_NETPLAY.md.
 */
#ifndef SWOS_NET_CLOCK_H
#define SWOS_NET_CLOCK_H

#ifdef SWOS_SDL_BUILD
#include <SDL.h>
#else
#include "swos_types.h"
uint32_t SDL_GetTicks(void);
void     SDL_Delay(uint32_t ms);
uint64_t SDL_GetPerformanceCounter(void);
#endif

#endif
