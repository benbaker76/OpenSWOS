/*
 * mod_scoreboard.c -- the new scoreboard mod (canonical, bin/mods/scoreboard; docs/MODS.md §35):
 * SWOS 2020's --new-scoreboard=1..4 (game.cpp's clock and score at g_scoresMode's corner,
 * render.cpp showTeamIcons' darkened box and the two kits; UpdateTime_395 / positionTimeSprite
 * taking the game's own clock away, SetCurrentPlayerName_163 the name under the box). SDL builds.
 *
 * Always up in a match, at the corner its setting names (OPTIONS -> MODS -> NEW SCOREBOARD):
 * [ CLOCK' | team 1's kit  SCORE  team 2's kit ] on a darkened box. The game's own clock is not
 * drawn; at the top left the name of the player on the ball goes under the box. The
 * bottom corners give way to the result banner. Not in a replay. "changes": "cosmetic".
 *
 * The setting's corners are SWOS 2020's modes: top-left 4 (its default), bottom-left 1,
 * bottom-right 2, top-right 3.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mod_draw8.h"
#include "mod_hudbox.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TOP_LEFT = 4, BOTTOM_LEFT = 1, BOTTOM_RIGHT = 2, TOP_RIGHT = 3 };

static int32_t s_test, s_testDrawn;     /* SWOS_SCOREBOARD_TEST (below) */

static int32_t corner(void)
{
    const char *c = ModApi_Setting("scoreboard", "corner", "top-left");
    return strcmp(c, "bottom-left") == 0 ? BOTTOM_LEFT : strcmp(c, "bottom-right") == 0 ? BOTTOM_RIGHT
         : strcmp(c, "top-right") == 0 ? TOP_RIGHT : TOP_LEFT;
}

static int32_t board_sprite(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    (void)gfx; (void)x;
    if (!ModApi_InMatch() || ModApi_InReplay())
        return 0;
    const int32_t kind = ModApi_SpriteKind(sprite);
    if (kind == MODSPRITE_CLOCK)
        return 1;                       /* (positionTimeSprite: 1000 off the screen) */
    if (kind == MODSPRITE_PLAYER_NAME && corner() == TOP_LEFT && !ModApi_HudHidden(MODHUD_SCOREBOARD)) {
        /* (under the box, where the Amiga's name goes: the DOS view puts it flush with the top, 14
         *  higher -- 7 lower left it inside the box, the two texts over each other; game_hud.c
         *  SetCurrentPlayerName) */
        extern int _gDosView;
        *y = (int16_t)(*y + 7 + (_gDosView ? 14 : 0));
    }
    return 0;
}

/* The board is drawn at the present, over the finished picture (mod_hudbox.h: SWOS 2020 drew it
 * over its output, after the scroll -- in the frame buffer it went with the pitch and flickered as
 * the camera moved), the picture under it shaded as SWOS 2020's index + 128 shades it, the kits
 * and the text over that (Playa, 2026-11-11/12). */
enum { kBoxW = 73, kBoxH = 9 };

static HudBox s_box;
/* A second leg's board is wider: its aggregate follows the score, "2-1 AGG" (SWOS 2020's, after the
 * box). On a right corner the box grows leftwards, the board keeping its place at the box's right. */
static int32_t s_extra;                 /* the width the aggregate adds; 0 not a second leg */
static int32_t s_shift;                 /* where the board's own parts start inside the box */
static int16_t s_agg[2];

/* The board's contents at the box's own (0, 0). */
static void board_contents(void *ctx)
{
    (void)ctx;
    int32_t sw, sh;
    uint8_t *fb;
    int32_t stride;
    fb = ModApi_Frame(&stride);         /* (the scratch buffer, while HudBox_Draw draws) */
    ModApi_ScreenSize(&sw, &sh);
    D8 d = { fb, stride, kBoxW + s_extra, kBoxH };
    /* showTeamIcons put the kits at 23 and 63 of the box; the first is drawn at 27, so the two sit
     * alike about the score (centred at 49): at 23 it was 4 nearer the clock (Playa, 2026-11-12) */
    D8_Kit(&d, 0, s_shift + 27, 1, 1);
    D8_Kit(&d, 1, s_shift + 63, 1, 1);
    /* the clock, right-aligned at the clock's ox + 20; the score centred at its ox + 47 (that ox
     * 2 in from the box's) */
    char buf[16];
    snprintf(buf, sizeof buf, "%d'", (int)ModApi_MatchMinute());
    ModApi_DrawText(s_shift + 2 + 20 - ModApi_TextWidth(buf, 1), 2, 2 /* kWhiteText2 */, buf, 1);
    int16_t goals[2];
    ModApi_LegScore(goals);             /* (this match's: a second leg starts at 0-0) */
    snprintf(buf, sizeof buf, "%d-%d", (int)goals[0], (int)goals[1]);
    ModApi_DrawText(s_shift + 2 + 47 - ModApi_TextWidth(buf, 1) / 2, 2, 2, buf, 1);
    if (s_extra) {
        snprintf(buf, sizeof buf, "%d-%d AGG", (int)s_agg[0], (int)s_agg[1]);
        ModApi_DrawText(s_shift + kBoxW, 2, 2, buf, 1);
    }
}

