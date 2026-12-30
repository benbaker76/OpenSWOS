/*
 * mod_hooks.h -- where a built-in (source) mod's code runs (docs/MODS.md §9, §16). Both targets.
 *
 * A built-in mod is code in the game, with a canonical manifest (bin/mods/<slug>/mod.json): its
 * hooks run only while that mod is on (Mods_IsOn). The hooks are fixed points of the engine, never
 * patches of its code, so an engine change does not break a mod. They draw or read; none may write
 * match state (a frame here is never re-simulated: it is already the one shown).
 */
#ifndef MOD_HOOKS_H
#define MOD_HOOKS_H

#include "swos_types.h"
#ifdef SWOS_SDL_BUILD
#include <SDL.h>
#else
typedef struct SDL_Renderer SDL_Renderer;     /* (no renderer on the Amiga: FrameDrawn is never called) */
#endif

/* A frame of the game is drawn (world, sprites and HUD); before the CRT effects, the touch
 * controls and the swap -- drawn over with gfx.h, in the picture's space (platform_sdl.c's
 * present, on either presenter). */
void ModHooks_FrameDrawn(void);

/* A match frame's pitch is drawn into the frame being made (src/game_loop.c, after
 * ScrollToCurrent) and its sprites are not yet: what is drawn here is under the players. The
 * frame may be one GGPO re-simulates (and never shows), so a hook here only draws. */
void ModHooks_PitchDrawn(void);
void ModHooks_PitchPaint(uint8_t *pixels, int32_t stride, int32_t w, int32_t h);
void ModHooks_PitchTint(uint8_t *rgba, int32_t w, int32_t h);

/* A match's player sprites are loaded and not yet recoloured: each team's first set (team 1:
 * sprites 227..327) is the raw art (src/color_sprites.c, ConvertColorsAndTextSprites). Read only. */
void ModHooks_PlayerSetsRaw(void);

/* An outfield or goalkeeper sprite (teamNumber 1 or 2) has just been drawn into the frame being
 * made with its top left at screen x, y (src/sprites.c DrawQueuedSprites); nothing has been drawn over it yet. May redraw
 * the sprite's own pixels and draw beside it. Like PitchDrawn, possibly a re-simulated frame. */
struct Sprite;
struct SpriteGraphics;
void ModHooks_PlayerDrawn(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t x, int16_t y);

/* A frame's sprites are about to be drawn (DrawQueuedSprites), then each of them: a mod may move a
 * sprite's drawing or leave it out (1). Drawing only -- the sprites are match state and are never
 * changed -- and possibly a re-simulated frame. FrameKept: the match is paused and the frame on
 * screen is shown again (platform_sdl.c Platform_KeepFrameFresh). */
void    ModHooks_SpritesBegin(void);
int32_t ModHooks_SpriteDraw(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t *x, int16_t *y);
void ModHooks_SpriteOutside(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t x, int16_t y);
int32_t ModHooks_CameraSprite(const struct SpriteGraphics *gfx, int16_t x, int16_t y);
void    ModHooks_FrameKept(void);

/* A replay frame (the in-match one, src/highlight.c DrawReplayFrame, or a .SRP's,
 * src/replay_v2.c ReplayV2_DrawFrame): its pitch is drawn into the frame and its sprites are not
 * yet -- what is drawn here is under them. `first`: the replay's first frame, or one it jumped
 * to; `fresh`: a frame not shown before (0 when paused, the frame drawn again). Then each of its
 * sprites is told, as recorded: its image and its top left in the world (ModApi_ReplayPlayerFeet
 * says whether it is a player and where his feet are). Draw only. */
void ModHooks_ReplayFrameBegin(int32_t first, int32_t fresh);
void ModHooks_ReplaySprite(uint16_t image, int16_t left, int16_t top);

/* The rest, each named for its ModDef hook (include/mod_api.h says when each runs):
 * Init (src/main.c, after Mods_Init), MenuDrawn (src/menu_system.c), MatchStart
 * (src/match_setup.c, InitGameRestoreTeams' end), MatchFrame (src/game_loop.c, after the
 * clock), MatchEvent (src/mod_match.c, from the event sites), MatchEnded (src/game_loop.c). */
struct ModMatchEvent;
struct ModMatchResult;
void ModHooks_Init(void);
void ModHooks_MenuDrawn(void);
void ModHooks_MatchStart(void);
void ModHooks_MatchFrame(void);
void ModHooks_MatchDrawn(void);
int32_t ModHooks_MatchKey(const char *key);
void ModHooks_MatchEvent(const struct ModMatchEvent *event);
void ModHooks_MatchMoment(const struct ModMatchEvent *event);   /* every run (re-simulations too) */
void ModHooks_SoundEvent(uint8_t event, uint16_t arg);
void ModHooks_NetFrame(int32_t frame);
void ModHooks_NetConfirmed(int32_t frame);
int32_t ModHooks_LobbyKeepsReady(void);
/* The pitch's picture (ModDef pitchLoaded ...). PitchTiles: the first mod's that has one this
 * frame, NULL none -- asked once a frame, called for every cell. */
