/*
 * mod_matchday.c -- the matchday mod (bin/mods/matchday): the ground's atmosphere. SDL builds;
 * cosmetic (the picture only: its dice are its own, nothing here is match state), so online too.
 *
 * - PAPER: as the match kicks off, paper streamers flutter down from the stands onto the track.
 * - FLARES: flares burn in the stands -- a red glow that flickers, its smoke drifting -- at
 *   kick-off and after each goal (on the light layer, src/light_layer.c).
 * - FLASHES: the crowd's flashes after a goal, in the stands and nowhere else.
 * - CONFETTI: at the final whistle of a match with a winner, confetti over everything.
 * - BREATH: on a frozen pitch every man's breath shows, a little puff now and then.
 * - BALL BOYS: round the pitch, each with a ball; they bring it to a throw-in, a corner or a goal kick
 *   and fetch the one that went out (src/matchday_ballboys.c).
 * `style` pixel: the flares and their smoke in flat, dithered tones; smooth: soft.
 * Each is a setting (on / off). Drawn once a frame's sprites are (spritesEnd), moved once a frame
 * the match moved on; nothing in a re-simulated frame twice (the events' frames, as the rumble mod).
 *
 * Under the 3D view the same goes to it as dots and figures (include/view3d.h): draw_3d.
 *
 * SWOS_MATCHDAY_TEST=1 (with SWOS_MOD_MATCH_TEST=1): after a minute (or at the end), PASS when paper,
 * flares and (after a goal) flashes were drawn and the ball boys brought and fetched a ball; SWOS_SCREENSHOT_DIR: pictures of them.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"
#include "display.h"
#include "importancia.h"
#include "matchday_ballboys.h"
#include "view3d.h"

#include <math.h>
#define MOD_FASTMATH_NAMES       /* (fminf & co inline: the per-pixel loops; include/mod_fastmath.h) */
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "matchday"
#define MAX_P 2600
#define SPR_GOAL_TOP 1091
#define SPR_GOAL_BOTTOM 1092

extern volatile uintptr_t _frontbufferBasePtr;
extern int _screen_width, _screen_height;
extern Sprite _ballSprite;
extern TeamGeneralInfo _topTeamData, _bottomTeamData;
extern void Platform_RequestScreenshot(void);

enum { K_PAPER, K_CONFETTI, K_SMOKE, K_BREATH };
/* A bit: world x, y (confetti: the screen's), its height z, how it moves, its life. */
typedef struct { float x, y, z, vx, vy, vz, phase; int16_t life, age; uint8_t kind, colour; const Sprite *man; } Bit;
/* A flare: where it burns (world), its colour, and -- one thrown onto the pitch -- its flight. */
typedef struct { float x, y, z, vx, vy, vz; int16_t life; uint8_t colour, flying; } Flare;   /* colour: its team, 0 / 1, and 2 for the shirt's second colour */
#define FLARES 20
/* each team's flares and smoke in its kit's colour (made at the first frames: build_colours); a
 * white kit's flares burn a warm white. A shirt of two colours: half of them in each */
static float kFlareRgb[4][3] = { { 1.0f, 0.22f, 0.06f }, { 0.30f, 0.45f, 1.0f }, { 1.0f, 0.22f, 0.06f }, { 0.30f, 0.45f, 1.0f } };

static Bit s_p[MAX_P];
static int32_t s_n;
static Flare s_flare[FLARES];
static int32_t s_flashUntil, s_goalEnd;       /* (the last goal's end: 1 top, 2 bottom) */
static uint32_t s_rng = 0x9E3779B9u, s_lastFrame, s_newest;
static int32_t s_on[6] = { 1, 1, 1, 1, 1, 1 };  /* paper, flares, flashes, confetti, breath, ballboy */
static uint8_t s_paperCol[4], s_confCol[6], s_breathCol;
static int32_t s_pixel = 1;             /* `style`: the flares and their smoke in flat tones */
static int32_t s_coloured, s_frozen, s_test, s_confettiFrom = -1;
static struct { int32_t paper, flares, flashes, confetti, breaths, shots; uint32_t shotAt; } s_t;

static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFFFF) / 16777216.0f;
}

static Bit *add(uint8_t kind)
{
    if (s_n >= MAX_P)
        return NULL;
    Bit *b = &s_p[s_n++];
    memset(b, 0, sizeof *b);
    b->kind = kind;
    return b;
}

/* A point in the stands round the pitch (world): `ring` how far beyond the lines. */
static void stand_point(float *x, float *y, float ring)
{
    const float r = rnd();
    if (r < 0.35f) {                    /* behind the top goal line */
        *x = 70.0f + rnd() * 532.0f;
        *y = 129.0f - 12.0f - rnd() * ring;
    } else if (r < 0.70f) {             /* behind the bottom one */
        *x = 70.0f + rnd() * 532.0f;
        *y = 769.0f + 12.0f + rnd() * ring;
    } else {                            /* the sides */
        *x = rnd() < 0.5f ? 81.0f - 12.0f - rnd() * ring : 590.0f + 12.0f + rnd() * ring;
        *y = 129.0f + rnd() * 640.0f;
    }
}

static void paper(int32_t n)
{
    for (int32_t i = 0; i < n; i++) {
        Bit *b = add(K_PAPER);
        if (!b)
            return;
        stand_point(&b->x, &b->y, 40.0f);
        b->z = 18.0f + rnd() * 20.0f;
        b->vx = (rnd() - 0.5f) * 0.5f;
        b->vy = (rnd() - 0.5f) * 0.3f;
        b->vz = -(0.15f + rnd() * 0.2f);
        b->phase = rnd() * 6.28f;
        b->life = (int16_t)(3200 + rnd() * 2600);   /* (lies a minute or two, then blows away) */
        b->colour = s_paperCol[(int32_t)(rnd() * 4)];
        if (s_test)
            s_t.paper++;
    }
}

/* Each team's supporters stand in one place all match (tester, round 2: not anywhere) -- left of the
 * goal in the top stand, right of it in the bottom one, whichever end the game has coloured as theirs
 * (supporters_top) -- and their
 * flares burn there, in their kit's colour; a goal lights the scorers' end. Team -1: both, n each. */
/* The stands are the same on every pitch but the training ground, which has none: the people at y
 * 16..64 and from 816 down, with a stairway up them at x 192..208 and another at 464..480 (the
 * walkway between the top stand's tiers: y 31..39). A flare burns in somebody's hand: never there. */