static void board_drawn(void)
{
    ModResultBanner banner;
    int32_t sw, sh;
    if (!ModApi_InMatch() || ModApi_InReplay() || ModApi_HudHidden(MODHUD_SCOREBOARD)) {
        HudBox_Off(&s_box);             /* (MODHUD_SCOREBOARD: TEAM TRAINING has none, as SWOS 2020's) */
        return;
    }
    const int32_t mode = corner();
    if ((mode == BOTTOM_LEFT || mode == BOTTOM_RIGHT) && ModApi_ResultBanner(&banner)) {
        HudBox_Off(&s_box);
        return;
    }
    ModApi_ScreenSize(&sw, &sh);
    int32_t ox, oy;                     /* (the clock's and score's) */
    int32_t left, right;                /* the HUD's box: on an ultrawide the 16:9 part, as the
                                         * game's own clock and the player's name (Playa) */
    ModApi_HudBox(&left, &right);
    if (right <= left || right > sw) {
        left = 0;
        right = sw;
    }
    switch (mode) {
    case BOTTOM_LEFT:  ox = left + 10;   oy = sh - 13; break;
    case BOTTOM_RIGHT: ox = right - 80;  oy = sh - 13; break;
    case TOP_RIGHT:    ox = right - 80;  oy = 5;        break;
    default:           ox = left + 10;   oy = 5 + 1;    break;
    }
    /* A penalty shoot-out keeps the camera on the top goal, the box over the crowd, where SWOS
     * 2020's shading (each channel less 61) leaves the clock and the score unreadable (Playa's
     * online shoot-out, 2026-11-21): a solid dark box for it. */
    ModShootout so;
    const int32_t shootout = ModApi_Shootout(&so) && !so.over;
    s_extra = 0;
    s_shift = 0;
    if (ModApi_Aggregate(s_agg)) {
        char agg[24];
        snprintf(agg, sizeof agg, "%d-%d AGG", (int)s_agg[0], (int)s_agg[1]);
        s_extra = ModApi_TextWidth(agg, 1) + 4;
        if (mode == TOP_RIGHT || mode == BOTTOM_RIGHT)
            s_shift = s_extra;
    }
    HudBox_Draw(&s_box, ox - 2 - s_shift, oy, kBoxW + s_extra, kBoxH,
                shootout ? HUDBOX_SOLID : HUDBOX_SHADE, 16, 16, 24, board_contents, NULL);
    s_testDrawn++;
}

static void board_kept(void) { HudBox_Kept(&s_box); }

static void board_present(void)
{
    if (ModApi_InMatch() && !ModApi_InReplay())
        HudBox_Present(&s_box);
}

/* SWOS_SCOREBOARD_TEST=1: in the first match (SWOS_MOD_MATCH_TEST's is one), PASS when the board
 * was drawn on the frames played. */
static void board_frame(void)
{
    if (s_test && ModApi_MatchFrames() == 600) {
        fprintf(stdout, "SCOREBOARD TEST %s: drawn %d times, corner %d\n", s_testDrawn > 0 ? "PASS" : "FAIL",
                (int)s_testDrawn, (int)corner());
        exit(s_testDrawn > 0 ? 0 : 1);
    }
}

static void board_init(void) { s_test = getenv("SWOS_SCOREBOARD_TEST") != NULL; }

const ModDef ModDef_scoreboard = {
    .slug = "scoreboard",
    .init = board_init,
    .spriteDraw = board_sprite,
    .matchFrame = board_frame,
    .matchDrawn = board_drawn,
    .frameKept  = board_kept,
    .frameUnder = board_present,
};
#endif
