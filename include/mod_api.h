/*
 * mod_api.h -- what a built-in mod may ask the game (src/mod_api.c; docs/MODS.md §16). Both targets:
 * the Amiga builds the same API (docs/MODS.md §30), where a call the Amiga
 * cannot answer says so (its comment) and frameDrawn never runs (it has no renderer).
 *
 * A mod's code (src/mod_<slug>.c) runs at the hooks of include/mod_hooks.h, and asks the game what
 * it needs through these, never through the game's own globals: an engine change then changes
 * this file's insides and no mod. Everything here READS, except the frame, which a mod may draw
 * into at a hook that says so. None of it is match state, and nothing here changes any.
 *
 * Coordinates: "world" is the pitch's pixels (as a sprite's x, y); "screen" the frame's, 0,0 at
 * its top left. A world point is on screen at world - ModApi_Camera().
 */
#ifndef MOD_API_H
#define MOD_API_H

#include "swos_types.h"
#ifdef SWOS_SDL_BUILD
#include <SDL.h>
#else
typedef struct SDL_Renderer SDL_Renderer;     /* (frameDrawn's: never called on the Amiga) */
#endif

struct Sprite;
struct SpriteGraphics;

/* ======================================================================================
 * A built-in mod: one ModDef, listed in src/mods_builtin.c (a fork lists its own in
 * src/fork_mods.inc, which OpenSWOS does not have, so a merge never meets the fork's list).
 * Each hook is optional (NULL) and runs only while the mod is on (OPTIONS -> MODS, [mods]).
 * They are fixed points of the engine, never patches of it; where each runs is said here and
 * in docs/MODS.md §16.
 *
 * Online, the match hooks (matchFrame, matchEvent) are told only frames as first played,
 * never one GGPO re-simulates. A mod whose "changes" is "gameplay" or "data" plays online only
 * against a player with the same mods -- uuid, version and files (Mods_OnlineSignature, the
 * handshake, §8.6); "cosmetic", "modes" and "career" mods never matter there.
 * ====================================================================================== */
typedef struct ModMatchEvent ModMatchEvent;
/* A pitch cell's tile (ModDef pitchTiles). */
typedef const uint8_t *(*ModPitchTileFn)(int32_t cell, const uint8_t *engineTile);
/* How a bench's figures are laid out from its point (the benchPoint hook): the engine's values
 * when a mod says nothing. seatStep: y between seats (7); columnSeats: places in the back column
 * after the coach on a long bench (7); columnStep, columnDy: the front column's x and y from the
 * back one (9, -53); arrowDx: the front column's arrow, mirrored, right of it (41). */
typedef struct ModBenchSteps {
    int16_t seatStep, columnSeats, columnStep, columnDy, arrowDx;
} ModBenchSteps;
struct TeamFileEx;                              /* (include/game_types.h: a team as its file has it) */
typedef struct ModMatchResult ModMatchResult;
typedef struct ModCompetitionResult ModCompetitionResult;
typedef struct ModPlayerMove ModPlayerMove;
typedef struct ModPlayerCreated ModPlayerCreated;
typedef struct ModJsonWriter ModJsonWriter;
typedef struct ModPlayerRow ModPlayerRow;
typedef struct ModCareerEvent ModCareerEvent;

/* What a gameplay mod's friendlyRules asks of the friendly's setup (the game sets it, and puts the
 * player's own back after the match): */
typedef struct ModFriendlyRules {
    uint8_t slowClock;      /* the slowest match clock (GAME LENGTH 10 minutes): half time and full
                             * time come late, after the mod's own end of the match */
    int8_t  autoReplays;    /* the goals' instant replays: 1 on, 0 off, -1 as the player has them */
} ModFriendlyRules;