void    ModHooks_PitchLoaded(const char *dir, int32_t pitchNumber);
void    ModHooks_PitchColoured(void);
void    ModHooks_PitchDropped(void);
const uint8_t *(*ModHooks_PitchTiles(void))(int32_t cell, const uint8_t *engineTile);
int32_t ModHooks_PitchCondition(int32_t pitchType, uint8_t *entry, uint8_t (*rgb)[3], int32_t max);
const char *ModHooks_PitchMapFile(void);        /* a mod's pitch map in place of the game's, else NULL */
void    ModHooks_PitchPalette(uint16_t *palette);
const char *ModHooks_MenuMusic(void);           /* a mod's menu music (a module), else NULL */
int32_t ModHooks_TeamListOpens(int32_t entry);  /* a team list's country (or -1 NATIONAL TEAMS) opens */
int32_t ModHooks_PitchBare(void);               /* no boards and no crowd drawn on the pitch */
/* The menus' backdrop from a mod (ModDef menuBackdrop): the first that gives one; 0 none. */
int32_t ModHooks_MenuBackdrop(const uint8_t **rgba, int32_t *w, int32_t *h);
void    ModHooks_MenuDrawBegin(void);
void    ModHooks_MenuFill(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h);        /* 1: a mod keeps this player's GO (lobbyKeepsReady) */
void ModHooks_MatchEnded(const struct ModMatchResult *result);

/* The career's (docs/MODS.md §27), each named for its ModDef hook: CareerNew (src/career_init.c
 * InitCareer), CareerSeasonEnd and CareerBeforeContinue (ContinueCareerNextSeason, ContinueCareer),
 * CompetitionFinished (src/career_season.c, where each title is decided), PlayerMoved (a buy, a
 * sale: src/transfer_market.c), PlayerCreated (a trialist, a replacement: the same file). */
struct PlayerFile;
void ModHooks_CareerNew(void);
void ModHooks_CareerSeasonEnd(uint16_t season);
void ModHooks_CareerBeforeContinue(void);
void ModHooks_CompetitionFinished(uint16_t season, uint8_t competitionId, uint8_t kind, uint8_t division,
                                  uint16_t winner);
void ModHooks_PlayerMoved(uint16_t fromTeam, uint8_t fromSlot, uint16_t toTeam, uint8_t toSlot);
void ModHooks_PlayerCreated(uint16_t team, uint8_t slot, uint8_t kind, struct PlayerFile *player);
/* A career moment the PC game shows a cutscene at (ModDef careerEvent; include/mod_api.h
 * ModCareerEvent says each kind's place): kind ModCareerEventKind, goalDiff the career team's goals
 * minus the other side's (MATCH, CUP_FINAL), message the memo (CHAIRMAN), flags (NEW_SEASON). */
void ModHooks_CareerEvent(uint8_t kind, int16_t goalDiff, uint16_t message, uint8_t flags);

/* The career save's "mods" section (src/save_format_json.c): the text that follows the career's
 * last member -- `,\n  "mods":{"<slug>":{...},...}` -- malloc'd, or NULL when no mod that is on
 * wrote one (the save is then the one it always was); and a loaded career's JSON, each mod that
 * is on told its object (or that there is none). */
/* A player's row filled (src/menus.c SquadAfterDrawCommon, src/play_match_menu.c DrawPlayerEntries,
 * src/transfer_market.c BuildTransferPlayerMenuEntry), before it is drawn: screen ModRowScreen. */
void ModHooks_PlayerRowDrawn(uint8_t screen, uint16_t team, uint8_t slot, int16_t row, int16_t firstCell,
                             int16_t cells, const struct PlayerFile *player);

/* A gameplay mod's rules (docs/MODS.md §36; ModDef matchWords, friendlyRules, matchName,
 * matchStep):
 *   g_modMatchWords     the words of the match state the mods that are on keep (sim_state.c's
 *                       SIM_OPTIONAL region: there only while MatchWordsUsed)
 *   FriendlyRules       a friendly being set up where its rules are decided -- offline in
 *                       InitAndPlayGame, online on the HOST in NetplayLobby_Start (a single
 *                       friendly): every mod's, what they ask of the setup merged into *out;
 *                       1 when one armed its rules
 *   MatchName           the name of the rules a friendly plays by, from the match state, NULL none
 *                       (InitAndPlayGame, every machine)
 *   MatchStep           each frame simulated (src/game_loop.c, after the clock), re-simulations
 *                       included: the only hook that may change the match
 *   ClearMatchState     the words back to zero: before a match is offered and after each friendly */
#define MOD_MATCH_WORDS 32
extern uint32_t g_modMatchWords[MOD_MATCH_WORDS];
int32_t     ModHooks_MatchWordsUsed(void);
struct ModFriendlyRules;
int32_t     ModHooks_FriendlyRules(struct ModFriendlyRules *out);
const char *ModHooks_MatchName(void);
void        ModHooks_MatchStep(void);
void        ModHooks_ClearMatchState(void);

char *ModHooks_CareerSaveSection(void);
void  ModHooks_CareerLoadSection(const char *json, int32_t len);

#endif /* MOD_HOOKS_H */
