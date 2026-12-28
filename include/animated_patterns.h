/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef ANIMATED_PATTERNS_H
#define ANIMATED_PATTERNS_H

#include "game_types.h"

/* ---- DrawAnimatedPatterns ----
 * Draws animated crowd fan patterns based on game state.
 * Called once per frame (including during replays).
 * 8-state machine: no_game, ball_out, greatest_cheers, middle_cheers,
 * other_team_scored, cheers_fading, game_hasnt_started, game_in_progress.
 */
void DrawAnimatedPatterns(void);

/* ---- ResetAnimatedPatternsForBothTeams ----
 * Resets animated pitch tiles (top + bottom fan sections) back to static,
 * and clears the animatedPatterns tracking array to 0xFFFF.
 */
void ResetAnimatedPatternsForBothTeams(void);

#ifdef SWOS_SDL_BUILD
/* ---- AnimatedPatterns_SyncTileMirror ----
 * Rebuilds the renderer's full-width tile pointers (s_pitchFullPtrs) for pitch
 * slots [first, first+count) from the pitchDatBuffer slots, after a rollback
 * restored those slots (src/sim_state.c).
 */
void AnimatedPatterns_SyncTileMirror(int32_t first, int32_t count);

/* A crowd cell whose tile is the match's (the host's, Pitch_ApplyCrowdLayout) and not this
 * pitch's own: the animation goes on flipping its slot -- that is the match -- but the cell
 * is drawn as this game loaded it, still. Cleared by LoadPitchMap. */
void AnimatedPatterns_ClearOwnCells(void);
void AnimatedPatterns_SetOwnCell(int32_t slot);
#endif

#ifdef SWOS_AMIGA_NETPLAY
/* The same on the Amiga, where a pitch slot is both the match's tile and the one drawn. The slot
 * keeps this pitch's own artwork, and a crowd cell that is not alike in the two games has a byte
 * here: STILL, the host has no fan there, so ours sits; HIDDEN, the host has a fan and this pitch
 * has none, so it only flips here (WAVING), for the match. 0: the slot says it all. The bytes are
 * match state: a rollback saves and loads them (amiga_net_match.c). */
#define CROWD_STILL   1
#define CROWD_HIDDEN  2
#define CROWD_WAVING  4
#define CROWD_CELLS   252               /* pitch.h's PITCH_CROWD_CELLS, in its order */
extern uint8_t g_crowdCell[CROWD_CELLS];
#endif

#endif