typedef struct ModDef {
    const char *slug;                   /* its folder: bin/mods/<slug> (canonical) */

    /* At start-up, after the settings and the mod list, before the first menu: register its
     * entries (ModApi_AddEntry) and its menus' handlers (ModApi_RegisterHandlers) here. */
    void (*init)(void);

    /* -- drawing -- */
    void (*frameDrawn)(void);                       /* the finished frame, before the swap: draw
                                                     * over it with gfx.h (either presenter) */
    void (*pitchDrawn)(void);                       /* a match's pitch in the frame, no sprites yet */
    /* The whole pitch as another mod is about to show it (the 3D view), w x h, the world's 0, 0 at its
     * corner: paint on the ground here what pitchDrawn / replayFrameBegin paint into the frame. Once
     * a frame shown. ModApi_PitchTilted says the frame's own ground is not shown. SDL builds. */
    void (*pitchPaint)(uint8_t *pixels, int32_t stride, int32_t w, int32_t h);
    /* ... and then in true colour, r g b a a pixel, w x h: what a mod tints with the light layer on the
     * ground (the turf mod's worn grass). In full light: the view lights it after. SDL builds. */
    void (*pitchTint)(uint8_t *rgba, int32_t w, int32_t h);
    void (*playerSetsRaw)(void);                    /* the match's raw player sprites (sets 227..) */
    void (*playerDrawn)(const struct Sprite *sprite, const struct SpriteGraphics *gfx,
                        int16_t x, int16_t y);      /* a player sprite just drawn at screen x, y */
    void (*replayFrameBegin)(int32_t first, int32_t fresh);         /* a replay's pitch drawn */
    void (*replaySprite)(uint16_t image, int16_t left, int16_t top); /* each recorded sprite */
    /* A replay's sprite about to be drawn (the in-match replay and VIEW's .SRP), in the order it is
     * drawn: its image, its world top-left and where on the frame (ModApi_Frame) it goes. 1 leaves
     * it out of the picture -- a mod draws its own there (spriteDraw's twin for a replay). */
    int32_t (*replaySpriteDraw)(uint16_t image, int16_t left, int16_t top, int16_t screenX, int16_t screenY);
    void (*menuDrawn)(void);            /* a menu frame drawn (ModApi_Frame), before it is shown */
    /* A frame's sprites (src/sprites.c DrawQueuedSprites): spritesBegin before the first, then
     * spriteDraw before each is drawn at screen x, y -- move it (*x, *y) or return 1 to leave it
     * out of the picture. Drawing only: the sprite itself is match state and is never changed. */
    void (*spritesBegin)(void);
    /* After a frame's sprites, live or a replay's (the last drawn, before the statistics): what a
     * mod draws among the sprites and has left -- below every one of them. Drawing only. */
    void (*spritesEnd)(void);
    int32_t (*spriteDraw)(const struct Sprite *sprite, const struct SpriteGraphics *gfx,
                          int16_t *x, int16_t *y);
    /* A match sprite outside the frame, after spritesBegin and never drawn: for a mod whose own
     * picture shows more than the frame. SDL builds. */
    void (*spriteOutside)(const struct Sprite *sprite, const struct SpriteGraphics *gfx,
                          int16_t x, int16_t y);
    /* A figure of the benches (or the arrow over one) about to be drawn at screen x, y, its
     * top-left: 1 leaves it out. SDL builds. */
    int32_t (*cameraSprite)(const struct SpriteGraphics *gfx, int16_t x, int16_t y);
    void (*frameKept)(void);            /* the match is paused: the frame shown again, as drawn */
    /* A DOS-tier pitch's PICTURE (SDL; the pitchmaps mod's Tile Map Editor maps). Drawing only: the
     * match plays on the game's own PITCHn.DAT/.BLK whatever these say. pitchLoaded after the
     * game read its own files (`dir` the graphics folder); pitchColoured when every fan tile has
     * its kit (bake then); pitchDropped when the next pitch is not loaded yet. pitchTiles, each
     * frame the pitch is drawn: the function that gives each cell's tile (engineTile the
     * engine's there, which says whether a fan sits or stands; NULL back: nothing, the
     * surround), or NULL to leave the engine's tiles. pitchCondition: the pitch condition's
     * palette entries (entry[], rgb[] 8-bit), how many; 0 says nothing. */
    void (*pitchLoaded)(const char *dir, int32_t pitchNumber);
    void (*pitchColoured)(void);
    void (*pitchDropped)(void);
    ModPitchTileFn (*pitchTiles)(void);
    int32_t (*pitchCondition)(int32_t pitchType, uint8_t *entry, uint8_t (*rgb)[3], int32_t max);
    /* The Amiga drawing's pitch (not MATCH GRAPHICS' PC tiers): pitchMapFile, the map to load in
     * place of the game's SWCPICHn.MAP -- a data path read through the mods (the moon mod's crater
     * pitch, "moon/SWCPITCH.MAP"), a whole Amiga map, whatever the pitch's number -- or NULL;
     * pitchPalette, the match's palette (12-bit, 0x0RGB, the game's 256) once the pitch's colours
     * are in it: change what the pitch needs (its grass). Drawing only. */
    const char *(*pitchMapFile)(void);
    void (*pitchPalette)(uint16_t *palette);
    /* The menus' music (SDL): a ProTracker module ("M.K.", RNC-packed or not), a data path read
     * through the mods, played in place of what MENU MUSIC would play -- or NULL. */
    const char *(*menuMusic)(void);
    /* The team lists (SDL): whether an entry opens -- a country or continent (its number), or -1
     * the NATIONAL TEAMS row. 0 shows it grey, and fire on it does nothing (the moon mod: only the
     * planets and the MILKY WAY open, as in the demo). Any mod's 0 wins. National teams closed
     * (-1) also means no national job offers in a career. */
    int32_t (*teamListOpens)(int32_t entry);
    /* A bare pitch (SDL): 1 -- no advertising boards and no crowd animation drawn (the moon mod's
     * craters). Drawing only: the boards and the crowd run as ever (their Rand() calls, match
     * state, recordings), they are only not drawn. */
    int32_t (*pitchBare)(void);
    /* Where a bench is drawn (the pitchmaps mod: a map's "bench-top" / "bench-bottom" point): `top`
     * 1 the top bench (a training game's: the top half), *x, *y the engine's base point -- the
     * coach 15 above it, the seats below -- and *steps its layout, all the engine's on the way in.
     * 1 when changed. DRAWING ONLY: the bench camera, when the bench shows, and a substitute's walk
     * on stay the engine's (they are match state). */
    int32_t (*benchPoint)(int32_t top, int16_t *x, int16_t *y, ModBenchSteps *steps);
    /* The menus' backdrop as a true-colour image (SDL; the backgrounds mod): asked each time the
     * game loads a menu backdrop (menubg / menubg2). 1 with *rgba (R, G, B, A bytes, w x h,
     * kept by the mod until the next call) -- the backdrop is then that image behind every menu,
     * filling the window; 0 the game's own. Drawing only. */
    int32_t (*menuBackdrop)(const uint8_t **rgba, int32_t *w, int32_t *h);
    /* A menu's entries drawn (SDL; the PC menu shading mod): menuDrawBegin when the whole menu is
     * drawn again (forget the boxes before), menuFill with each entry's box -- its colour (0-15)
     * and place in the frame's pixels -- as the game fills it (not a frame's 1-pixel lines). Drawing
     * only: what a mod paints goes over the picture (frameDrawn), where the box still has its
     * colour (text and pictures on it have others). */
    void (*menuDrawBegin)(void);
    void (*menuFill)(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h);
    /* Like frameDrawn, but every mod's frameUnder runs before any mod's frameDrawn: shading that
     * belongs to the picture (a darkened band), so what the other mods draw goes over it. */
    void (*frameUnder)(void);

    /* -- the match -- */
    void (*matchStart)(void);           /* kick-off: the teams on the pitch, the setup applied */
    void (*matchFrame)(void);           /* each frame played, after the clock moved */
    void (*matchEvent)(const ModMatchEvent *event);
    void (*matchEnded)(const ModMatchResult *result);   /* any match's final whistle */
    /* A match frame's picture, after its sprites, the bench and the statistics, before it is
     * shown: draw into it (ModApi_Frame; ModApi_DrawText in the match's fonts). The frame is drawn
     * whole again the next time, so nothing needs undrawing. SDL only (the Amiga AGA match frame
     * keeps what is drawn: it undraws only the sprites). Drawing only: never the match. */
    void (*matchDrawn)(void);
    /* A key pressed during a match (SDL; its name as SDL names it: "F1", "Left Alt", "9", "-"),
     * before the game sees it: 1 takes it (the game then never does). For a mod's own match's
     * keys (SWOS 2020's training drills) -- check ModApi_ModMatch first. Not while a name is
     * typed. Do the match's work at the next matchFrame, not here. */
    int32_t (*matchKey)(const char *key);

    /* -- an online match as it is played, re-simulations included (docs/MODS.md §16) --
     * GGPO plays frames again after a rollback, so matchFrame / matchEvent see each frame's first
     * run only, and what they hear can be taken back (a goal a rollback undoes). A mod that must
     * tell only what FINALLY happened (a post to a server) uses these instead: netFrame(frame)
     * before each frame is played -- again after a rollback, when what frames >= frame said is
     * void --, matchMoment with every event of every run (matchEvent's), soundEvent with the
     * PC sound events (dos_sound.h: the woodwork, a corner, a save ...; every run, offline too),
     * and netConfirmed(frame) once every frame <= frame is final. netFrame and netConfirmed are
     * an online match's only. Nothing here may change the match. */
    void (*netFrame)(int32_t frame);
    void (*netConfirmed)(int32_t frame);
    void (*matchMoment)(const ModMatchEvent *event);
    void (*soundEvent)(uint8_t event, uint16_t arg);

    /* -- the online lobby (src/netplay_lobby.c) --
     * The other player's side changed (team, tactic, line-up): the lobby takes this player's GO
     * down so they see it before a start. Return 1 to leave it as it is (SWOS 2020's: a confirmed
     * line-up stays confirmed). Safe either way: the other player's own GO goes down with their
     * change, so a match starts only on sides both games have. */
    int32_t (*lobbyKeepsReady)(void);

    /* -- the career (docs/MODS.md §27): a "career" mod's hooks. Unlike the rest, a career
     * hook may change the career -- its squads, its players -- through the game's career
     * code; never a match. None runs in a match, nor online. -- */
    void (*careerNew)(void);            /* a new career: its clubs set up, before its first
                                         * season (InitCareer, before InitializeNewSeason) */
    void (*careerSeasonEnd)(uint16_t season);   /* a season over and the next set up, after
                                         * either job branch (ContinueCareerNextSeason's end);
                                         * `season` the new one's index (0 the first) */
    void (*careerBeforeContinue)(void); /* ContinueCareer, before the next season's menu: may
                                         * show a menu of its own (ModApi_ShowMenu) */
    void (*competitionFinished)(const ModCompetitionResult *result);   /* a title decided */
    void (*playerMoved)(const ModPlayerMove *move);         /* a player bought or sold */
    void (*playerCreated)(const ModPlayerCreated *created); /* a new player in a club: may
                                         * rewrite him (created->player) */

    /* -- its section of the career save: "mods": { "<slug>": { ... } } in the .CAR JSON --
     * careerSave writes the object's members (ModJson_Printf: `"ages":[...],"winners":[...]`,
     * named fields, never addresses: CLAUDE.md); nothing written, no section. careerLoad gets
     * the object's text when a career is loaded, or NULL / 0 for a career without it (start
     * the mod's records empty). A new career is careerNew, never careerLoad. -- */
    void (*careerSave)(ModJsonWriter *out);
    void (*careerLoad)(const char *json, int32_t len);

    /* -- gameplay: rules a match is PLAYED by (a "gameplay" mod's; docs/MODS.md §36) --
     * Unlike every hook above, matchStep runs on every frame SIMULATED -- an online match's
     * re-simulations too -- so it may change the match (end it, go to penalties: ModApi_EndMatch,
     * ModApi_StartShootout). What it keeps from one frame to the next must then be match state:
     * matchWords asks for that many 32-bit words of it (ModApi_MatchState; up to MOD_MATCH_WORDS
     * between the mods that are on), saved and loaded by a rollback, sent in a resync, recorded in
     * a .SRP. Only a mod whose "changes" is "gameplay" gets them (both online players have it then).
     *   friendlyRules  a friendly is being set up where its rules are decided: offline at
     *                  InitAndPlayGame (the FRIENDLY menu's, the arcade cabinet's, a mod's own
     *                  ModApi_PlayMatch -- check ModApi_ModMatch/AnyModMatch), online on the HOST
     *                  as it offers a single friendly (NetplayLobby_Start). Arm the rules from this
     *                  player's settings into the words and say what the setup must be (*out);
     *                  1 when armed, 0 not. Never on the online joiner, nor for a recording played
     *                  again: the host's words come to them in the kick-off state, its setup in the
     *                  setup -- that is how the host's settings are the match's.
     *   matchName      the name the screens give the match (the stadium's "FRIENDLY"), from the
     *                  words; NULL none. Every machine, InitAndPlayGame.
     *   matchStep      each frame simulated, after the clock (where Arcade_MatchTick ran).
     * The words are zero outside a friendly the mod armed (cleared after each), so a cup, a
     * career or a plain friendly never sees them set. */
    uint8_t matchWords;
    int32_t (*friendlyRules)(struct ModFriendlyRules *out);
    const char *(*matchName)(void);
    void (*matchStep)(void);

    /* -- a player's row in a list screen, filled and not yet drawn (docs/MODS.md §29): the
     * hook may rewrite its cells' text (ModApi_MenuText, the text kept by the mod), show or hide
     * them, move them (ModApi_SetMenuEntryRect). Display only: no game state. -- */
    void (*playerRowDrawn)(const ModPlayerRow *row);

    /* -- the career's moments the PC game shows a cutscene at (docs/MODS.md §37; the PC cutscenes
     * mod) -- told in a career's menus, never in a match, never online. Display only: what runs
     * here may show something and wait for the player, never change the career, its saves or the
     * game's random numbers (ModCareerEvent says where each is told). -- */
    void (*careerEvent)(const ModCareerEvent *event);
} ModDef;

/* playerRowDrawn's argument */
typedef enum {
    MODROWS_SQUAD,          /* a squad (VIEW SQUAD, the career's squads; SquadAfterDrawCommon) */
    MODROWS_PLAY_MATCH,     /* PLAY MATCH's line-up (DrawPlayerEntries) */
    MODROWS_MARKET          /* a transfer screen's player row (BuildTransferPlayerMenuEntry): your
                             * transfer list, the markets, another club's squad, an offer */
} ModRowScreen;
struct ModPlayerRow {
    uint8_t  screen;        /* ModRowScreen */
    uint8_t  slot;          /* his slot in the team's file; 0xFF when the screen does not say */
    uint16_t team;          /* the team, file << 8 | ordinal; 0xFFFF when the screen does not say */
    int16_t  row;           /* the row on the screen, 0 the first (-1 none: an offer's) */
    int16_t  firstCell;     /* the menu entry of the row's first cell (ModApi_MenuText's entry) */
    int16_t  cells;         /* how many cells the row has */
    const struct PlayerFile *player;
};
/* For a row's hook: which of a squad's two views is shown -- 1 GOALS (its goals and clubs),
 * 0 the SKILLS one (the original's _isSquadViewMode) -- and a nationality's three letters as the
 * game shows them (PlayerFile.nationality; out: 4 bytes, NUL-ended). 0 when there is one. */
int32_t ModApi_SquadGoalsView(void);
int32_t ModApi_NationalityCode(uint8_t nationality, char *out);

/* ---- the career hooks' arguments (ModDef's career hooks) ---- */
typedef enum {
    MODCOMP_LEAGUE,         /* a league division: `division` 0 the top */
    MODCOMP_CUP,            /* the career country's main competition when it is a cup */
    MODCOMP_SECOND_CUP,     /* its secondary competition (a domestic cup) */
    MODCOMP_THIRD_CUP,      /* its tertiary competition (a league cup) */
    MODCOMP_CONTINENTAL     /* a European club cup's holder (Champions, Cup Winners', UEFA) */
} ModCompKind;
struct ModCompetitionResult {
    uint16_t season;        /* the season it was played in (0 the first) */
    uint8_t  competitionId; /* comp_id() (include/comp_identity.h): the competition's identity */
    uint8_t  kind;          /* ModCompKind */
    uint8_t  division;      /* a league's division (0 the top); 0 for a cup */
    uint16_t winner;        /* the winning team: file (country) << 8 | ordinal */
};
/* A career moment (ModDef careerEvent), where the PC game (swos.asm) would show a cutscene:
 *   MODCAREER_MATCH       a league fixture of the career team the player PLAYED or WATCHED (not a
 *                         VIEW RESULT, not the off-season's other countries): its result.
 *                         DIY_PlayOrSimulateLeagueFixture's end (swos.asm cseg_88A12's)
 *   MODCAREER_CUP_FINAL   a cup's last match (a cup without groups, or with groups and a final:
 *                         as the PC game, at the end of every stage of the latter), the career
 *                         team in it, played or watched: its result. DIY_PlayCupMatchAndAdvance
 *                         (cseg_28E76's end)
 *   MODCAREER_NEW_SEASON  the next season set up, before its first menu, when the manager stays
 *                         (no job taken): what the season was -- a cup won, promoted, relegated.
 *                         ContinueCareerNextSeason (where the PC game calls PlayNewSeasonAnimations)
 *   MODCAREER_CHAIRMAN    a memo from the chairman (or the president) about to be shown: which.
 *                         ShowChairmanMessage (PlayChairmanScene's place) */
