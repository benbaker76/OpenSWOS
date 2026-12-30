/*
 * picture_hold.c -- the match waits and its PICTURE goes on (SDL, offline): for what the mods draw
 * between two moments of the match -- the men walking back after a goal, a man seen to -- that has no
 * time in it. holdFrame (mod_api.h) waits too, but shows the last frame again.
 *
 * A mod that wants the match to wait says so while a frame is drawn, each frame anew: PictureHold_Keep.
 * The next pass of the loop then draws the pitch and the sprites as ever, with every mod's hooks, and
 * plays nothing: the match state (src/sim_state.c, all of it) is saved before and put back after, so a
 * match with waits in it is the match without them, to the byte, dice included.
 *
 * For the mods' clocks the waited frames count: ModApi_MatchFrames has them, and _frameCount while the
 * frame is drawn. The engine's own never do (g_frameHeld: src/interrupts.c).
 */
#ifdef SWOS_SDL_BUILD
#include "sim_state.h"
#include "mod_api.h"

#include <stdlib.h>

#define MOST 1500                               /* (half a minute on end: a mod gone wrong must not hang it) */

extern uint16_t _frameCount, _playGame, _replayState, _goIntoHighlightsLoop, _showingUserStats, _inSubstitutesMenu;
extern volatile uint16_t _paused;
int32_t g_frameHeld;            /* this pass is a wait: the match's clock stands still, as while paused (src/interrupts.c) */
extern void ScrollToCurrent(void), DrawSprites(void), DrawBenchAndSubsMenu(void);
extern void ModHooks_PitchDrawn(void), ModHooks_MatchDrawn(void), Platform_DrawVolumes(void);

static int32_t s_keep, s_drawing, s_run;
static uint32_t s_held;

/* The match is to wait one frame more. 0: it does not (online, a menu up, too long already). */
int32_t PictureHold_Keep(void)
{
    if (!ModApi_OfflineMatch() || s_run >= MOST)
        return 0;
    s_keep = 1;
    return 1;
}

/* Is the frame being drawn one the match waits in? */
int32_t PictureHold_On(void) { return s_drawing; }
uint32_t PictureHold_Frames(void) { return s_held; }            /* this match's, all of them */
void PictureHold_Start(void) { s_keep = s_run = 0; s_held = 0; }

/* A pass of the loop: 1 when it was a wait. */
int32_t PictureHold_Frame(void)
{
    static uint8_t *state;
    static uint32_t room;
    static int32_t test = -1;                   /* SWOS_PICTUREHOLD_TEST=1: a wait of 60 frames now and then; the match must not know */
    static uint32_t at;
    if (test < 0)
        test = getenv("SWOS_PICTUREHOLD_TEST") != NULL;
    if (test && ModApi_OfflineMatch() && (s_run ? s_run < 60 : ModApi_MatchFrames() > at + 300))
        s_keep = 1, at = ModApi_MatchFrames();
    const int32_t keep = s_keep && !_paused && _playGame && !_replayState && !_goIntoHighlightsLoop && !_showingUserStats;
    s_keep = 0;
    if (!keep) {
        s_run = 0;
        return 0;
    }
    const uint32_t size = SimState_Size(SIM_TIER_ALL);
    if (size > room) {
        uint8_t *p = (uint8_t *)realloc(state, size);
        if (!p)
            return 0;
        state = p;
        room = size;
    }
    SimState_Save(state, SIM_TIER_ALL);
    g_frameHeld = 1;                            /* (till the next pass: its vblank too) */
    s_drawing = 1;
    s_run++;
    s_held++;
    _frameCount = (uint16_t)(_frameCount + s_run);
    ScrollToCurrent();
    ModHooks_PitchDrawn();
    DrawSprites();
    DrawBenchAndSubsMenu();
    ModHooks_MatchDrawn();
    Platform_DrawVolumes();
    s_drawing = 0;
    SimState_Load(state, SIM_TIER_ALL);
    return 1;
}
#endif
