/*
 * sim_only.h -- a frame of the match simulated and not drawn (the Amiga's netplay build).
 *
 * A rollback plays frames again that nobody sees. On the PC they are drawn like any other: the
 * drawing writes match state (DrawSprites sets `onScreen`, DrawAnimatedPatterns picks the fans
 * and calls Rand). On the Amiga the drawing is most of a frame, so only its pixels are left
 * out: every decision is still made, no blit runs, the buffers are not swapped and the VBlank
 * is not waited for. Both buffers stay exactly as the last shown frames left them.
 *
 * On every other build SIM_ONLY() is the constant 0 and nothing changes.
 */
#ifndef SIM_ONLY_H
#define SIM_ONLY_H

#include "swos_types.h"

#ifdef SWOS_AMIGA_NETPLAY
extern uint8_t g_simOnly;
#define SIM_ONLY() (g_simOnly != 0)

/* Around SimState_Load: the camera is match state, its place in the scrolling buffer is this
 * display's, and the two move together. Before keeps the camera, After moves the place. */
void SimOnly_BeforeLoad(void);
void SimOnly_AfterLoad(void);

/* The fans a buffer may show wrong after a rollback: a tile a replayed frame changed, or a
 * shown frame drew before it was undone. Drawn again on the next two shown frames. */
void    SimOnly_NoteFan(uint16_t patternIndex);
int32_t SimOnly_NextFan(void);          /* the next to draw again, -1 when there is none */
#else
#define SIM_ONLY() 0
#endif

#endif
