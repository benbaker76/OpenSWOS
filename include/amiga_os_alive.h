/* amiga_os_alive.h -- a match with AmigaDOS left running (src/amiga_os_alive.c). */
#ifndef AMIGA_OS_ALIVE_H
#define AMIGA_OS_ALIVE_H
#include "swos_types.h"

extern int32_t g_osAlive;                       /* exec has its vectors; the game's are under it */
void OsAlive_Enter(void);
void OsAlive_Leave(void);

extern int32_t g_stepInput;                     /* the frame's input is match_step.c's, not the ports' */
/* This player's controls now, as match_step.h packs them: the stick of port 1 (his whichever side
 * he plays), its two buttons, and the key held (or tapped since the last call). */
void OsAlive_ReadInput(uint8_t out[2]);

/* The test (det_probe.c): a datagram and a timer request a frame. Start: 0, or what failed. */
int32_t         OsAlive_TestStart(void);
void            OsAlive_TestFrame(uint32_t frame, uint32_t hash);
const uint32_t *OsAlive_TestEnd(void);          /* 8 counters */
#endif