static int32_t on_stairs(float x)
{
    const float clear = 7.0f;
    return (x > 192.0f - clear && x < 208.0f + clear) || (x > 464.0f - clear && x < 480.0f + clear);
}

/* Somebody in the stand behind one goal (1 the top one, 2 the bottom), a little in from its edges: a
 * flash there lights nothing but people. There are none along the sides, nor on the walkway. */
static void fan_point(int32_t end, float *x, float *y)
{
    do {
        *x = end == 2 ? 32.0f + rnd() * 608.0f : 10.0f + rnd() * 652.0f;    /* (grass in its corners) */
    } while (on_stairs(*x));
    if (end == 2)
        *y = 825.0f + rnd() * 44.0f;
    else
        *y = rnd() < 0.3f ? 20.0f + rnd() * 4.0f : 47.0f + rnd() * 9.0f;
}

/* the training ground, a mod's bare pitch (the moon's): nobody there */
static int32_t no_crowd(void)
{
    extern uint16_t _pitchNumberAndType;
    extern int32_t ModHooks_PitchBare(void);
    return (_pitchNumberAndType >> 8) == 5 || ModHooks_PitchBare();
}

/* Is that team's crowd the top stand's? The game's fans there wear the second team's colours, or the
 * first's when it has swapped them (pitch.c, by the first team's name); no end changes at half time. */
static int32_t supporters_top(int32_t team)
{
    extern uint16_t _fansSidesSwapped;
    return (team == 1) != (_fansSidesSwapped != 0);
}

static void supporters_point(int32_t team, float *x, float *y)
{
    const int32_t top = supporters_top(team);
    do {                                /* (in a match that matters, all along the stand) */
        *x = match_level() == IMPORTANCIA_BIG ? 100.0f + rnd() * 472.0f : (top ? 120.0f : 402.0f) + rnd() * 150.0f;
    } while (on_stairs(*x));
    *y = top ? 44.0f + rnd() * 16.0f : 824.0f + rnd() * 18.0f;
}

/* (the Supporters mod: the flares at the start are lit when it calls for them) */
extern int32_t Hinchada_LightsFlares(void) __attribute__((weak));

static void light_flares(int32_t n, int32_t frames, int32_t team)
{
    if (no_crowd())
        return;
    if (team < 0) {
        light_flares(n, frames, 0);
        light_flares(n, frames, 1);
        return;
    }
    for (int32_t i = 0; i < FLARES && n > 0; i++) {
        if (s_flare[i].life > 0)
            continue;
        memset(&s_flare[i], 0, sizeof s_flare[i]);
        supporters_point(team, &s_flare[i].x, &s_flare[i].y);
        s_flare[i].colour = (uint8_t)(team + (n & 1) * 2);
        s_flare[i].life = (int16_t)(frames + rnd() * frames * 0.5f);
        n--;
        /* now and then one is thrown onto the track, still burning */
        if (rnd() < 0.12f) {
            const float tx = s_flare[i].x, ty = supporters_top(team) ? 104.0f + rnd() * 10.0f : 794.0f - rnd() * 10.0f;
            const float T = 55.0f;
            s_flare[i].flying = 1;
            s_flare[i].z = 12.0f;
            s_flare[i].vx = (tx - s_flare[i].x) / T;
            s_flare[i].vy = (ty - s_flare[i].y) / T;
            s_flare[i].vz = 0.5f * 0.06f * T - 12.0f / T;      /* (lands at T under gravity 0.06) */
        }
        if (s_test)
            s_t.flares++;
    }
}

static void confetti(int32_t n)
{
    for (int32_t i = 0; i < n; i++) {
        Bit *b = add(K_CONFETTI);
        if (!b)
            return;
        b->x = rnd() * (float)_screen_width;
        b->y = -rnd() * 60.0f;
        b->vx = (rnd() - 0.5f) * 0.6f;
        b->vy = 0.5f + rnd() * 0.7f;
        b->phase = rnd() * 6.28f;
        b->life = (int16_t)(420 + rnd() * 200);
        b->colour = s_confCol[(int32_t)(rnd() * 6)];
        if (s_test)
            s_t.confetti++;
    }
}

/* The first of these palette entries that is light enough for a flare, as its light; that entry, -1 none. */
static int32_t flare_colour(const int32_t *pick, int32_t n, float rgb[3])
{
    for (int32_t k = 0; k < n; k++) {
        uint8_t r, g, b;
        if (pick[k] < 0 || pick[k] > 255)
            continue;
        ModApi_PaletteColour((uint8_t)pick[k], &r, &g, &b);
        if (r + g + b < 120)
            continue;
        const float m = (float)(r > g ? (r > b ? r : b) : (g > b ? g : b));
        rgb[0] = (float)r / m;
        rgb[1] = (float)g / m;
        rgb[2] = (float)b / m;
        if (rgb[0] > 0.85f && rgb[1] > 0.85f && rgb[2] > 0.85f) {
            rgb[1] = 0.88f;                         /* (white: a warm white) */
            rgb[2] = 0.70f;
        }
        return pick[k];
    }
    return -1;
}

static void build_colours(void)
{
    static const uint8_t paper[4][3] = { { 250, 250, 250 }, { 200, 220, 255 }, { 255, 250, 200 }, { 235, 235, 235 } };
    static const uint8_t conf[6][3] = { { 240, 40, 40 }, { 250, 220, 40 }, { 40, 120, 240 }, { 40, 200, 80 },
                                        { 250, 250, 250 }, { 240, 120, 200 } };
    s_breathCol = ModApi_NearestColour(220, 226, 232);
    for (int32_t i = 0; i < 4; i++)
        s_paperCol[i] = ModApi_NearestColour(paper[i][0], paper[i][1], paper[i][2]);
    for (int32_t i = 0; i < 6; i++)
        s_confCol[i] = ModApi_NearestColour(conf[i][0], conf[i][1], conf[i][2]);
    /* each team's flares in its shirt's colour (its stripes' or shorts' when the shirt is near
     * black: a flare is light); white burns a warm white */
    for (int32_t t = 0; t < 2; t++) {
        int32_t type = 0, shirt = -1, stripes = -1, shorts = -1;
        if (!ModApi_MatchKit(t, &type, &shirt, &stripes, &shorts))
            continue;
        extern int32_t Hinchada_Kit(int32_t side, int32_t *type, int32_t *shirt, int32_t *stripes, int32_t *shorts) __attribute__((weak));
        if (Hinchada_Kit)                           /* (their first kit, whatever they play in) */
            Hinchada_Kit(t, &type, &shirt, &stripes, &shorts);
        const int32_t pick[3] = { shirt, type ? stripes : shorts, shorts };
        const int32_t first = flare_colour(pick, 3, kFlareRgb[t]), other = first == stripes ? shirt : stripes;
        memcpy(kFlareRgb[t + 2], kFlareRgb[t], sizeof kFlareRgb[t]);
        if (type)                                   /* (one near black gives no light: all in the first) */
            flare_colour(&other, 1, kFlareRgb[t + 2]);
    }
}