typedef enum {
    MODCAREER_MATCH = 1,
    MODCAREER_CUP_FINAL,
    MODCAREER_NEW_SEASON,
    MODCAREER_CHAIRMAN
} ModCareerEventKind;
#define MODCAREER_WON_CUP   0x01    /* (NEW_SEASON's flags: the game's playWinCupAnimation ...) */
#define MODCAREER_PROMOTED  0x02
#define MODCAREER_RELEGATED 0x04
struct ModCareerEvent {
    uint8_t  kind;          /* ModCareerEventKind */
    uint8_t  national;      /* the career is a national team's (the memos are the president's) */
    int16_t  goalDiff;      /* MATCH, CUP_FINAL: the career team's goals minus the other side's */
    uint16_t message;       /* CHAIRMAN: the memo's number (1..38, chairman_memo.c's table) */
    uint8_t  flags;         /* NEW_SEASON: MODCAREER_WON_CUP | PROMOTED | RELEGATED */
};
struct ModPlayerMove {
    uint16_t fromTeam, toTeam;  /* team ids, file << 8 | ordinal */
    uint8_t  fromSlot, toSlot;  /* the player's slot in each team's file (0..15, 16..31 reserves) */
};
typedef enum {
    MODPLAYER_TRIALIST,     /* a trialist in the career club (an emergency or a training one) */
    MODPLAYER_REPLACEMENT   /* a new player at another club, where one you bought had been */
} ModPlayerKind;
struct PlayerFile;
struct ModPlayerCreated {
    uint16_t team;          /* the club, file << 8 | ordinal */
    uint8_t  slot;          /* his slot in its file */
    uint8_t  kind;          /* ModPlayerKind */
    struct PlayerFile *player;  /* made by the game; the hook may change him */
};
/* ---- the career (src/mod_career.c, docs/MODS.md §31): through the game's own career code.
 * Team ids are file << 8 | ordinal, slots a player's place in the team's file (0..15; 0..31
 * for your club). Each gives -1 outside a career or when it cannot. ---- */
/* A club's players as the career has them now (its live copy, or its file with the career's
 * transfers on it), without disturbing what a screen shows. 0 when read. */
int32_t ModApi_CareerTeam(uint16_t team, struct PlayerFile *out);   /* (out: 16 of them) */
/* A club's name as the career has it (as ModApi_CareerTeam finds the club). 0 when read. */
int32_t ModApi_CareerTeamName(uint16_t team, char *out, int32_t cap);
/* The contest a competition's STATISTICS screen shows (from its MODPOINT_COMPETITION_STATS
 * entry): its competition id (as competitionFinished's), whether it is its country's league --
 * then `division` is its division, 0 the top -- or a cup (a continental league phase included).
 * 0 when one is shown. */
int32_t ModApi_ViewedCompetition(uint8_t *competitionId, int32_t *league, uint8_t *division);
/* Every club of the career's countries (those with a league: no national team), as the career
 * has it now -- what ModApi_CareerTeam would give each, read a team file at a time. `each` returns
 * nonzero to stop, and may call the other career calls. The clubs visited; -1 not possible. */
typedef struct {
    uint16_t team;                      /* file << 8 | ordinal */
    uint8_t  league;                    /* its division in its country (TeamFile.league) */
    char     name[17];                  /* (NUL-ended) */
    uint8_t  order[16];                 /* its line-up: order[place] = a file slot (TeamFile.playerNumbers) */
    const struct PlayerFile *players;   /* its 16, by file slot */
} ModCareerClub;
int32_t ModApi_CareerClubs(int32_t (*each)(const ModCareerClub *club, void *ctx), void *ctx);
/* A player's value as the transfer screens show it, in thousands; -1 for no player. */
int32_t ModApi_PlayerValue(const struct PlayerFile *player);
/* Your own club's player at `slot` (0..31, the reserves included) becomes `player`: a new man
 * in his place, for the rest of the career (a mod's retirements). Not a national team's squad.
 * 0 written. */
int32_t ModApi_SetOwnPlayer(uint16_t slot, const struct PlayerFile *player);
/* Another club's player at `slot` becomes `player` for the rest of the career (the career's
 * pool and every live copy, as the game's transfers are kept; not your club). 0 written, -1 not
 * (the pool full: foreign_pool_capacity). */
int32_t ModApi_SetCareerPlayer(uint16_t team, uint16_t slot, const struct PlayerFile *player);
/* Make an offer for another club's player: the game's offer screen (BUY PLAYER's own tests:
 * time to negotiate, room to buy). 1 when the transfer was made, 0 not, -1 not possible. From
 * MODPOINT_BUY_PLAYER / MODPOINT_TRANSFER_MARKET's entry the screen then closes as the game's
 * buys do. */
int32_t ModApi_OfferForPlayer(uint16_t team, uint16_t slot);
/* A national selector's pick from MODPOINT_NATIONAL_ADD_PLAYER's entry: checked as the squad
 * screen greys players out (nationality, called up, unavailable); when the entry returns, ADD
 * PLAYER closes and the game adds him as HOME / ABROAD would (or keeps him pending for a
 * replacement when the squad is full). 0 picked. */
int32_t ModApi_CallUpPlayer(uint16_t team, uint16_t slot);
/* Your player at file slot `slot` onto your transfer list. 0 listed, 1 already there, -1 not
 * (the list full: transfer_list_capacity; no player). */
int32_t ModApi_ListPlayer(uint16_t slot);

