/*
 * mod_scoreboard.c -- the scoreboard mod (canonical, bin/mods/scoreboard; docs/MODS.md §35):
 * SWOS 2020's --new-scoreboard=1..4 (game.cpp's clock and score at g_scoresMode's corner,
 * render.cpp showTeamIcons' darkened box and the two kits; UpdateTime_395 / positionTimeSprite
 * taking the game's own clock away, SetCurrentPlayerName_163 the name under the box). SDL builds.
 *
 * Always up in a match, at the corner [mod.scoreboard] corner names (OPTIONS -> MODS, or OPTIONS ->
 * SETTINGS -> DISPLAY); with the mod off the game's own clock and score. "changes": "cosmetic".
 *   clock = compact   [ CLOCK' | team 1's kit  SCORE  team 2's kit ] on a darkened box; at the top
 *                     left the name of the player on the ball goes under it
 *   clock = full      (SWOS United 1.0C) swos.eu's replayer's score clock: a row a side with its name
 *                     in the micro font, its kit and its goals, the minute under them (full_contents)
 *   names = players | teams      whose names the full one shows online
 * The bottom corners give way to the result banner. A whole-match replay (.SRP) shows the same clock
 * (Scoreboard_Replay, from highlight.c); goal replays and highlights have the game's.
 *
 * The setting's corners are SWOS 2020's modes: top-left 4 (its default), bottom-left 1,
 * bottom-right 2, top-right 3.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mod_draw8.h"
#include "mod_hudbox.h"
#include "mod_micro.h"
#include "game_types.h"
#include "team_colors.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TOP_LEFT = 4, BOTTOM_LEFT = 1, BOTTOM_RIGHT = 2, TOP_RIGHT = 3 };

static int32_t s_test, s_testDrawn;     /* SWOS_SCOREBOARD_TEST (below) */

#define SLUG "scoreboard"

enum { CLOCK_COMPACT, CLOCK_FULL };

static int32_t clock_kind(void)
{
    return strcmp(ModApi_Setting(SLUG, "clock", "compact"), "full") == 0 ? CLOCK_FULL : CLOCK_COMPACT;
}

static int32_t corner(void)
{
    const char *c = ModApi_Setting(SLUG, "corner", "top-left");
    return strcmp(c, "bottom-left") == 0 ? BOTTOM_LEFT : strcmp(c, "bottom-right") == 0 ? BOTTOM_RIGHT
         : strcmp(c, "top-right") == 0 ? TOP_RIGHT : TOP_LEFT;
}

