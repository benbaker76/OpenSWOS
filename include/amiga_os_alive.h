/* amiga_os_alive.h -- a match with AmigaDOS left running (src/amiga_os_alive.c). */
#ifndef AMIGA_OS_ALIVE_H
#define AMIGA_OS_ALIVE_H
#include "swos_types.h"

/* The game's own stack. Online, GGPO-X's receive path alone keeps 10 KB of packets on it. */
#ifdef SWOS_AMIGA_NETPLAY
#define SWOS_STACK_BYTES 49152u
#else
#define SWOS_STACK_BYTES 16384u
#endif

/* An OS library call: base, vector offset, the argument registers; d0 back. */
typedef struct { uint32_t d0, d1, d2, d3, a0, a1, a2; } OsRegs;
uint32_t OsAlive_Call(uint32_t base, int32_t lvo, const OsRegs *r);

extern int32_t g_osAlive;                       /* exec has its vectors; the game's are under it */
void OsAlive_Enter(void);
void OsAlive_Leave(void);

extern int32_t g_stepInput;                     /* the frame's input is match_step.c's, not the ports' */
/* This player's controls now, as match_step.h packs them: the stick of port 1 (his whichever side
 * he plays), its two buttons, and the key held (or tapped since the last call). */
void OsAlive_ReadInput(uint8_t out[2]);
void OsAlive_FeedKeys(void);                    /* the keys pressed since, into the menus' _keyBuffer */
extern void (*g_vsyncPoll)(void);               /* while WaitForVSync waits (game_utils.c) */
extern void (*g_menuFrameHook)(void);           /* every GetKey (menu_system.c) */

/* The test (det_probe.c): a datagram and a timer request a frame. Start: 0, or what failed. */
int32_t         OsAlive_TestStart(void);
void            OsAlive_TestFrame(uint32_t frame, uint32_t hash);
const uint32_t *OsAlive_TestEnd(void);          /* 8 counters */
#endif