static int32_t md_sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    (void)y;
    return BallBoys_Sprite(spr, gfx, x);
}

static void md_outside(const Sprite *spr, const SpriteGraphics *gfx, int16_t x, int16_t y)
{
    (void)gfx; (void)x; (void)y;
    BallBoys_Outside(spr);
}

/* ---- each frame ---- */
static void move(void)
{
    const uint32_t f = ModApi_MatchFrames();
    int32_t w = 0;
    for (int32_t i = 0; i < s_n; i++) {
        Bit *b = &s_p[i];
        b->age++;
        switch (b->kind) {
        case K_PAPER:                   /* flutters down, drifting; lies on the track, then the wind takes it */
            if (b->z > 0.0f) {
                b->x += b->vx + sinf(b->phase + (float)b->age * 0.15f) * 0.35f;
                b->y += b->vy;
                b->z += b->vz;
                if (b->z < 0.0f)
                    b->z = 0.0f;
            } else {
                /* down: flat and still (vy 0: no flutter, no flip -- it looked like popcorn, tester
                 * round 2) until a gust, late in its life, skids it along the track */
                b->vy = 0.0f;
                const float gust = sinf((float)b->age * 0.013f + b->phase) * 0.5f + 0.5f;
                if (b->life - b->age < 900 && gust > 0.62f) {
                    b->x += 0.30f + gust * 0.45f;
                    b->y += sinf((float)b->age * 0.07f + b->phase) * 0.10f;
                    b->vy = 1.0f;       /* (moving this frame: it may turn) */
                    if (rnd() < 0.004f)
                        b->vz = 0.25f;
                }
                if (b->vz > 0.0f || b->z > 0.0f) {
                    b->z += b->vz;
                    b->vz -= 0.03f;
                    if (b->z < 0.0f) {
                        b->z = 0.0f;
                        b->vz = 0.0f;
                    }
                }
            }
            break;
        case K_CONFETTI:                /* the screen's: falls through it */
            b->x += b->vx + sinf(b->phase + (float)b->age * 0.2f) * 0.6f;
            b->y += b->vy;
            break;
        case K_BREATH:                  /* goes with the man as he runs, drifting off his face */
            if (b->man) {
                b->x = (float)b->man->x.raw / 65536.0f + b->phase + b->vx * (float)b->age;
                b->y = (float)b->man->y.raw / 65536.0f;
                b->z += b->vz;
                break;
            }
            /* fall through */
        case K_SMOKE:                   /* rises (up the screen), spreads, thins */
            b->x += b->vx;
            b->y += b->vy;
            b->z += b->vz;
            break;
        }
        if (b->age < b->life)
            s_p[w++] = *b;
    }
    s_n = w;
    for (int32_t i = 0; i < FLARES; i++)
        if (s_flare[i].life > 0) {
            Flare *fl = &s_flare[i];
            fl->life--;
            if (fl->flying) {                           /* in the air: an arc onto the grass */
                fl->x += fl->vx;
                fl->y += fl->vy;
                fl->z += fl->vz;
                fl->vz -= 0.06f;
                if (fl->z <= 0.0f) {
                    fl->z = 0.0f;
                    fl->flying = 0;
                    fl->life = (int16_t)(fl->life < 500 ? fl->life : 500);
                }
            }
            if (fl->life % 3 == 0) {                    /* its smoke: thick, in its colour */
                Bit *b = add(K_SMOKE);
                if (b) {
                    b->x = fl->x + (rnd() - 0.5f) * 4.0f;
                    b->y = fl->y;
                    b->z = fl->z;
                    b->vx = 0.18f + rnd() * 0.25f;      /* (the wind) */
                    b->vy = -0.08f - rnd() * 0.12f;
                    b->vz = 0.16f;
                    b->colour = fl->colour;
                    b->life = (int16_t)(120 + rnd() * 90);
                }
            }
        }
    /* paper for the first seconds, flares at kick-off */
    const int32_t level = match_level();
    if (s_on[0] && f < (level == IMPORTANCIA_BIG ? 600 : level == IMPORTANCIA_ROUTINE ? 120 : 400) && f % 3 == 0)
        paper(level == IMPORTANCIA_BIG ? 5 : level == IMPORTANCIA_ROUTINE ? 1 : 3);
    if (s_on[1] && f == 20 && !(Hinchada_LightsFlares && Hinchada_LightsFlares()))
        light_flares(level == IMPORTANCIA_BIG ? 9 : level == IMPORTANCIA_COMMON ? 2 : level == IMPORTANCIA_ROUTINE ? 0 : 4, 1500, -1);
    if (s_on[1] && f > 600 && f % 1500 == 0 && rnd() < (level == IMPORTANCIA_BIG ? 0.9f : level == IMPORTANCIA_COMMON ? 0.3f : level == IMPORTANCIA_ROUTINE ? 0.0f : 0.5f))   /* (and now and then in the match) */
        light_flares((level == IMPORTANCIA_BIG ? 3 : 1) + (int32_t)(rnd() * 2.0f), 700, rnd() < 0.5f ? 0 : 1);
    /* breath: on a frozen pitch, each man now and then */
    if (s_on[4] && s_frozen && f % 2 == 0) {
        TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
        const int32_t t = rnd() < 0.5f ? 0 : 1, i = (int32_t)(rnd() * 11.0f) % 11;
        Sprite **spr = (Sprite **)teams[t]->spritesTable;
        if (spr && spr[i] && rnd() < 0.7f) {
            Bit *b = add(K_BREATH);
            if (b) {
                const float dir = spr[i]->direction >= 2 && spr[i]->direction <= 4 ? 1.0f :
                                  spr[i]->direction >= 6 ? -1.0f : 0.0f;
                b->x = (float)spr[i]->x.raw / 65536.0f + dir * 3.0f;
                b->y = (float)spr[i]->y.raw / 65536.0f;
                b->z = 13.0f;
                b->vx = dir * 0.12f + (rnd() - 0.5f) * 0.1f;
                b->phase = dir * 3.0f;
                b->man = spr[i];
                b->vy = 0.0f;
                b->vz = 0.10f;
                b->life = 26;
                if (s_test)
                    s_t.breaths++;
            }
        }
    }
    extern int32_t Fulltime_Beaten(void) __attribute__((weak));
    if (s_confettiFrom >= 0 && (int32_t)f - s_confettiFrom < (Importancia_IsFinal && Importancia_IsFinal() ? 600 : 250) && level != IMPORTANCIA_ROUTINE && f % 2 == 0 && !(Fulltime_Beaten && Fulltime_Beaten()))
        confetti(10);
}