/* careerSave's writer: appends text to the mod's object (printf's format). */
void ModJson_Printf(ModJsonWriter *out, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

/* ---- entries: a mod's rows in the game's screens (H1) ----
 * MODPOINT_MODES: the MODES screen, which the main menu's MODES button opens (shown only while
 * an entry is there). MODPOINT_AFTER_MATCH: a screen after a friendly's final whistle (and
 * its replay menu), shown only while an entry is there (H6). MODPOINT_COMPETITIONS: PRESET
 * COMPETITION's world list, one row above WORLD CUP -- the entry's label when there is one,
 * MORE COMPETITIONS (a list of them) when more; see "competitions from mods" below. A fork's
 * own screen shows any
 * point's list with ModApi_ShowEntries. Labels are shown in capitals; up to 8 a point. */
typedef enum {
    MODPOINT_MODES, MODPOINT_AFTER_MATCH, MODPOINT_COMPETITIONS,
    /* A row in a career screen (docs/MODS.md §28): shown with the entry's label while one mod has
     * an entry there, MORE (a list of them) when several, hidden when none. */
    MODPOINT_BUY_PLAYER,            /* TRANSFER MARKET -> BUY PLAYER, above EXIT */
    MODPOINT_TRANSFER_MARKET,       /* TRANSFER MARKET, beside BUY PLAYER */
    MODPOINT_NATIONAL_ADD_PLAYER,   /* a national team's ADD PLAYER, under ABROAD */
    MODPOINT_COMPETITION_STATS,     /* a competition's STATISTICS, after WINNERS */
    MODPOINT_COUNT
} ModPoint;
int32_t ModApi_AddEntry(ModPoint point, const char *slug, const char *label, void (*select)(void));
int32_t ModApi_EntryCount(ModPoint point);
const char *ModApi_EntryLabel(ModPoint point, int32_t index);   /* (as shown: capitals) */
void    ModApi_ShowEntries(ModPoint point);
/* One mod's entry, from a screen of a fork's own (a COMPETITIONS screen's SPEEDRUNS row): its
 * index at the point (the first with that slug; -1 none, the mod off), and running it. */
int32_t ModApi_FindEntry(ModPoint point, const char *slug);
int32_t ModApi_RunEntry(ModPoint point, int32_t index);     /* 0 when it ran */
/* The main menu is the one being shown (a mod's replacement of it too: by the menu, not its
 * onInit). */
int32_t ModApi_IsMainMenu(void);
/* The PLAY MATCH screen (the line-up before a friendly, a mod's match's too) is the one shown. */
int32_t ModApi_IsPlayMatchMenu(void);
/* Where a menu's x 0 is in the frame (ModApi_Frame): a wide screen centres the 336 of a menu. */
int32_t ModApi_MenuMargin(void);

/* ---- a mod's own menus' handlers (H10) ----
 * A mod's menus (its JSON, data_json/menus/<slug>/..., through the overlay) name their
 * handlers "<slug>.<name>"; these are registered under that name, so they resolve only while
 * the mod is on (its init registers them). A mod replacing one of the game's menus names its
 * own onInit, never the engine's. MenuJson_Load(<path>) + ShowMenu shows one. */
typedef struct {
    const char *name;                   /* without the "<slug>." */
    void (*fn)(void);
} ModHandler;
int32_t ModApi_RegisterHandlers(const char *slug, const ModHandler *handlers, int32_t count);
int32_t ModApi_ShowMenu(const char *menuPath);  /* MenuJson_Load + ShowMenu; 0 when shown */
/* The menu being shown, from its handlers: an entry's text (kept by the caller: the menu holds
 * the pointer), whether it is shown, and its up / down neighbours (-1 none). */
void    ModApi_MenuText(int32_t entry, const char *text);
void    ModApi_MenuVisible(int32_t entry, int32_t shown);
void    ModApi_MenuNav(int32_t entry, int32_t up, int32_t down);
void    ModApi_MenuSelect(int32_t entry);       /* the cursor on it */

/* The menu being shown, more of it (a list or a teams screen laid out by the mod): the entry the
 * cursor is on (-1 none); an entry's place and size (a -1 in Set leaves that one); all four of
 * its neighbours (-1 none); its background colour (a palette index: the friendly team list's
 * 10 red COMPUTER, 11 purple PLAYER-COACH, 13 blue COACH); whether it is disabled; and drawing it
 * again now (after a change while the menu is up). */
int32_t ModApi_MenuCurrentEntry(void);
/* An entry's image ("image" in the JSON, docs/MENUS.md §13) changed while the menu is up -- a
 * path, NULL none; its place ("image_x" / "image_y") kept. */
void    ModApi_SetMenuImage(int32_t entry, const char *path);
void    ModApi_MenuEntryRect(int32_t entry, int32_t *x, int32_t *y, int32_t *w, int32_t *h);
void    ModApi_SetMenuEntryRect(int32_t entry, int32_t x, int32_t y, int32_t w, int32_t h);
void    ModApi_MenuNav4(int32_t entry, int32_t left, int32_t right, int32_t up, int32_t down);
void    ModApi_MenuColour(int32_t entry, int32_t colour);
void    ModApi_MenuDisabled(int32_t entry, int32_t disabled);
void    ModApi_MenuRedraw(int32_t entry);
/* The game's error box with `text` (copied), until the player presses fire. */
void    ModApi_ShowError(const char *text);
/* A dialog of the game's (include/menu_dialog.h; SDL builds): a title, text (any case, shown in
 * capitals; '|' or a newline starts a paragraph) and 1..4 buttons stacked at the bottom; returns
 * the button chosen (0..count-1), or -1 for ESC. From the menus -- an entry's handler, a menu
 * point -- never during a match. */
int32_t ModApi_ShowDialog(const char *title, const char *text, const char *const *buttons, int32_t count,
                          int32_t defaultButton);
/* A cutscene over the whole screen (SDL; the PC cutscenes mod, docs/DOS_VIDEO.md), from the menus
 * -- a careerEvent, a mod's entry --, never in a match. ModApi_CutsceneBlocked says first whether
 * one may play: NULL when it may, else why not (the one rule for every cutscene: the career
 * autopilot, a rig, an online match or lobby, no sound, the intro skipped as the PC game's
 * skipIntro, a run with no window). `test` 1 (a test's own clip) lets the skipped intro and a
 * windowless run through; 2 (a test driving a career with the autopilot) the autopilot and the
 * rig too. Then:
 *   Begin          the game's picture fades to black; its music and sounds are held
 *   Frame          shows a picture (w x h palette indices, centred 1:1, the rest its darkest colour)
 *                  in its own palette (768 bytes, R G B 0-255) at `level` (0 black .. 256 full) and
 *                  waits for the next frame (the game's pace): 1 when the player pressed a key, a
 *                  mouse or pad button or touched the screen since Begin (a skip) or closed the game
 *   FrameHD        as Frame, for a true-colour picture at a higher resolution: `rgba` (w x h, R G B
 *                  A bytes, kept by the caller until the next call) drawn at the window's own
 *                  resolution where an `origW` x `origH` picture would be shown by Frame (centred,
 *                  scaled as the game's picture is), black around it; `changed` 1 when its pixels
 *                  are new since the last call (else the uploaded copy is drawn again)
 *   Sound          plays unsigned 8-bit mono samples at `rate` Hz (the caller keeps them) alone
 *   SoundPlaying   1 while it plays
 *   End            the game's picture and sound back; the press that skipped dropped; the menu
 *                  fades in on its next frame (as the PC game's menuFade) */
const char *ModApi_CutsceneBlocked(int32_t test);
void    ModApi_CutsceneBegin(void);
int32_t ModApi_CutsceneFrame(const uint8_t *pixels, int32_t w, int32_t h, const uint8_t *rgb, int32_t level);
int32_t ModApi_CutsceneFrameHD(const uint8_t *rgba, int32_t w, int32_t h, int32_t origW, int32_t origH,
                               int32_t level, int32_t changed);
void    ModApi_CutsceneSound(const uint8_t *pcm, uint32_t len, int32_t rate);
int32_t ModApi_CutsceneSoundPlaying(void);
void    ModApi_CutsceneEnd(void);
/* The game's language ([general] language: "en", "fr", "de", "it" ...). */
const char *ModApi_Language(void);
/* Every file in a folder (an absolute path: ModApi_ModDir(slug) + "/..."), not the dot ones:
 * `each` is called with its name (stop by returning nonzero); how many there were. */
/* The player's assets folder (where the setup put the game's data from their own copy): a mod
 * that plays files the player brings looks there, as HISTORIC TOURNAMENTS does. */
const char *ModApi_AssetsDir(void);
/* The last match's whole recording (a .SRP, docs/REPLAY_FORMAT_V2.md): its path, for an after-
 * the-match screen (SHARE THIS MATCH, SAVE REPLAY). Written at the final whistle, so read at
 * MODPOINT_AFTER_MATCH or later. 1 when there is one. */
int32_t ModApi_LatestReplay(char *out, int32_t cap);
/* Highlights (a .HIL: SWOS's, the PC's or SWOS 2020's) in the save folder's mods/<slug>/<name>,
 * shown in the highlights viewer -- scene 1..n that one alone, 0 every scene. 0 shown, -1 not a
 * highlights file (said). SDL builds (SWOS Galore's charts). Copied to the save folder as
 * <SLUG>.HIL first (the highlights loaders take a bare name there). */
int32_t ModApi_ViewHighlights(const char *slug, const char *name, int32_t scene);
int32_t ModApi_ListFiles(const char *dir, int32_t (*each)(const char *name, void *ctx), void *ctx);
/* A whole file by its path (as ModApi_ListFiles' folders are named), NUL-terminated; free() it.
 * NULL when it cannot be read. */
void *ModApi_ReadFile(const char *path, uint32_t *size);

/* ---- competitions from mods (MODPOINT_COMPETITIONS; docs/MODS.md §20) ----
 * A .DIY a mod brings, played as a preset competition: STARTED, not resumed. The flow: the
 * entry's select shows the mod's screens; one loads a file (ModApi_LoadCompetition), may show
 * its teams (ModApi_CompTeam*) for the player to pick who plays which, and on PLAY calls
 * ModApi_StartCompetition -- the screens are left (each its exit), the chooser closes, and the
 * competition starts as LOAD OLD COMPETITION's does. Backing out of one that was loaded:
 * ModApi_UnloadCompetition (a new load does it too).
 *
 * A file is this game's JSON .DIY, or the PC game's / SWOS 2020's own (diy_import_dos.c).
 * It loads in any world (a .DIY carries its teams) with the player's options and USER tactics
 * kept, every team COMPUTER; SAVE then offers the file's own name. 0 = loaded. */
int32_t ModApi_LoadCompetition(const char *path);
void    ModApi_UnloadCompetition(void);
void    ModApi_StartCompetition(void);
/* A file's competition name without loading it (for a list); 1 when it is a competition. */
int32_t ModApi_CompetitionFileName(const char *path, char *out, int32_t cap);
/* The loaded competition: its name, its teams, and who plays each. */
enum { MODCONTROL_COMPUTER, MODCONTROL_PLAYER_COACH, MODCONTROL_COACH };
const char *ModApi_CompName(void);
int32_t     ModApi_CompTeamCount(void);
const char *ModApi_CompTeamName(int32_t team);          /* (until the next call) */
int32_t     ModApi_CompTeamControls(int32_t team);      /* MODCONTROL_* */
void        ModApi_SetCompTeamControls(int32_t team, int32_t controls);

/* ---- Europe's cups as 36-club league phases in 96/97 (H8; docs/MODS.md §22) ----
 * A mod's three records (the Champions League, the Europa League, the Conference League -- the
 * engine's Champions Cup, Cup Winners' Cup and UEFA Cup slots; game_types.h
 * CompetitionLeaguePhase: six stages, 36 in 2 groups of 18, the play-offs 16, then 16, 8, 4, 2),
 * each country's places from the second season ({team file, CL, EL, UECL}, `count` rows) and the
 * UEFA seeds the qualifying rounds draw on (uefa_coef.h; NULL none). From the mod's init, before
 * the world is known: played only when 96/97 is the world (a world's own cups win), in PRESET
 * (an entry of the mod's, MODPOINT_COMPETITIONS), SEASON and CAREER. The arrays must outlive the
 * run (static). 0 = kept. */
struct WorldUefaSeeds;
int32_t ModApi_SetLeaguePhases(const char *slug, void *cups /* CompetitionLeaguePhase[3] */,
                               const uint8_t (*places)[4], int32_t count, const struct WorldUefaSeeds *seeds);

/* ---- the online provider (H9; docs/MODS.md §25) ----
 * A mod that runs a project's online service (SWOS United's: its server, its log-ins, its
 * rankings and leagues) gives the game its matchmaker and the account functions of
 * include/online_account.h, at run time: a field left NULL / 0 keeps OpenSWOS's own answer
 * (no accounts, its server). The server the player typed on the log-in screen still wins over
 * mmHost, and a test's SWOS_MM_HOST over both. From the mod's init; one provider (the last
 * mod to set it). */
#include "online_account.h"
typedef struct {
    const char *name;                       /* for the log ("SWOS UNITED") */
    const char *mmHost;                     /* its matchmaker, NULL OpenSWOS's */
    uint16_t    mmPort;                     /* 0 the default */
    void        (*init)(void);              /* Account_Init (with the online menus) */
    int32_t     (*has)(AccountFeature feature);
    int32_t     (*enabled)(void);
    const char *(*prompt)(void);
    const char *(*url)(AccountLink link);
    void        (*begin)(const char *user, const char *password);
    int32_t     (*poll)(void);
    const char *(*error)(void);
    int32_t     (*chooseMode)(void);
    void        (*lobbyOpened)(int32_t host);
    void        (*lobbyPeer)(const char *name);
    void        (*lobbyPoll)(void);
    int32_t     (*lobbyCanStart)(void);
    const char *(*matchText)(void);
    void        (*selectMatch)(void);
    void        (*userSelected)(const char *name);
    void        (*matchPlayed)(const AccountResult *result);
    /* (added 2026-11-07, from SWOS United; NULL keeps OpenSWOS's answer) */
    int32_t     (*chosenStyle)(void);                       /* -1 OPEN asks */
    int32_t     (*joinAllowed)(const char *name);           /* 1 */
    int32_t     (*playerInfo)(const char *name, char *country, uint32_t cap, int32_t *srn);   /* 0 */
    int32_t     (*cupLocked)(void);                         /* 0 */
    void        (*lobbyClosed)(void);
    const char *(*matchTournament)(void);                   /* NULL */
    void        (*showPlayer)(const char *name);
    void        (*teamImportStart)(void);
    int32_t     (*teamImportPoll)(const char **line1, const char **line2, int32_t *changed);
    void        (*teamImportAnswer)(int32_t yes);
    void        (*teamImportReset)(void);
} ModOnlineProvider;
int32_t ModApi_SetOnlineProvider(const char *slug, const ModOnlineProvider *provider);   /* (kept) */

/* ---- services: what one mod offers others (docs/MODS.md §33) ----
 * A mod registers a service by name; any mod calls it by that name with a method and its
 * arguments (JSON text) and gets the answer as text. A service a build has no mod for is
 * simply absent (-1), so a mod that uses one works without it: a fork adds the service, the
 * mod that calls it stays the same. SWOS United's online records are one ("online-records":
 * the challenges' and speedruns' records on its server; the methods are in
 * src/mod_challenges.c and src/mod_speedrun.c, where they are called).
 *
 * A call never waits on a network: a method that needs one answers 1 (pending) until its
 * answer has come, and the caller asks again (each frame, as a menu draws); a result sent is
 * queued and sent in the background. Never from inside a match frame. */
typedef int32_t (*ModServiceFn)(const char *method, const char *args, char *out, uint32_t cap);
/* 0 registered; 1 a service of that name is there already (the first stays). From init. */
int32_t ModApi_RegisterService(const char *slug, const char *name, ModServiceFn fn);
/* -1: no such service (or no such method: the service's answer); 0: done, out[] (cap) its text;
 * 1: pending, ask again. out may be NULL with cap 0 when no answer is wanted. */
int32_t ModApi_CallService(const char *name, const char *method, const char *args, char *out, uint32_t cap);
/* A JSON string's text, quotes and backslashes escaped, control characters dropped -- for the
 * args of a call. Returns out. */
char   *ModApi_JsonEscape(const char *in, char *out, uint32_t cap);

/* ---- LIVE CAST: the live online matches (src/live_cast.c; docs/NETPLAY.md §7) ----
 * On the server matchmaking uses (the provider's, the player's typed one, the default). */
typedef struct {
    uint64_t id;                            /* for ModApi_LiveWatch */
    char     players[2][24], teams[2][24];
    uint32_t frames;                        /* recorded so far */
} ModLiveMatch;
/* The live matches (up to `cap`): how many, -1 when the server cannot be reached. Blocks up to
 * ~2 s: show a "LOOKING..." line first. */
int32_t ModApi_LiveList(ModLiveMatch *out, int32_t cap);
/* Is anything live? 1 / 0, -1 not known: the last answer, never waiting -- asked again in the
 * background at most every 20 s (a main-menu icon calls it each frame). */
int32_t ModApi_LiveAny(void);
/* Watch a match (0: the one recorded the longest) in the replay viewer, ~3 s behind the players,
 * and return to the calling menu: 0 when the match ended, 1 the viewer left (ESC), -1 no such
 * match or no server. */
int32_t ModApi_LiveWatch(uint64_t id);

/* ---- a match a mod plays (H2, H4) ---- */
typedef enum { MODSIDE_CPU, MODSIDE_PLAYER1, MODSIDE_PLAYER2 } ModSide;

typedef struct {
    uint16_t team[2];       /* a team's id: its file (country) << 8 | ordinal -- team 0 at the top */
    uint8_t  side[2];       /* ModSide */
    int8_t   pitchType;     /* 0..6 as ModApi_PitchType, -1 random */
    uint8_t  length;        /* the clock's speed, the friendly's game length: 0..3 */
    uint8_t  extraTime;     /* a draw at full time: extra time ... */
    uint8_t  penalties;     /* ... and/or penalties */
    uint8_t  shootoutOnly;  /* straight to a penalty shoot-out */
    uint8_t  subsMin, subsMax;
    uint8_t  autoReplays;   /* the goals' instant replays (default: the player's AUTO REPLAYS) */
    uint8_t  stadium;       /* show the stadium screen before (0: straight to the pitch) */
    uint8_t  replayMenu;    /* show REPLAY / EXIT after (0: straight back to the mod) */
    int8_t   score[2];      /* the score at kick-off */
    int16_t  minute;        /* the clock at kick-off, 0..119 (45 and 105 play as 46 and 106: half
                             * time is its own flow); from 46 the second half, playingUp then as it
                             * is played; from 90 extra time (extraTime on), from 106 its second
                             * half; 120 only with shootoutOnly (the clock it shows) */
    const char *name;       /* the match's name on the screens ("PRACTICE"), NULL the friendly's */
    uint8_t  chosen;        /* the teams ModApi_ChooseTeams chose (team[] unused): the sides as
                             * the player set them there (a CPU team the CPU, the rest players) */
    /* the rules of a practice (SWOS United's map: G1, G4, G7, G9) */
    int8_t   playingUp;     /* the team attacking the top goal first, 0 / 1; -1 as the game draws */
    int8_t   kickOff;       /* the team kicking off, 0 / 1; -1 as the game draws */
    uint8_t  clockStopped;  /* the clock stays at its start: no half time, no end (EndMatch ends it) */
    uint8_t  noCards;       /* fouls, no bookings */
    uint8_t  noInjuries;    /* tackles injure nobody */
    uint8_t  linesOut[2];   /* per team, MODLINE_* bits: those outfielders are not on the pitch */
    uint32_t sentOff[2];    /* per team, bit n: the player with shirt number n starts sent off (G3) */
    /* petarku's game modes (PR #3, H1-H3) */
    uint8_t  kickOffAlways; /* kickOff's team takes EVERY kick-off: after a goal and each period too */
    uint8_t  hideClock;     /* no clock on the screen (with clockStopped: a practice that never ends) */
    uint8_t  playMatchScreen; /* the friendly's PLAY MATCH screen before kick-off (EDIT TACTICS, VIEW
                             * OPPONENT, the line-up), for the player's sides; 0 straight to the pitch */
    uint8_t  shootoutOrder[2][10]; /* per team, its penalty takers in turn by line-up slot (1..10, the
                             * goalkeeper never), the 11th kick the first again; a 0 anywhere in a
                             * team's list: the game's own order for it (H5) */
    uint8_t  manualKeeper;  /* at a penalty (a shoot-out's or a match's), a player's goalkeeper
                             * defending it dives where his stick is held -- left / right, down-left
                             * / down-right for low -- the moment the kick is struck (G8):
                             * 0 the game's keeper, 1 a neutral stick leaves it to the game,
                             * 2 a neutral stick stands still */
    /* SWOS 2020's PRACTICE -> PENALTY SHOOTOUT (its ChallengeGame, gameMode 1) */
    uint8_t  keeperDive;    /* at a shoot-out, a player's goalkeeper is his to dive, as SWOS 2020's
                             * setPlayerGKControl: the stick held as the kick comes -- right / left
                             * (or down-right / down-left) a low dive that way, up-right / up-left a
                             * high one, nothing at all he stays, up the game's keeper again, down
                             * as before. The game's own dive, its side and height chosen; the
                             * keeper carries the player mark */
    uint8_t  cameraTop;     /* the match starts with the camera at the top goal (not drawn) */
    uint8_t  shootoutStats; /* the statistics' GOALS are the shoot-out's, POSSESSION none */
    uint8_t  shortStops;    /* a ball come to rest calls the next event at once, and the match's
                             * start does not wait (SWOS 2020's GS_GK_55_50 = 1, StartingMatch's 1
                             * for 100); quickRestarts without the kick-off's (which a CPU's
                             * kick-off repeats each frame) */
    /* where the match starts (H6, H7: a challenge's moment) */
    uint8_t  pitchNumber;   /* the pitch's own art, 1..6 (with pitchType, an exact pitch); 0 the game's */
    struct {
        uint8_t kind;       /* MODRESTART_*: the first kick-off is this break instead */
        uint8_t team;       /* 0 / 1: the team that takes it */
        uint8_t wing;       /* a corner: 0 the left flag, 1 the right, as the taker attacks */
        int16_t x, y;       /* a free kick: where the foul was (world; MODRESTART_FREE_KICK) */
    } restart;
    struct {
        int8_t  team;       /* 0 / 1 (its team-mate scores: an own goal is not one), -1 an unused row */
        uint8_t shirt;      /* the scorer's shirt number (a man on the pitch at kick-off) */
        uint8_t minute;
        uint8_t penalty;    /* scored from a penalty */
    } scorers[8];           /* goals already in the scorer lists at kick-off -- with score[], which
                             * is the score; a challenge's "2-1, 70th minute" names who scored */
    /* the match's own rules (G9: SWOS 2020's training and challenges) */
    uint8_t  quickRestarts; /* a break restarts at once: no wait for the ball, the CPU never waits */
    uint8_t  restartInBreaks; /* ModApi_Restart in a break too (the kick-off's wait, a set piece; not a
                             * goal, a penalty or the match's end) -- SWOS 2020's training keys */
    uint8_t  straightReds;  /* every foul that is carded is a red (noCards still wins) */
    uint8_t  noTackles;     /* nobody slides in */
    /* what is not drawn (G13, G5): only the picture, the match plays as ever */
    uint8_t  hideHud;       /* MODHUD_* bits */
    uint16_t ghosts[2];     /* per team, bit n: line-up slot n plays but is never drawn (training) */
    /* a scenario's (SWOS 2020's challenges, docs/MODS.md §34) */
    const struct TeamFileEx *teamData[2];   /* a team given whole -- one from an .EDT or a .DIY, not
                             * the database: played in place of team[t] (its id then unused). NULL:
                             * team[t]'s. The match plays a copy; the mod's stays as it is. */
    uint8_t  extraTimeRule; /* MODET_*: how extra time ends */
    struct { uint8_t shirt, level; } injured[2][8];   /* per team, players who start injured: by
                             * shirt number, level 1..7 (the player record's injury, bits 5-7, as
                             * SWOS 2020's scenarios set it); shirt 0 an unused row */
    uint8_t  secondLeg;     /* the second leg of a tie: firstLeg[] the first's (team[t]'s goals in
                             * it), so the aggregate and away goals decide at 90 and 120 */
    int8_t   firstLeg[2];
} ModMatchSetup;
enum { MODET_NORMAL, MODET_GOLDEN_GOAL,   /* the first goal of extra time ends the match */
       MODET_SILVER_GOAL };               /* extra time ends at its half when the score is not level */
enum { MODRESTART_KICK_OFF, MODRESTART_CORNER, MODRESTART_FREE_KICK, MODRESTART_PENALTY,
       MODRESTART_THROW_IN,     /* (a throw-in: x the touchline -- < 336 the left -- y where) */
       MODRESTART_GOAL_KICK };  /* (wing as for a corner: 0 his left as he attacks) */
enum { MODHUD_RESULT = 1,       /* the score / result banner (a goal's, half and full time) */
       MODHUD_PLAYER_NAME = 2,  /* the name of the player on the ball */
       MODHUD_SCORES = 4,       /* the result banner without its HALF TIME / FULL TIME title: the
                                 * names, the score, the scorers, the grid */
       MODHUD_SCOREBOARD = 8    /* the scoreboard mod's clock and score box (ModApi_HudHidden) */ };

enum { MODLINE_DEFENCE = 1, MODLINE_MIDFIELD = 2, MODLINE_ATTACK = 4 };   /* (backs and defenders;
                                                                           * wings and midfielders; attackers) */

/* The team packs the mods that are on bring (include/team_packs.h): how many, and each one's
 * number, name and description ("" when its file has none). */
int32_t ModApi_PackCount(void);
int32_t ModApi_PackInfo(int32_t i, int32_t *number, const char **name, const char **description);
/* The game's team list of that pack, two teams picked as on the friendly's team screen (who
 * plays each too); 1 when picked (then ModMatchSetup.chosen plays them), 0 when the player left. */
int32_t ModApi_ChooseFromPack(int32_t number);
/* The friendly's team screen: the player picks two teams, and who plays each (CPU / player).
 * 1 when two were chosen (then ModMatchSetup.chosen plays them), 0 when the player left. */
int32_t ModApi_ChooseTeams(void);
/* The same team screen with a title and a start button of a mod's own ("SHOOTOUT", "START
 * SHOOTOUT"). */
int32_t ModApi_ChooseTeamsTitled(const char *title, const char *button);
/* One team, on the same screen (SWOS 2020's TEAM TRAINING), whole into *out: a setup's teamData. */
int32_t ModApi_ChooseOneTeam(const char *title, const char *button, struct TeamFileEx *out);
/* A random team of a team file (a country's clubs; 80-85 the national teams, 72 the original
 * custom teams, 100 the custom ones), whole, into *out: a setup's teamData. 0 when the file has
 * none. */
int32_t ModApi_RandomTeamData(int32_t file, struct TeamFileEx *out);
/* A database team by its uuid (docs/TEAM_IDS.md): its id for ModMatchSetup.team, or 0. The Amiga
 * has no team database: there it is always 0, and a mod gives the team's number as well
 * (ModApi_TeamByUuidNumber). */
uint16_t ModApi_TeamByUuid(const char *uuid);
/* The same with the team's number (country << 8 | ordinal) beside its uuid, for the Amiga: there the
 * number is taken when the uuid is the one derived from it (a 96/97 team), and alone when there is
 * no uuid. On SDL the uuid decides, and the number is used only without one. 0: no such team. */
uint16_t ModApi_TeamByUuidNumber(const char *uuid, uint16_t number);
/* A team's player by line-up slot (0 the goalkeeper, 1..10 the outfield, 11.. the bench), for a
 * mod's own squad screen (a shoot-out order): from the database by team id, or from a team
 * ModApi_ChooseTeams chose (0 / 1, as the player may have changed it). 1 when there is one. */
typedef struct {
    char    name[24];
    uint8_t position;       /* 0 GK, 1 RB, 2 LB, 3 CD, 4 RW, 5 LW, 6 MF, 7 ST */
    uint8_t shirt;
    uint8_t passing, shooting, heading, tackling, control, speed, finishing;   /* 0..7 each */
} ModTeamPlayer;
int32_t ModApi_TeamPlayer(uint16_t teamId, int32_t slot, ModTeamPlayer *out);
/* One player (by line-up slot, 0..15) of a team given whole (a setup's teamData): 1 when there. */
int32_t ModApi_TeamDataPlayer(const struct TeamFileEx *team, int32_t slot, ModTeamPlayer *out);
int32_t ModApi_ChosenTeamPlayer(int32_t team, int32_t slot, ModTeamPlayer *out);
/* A random national team's id (its own random numbers: the match's are not taken), or 0. */
uint16_t ModApi_RandomTeam(void);
/* The last chosen teams again (a retry: the ones the last ModMatchSetup.chosen match played,
 * as they were chosen). 1 when there are some. */
int32_t ModApi_ChosenAgain(void);
/* After ModApi_ChooseTeams: whether a chosen team (0 / 1) is a player's (1) or the CPU's (0),
 * and its name. */
int32_t     ModApi_ChosenIsPlayer(int32_t team);
/* A chosen team's uuid (docs/TEAM_IDS.md), for a mod that writes the choice down (a custom
 * challenge): 1 when it has one. */
int32_t     ModApi_ChosenTeamUuid(int32_t team, char *out, int32_t cap);
uint16_t    ModApi_ChosenTeamNumber(int32_t team);     /* its number, country << 8 | ordinal; 0 none */
const char *ModApi_ChosenName(int32_t team);
/* The match's frames a second, by the gameplay style (Amiga and Moon 50, DOS 70, XBOX and Amiga60 60): a frame count
 * in seconds. */
int32_t ModApi_FrameRate(void);

/* A setup with the friendly's defaults: CPU v CPU, random pitch, length 0, 2 from 5 subs, no
 * extra time or penalties, replays on, the stadium and the replay menu shown, 0-0 at 0. */
void ModApi_DefaultSetup(ModMatchSetup *setup);    /* (and no scorers: every row's team -1) */

struct ModMatchResult {
    int16_t  goals[2], penaltyGoals[2];
    int8_t   winner;        /* 0 / 1, -1 a draw */
    uint8_t  quit;          /* left the match (the game quitting, or a team's ESC) */
    uint8_t  endedByMod;    /* ModApi_EndMatch ended it */
    uint8_t  modMatch;      /* it was ModApi_PlayMatch's */
    int16_t  minute;        /* the clock at the end */
    uint32_t frames;        /* frames played from kick-off */
};

/* Plays it now, and returns when it is over: 0 and the result, -1 when it could not start (a
 * team not found). Called from a mod's handler (a menu's onSelect, an entry): what comes after
 * is the mod's -- show its retry screen, play again, return to its menu. */
int32_t ModApi_PlayMatch(const char *slug, const ModMatchSetup *setup, ModMatchResult *result);
int32_t ModApi_ModMatch(const char *slug);      /* this mod's match is the one being played */
void    ModApi_EndMatch(void);                  /* the final whistle now, on the score as it is */
/* The match's MODHUD_* bits from now (a setup's hideHud, changed while it is played). */
void    ModApi_SetHideHud(int32_t bits);
/* Does the match being played hide any of these MODHUD_* bits? (For a mod's own HUD: the scoreboard.) */
int32_t ModApi_HudHidden(int32_t bits);
/* The referee's final whistle now (G10: a golden or silver goal, a speedrun's target): the match
 * ends as a shoot-out's does -- `winner` (0 / 1; -1 by the score, a level one the top team's)
 * celebrates, the other team mourns -- then the players leave and the result is told as ever. */
void    ModApi_FinalWhistle(int32_t winner);
/* A break now, as the referee would give it (G6: a training drill's corner, a free kick where a
 * drill wants one): MODRESTART_* for `team` (0 / 1) -- a corner's wing as the taker attacks, a
 * free kick's foul at x, y (world). From matchFrame, the ball in play; 0 when given. */
int32_t ModApi_Restart(int32_t kind, int32_t team, int32_t wing, int16_t x, int16_t y);
/* A player's (1, 2) fire button held for `frames` frames of a mod's match, as if pressed: a short
 * one kicks or passes, a long one the high kick (SWOS 2020's training F10 / F11). */
void    ModApi_PressFire(int32_t player, int32_t frames);
/* Where a side's (0, 1) controlled player is (world), in a mod's match: 0 when none. */
int32_t ModApi_ControlledPlayer(int32_t side, int16_t *x, int16_t *y);
void    ModApi_StartShootout(void);             /* to penalties now */
void    ModApi_Score(int16_t goals[2]);         /* the score now: a second leg's is the tie's aggregate */
/* This match's own score (a second leg starts at 0-0, the first leg's goals not in it), and the tie's
 * aggregate with 1 when this is a second leg (0, and agg[] the same as the score, when it is not). */
void    ModApi_LegScore(int16_t goals[2]);
int32_t ModApi_Aggregate(int16_t agg[2]);
uint32_t ModApi_MatchFrames(void);              /* frames played from kick-off */
/* A gameplay mod's words of the match state (ModDef matchWords; docs/MODS.md §36): NULL when it
 * has none (off, not a gameplay mod, or the pool full), else *count of them. */
uint32_t *ModApi_MatchState(const char *slug, int32_t *count);
/* Where the match is, as the simulation has it (for matchStep): */
typedef struct {
    uint8_t inPlay;         /* the game in progress: kicked off and the ball live or about to be */
    uint8_t shootout;       /* a penalty shoot-out is on */
    uint8_t goalCelebration;/* a goal's celebration (the goal camera) is running */
    uint8_t replay;         /* an instant replay is showing */
} ModMatchPhase;
int32_t ModApi_MatchPhase(ModMatchPhase *out);  /* 0 outside a match */

/* A shoot-out as it stands (SWOS 2020's scoreboard draws from it): 0 when none is being played.
 * Team 0 is team 1 (the banner's left), 1 team 2. */
typedef struct {
    int16_t  attempts[2];   /* kicks set up so far, the one being taken counted */
    int16_t  goals[2];
    int16_t  shooter[2];    /* the shooter index of each side's last kick: 1..10, the line-up slot
                             * (10 kicks first, then 9 .. 1, then 10 again) */
    int8_t   kicking;       /* the side taking the kick now, 0 / 1 */
    uint8_t  over;          /* the shoot-out is decided: the players leaving, the result up */
    uint8_t  inProgress;    /* the kick is being taken (not yet the next one set up) */
    int16_t  gameState;     /* the game's state (ST_*): 24 the players leaving, 26 the result */
    uint8_t  side[2];       /* ModSide: who plays each */
    int8_t   keeperTurn;    /* the side whose keeper a player is diving (keeperDive), -1 none */
    int16_t  keeperStick;   /* that player's stick (0 up .. 7 up-left, -1 none) */
    int16_t  keeperX, keeperY; /* the defending keeper on the pitch */
    uint8_t  ballOnSpot;    /* the ball on the spot, the keeper in the middle of his line */
} ModShootout;
int32_t ModApi_Shootout(ModShootout *out);
/* A side's player by shooter index (1..10: the line-up slot it kicks from) -- his short name,
 * shirt number and face (0 white, 1 ginger, 2 black, 3 black with blond hair) -- and a side's kit:
 * its shirt type (0 plain, 1 coloured sleeves, 2 stripes, 3 hoops) and colours (palette indices). */
int32_t ModApi_ShootoutTaker(int32_t side, int32_t shooter, char *name, int32_t cap, int32_t *shirt,
                             int32_t *face);
int32_t ModApi_MatchKit(int32_t side, int32_t *type, int32_t *shirt, int32_t *stripes, int32_t *shorts);
/* What a player (1, 2) plays with, as SWOS 2020 names it in capitals: "JOYPAD", else "KEYBOARD1" /
 * "KEYBOARD2" (the Amiga: "JOYSTICK"). Two players and one pad: the pad is player 2's. */
const char *ModApi_ControllerName(int32_t player);
/* An online match's penalty shoot-out is on: it plays as PRACTICE's (each player's keeper his to
 * dive, the short stops), and ModApi_Shootout describes it -- the practice mod draws its board. */
int32_t     ModApi_OnlineShootout(void);
/* The keeper's dive as a player chose it (keeperDive, an online shoot-out): match state -- the
 * rollback registry keeps it (sim_state.c). 16-bit words: team (1, 2; 0 none), manual, dive, the
 * height from which a dive is high, the sides the game's 2 and 6 dives go, the stick (-1 none). */
typedef struct { int16_t team, manual, dive, height, dir2, dir6, stick; } ModKeeperDive;
extern ModKeeperDive g_modKeeperDive;

/* ---- match events (H3): ModDef.matchEvent ---- */
typedef enum {
    MODEVENT_GOAL,              /* team scored: player its scorer (own goal: the other team's man) */
    MODEVENT_OWN_GOAL,
    MODEVENT_PENALTY_GOAL,
    MODEVENT_SHOOTOUT_KICK,     /* a shoot-out kick taken: arg 1 scored, 0 missed */
    MODEVENT_FOUL,              /* team's player fouled */
    MODEVENT_YELLOW_CARD,
    MODEVENT_SECOND_YELLOW,     /* (and so off) */
    MODEVENT_RED_CARD,
    MODEVENT_INJURY,
    MODEVENT_HALF_TIME,
    MODEVENT_SECOND_HALF,
    MODEVENT_FULL_TIME,         /* the 90 minutes up (a draw may go on) */
    MODEVENT_EXTRA_TIME,
    MODEVENT_SHOOTOUT,          /* the shoot-out starts */
    MODEVENT_FINAL_WHISTLE,     /* the match is over */
    MODEVENT_TACKLE,            /* team's player won the ball with a good tackle */
    MODEVENT_EXTRA_TIME_HALF,   /* extra time's first half over */
    MODEVENT_SUBSTITUTION,      /* team's: player the slot of the man coming on, arg the bench slot
                                 * of the man going off (ModApi_MatchPlayerName, after the swap) */
    MODEVENT_PENALTY,           /* a penalty given to team (in the match, not the shoot-out) */
    MODEVENT_PENALTY_KICK,      /* team's player took a penalty (the match's or a shoot-out's): in
                                 * if a PENALTY_GOAL / SHOOTOUT_KICK scored follows */
} ModEventKind;
/* A goal's arg (MODEVENT_GOAL / OWN_GOAL / PENALTY_GOAL): MODGOAL_HEADER when its scorer headed
 * it in (he headed the ball within the last 75 frames). */
enum { MODGOAL_HEADER = 1 };

struct ModMatchEvent {
    uint8_t  kind;              /* ModEventKind */
    int8_t   team;              /* 0 / 1 (top / bottom), -1 none */
    int8_t   player;            /* the player's index in his team (0 the goalkeeper), -1 none */
    int8_t   arg;
    int16_t  minute;
    uint32_t frame;             /* ModApi_MatchFrames() */
};

/* ---- when ---- */
int32_t  ModApi_InMenus(void);          /* the front end (no match, no replay) */
int32_t  ModApi_InMatch(void);          /* a match is being played (its frame loop runs; not the REPLAY / EXIT screen after it) */
int32_t  ModApi_InReplay(void);         /* a replay is being shown: the in-match one or VIEW's */
uint32_t ModApi_Ticks(void);            /* real time, ms: for what a mod animates by itself */

/* ---- the match ---- */
int32_t  ModApi_PitchType(void);        /* 0 frozen, 1 muddy, 2 wet, 3 soft, 4 normal, 5 dry, 6 hard */
int32_t  ModApi_MatchMinute(void);      /* the clock's minute, 0.. (120 in extra time) */

/* The match's two teams as the banner names them (0 the left name, team 1; 1 the right): the name,
 * and the number the team has in its file -- country (the team file: a club's country; 80-85 the
 * national teams; 72 a competition's own teams, as a .DIY's are) << 8 | ordinal. 0 outside a match. */
typedef struct {
    char     name[18];
    uint16_t team;
    uint8_t  country;   /* the country it plays for: its file's (World_FileCountry -- a world's second
                         * file is its country's), 80-85 a national team's continent file */
    char     uuid[37];  /* its database id (docs/TEAM_IDS.md), "" when it has none (a .DIY's own
                         * teams; the Amiga, which has no team database) */
} ModMatchTeam;
int32_t  ModApi_MatchTeam(int32_t side, ModMatchTeam *out);
/* A player of a side (0 top, 1 bottom) in a match, by slot -- 0..10 on the pitch, 11.. the bench,
 * a matchEvent's `player` -- as the game shows him (his short name); 0 when there is none. */
int32_t  ModApi_MatchPlayerName(int32_t side, int32_t slot, char *out, int32_t cap);

/* The result banner (the score panel at kick-off, after a goal, at half and full time), in screen
 * pixels when it is up: its box's left and right, and the top and height of the team names' row
 * (both names are on one row). 0 when it is not up. */
typedef struct {
    int16_t left, right;
    int16_t nameTop, nameHeight;
} ModResultBanner;
int32_t  ModApi_ResultBanner(ModResultBanner *out);
/* The match HUD's box across the screen, in picture x: [left, right). The screen's width up to
 * 16:9, centred on an ultrawide -- where the game's own name and clock sit (display.h HUD_WIDTH). */
void     ModApi_HudBox(int32_t *left, int32_t *right);

/* The players as they are now (in a match, not a replay): up to 22, team 0's first, each team's
 * goalkeeper its first. */
typedef struct {
    int16_t x, y, z;                    /* world: his feet; z his height off the ground */
    int16_t direction;                  /* 0 up the screen, clockwise to 7 */
    uint8_t team;                       /* 0, 1 */
    uint8_t index;                      /* 0 the goalkeeper .. 10 */
    uint8_t onPitch;                    /* drawn this match (not sent off and walked away) */
    uint8_t face;                       /* 0 white, 1 ginger, 2 black, 3 black with blond hair */
    const char *name;                   /* his full name */
    const char *club;                   /* his team's name */
} ModPlayer;
int32_t  ModApi_Players(ModPlayer *out, int32_t max);

/* A recorded (replay) sprite, given as the replay hooks give it (its top left in the world):
 * whether it is an outfield player's frame, and where his feet are. */
int32_t  ModApi_ReplayPlayerFeet(uint16_t image, int16_t left, int16_t top, int16_t *x, int16_t *y);

/* ---- the screen ---- */
void     ModApi_Camera(int16_t *x, int16_t *y);     /* the world point at screen 0,0 */
/* Draws a pitch cell (0..2309: row * 42 + column) again in this frame, as the crowd draws a fan it
 * flipped: into the frame and the clean pitch sprites are undrawn from, its tile from the
 * pitchTiles hook. For a mod whose own crowd changes cells (the pitchmaps mod): call it from
 * spritesBegin / replayFrameBegin, and again the next frame (the other of the two buffers). Off
 * screen, nothing. Drawing only. */
void     ModApi_RedrawPitchCell(int32_t cell);
void     ModApi_ScreenSize(int32_t *w, int32_t *h);
/* The 8bpp frame being drawn and its row stride; only at a hook that says it may be drawn into. */
uint8_t *ModApi_Frame(int32_t *stride);
/* A mod shows the match from a tilted camera (the 3D view): its ground is pitchPaint's, and what is
 * drawn into the frame lies flat over the picture. SDL builds. */
int32_t  ModApi_PitchTilted(void);
/* Until it is given back (NULL), ModApi_Frame and ModApi_ScreenSize are this picture: for a mod that
 * draws a sprite apart and lets the other mods' playerDrawn draw on it there. SDL builds. */
void     ModApi_LendFrame(uint8_t *pixels, int32_t stride, int32_t w, int32_t h);

/* ---- text on the menu frame (from menuDrawn) ----
 * The game's menu fonts: small (the build line's) or big (the entries'). x, y on the menu as its
 * entries are placed (the wide screen's margin added here); colour a palette index. Width in
 * pixels. The current menu's ticker box (its JSON's "ticker_entry", docs/MENUS.md §13), -1 none;
 * and a box of the menu's background painted back (a classic menu is not redrawn each frame, so
 * what moves paints its old place back first). */
void     ModApi_DrawText(int32_t x, int32_t y, int32_t colour, const char *text, int32_t small);
int32_t  ModApi_TextWidth(const char *text, int32_t small);
int32_t  ModApi_MenuTickerEntry(void);
void     ModApi_RestoreMenuBackground(int32_t x, int32_t y, int32_t w, int32_t h);
/* The game's text as a picture (to draw with gfx.h -- a ticker that glides at the window's
 * resolution): R, G, B, A bytes, clear where the text is not, *w its width x *h 12 rows, the
 * text's top at row 2 (where ModApi_DrawText's y would be). 0 when it does not fit `cap` bytes.
 * From menuDrawn (it draws through the frame's text routine, on a scratch frame). */
int32_t  ModApi_TextImage(const char *text, int32_t small, int32_t colour, uint8_t *rgba, int32_t cap,
                          int32_t *w, int32_t *h);

/* ---- the picture through a RetroArch slang preset (the GPU presenter; src/gpu_slang.c) ----
 * A preset (.slangp) to draw the picture through, from the next frame; NULL / "" none. A preset
 * parameter's value (its #pragma parameter name) over the preset's own. 0 when this build cannot
 * (SDL's renderer, or no shader compiler: SHADERCC=0). */
int32_t  ModApi_SetShaderPreset(const char *path);
void     ModApi_SetShaderParameter(const char *name, float value);

/* ---- light: a layer of light over the match's picture (src/light_layer.c, include/light_layer.h,
 * docs/RENDERING.md "The light layer") ----
 * SHADE multiplies the picture (1 = as it is, 0 = black), GLOW is added to it (0 = nothing, 1 =
 * white); per channel, so light can be coloured. On the world only, under the HUD, on either
 * presenter and in the captures; smooth, in true colour. Written while a frame's sprites are
 * drawn (spritesBegin .. spritesEnd, spriteDraw); each frame starts blank, and a frame no mod
 * lit shows nothing more. In the picture's pixels: a sprite's x from spriteDraw plus the wide
 * screen's margin -- ModApi_LightFromWorld turns a pitch point into them. Several mods write the
 * same layer: shades multiply, glows add. Drawing only. */
int32_t  ModApi_LightSize(int32_t *w, int32_t *h);  /* 0 outside a frame's sprites */
void     ModApi_LightFromWorld(float wx, float wy, float *x, float *y);
/* While on, pixels and ellipses (not rows, grids or the ambient) light the ground alone: where a man,
 * the ball or anything else has been drawn on the pitch so far this frame they write nothing, so what
 * lies on the grass (a puddle, a shadow) is under who stands on it. Off again when done. */
void     ModApi_LightGroundOnly(int32_t on);
/* A pixel of the ground itself changed in the frame (no man's): still ground for the above. */
void     ModApi_LightGroundPaint(int32_t x, int32_t y, uint8_t colour);
void     ModApi_LightAmbient(float r, float g, float b);   /* the whole picture's shade, this frame */
void     ModApi_LightShadePixel(int32_t x, int32_t y, float r, float g, float b);
/* A run of a row at once (the costly per-pixel work): `n` pixels from x, y, shaded by rgb[3*i..] each
 * (0..1) -- as many ModApi_LightShadePixel calls, at a fraction of their cost. */
void     ModApi_LightShadeRow(int32_t x, int32_t y, int32_t n, const float *rgb);
/* A soft shade over the picture from a coarse grid: the light (r, g, b, 0..1) at gw x gh points
 * `cell` pixels apart (a power of two, at most 16), the first at picture x0, y0; smooth between
 * them, nothing outside. What is wide and soft (clouds, a stand's shadow) costs one pass this way. */
void     ModApi_LightShadeGrid(int32_t cell, int32_t x0, int32_t y0, int32_t gw, int32_t gh, const float *rgb);
/* The same in flat steps, for a shadow with a drawn edge: how dark (0..1) at each point; between them
 * the nearest whole number of `step`s, times each channel's `tint`. The edge in blocks of `chunk`
 * pixels (1, 2, 4 .. up to `cell`). */
void     ModApi_LightShadeBands(int32_t cell, int32_t x0, int32_t y0, int32_t gw, int32_t gh, const float *dark,
                                float step, const float tint[3], int32_t chunk);
/* Where the sun does not reach: with LIGHT_SUN_BLOCKS, the pixels ModApi_LightShadeBands darkens are
 * kept in mind for the frame (a stand's shadow); with LIGHT_SUN_NEEDED it leaves those alone (a cloud
 * is higher than the stand: no shadow of its own in there). LIGHT_SUN_ANY again when done. */
enum { LIGHT_SUN_ANY, LIGHT_SUN_BLOCKS, LIGHT_SUN_NEEDED };
void     ModApi_LightSun(int32_t how);
int32_t  ModApi_LightSunBlocked(int32_t x, int32_t y);  /* 1: marked so this frame (picture pixels) */
/* What is there so far, r, g, b 0..1: the picture's colour is shown times `shade`, plus `glow`. */
void     ModApi_LightAt(int32_t x, int32_t y, float shade[3], float glow[3]);
void     ModApi_LightGlowPixel(int32_t x, int32_t y, float r, float g, float b);
/* A row at once, as ModApi_LightShadeRow: rgb times amount[i] added to each of the `n` pixels; and a veil of
 * that colour over them, amount[i] (0..1) thick: what is under it that much less, the glow so far too. */
void     ModApi_LightGlowRow(int32_t x, int32_t y, int32_t n, const float *amount, const float rgb[3]);
void     ModApi_LightVeilRow(int32_t x, int32_t y, int32_t n, const float *amount, const float rgb[3]);
/* An ellipse centred cx, cy, radii rx, ry, turned `angle` radians, full in its middle and fading
 * to nothing at its edge over `soft` (0..1 of the radius). Shade: the picture times r, g, b at its
 * middle; glow: r, g, b added there. */
void     ModApi_LightShadeEllipse(float cx, float cy, float rx, float ry, float angle, float soft,
                                  float r, float g, float b);
void     ModApi_LightGlowEllipse(float cx, float cy, float rx, float ry, float angle, float soft,
                                 float r, float g, float b);

/* ---- colours ---- */
void     ModApi_PaletteColour(uint8_t index, uint8_t *r, uint8_t *g, uint8_t *b);  /* as last shown */
uint8_t  ModApi_NearestColour(uint8_t r, uint8_t g, uint8_t b);                    /* (not entry 0) */

/* ---- the mod's own files ---- */
/* The folder of the mod of that slug (its mod.json beside), or NULL when it is not on. */
const char *ModApi_ModDir(const char *slug);
/* Where a mod's DOWNLOADED data lives, whether the mod is built in or downloaded itself: the
 * player's folder's moddata/<slug> (a DLC manager installs there; the pitchmaps mod's maps are
 * moddata/pitchmaps/<uuid>/). One static buffer: copy it. Never inside the game's own folder,
 * which a player's install may not be able to write. */
const char *ModApi_DataDir(const char *slug);

/* ---- its settings: SWOS.ini [mod.<slug>] ----
 * Declared in mod.json -- "settings": [{ "key", "label", "choices": ["a", "b"], "default": "a" }]
 * (no choices: off / on) -- and shown on the mod's page (OPTIONS -> MODS, fire on its name),
 * where fire cycles one; read here at any time (a change is seen at once). */
const char *ModApi_Setting(const char *slug, const char *key, const char *fallback);
int32_t     ModApi_SettingInt(const char *slug, const char *key, int32_t fallback);  /* (on/true 1, off/false 0) */
int32_t     ModApi_SetSetting(const char *slug, const char *key, const char *value);

/* ---- a hotkey (SDL builds; docs/MODS.md "Hotkeys") ----
 * A key that does something of the mod's, anywhere -- menus or match: `key` is the mod's
 * choice by SDL's name ("F5"), which the player can change or switch off in SWOS.ini
 * ([mod.<slug>] hotkey = F7 / off). Pressed alone (no Ctrl/Alt/Shift), it is the mod's and
 * the game never sees it. The handler must change only what is DRAWN: it works during an
 * online match too, on one machine. Refused (0): the game's own keys (F2 arcade service, F3
 * the match chat, F9/F11/F12 screenshots, the letters, digits and the keys play and the menus
 * use), a key another mod has, a name SDL does not know. 1 = the key is the mod's. From init. */
int32_t     ModApi_AddHotkey(const char *slug, const char *key, const char *what, void (*fn)(void));

/* ---- switching a tweak: [tweaks] keys (docs/MODS.md §4) ----
 * Switches the game's own tweak `key` ("cpu_cards", ...) on or off for as long as the game
 * runs; never written to SWOS.ini, so the player's own setting is back when the mod is off.
 * Only an offline-only tweak: online, and under the rigs, it is off whatever a mod says. Call
 * it from init (before the menus) and again whenever the mod's own setting for it changes
 * -- matchStart is a good place, as a setting is seen at once. 0 = done, 1 = no such tweak
 * or not a mod's to switch. */
int32_t     ModApi_SetTweak(const char *slug, const char *key, int32_t on);

/* ---- its save data: the save folder's mods/<slug>/<name> ----
 * A mod's records (a challenge's stars, a speedrun's times): named fields -- JSON or text --
 * never memory dumps (CLAUDE.md). Saved as the game saves (durable on the web and the Switch).
 * `name` is a plain file name. Load returns a malloc'd buffer (NUL-terminated past its size;
 * free() it) or NULL. */
int32_t ModApi_SaveFile(const char *slug, const char *name, const void *data, uint32_t size);
void   *ModApi_LoadFile(const char *slug, const char *name, uint32_t *size);

/* ---- match extras (SWOS 2020 port, agent C; src/mod_extras.c, docs/MODS.md §35) ---- */

/* An offline match a player may change: a match is on, not online, not a rig's (the replay and
 * rollback rigs, --srp-resim, the career autopilot). What changes how a match plays checks it. */
int32_t ModApi_OfflineMatch(void);
/* A mod's match (ModApi_PlayMatch, any mod's) is the one being played. */
int32_t ModApi_AnyModMatch(void);

/* The ball now (in a match): world x, y and its height z; the whole pixels it moves by each frame;
 * its speed; free when no player has it at his feet. 0 outside a match. */
typedef struct {
    int16_t x, y, z;
    int16_t deltaX, deltaY, deltaZ;
    int16_t speed;
    uint8_t free;
} ModBall;
int32_t ModApi_Ball(ModBall *out);

/* What a sprite a spriteDraw / playerDrawn hook is given is: */
enum { MODSPRITE_OTHER, MODSPRITE_BALL, MODSPRITE_CLOCK /* the HUD's clock */,
       MODSPRITE_PLAYER_NAME /* the HUD's name of the player on the ball */ };
int32_t ModApi_SpriteKind(const struct Sprite *sprite);

/* Who plays a team (0 team 1, 1 team 2, as the banner names them) from now: cpu 1 the computer, 0
 * back to whoever played it at kick-off (SWOS 2020's AUTOPLAY, F1). Only in ModApi_OfflineMatch;
 * call it from matchFrame. Every team is its own again at the final whistle and at the next
 * kick-off. 0 done, 1 refused. ModApi_TeamControl: MODSIDE_* that team plays as now (a coach-only
 * team counts as its player's). */
int32_t ModApi_SetTeamControl(int32_t team, int32_t cpu);
int32_t ModApi_TeamControl(int32_t team);

/* The pitch the next match is played on (offline; a mod's match with a pitchNumber in its setup
 * keeps that): its art 1..6 (6 the training pitch), 0 the one the game draws. It holds until that
 * match's final whistle. Only the picture and its number change: the match draws its random
 * numbers as ever. 0 done, 1 refused (online, a rig). ModApi_PitchNumber: the match's, 1..6. */
int32_t ModApi_SetMatchPitch(int32_t number);
int32_t ModApi_PitchNumber(void);
/* PLAY MATCH pressed (the friendly's, a cup's, a career's screen) to start a match a player is
 * in, offline, from the first player's screen: fn runs then, before the match is set up -- it may
 * show a menu (ModApi_ShowMenu). One per mod. From init. */
int32_t ModApi_OnPlayMatch(const char *slug, void (*fn)(void));

/* An online match's connection, as this game sees it (SDL; 0 when no online match is on): what
 * a draw-only overlay shows. Read at matchDrawn; nothing here touches the match. */
typedef struct {
    uint8_t  resimulating;      /* the frame being drawn is a re-simulation (not shown) */
    int16_t  pingMs;            /* GGPO's ping, -1 not known yet */
    int16_t  jitterMs;          /* the mean change of the ping from one second to the next, lately */
    int16_t  localBehindX10;    /* frames x 10 this game runs behind the other (GGPO's timesync) */
    int16_t  remoteBehindX10;   /* ... and the other behind this one, as it last said */
    int16_t  delay;             /* the input delay agreed, frames */
    uint32_t rollbacks;         /* rollbacks (state loads) this session */
    uint32_t rollbacksBySize[8];/* ... by frames rolled back, 1..7 (7: 7 or more) */
    uint32_t holds;             /* waits at the prediction limit since kick-off */
    uint32_t frame;             /* the frame played */
} ModNetStats;
int32_t ModApi_NetStats(ModNetStats *out);

/* ---- challenges, speedrun, after-match screens (SWOS 2020 port, agent B) ---- */

/* SWOS 2020's small menu pictures (drawMapEx; src/mod_menu_tools.c): map `name` of the mod's
 * pixmaps.txt (scripts/extract_swos2020_pixmaps.py), its piece at ox, oy of size w, h, into the
 * frame (ModApi_Frame) at x, y -- `half` at half size, as drawMapExHalf. AtEntry: x, y from the
 * shown menu's `entry` (SWOS 2020's e->x + dx, e->y + dy). From a menu's onDraw. The pixels drawn. */
int32_t ModApi_DrawMap(const char *slug, const char *name, int32_t x, int32_t y, int32_t ox, int32_t oy,
                       int32_t w, int32_t h, int32_t half);
int32_t ModApi_DrawMapAtEntry(const char *slug, const char *name, int32_t entry, int32_t dx, int32_t dy,
                              int32_t ox, int32_t oy, int32_t w, int32_t h, int32_t half);
/* Typing into the shown menu's entry (a text entry), the game's own way (InputText: fire / enter
 * keeps it, escape leaves it): `text` is shown there and edited in place, at most maxLen (1..98)
 * letters -- its buffer larger. 1 when it was kept. From the entry's onSelect. */
int32_t ModApi_MenuInputText(int32_t entry, char *text, int32_t maxLen);

#endif /* MOD_API_H */
