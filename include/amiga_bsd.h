/* amiga_bsd.h -- the network and the clock for GGPO-X on the Amiga (src/amiga_bsd.c). */
#ifndef AMIGA_BSD_H
#define AMIGA_BSD_H
#include "swos_types.h"

/* Between OsAlive_Enter and OsAlive_Leave. 0: there is a TCP/IP stack and a clock. */
int32_t  Bsd_Open(void);
int32_t  Bsd_OpenClock(void);     /* the clock alone (1, 2): no network */
void     Bsd_Close(void);
uint32_t Bsd_Microseconds(void);        /* since Bsd_Open; wraps after 71 minutes */
/* Is there a floating-point unit (GGPO-X's code needs one)? */
int32_t  Bsd_HaveFpu(void);
#endif