/* The smoke's big puffs. A flare keeps ~55 puffs up, most of them wide and nearly clear, one over
 * another: drawn one by one they were half of the mods' time with a stand in the picture (the
 * supporters' flares: worst at the top, after a goal). They are smooth, so they are gathered on a
 * grid of one cell in 4x4 pixels -- the light they let through multiplied, their colour's light
 * added, as the light layer does -- and laid over the picture once. The grid stays put on the
 * pitch, not on the screen, so it does not swim as the camera moves. */
#define CELL 4
#define SMOKE_W 256
#define SMOKE_H 160
#define BIG_PUFF 14.0f          /* (smaller ones are few pixels, and too small for the grid) */
static float s_smoke[SMOKE_H][SMOKE_W][6];              /* shade r g b, glow r g b */
static int16_t s_smokeL[SMOKE_H], s_smokeR[SMOKE_H];    /* each row's cells in use, L > R none */
static int32_t s_smokeW, s_smokeH, s_smokeX, s_smokeY;  /* cells in use; the first cell's pixel */

static int32_t smoke_begin(int32_t lw, int32_t lh)
{
    float ox, oy;
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    s_smokeX = -CELL + ((fm_floori(ox) % CELL) + CELL) % CELL - CELL / 2;
    s_smokeY = -CELL + ((fm_floori(oy) % CELL) + CELL) % CELL - CELL / 2;
    s_smokeW = (lw - s_smokeX) / CELL + 2;
    s_smokeH = (lh - s_smokeY) / CELL + 2;
    if (s_smokeW > SMOKE_W || s_smokeH > SMOKE_H)
        return 0;
    for (int32_t y = 0; y < s_smokeH; y++) {
        s_smokeL[y] = SMOKE_W;
        s_smokeR[y] = -1;
    }
    return 1;
}

/* one puff: ModApi_LightShadeEllipse + ModApi_LightGlowEllipse's weights (soft 1), on the grid */
static void smoke_puff(float px, float py, float rx, float ry, const float *shade, const float *glow)
{
    const float cx = (px - (float)s_smokeX) / CELL, cy = (py - (float)s_smokeY) / CELL;     /* (cells; a cell's */
    const float ix = CELL / rx, iy = CELL / ry;                                             /* value: its centre) */
    int32_t x0 = fm_floori(cx - 1.0f / ix), x1 = fm_floori(cx + 1.0f / ix) + 1;
    int32_t y0 = fm_floori(cy - 1.0f / iy), y1 = fm_floori(cy + 1.0f / iy) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > s_smokeW - 1) x1 = s_smokeW - 1;
    if (y1 > s_smokeH - 1) y1 = s_smokeH - 1;
    if (x0 > x1)
        return;
    for (int32_t y = y0; y <= y1; y++) {
        if (s_smokeL[y] > s_smokeR[y]) {        /* the row's first puff */
            s_smokeL[y] = (int16_t)x0;
            s_smokeR[y] = (int16_t)(x0 - 1);
        }
        while (s_smokeL[y] > x0) {
            float *c = s_smoke[y][--s_smokeL[y]];
            c[0] = c[1] = c[2] = 1.0f;
            c[3] = c[4] = c[5] = 0.0f;
        }
        while (s_smokeR[y] < x1) {
            float *c = s_smoke[y][++s_smokeR[y]];
            c[0] = c[1] = c[2] = 1.0f;
            c[3] = c[4] = c[5] = 0.0f;
        }
        const float v = ((float)y + 0.5f - cy) * iy;
        for (int32_t x = x0; x <= x1; x++) {
            const float u = ((float)x + 0.5f - cx) * ix, d2 = u * u + v * v;
            if (d2 >= 1.0f)
                continue;
            float w = 1.0f - __builtin_sqrtf(d2);
            w = w * w * (3.0f - 2.0f * w);
            float *c = s_smoke[y][x];
            for (int32_t k = 0; k < 3; k++) {
                c[k] *= 1.0f - w * (1.0f - shade[k]);
                c[k + 3] += w * glow[k];
            }
        }
    }
}

/* The grid in flat tones (`style` pixel): how thick the smoke is in four steps, from a tint to a
 * body of colour, one dithered into the next on the ground's own pixels. */