enum { kNameOverFull = -12 };           /* the name on the ball, from its place without a clock */
static int32_t board_sprite(const struct Sprite *sprite, const struct SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    (void)gfx; (void)x;
    if (!ModApi_InMatch() || ModApi_InReplay())
        return 0;
    const int32_t kind = ModApi_SpriteKind(sprite);
    if (kind == MODSPRITE_CLOCK)
        return 1;                       /* (positionTimeSprite: 1000 off the screen) */
    if (kind == MODSPRITE_PLAYER_NAME && corner() == TOP_LEFT && !ModApi_HudHidden(MODHUD_SCOREBOARD)) {
        /* (FULL: over its first row, at the screen's top. COMPACT: under the box, where the Amiga's
         *  name goes -- 7 lower left it inside the box, the two texts over each other. The DOS view
         *  puts it flush with the top, 14 higher: game_hud.c SetCurrentPlayerName) */
        extern int _gDosView;
        *y = (int16_t)(*y + (clock_kind() == CLOCK_FULL ? kNameOverFull : 7) + (_gDosView ? 14 : 0));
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

static int16_t s_goals[2];
static int32_t s_minute;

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
    snprintf(buf, sizeof buf, "%d'", (int)s_minute);
    ModApi_DrawText(s_shift + 2 + 20 - ModApi_TextWidth(buf, 1), 2, 2 /* kWhiteText2 */, buf, 1);
    snprintf(buf, sizeof buf, "%d-%d", (int)s_goals[0], (int)s_goals[1]);
    ModApi_DrawText(s_shift + 2 + 47 - ModApi_TextWidth(buf, 1) / 2, 2, 2, buf, 1);
    if (s_extra) {
        snprintf(buf, sizeof buf, "%d-%d AGG", (int)s_agg[0], (int)s_agg[1]);
        ModApi_DrawText(s_shift + kBoxW, 2, 2, buf, 1);
    }
}

/* ---- the FULL score clock (Redhair's, from swos.eu's replayer: drawNamesScoreClock) ----
 * A row a side: its name right-aligned, its kit, its goals centred in their field; under them the
 * minute, right-aligned where the names end, and "MINS." from where the kits start -- in a second
 * leg one text with the aggregate, "MINS. 3-2 AGG", so neither moves the other. Up to 63 columns
 * of a name, cut with a full stop. In a shoot-out its goals have a second column and the picture
 * behind it all is darkened (the crowd is there). */
enum { kNameW = 63, kKitX = 67, kGoalsX = 73, kFieldW = 15, kFieldStep = 16, kRowH = 9,
       kMinuteY = 21, kFullH = 29, kPad = 3, kFullMarginX = 16, kFullMarginY = 10 };
enum { kInk = 2 /* kWhiteText2 */, kShadow = 8 };       /* (the match fonts' two colours) */

typedef struct {
    char    name[2][32];
    int16_t goals[2], agg[2], pens[2];
    int32_t minute, second;             /* second: `agg` is shown */
    int32_t shootout, noPens;           /* shootout: darkened behind, `pens` shown -- not with noPens */
} FullClock;
static FullClock s_full;

static void dot8(void *ctx, int32_t x, int32_t y, int32_t ink) { D8_Put((const D8 *)ctx, x, y, ink ? kInk : kShadow); }

/* The board's kit, 5 x 5, as D8_Kit has it but without its margin and with the texts' shadow. */
static void small_kit(const D8 *d, int32_t side, int32_t x, int32_t y)
{
    static const char *const k[4][5] = {
        { "12221", "12221", ".222.", ".333.", ".333." },
        { "21112", "21112", ".111.", ".333.", ".333." },
        { "12121", "12121", ".212.", ".333.", ".333." },
        { "11111", "12221", ".111.", ".333.", ".333." },
    };
    extern TeamGame _topTeamInGame, _bottomTeamInGame;
    const TeamGame *t = side ? &_bottomTeamInGame : &_topTeamInGame;    /* (a replay's too) */
    const uint8_t col[3] = { (uint8_t)TeamColors_PartEntry(t, 0, (uint16_t)t->prShirtCol, 0),
                             (uint8_t)TeamColors_PartEntry(t, 1, (uint16_t)t->prStripesCol, 0),
                             (uint8_t)TeamColors_PartEntry(t, 2, (uint16_t)t->prShortsCol, 0) };
    for (int32_t pass = 0; pass < 2; pass++)
        for (int32_t j = 0; j < 5; j++)
            for (int32_t i = 0; i < 5; i++) {
                const char c = k[t->prShirtType & 3][j][i];
                if (c != '.')
                    D8_Put(d, x + i + !pass, y + j + !pass, pass ? col[c - '1'] : kShadow);
            }
}

static void full_contents(void *ctx)
{
    const FullClock *f = (const FullClock *)ctx;
    char buf[48];
    D8 d;
    if (!D8_Begin(&d))
        return;
    d.h = kFullH + 2 * kPad;            /* (the scratch buffer's rows) */
    /* two figures touch the kit where one stands clear of it: both sides' goals 2 to the right */
    const int32_t wide = f->goals[0] > 9 || f->goals[1] > 9 ? 2 : 0;
    for (int32_t i = 0; i < 2; i++) {
        const int32_t y = kPad + i * kRowH;
        Micro_Text(kPad + kNameW - Micro_Width(f->name[i]), y + 1, f->name[i], dot8, &d);
        small_kit(&d, i, kPad + kKitX, y + 1);
        for (int32_t c = 0; c < (f->shootout && !f->noPens ? 2 : 1); c++) {
            snprintf(buf, sizeof buf, "%d", (int)(c ? f->pens[i] : f->goals[i]));
            ModApi_DrawText(kPad + kGoalsX + c * kFieldStep + wide + (kFieldW - ModApi_TextWidth(buf, 0) + 2) / 2, y,
                            kInk, buf, 0);
        }
    }
    snprintf(buf, sizeof buf, "%d", (int)f->minute);
    ModApi_DrawText(kPad + kNameW - ModApi_TextWidth(buf, 0), kPad + kMinuteY, kInk, buf, 0);
    if (f->second)
        snprintf(buf, sizeof buf, "MINS. %d-%d AGG", (int)f->agg[0], (int)f->agg[1]);
    else
        snprintf(buf, sizeof buf, "MINS.");
    Micro_Text(kPad + kKitX, kPad + kMinuteY + 2, buf, dot8, &d);
}

/* The clock at the setting's corner, laid out the same in each of them. */
static void full_draw(const FullClock *f, int32_t mode)
{
    int32_t left, right, sw, sh;
    ModApi_ScreenSize(&sw, &sh);
    ModApi_HudBox(&left, &right);
    if (right <= left || right > sw) {
        left = 0;
        right = sw;
    }
    int32_t w = kGoalsX + kFieldW + (f->shootout && !f->noPens ? kFieldStep : 0) +
                (f->goals[0] > 9 || f->goals[1] > 9 ? 2 : 0);
    if (f->second) {
        char agg[48];
        snprintf(agg, sizeof agg, "MINS. %d-%d AGG", (int)f->agg[0], (int)f->agg[1]);
        const int32_t aw = kKitX + Micro_Width(agg) + 1;
        if (aw > w)
            w = aw;
    }
    const int32_t x = mode == TOP_RIGHT || mode == BOTTOM_RIGHT ? right - kFullMarginX - w : left + kFullMarginX;
    const int32_t y = mode == BOTTOM_LEFT || mode == BOTTOM_RIGHT ? sh - kFullMarginY - kFullH : kFullMarginY;
    HudBox_Draw(&s_box, x - kPad, y - kPad, w + 2 * kPad, kFullH + 2 * kPad,
                f->shootout ? HUDBOX_HALF : HUDBOX_CLEAR, 0, 0, 0, full_contents, (void *)f);
}

/* A side's name on the clock: online the player's, where the setting asks for them (and they are
 * known), else its team's. */
static void full_names(FullClock *f, const char *const players[2])
{
    extern TeamGame _topTeamInGame, _bottomTeamInGame;
    const int32_t named = strcmp(ModApi_Setting(SLUG, "names", "players"), "teams") != 0 && players[0][0] && players[1][0];
    for (int32_t i = 0; i < 2; i++) {
        char team[20];
        snprintf(team, sizeof team, "%.17s", (const char *)(i ? _bottomTeamInGame.teamName : _topTeamInGame.teamName));
        Micro_Fit(f->name[i], (int32_t)sizeof f->name[i], named ? players[i] : team, kNameW);
    }
}

extern const char *HudPlayers_Name(int32_t side);        /* "" offline (src/mod_display2020.c) */

static void full_match(int32_t mode)
{
    extern uint16_t _team1PenaltyGoals, _team2PenaltyGoals;
    const char *const players[2] = { HudPlayers_Name(0), HudPlayers_Name(1) };
    ModMatchPhase ph;
    ModShootout so;
    full_names(&s_full, players);
    ModApi_LegScore(s_full.goals);
    s_full.second = ModApi_Aggregate(s_full.agg);
    s_full.minute = ModApi_MatchMinute();
    s_full.shootout = ModApi_MatchPhase(&ph) && ph.shootout;
    /* (PRACTICE's shoot-out has its own board for the penalties) */
    s_full.noPens = s_full.shootout && ModApi_Shootout(&so) && !ModApi_OnlineShootout();
    s_full.pens[0] = (int16_t)_team1PenaltyGoals;
    s_full.pens[1] = (int16_t)_team2PenaltyGoals;
    full_draw(&s_full, mode);
}

/* The compact board: s_goals, s_minute and -- `second` -- s_agg, at the corner. */
static void compact_draw(int32_t mode, int32_t second, int32_t shootout)
{
    int32_t sw, sh;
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
    s_extra = 0;
    s_shift = 0;
    if (second) {
        char agg[24];
        snprintf(agg, sizeof agg, "%d-%d AGG", (int)s_agg[0], (int)s_agg[1]);
        s_extra = ModApi_TextWidth(agg, 1) + 4;
        if (mode == TOP_RIGHT || mode == BOTTOM_RIGHT)
            s_shift = s_extra;
    }
    HudBox_Draw(&s_box, ox - 2 - s_shift, oy, kBoxW + s_extra, kBoxH,
                shootout ? HUDBOX_SOLID : HUDBOX_SHADE, 16, 16, 24, board_contents, NULL);
}

static int32_t s_replay;                /* the box is a replay's (Scoreboard_Replay) */

static void board_drawn(void)
{
    ModResultBanner banner;
    s_replay = 0;
    if (!ModApi_InMatch() || ModApi_InReplay() || ModApi_HudHidden(MODHUD_SCOREBOARD)) {
        HudBox_Off(&s_box);             /* (MODHUD_SCOREBOARD: TEAM TRAINING has none, as SWOS 2020's) */
        return;
    }
    const int32_t mode = corner();
    if ((mode == BOTTOM_LEFT || mode == BOTTOM_RIGHT) && ModApi_ResultBanner(&banner)) {
        HudBox_Off(&s_box);
        return;
    }
    if (clock_kind() == CLOCK_FULL) {
        full_match(mode);
    } else {
        ModShootout so;
        ModApi_LegScore(s_goals);       /* (this match's: a second leg starts at 0-0) */
        s_minute = ModApi_MatchMinute();
        compact_draw(mode, ModApi_Aggregate(s_agg), ModApi_Shootout(&so) && !so.over);
    }
    s_testDrawn++;
}

/* A whole-match replay's frame (highlight.c): its goals -- a second leg's with the first leg's
 * `first` in them -- and minute. 0 with the mod off: the game's own is drawn. The bottom corners are
 * the replay's own box's: at the top there. */
int32_t Scoreboard_Replay(const int16_t goals[2], const int16_t first[2], int32_t minute)
{
    extern const char *ReplayV2_PlayerName(int32_t player);
    extern int32_t Mods_IsOn(const char *slug);
    int32_t mode = corner();
    s_replay = Mods_IsOn(SLUG) && minute >= 0;
    if (!s_replay)
        return 0;
    mode = mode == BOTTOM_LEFT ? TOP_LEFT : mode == BOTTOM_RIGHT ? TOP_RIGHT : mode;
    const int32_t second = first[0] || first[1];
    for (int32_t i = 0; i < 2; i++) {
        s_agg[i] = s_full.agg[i] = goals[i];
        s_goals[i] = s_full.goals[i] = (int16_t)(goals[i] > first[i] ? goals[i] - first[i] : 0);
    }
    s_minute = s_full.minute = minute;
    if (clock_kind() == CLOCK_FULL) {
        const char *const players[2] = { ReplayV2_PlayerName(1), ReplayV2_PlayerName(2) };
        full_names(&s_full, players);
        s_full.second = second;
        s_full.shootout = 0;            /* (a recording does not say) */
        full_draw(&s_full, mode);
    } else {
        compact_draw(mode, second, 0);
    }
    return 1;
}

static void board_kept(void) { HudBox_Kept(&s_box); }

static void board_present(void)
{
    if (s_replay ? ModApi_InReplay() : ModApi_InMatch() && !ModApi_InReplay())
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
    .slug = SLUG,
    .init = board_init,
    .spriteDraw = board_sprite,
    .matchFrame = board_frame,
    .matchDrawn = board_drawn,
    .frameKept  = board_kept,
    .frameUnder = board_present,
};
#endif
