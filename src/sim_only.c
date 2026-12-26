/* sim_only.c -- frames simulated and not drawn (include/sim_only.h). */
#include "sim_only.h"

#ifdef SWOS_AMIGA_NETPLAY
#include "game_types.h"

extern FixedPoint _cameraX, _cameraY;
extern void SetCameraCoordinates(int16_t targetX, int16_t targetY);

uint8_t g_simOnly;

#define FANS 48                         /* eight frames' worth, at most a few each */

static int16_t  s_camX, s_camY;
static uint16_t s_fan[FANS];
static uint8_t  s_fanLeft[FANS];        /* shown frames it is still to be drawn on */
static uint8_t  s_fanHead, s_fanAt;

void SimOnly_BeforeLoad(void)
{
    s_camX = _cameraX.s.i;
    s_camY = _cameraY.s.i;
}

void SimOnly_AfterLoad(void)
{
    const int16_t x = _cameraX.s.i, y = _cameraY.s.i;
    uint8_t i;
    _cameraX.s.i = s_camX;
    _cameraY.s.i = s_camY;
    SetCameraCoordinates(x, y);
    for (i = 0; i < FANS; i++)          /* what the undone frames drew: all of the last few */
        if (s_fan[i])
            s_fanLeft[i] = 2;
}

/* Index 0 is the pitch's corner tile, never a fan's (their rows start at 21). */
void SimOnly_NoteFan(uint16_t patternIndex)
{
    uint8_t i;
    for (i = 0; i < FANS; i++)
        if (s_fan[i] == patternIndex) {
            if (SIM_ONLY())
                s_fanLeft[i] = 2;
            return;
        }
    s_fan[s_fanHead] = patternIndex;
    s_fanLeft[s_fanHead] = SIM_ONLY() ? 2 : 0;
    if (++s_fanHead == FANS)
        s_fanHead = 0;
}

int32_t SimOnly_NextFan(void)
{
    while (s_fanAt < FANS) {
        const uint8_t i = s_fanAt++;
        if (s_fanLeft[i]) {
            s_fanLeft[i]--;
            return s_fan[i];
        }
    }
    s_fanAt = 0;
    return -1;
}
#endif