static void smoke_tones(int32_t lw, int32_t lh)
{
    static const float kShade[5] = { 1.0f, 0.84f, 0.66f, 0.50f, 0.40f }, kGlow[5] = { 0.0f, 0.10f, 0.24f, 0.40f, 0.56f };
    static const float kDither[2][2] = { { 0.32f, 0.68f }, { 0.80f, 0.50f } };
    static const float kNone[6] = { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
    for (int32_t j = 0; j + 1 < s_smokeH; j++) {
        const int32_t in0 = s_smokeL[j] <= s_smokeR[j], in1 = s_smokeL[j + 1] <= s_smokeR[j + 1];
        if (!in0 && !in1)
            continue;
        const int32_t l = !in1 || (in0 && s_smokeL[j] < s_smokeL[j + 1]) ? s_smokeL[j] : s_smokeL[j + 1];
        const int32_t r = !in1 || (in0 && s_smokeR[j] > s_smokeR[j + 1]) ? s_smokeR[j] : s_smokeR[j + 1];
        for (int32_t i = l - 1; i <= r; i++) {
            const float *q[4];
            for (int32_t k = 0; k < 4; k++) {
                const int32_t cy = j + (k >> 1), cx = i + (k & 1);
                q[k] = cx >= s_smokeL[cy] && cx <= s_smokeR[cy] ? s_smoke[cy][cx] : kNone;
            }
            float most = 0.0f;
            for (int32_t k = 0; k < 4; k++)
                most = fmaxf(most, fmaxf(q[k][3], fmaxf(q[k][4], q[k][5])));
            if (most < 0.05f)
                continue;
            const int32_t px = s_smokeX + i * CELL + CELL / 2, py = s_smokeY + j * CELL + CELL / 2;
            for (int32_t y = 0; y < CELL; y++) {
                const float fy = ((float)y + 0.5f) / CELL;
                for (int32_t x = 0; x < CELL; x++) {
                    if (px + x < 0 || py + y < 0 || px + x >= lw || py + y >= lh)
                        continue;
                    const float fx = ((float)x + 0.5f) / CELL;
                    float c[3];
                    for (int32_t k = 0; k < 3; k++) {
                        const float a = q[0][k + 3] + (q[1][k + 3] - q[0][k + 3]) * fx;
                        const float b = q[2][k + 3] + (q[3][k + 3] - q[2][k + 3]) * fx;
                        c[k] = a + (b - a) * fy;
                    }
                    const float v = fmaxf(c[0], fmaxf(c[1], c[2]));
                    int32_t lev = (int32_t)(3.2f * v / (v + 0.35f) * 1.25f + kDither[y & 1][x & 1]);
                    if (lev <= 0)
                        continue;
                    if (lev > 4)
                        lev = 4;
                    const float s = kShade[lev], g = kGlow[lev] / v;
                    ModApi_LightShadePixel(px + x, py + y, s, s, s);
                    ModApi_LightGlowPixel(px + x, py + y, c[0] * g, c[1] * g, c[2] * g);
                }
            }
        }
    }
}

/* A flare in flat tones: its light on the people round it in two dithered rings, the flame a
 * few pixels -- white, its colour round them -- of a shape that changes, sparks off it. */
static void flare_tones(float px, float py, const float *c, float big, uint32_t f, int32_t i)
{
    static const char *const kFlame[3][7] = {
        { "..o..", ".owo.", "owwwo", "owwwo", ".owo.", "..o..", "....." },
        { ".....", "..o..", ".owo.", "owwwo", ".www.", "..o..", "....." },
        { "...o.", ".oo..", ".owwo", "owwwo", ".www.", "..o..", "....." },
    };
    const int32_t x0 = (int32_t)floorf(px), y0 = (int32_t)floorf(py) - 3;
    const uint32_t step = f / 4u + (uint32_t)i * 7u;    /* (as a sprite's frames: not every frame) */
    const int32_t frame = (int32_t)((step * 2654435761u >> 16) % 3u);
    const float r1 = (13.0f + (float)(frame & 1)) * big, r2 = 7.0f * big;
    for (int32_t dy = -15; dy <= 15; dy++)
        for (int32_t dx = -15; dx <= 15; dx++) {
            const float d2 = (float)(dx * dx) + (float)(dy * dy) * 1.5f;
            if (d2 >= r1 * r1)
                continue;
            const float g = d2 < r2 * r2 ? 0.34f : ((dx + dy) & 1) ? 0.20f : 0.0f;
            if (g > 0.0f)
                ModApi_LightGlowPixel(x0 + dx, y0 + dy, g * c[0], g * c[1], g * c[2]);
        }
    for (int32_t y = 0; y < 7; y++)
        for (int32_t x = 0; x < 5; x++) {
            const char p = kFlame[frame][y][x];
            if (p == '.')
                continue;
            ModApi_LightShadePixel(x0 - 2 + x, y0 - 3 + y, 0.2f, 0.2f, 0.2f);
            if (p == 'w')
                ModApi_LightGlowPixel(x0 - 2 + x, y0 - 3 + y, 1.0f, 0.97f, 0.86f);
            else
                ModApi_LightGlowPixel(x0 - 2 + x, y0 - 3 + y, 0.25f + 0.7f * c[0], 0.25f + 0.7f * c[1], 0.15f + 0.7f * c[2]);
        }
    for (int32_t k = 0; k < 3; k++) {
        const uint32_t h = (step + (uint32_t)k * 31u) * 2246822519u;
        ModApi_LightGlowPixel(x0 - 5 + (int32_t)((h >> 12) % 11u), y0 - 6 + (int32_t)((h >> 20) % 9u), 0.9f, 0.8f, 0.5f);
    }
}

/* the grid over the picture, smoothed between cells */
static void smoke_end(int32_t lw, int32_t lh)
{
    static const float kNone[6] = { 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f };
    static float mix[SMOKE_W + 2][6], row[SMOKE_W * CELL][3];
    for (int32_t y = 0; y < lh; y++) {
        const int32_t py = y - s_smokeY - CELL / 2;     /* (from the first cell's centre) */
        const int32_t j = py / CELL;
        const float fy = ((float)(py % CELL) + 0.5f) / CELL;
        if (j < 0 || j + 1 >= s_smokeH)
            continue;
        const int32_t in0 = s_smokeL[j] <= s_smokeR[j], in1 = s_smokeL[j + 1] <= s_smokeR[j + 1];
        if (!in0 && !in1)
            continue;
        const int32_t l = !in1 || (in0 && s_smokeL[j] < s_smokeL[j + 1]) ? s_smokeL[j] : s_smokeL[j + 1];
        const int32_t r = !in1 || (in0 && s_smokeR[j] > s_smokeR[j + 1]) ? s_smokeR[j] : s_smokeR[j + 1];
        /* mix[i]: cell l - 1 + i of this row, an empty one at each end */
        const int32_t cells = r - l + 3;
        for (int32_t i = 0; i < cells; i++) {
            const int32_t c = l - 1 + i;
            const float *a = c >= s_smokeL[j] && c <= s_smokeR[j] ? s_smoke[j][c] : kNone;
            const float *b = c >= s_smokeL[j + 1] && c <= s_smokeR[j + 1] ? s_smoke[j + 1][c] : kNone;
            for (int32_t k = 0; k < 6; k++)
                mix[i][k] = a[k] + (b[k] - a[k]) * fy;
        }
        const int32_t from = s_smokeX + (l - 1) * CELL + CELL / 2;      /* mix[0]'s centre */
        int32_t x0 = from < 0 ? 0 : from, x1 = from + (cells - 1) * CELL;
        if (x1 > lw) x1 = lw;
        for (int32_t x = x0; x < x1; x++) {
            const int32_t i = (x - from) / CELL;
            const float fx = ((float)((x - from) % CELL) + 0.5f) / CELL;
            const float *a = mix[i], *b = mix[i + 1];
            for (int32_t k = 0; k < 3; k++)
                row[x - x0][k] = a[k] + (b[k] - a[k]) * fx;
            const float gr = a[3] + (b[3] - a[3]) * fx, gg = a[4] + (b[4] - a[4]) * fx, gb = a[5] + (b[5] - a[5]) * fx;
            if (gr + gg + gb > 0.0f)
                ModApi_LightGlowPixel(x, y, gr, gg, gb);
        }
        ModApi_LightShadeRow(x0, y, x1 - x0, row[0]);
    }
}

static void glow_3d(float x, float y, float z, float w, float h, const float *c, float a, int32_t flags)
{
    uint8_t rgba[4];
    for (int32_t k = 0; k < 3; k++)
        rgba[k] = (uint8_t)(fminf(fmaxf(c[k], 0.0f), 1.0f) * 255.0f);
    rgba[3] = (uint8_t)(fminf(a, 1.0f) * 255.0f);
    View3D_Dot(x, y, z, w, h, rgba, flags);
}

/* All but the confetti, which falls over the screen: flares and flashes where they are on the stand's
 * picture (DOT_PAINTED), the smoke in puffs, paper and breath in the air. */
static void draw_3d(void)
{
    static const float kWhite[3] = { 1.0f, 0.97f, 0.88f }, kFlash[3] = { 0.95f, 0.95f, 1.0f };
    const uint32_t f = ModApi_MatchFrames();
    for (int32_t i = 0; i < s_n; i++) {
        const Bit *b = &s_p[i];
        const float age = (float)b->age / (float)b->life;
        if (b->kind == K_SMOKE) {
            const float r = 6.0f + age * 28.0f, a = 0.30f * (1.0f - age) * (1.0f - age * 0.3f), tint = 0.65f * (1.0f - age);
            const float *c = kFlareRgb[b->colour & 3];
            const float col[3] = { c[0] * tint + 0.75f * (1.0f - tint), c[1] * tint + 0.75f * (1.0f - tint), c[2] * tint + 0.78f * (1.0f - tint) };
            glow_3d(b->x, b->y, b->z + 1.0f, 2.0f * r, 1.6f * r, col, a, DOT_PAINTED | DOT_PUFF | DOT_GLOWS);
        } else if (b->kind == K_BREATH) {
            const float r = 1.2f + age * 2.6f;
            glow_3d(b->x, b->y + 0.5f, b->z, 2.4f * r, 2.0f * r, kFlash, 0.55f * (1.0f - age), DOT_PUFF);
        } else if (b->kind == K_PAPER) {
            uint8_t c[4] = { 0, 0, 0, 255 };
            const int32_t still = b->z <= 0.0f && b->vy == 0.0f;
            const int32_t across = ((int32_t)(b->phase * 10.0f) + (still ? 0 : b->age / 6)) & 1;
            ModApi_PaletteColour(b->colour, &c[0], &c[1], &c[2]);
            View3D_Dot(b->x, b->y, b->z, across ? 2.0f : 1.0f, across ? 1.0f : 2.0f, c, 0);
        }
    }
    for (int32_t i = 0; i < FLARES; i++) {
        const Flare *q = &s_flare[i];
        enum { ON = DOT_PAINTED | DOT_GLOWS };
        if (q->life <= 0)
            continue;
        const uint32_t step = f / 4u + (uint32_t)i * 7u;
        const float big = q->flying ? 0.6f : 1.0f, turn = (float)((step * 2654435761u >> 16) % 3u);
        const float *c = kFlareRgb[q->colour & 3], z = q->z + 4.0f;
        const float rim[3] = { 0.25f + 0.7f * c[0], 0.25f + 0.7f * c[1], 0.15f + 0.7f * c[2] };
        glow_3d(q->x, q->y, z, 32.0f * big + turn, 26.0f * big + turn, c, 0.42f, ON | DOT_PUFF);
        glow_3d(q->x, q->y, z, 15.0f * big, 13.0f * big, c, 0.55f, ON | DOT_PUFF);
        glow_3d(q->x, q->y, z, 5.0f, 3.0f, rim, 1.0f, ON);
        glow_3d(q->x + (turn - 1.0f) * 0.5f, q->y, z + 1.0f, 3.0f, 5.0f, rim, 1.0f, ON);
        glow_3d(q->x, q->y, z, 3.0f, 3.0f, kWhite, 1.0f, ON);
        for (int32_t k = 0; k < 3; k++) {
            const uint32_t h = (step + (uint32_t)k * 31u) * 2246822519u;
            glow_3d(q->x - 5.0f + (float)((h >> 12) % 11u), q->y, z + 4.0f - (float)((h >> 20) % 9u), 1.0f, 1.0f, kWhite, 0.8f, ON);
        }
    }
    if ((int32_t)f < s_flashUntil && s_on[2] && !no_crowd()) {
        const int32_t goal = s_goalEnd ? s_goalEnd : (rnd() < 0.5f ? 1 : 2);
        for (int32_t k = 0; k < 14; k++) {
            float x, y;
            enum { ON = DOT_PAINTED | DOT_GLOWS };
            if (rnd() > (k < 4 ? 0.12f : 0.25f))
                continue;
            const float s = k < 4 ? 1.5f : 1.0f;
            fan_point(rnd() < 0.8f ? goal : 3 - goal, &x, &y);
            glow_3d(x, y, 1.0f, 11.0f * s, 11.0f * s, kFlash, 0.75f, ON | DOT_PUFF);
            glow_3d(x, y, 1.0f, 8.0f * s, 1.0f, kFlash, 0.8f, ON);
            glow_3d(x, y, 1.0f, 1.0f, 6.0f * s, kFlash, 0.8f, ON);
            if (s_test)
                s_t.flashes++;
        }
    }
}

static void draw(void)
{
    const int32_t tilted = ModApi_PitchTilted();
    if (tilted)
        draw_3d();
    int32_t lw = 0, lh = 0;
    const int32_t light = ModApi_LightSize(&lw, &lh);
    const uint32_t f = ModApi_MatchFrames();
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    const int32_t grid = light && smoke_begin(lw, lh);
    for (int32_t i = 0; i < s_n; i++) {
        const Bit *b = &s_p[i];
        float px, py;
        if (tilted && b->kind != K_CONFETTI)
            continue;
        if (b->kind == K_CONFETTI) {
            px = b->x;
            py = b->y;
        } else {
            ModApi_LightFromWorld(b->x, b->y, &px, &py);
            py -= b->z;
        }
        const int32_t sx = (int32_t)floorf(px), sy = (int32_t)floorf(py);
        if (b->kind == K_BREATH) {      /* a little cloud of dots, thinning as it goes */
            const float age = (float)b->age / (float)b->life;
            const float r = 1.2f + age * 2.6f, r2 = r * r;
            const int32_t keep = age < 0.35f ? 2 : age < 0.7f ? 3 : 5;   /* one dot in `keep` */
            for (int32_t yy = -3; yy <= 3; yy++)
                for (int32_t xx = -4; xx <= 4; xx++) {
                    if ((float)(xx * xx) + (float)(yy * yy) * 1.6f > r2)
                        continue;
                    const int32_t X = sx + xx, Y = sy + yy;
                    if (X < 0 || Y < 0 || X >= _screen_width || Y >= _screen_height ||
                        (uint32_t)(X * 7 + Y * 13 + b->age) % (uint32_t)keep)
                        continue;
                    fb[(size_t)Y * FRONTBUFFER_ROW_STRIDE_BYTES + X] = s_breathCol;
                }
            continue;
        }
        if (b->kind == K_SMOKE) {
            if (!light)
                continue;
            const float age = (float)b->age / (float)b->life;     /* 0 .. 1 */
            const float r = 6.0f + age * 28.0f;
            const float a = 0.30f * (1.0f - age) * (1.0f - age * 0.3f);
            const float *c = kFlareRgb[b->colour & 3];
            /* a coloured haze: shade toward its colour, and its colour's light (whiter as it thins) */
            const float tint = 0.65f * (1.0f - age);
            const float cr = c[0] * tint + 0.75f * (1.0f - tint), cg = c[1] * tint + 0.75f * (1.0f - tint),
                        cb = c[2] * tint + 0.78f * (1.0f - tint);
            const float shade[3] = { 1.0f - a * (1.0f - cr) * 0.9f, 1.0f - a * (1.0f - cg) * 0.9f, 1.0f - a * (1.0f - cb) * 0.9f };
            const float glow[3] = { a * cr * 0.7f, a * cg * 0.7f, a * cb * 0.7f };
            if (grid && (s_pixel || r >= BIG_PUFF)) {
                smoke_puff(px, py, r, r * 0.8f, shade, glow);
            } else {
                ModApi_LightShadeEllipse(px, py, r, r * 0.8f, 0.0f, 1.0f, shade[0], shade[1], shade[2]);
                ModApi_LightGlowEllipse(px, py, r, r * 0.8f, 0.0f, 1.0f, glow[0], glow[1], glow[2]);
            }
            continue;
        }
        if (sx < 0 || sy < 0 || sx >= _screen_width || sy >= _screen_height)
            continue;
        uint8_t *p = fb + (size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + sx;
        *p = b->colour;
        /* a streamer is two pixels, turned by its flutter; confetti one or two */
        if (b->kind == K_CONFETTI) {            /* a square of 2, a turning one a line */
            const int32_t turn = ((int32_t)(b->phase * 10.0f) + b->age / 5) % 3;
            if (sx + 1 < _screen_width)
                p[1] = b->colour;
            if (turn && sy + 1 < _screen_height) {
                p[FRONTBUFFER_ROW_STRIDE_BYTES] = b->colour;
                if (sx + 1 < _screen_width)
                    p[FRONTBUFFER_ROW_STRIDE_BYTES + 1] = b->colour;
            }
            continue;
        }
        /* (a streamer turns as it flutters down or skids; lying, it keeps one shape) */
        const int32_t still = b->kind == K_PAPER && b->z <= 0.0f && b->vy == 0.0f;
        const int32_t across = still ? ((int32_t)(b->phase * 10.0f) & 1) : ((int32_t)(b->phase * 10.0f) + b->age / 6) & 1;
        if (b->kind == K_PAPER || across) {
            const int32_t ox = across ? 1 : 0, oy = across ? 0 : 1;
            if (sx + ox < _screen_width && sy + oy < _screen_height)
                p[oy * FRONTBUFFER_ROW_STRIDE_BYTES + ox] = b->colour;
        }
    }
    if (!light || tilted)
        return;
    if (grid && s_pixel)
        smoke_tones(lw, lh);
    else if (grid)
        smoke_end(lw, lh);
    /* the flares: a flickering red-orange glow, a white-hot core */
    for (int32_t i = 0; i < FLARES; i++) {
        if (s_flare[i].life <= 0)
            continue;
        float px, py;
        ModApi_LightFromWorld(s_flare[i].x, s_flare[i].y, &px, &py);
        py -= s_flare[i].z;
        const float *c = kFlareRgb[s_flare[i].colour & 3];
        const float fl = 0.75f + 0.25f * sinf((float)f * 1.7f + (float)i) * sinf((float)f * 0.63f + (float)i * 2.0f);
        const float big = s_flare[i].flying ? 0.6f : 1.0f;
        if (s_pixel) {
            flare_tones(px, py, c, big, f, i);
            continue;
        }
        /* (bigger than 0.3's: tester, round 2) */
        ModApi_LightGlowEllipse(px, py - 3.0f, 38.0f * big, 31.0f * big, 0.0f, 1.0f, 0.40f * c[0] * fl, 0.40f * c[1] * fl,
                                0.40f * c[2] * fl);
        ModApi_LightGlowEllipse(px, py - 3.0f, 14.0f * big, 12.0f * big, 0.0f, 1.0f, 0.60f * c[0] * fl, 0.60f * c[1] * fl,
                                0.60f * c[2] * fl);
        ModApi_LightGlowEllipse(px, py - 3.0f, 3.6f, 3.6f, 0.0f, 0.7f, 1.0f, 0.95f, 0.85f);
    }
    /* the crowd's flashes, mostly at the end of the goal, now and then a big one */
    if ((int32_t)f < s_flashUntil && s_on[2] && !no_crowd()) {
        const int32_t goal = s_goalEnd ? s_goalEnd : (rnd() < 0.5f ? 1 : 2);
        for (int32_t k = 0; k < 14; k++) {
            const int32_t big = k < 4;
            if (rnd() > (big ? 0.12f : 0.25f))
                continue;
            float wx, wy, px, py;
            fan_point(rnd() < 0.8f ? goal : 3 - goal, &wx, &wy);
            ModApi_LightFromWorld(wx, wy, &px, &py);
            const float k1 = big ? 0.6f : 0.4f;
            ModApi_LightGlowEllipse(px, py, 12.0f * k1, 12.0f * k1, 0.0f, 1.0f, 0.70f, 0.70f, 0.78f);
            ModApi_LightGlowEllipse(px, py, 8.0f * k1, 1.0f, 0.0f, 0.6f, 0.9f, 0.9f, 1.0f);     /* (its star) */
            ModApi_LightGlowEllipse(px, py, 1.0f, 6.0f * k1, 0.0f, 0.6f, 0.9f, 0.9f, 1.0f);
            ModApi_LightGlowEllipse(px, py, 2.0f * k1 + 0.6f, 2.0f * k1 + 0.6f, 0.0f, 0.5f, 1.0f, 1.0f, 1.0f);
            if (s_test)
                s_t.flashes++;
        }
    }
}

static void md_begin(void)
{
    BallBoys_Begin();
}

static void md_end(void)
{
    BallBoys_End();
    if (!ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    if (!s_coloured && f > 2) {
        build_colours();
        s_coloured = 1;
    }
    if (f != s_lastFrame) {
        s_lastFrame = f;
        move();
        if (s_test && s_t.shotAt && f >= s_t.shotAt) {
            s_t.shotAt = 0;
            if (s_t.shots++ < 8)
                Platform_RequestScreenshot();
        }
    }
    draw();
}

static int32_t s_shootout;              /* it went to penalties (a final: confetti for them too) */
static int32_t score_differs(void)
{
    int16_t g[2];
    ModApi_Score(g);
    return g[0] != g[1] || s_test;
}

static void md_event(const ModMatchEvent *e)
{
    if (ModApi_InReplay() || e->frame < s_newest)
        return;                         /* (a re-simulated frame's: seen before) */
    s_newest = e->frame;
    switch (e->kind) {
    case MODEVENT_GOAL:
    case MODEVENT_OWN_GOAL:
    case MODEVENT_PENALTY_GOAL:
        if (s_on[2])
            s_flashUntil = (int32_t)e->frame + 300;
        if (s_on[1])
            light_flares(match_level() == IMPORTANCIA_BIG ? 9 : match_level() == IMPORTANCIA_COMMON ? 5 : match_level() == IMPORTANCIA_ROUTINE ? 2 : 7, 900,
                         e->team == 1 ? 1 : 0);   /* (the scorers' end lights up) */
        s_goalEnd = (float)_ballSprite.y.raw / 65536.0f < 449.0f ? 1 : 2;
        if (s_test && !s_t.shotAt)
            s_t.shotAt = e->frame + 12;
        break;
    case MODEVENT_SHOOTOUT:
        s_shootout = 1;
        break;
    case MODEVENT_FINAL_WHISTLE:
        if (s_on[3] && (score_differs() || (s_shootout && Importancia_IsFinal && Importancia_IsFinal())))
            s_confettiFrom = (int32_t)e->frame;
        break;
    default:
        break;
    }
}

/* The Supporters mod's: flares for a team's end. Nothing while this mod or its flares are off. */
void Matchday_Flares(int32_t team, int32_t n, int32_t frames)
{
    extern int32_t Mods_IsOn(const char *slug);
    if (Mods_IsOn(SLUG) && s_on[1] && team >= 0 && team < 2)
        light_flares(n, frames, team);
}

static void md_start(void)
{
    static const char *keys[6] = { "paper", "flares", "flashes", "confetti", "breath", "ballboy" };
    for (int32_t i = 0; i < 6; i++)
        s_on[i] = strcmp(ModApi_Setting(SLUG, keys[i], "on"), "off") != 0;
    s_pixel = strcmp(ModApi_Setting(SLUG, "style", "pixel"), "smooth") != 0;
    s_coloured = 0;                     /* (the match's palette is not up yet: at the first frame) */
    s_n = 0;
    memset(s_flare, 0, sizeof s_flare);
    s_flashUntil = s_goalEnd = 0;
    s_lastFrame = s_newest = 0;
    s_confettiFrom = -1;
    s_shootout = 0;
    BallBoys_Start(s_on[5]);
    s_frozen = ModApi_PitchType() == 0 || getenv("SWOS_MATCHDAY_COLD") != NULL;
    if (s_test)
        s_t.shotAt = 60;                /* (a picture of the paper) */
}

static void md_frame(void)
{
    if (!s_test)
        return;
    static int32_t frames;
    /* (the test: a goal from 600 once the ball is near a goal -- the camera there -- the whistle at
     * 2400, whatever the match did) */
    static int32_t goalAt;
    const float by = (float)_ballSprite.y.raw / 65536.0f;
    if (!goalAt && frames >= 600 && (by < 230.0f || by > 668.0f || frames >= 1800))
        goalAt = frames;
    if (frames == goalAt || frames == 2400) {
        ModMatchEvent e;
        memset(&e, 0, sizeof e);
        e.kind = frames == goalAt ? MODEVENT_GOAL : MODEVENT_FINAL_WHISTLE;
        e.frame = ModApi_MatchFrames();
        md_event(&e);
        s_t.shotAt = e.frame + (frames == goalAt ? 20 : 120);
    }
    /* (a ball out over the left touchline: a throw-in for the ball boys; again while none came of it) */
    extern uint16_t _gameStatePl;
    int32_t boys, given, fetched;
    BallBoys_Counts(&boys, &given, &fetched);
    if (s_on[5] && !given && frames >= 300 && frames % 150 == 0 && _gameStatePl == ST_GAME_IN_PROGRESS) {
        _topTeamData.playerHasBall = _bottomTeamData.playerHasBall = 0;
        _ballSprite.x.raw = 100 << 16;
        _ballSprite.y.raw = 300 << 16;
        _ballSprite.z.raw = 0;
        _ballSprite.deltaZ.raw = 0;
        _ballSprite.destX = -900;
        _ballSprite.destY = 320;
        _ballSprite.speed = 1500;
    }
    if (++frames == 3000) {
        const int32_t ok = s_t.paper > 100 && s_t.flares > 0 && s_t.flashes > 0 && s_t.confetti > 0 &&
                           (!s_on[5] || (boys > 0 && given > 0 && fetched > 0));
        fprintf(stdout, "MATCHDAY TEST %s: paper %d, flares %d, flashes %d, breaths %d, confetti %d, ball boys drawn %d, balls given %d, fetched %d\n",
                ok ? "PASS" : "FAIL", (int)s_t.paper, (int)s_t.flares, (int)s_t.flashes,
                (int)s_t.breaths, (int)s_t.confetti, (int)boys, (int)given, (int)fetched);
        exit(ok ? 0 : 1);
    }
}

static void md_init(void)
{
    s_test = getenv("SWOS_MATCHDAY_TEST") != NULL;
}

const ModDef ModDef_matchday = {
    .slug = SLUG,
    .init = md_init,
    .playerSetsRaw = BallBoys_SetsRaw,
    .matchStart = md_start,
    .matchFrame = md_frame,
    .matchEvent = md_event,
    .spritesBegin = md_begin,
    .spriteDraw = md_sprite,
    .spriteOutside = md_outside,
    .spritesEnd = md_end,
};
#endif
