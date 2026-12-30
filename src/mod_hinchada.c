/*
 * mod_hinchada.c -- the hinchada mod (bin/mods/hinchada): the supporters behind the goals.
 *
 * Each end belongs to one team all match (pitch.c colours them). At each, in its team's colours:
 *   - PEOPLE sing with their arms up, man by man: the game draws its fans in pairs of tiles, sitting and
 *     arms up, and flips a few whole tiles; here each man in a tile (what differs between the two, taken
 *     apart) has his own turn. Nothing is moved or cut, and nobody on the stairways;
 *   - FLAGS on poles, waved; BANNERS on the rail, with the team's name and a phrase of its country's
 *     (phrases.txt); STREAMERS, long strips down the stand; a TIFO, a cloth over half the stand, let down
 *     from its top row towards the pitch and drawn back; at night, PHONES.
 * When: one of five scripts for each end, a match's own. The match starts in the middle of the pitch, where
 * no stand is to be seen, and then an end comes into the picture for a second or two at a time: its clock
 * starts the first time, and what is there to be watched (the tifo, the streamers, the flares) waits until
 * somebody can. A goal, the half and the score change it. The flares are the matchday mod's.
 *
 * The engine's own flipping of the crowd is match state and goes on under this, untouched: here only the
 * frame is drawn, before its sprites (spritesBegin: the engine draws its fans again after the pitch).
 * Its own random numbers; online too. Not on the training ground, a map or a bare pitch of another mod's.
 *
 * Under the 3D view an end's canvas goes on the picture its stand is cut from (pitchTint), so all of it
 * stands up with the stand, and the phones are dots on it.
 *
 * SWOS_HINCHADA_TEST=1 (with SWOS_MOD_MATCH_TEST=1): the ball kept at one end, then the other, a goal
 * at each; PASS when all of it was drawn at both, the tifo was drawn back and the stairways were left alone.
 * SWOS_HINCHADA_SCRIPT, SWOS_HINCHADA_TEAMS=NAME,country,NAME,country: these; SWOS_SCREENSHOT_DIR: pictures.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mod_hooks.h"
#include "mods.h"
#include "game_types.h"
#include "display.h"
#include "platform_sdl.h"
#include "view3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SLUG "hinchada"
#define TILE 16
#define COLS 42
#define FAN_TILES 22                                /* 1..22: sitting (odd), arms up (even) */

extern volatile uintptr_t _frontbufferBasePtr;
extern int _screen_width, _screen_height;
extern uint8_t *_s_pitchFullPtrs[];
extern uint8_t _pitchChunkyBuffer[];
extern float Floodlights_Sun(void) __attribute__((weak));
extern void Matchday_Flares(int32_t team, int32_t n, int32_t frames) __attribute__((weak));

static uint32_t s_rng;
static uint32_t rnd32(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}
static int32_t pick(int32_t n) { return (int32_t)(rnd32() % (uint32_t)n); }
static uint32_t mix(uint32_t h)
{
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return h ^ (h >> 16);
}

/* ---- the scripts ---- */

enum { PEOPLE, FLAGS, BANNERS, STREAMERS, TIFO, LEVELS, FLARES = LEVELS };
enum { N_FLAGS = 14, N_SLOTS = 7, N_STREAMERS = 14 };
typedef struct { int16_t at; uint8_t what, to; } Step;          /* frames since it was first seen; per cent, flares: how many */
typedef struct { const char *name; uint8_t odds; Step half[2][12]; } Script;
#define END { -1, 0, 0 }
static const Script kScripts[] = {
    { "classic", 3, {
        { { 0, PEOPLE, 45 }, { 0, TIFO, 100 }, { 100, TIFO, 0 }, { 130, FLARES, 4 }, { 140, PEOPLE, 70 }, { 150, BANNERS, 100 },
          { 190, FLAGS, 60 }, END },
        { { 0, BANNERS, 100 }, { 0, FLAGS, 90 }, { 0, PEOPLE, 70 }, { 600, FLAGS, 50 }, { 600, PEOPLE, 45 }, END } } },
    { "flares", 2, {
        { { 0, PEOPLE, 60 }, { 0, FLARES, 5 }, { 90, TIFO, 100 }, { 190, TIFO, 0 }, { 210, FLAGS, 65 }, { 250, BANNERS, 100 }, END },
        { { 0, BANNERS, 100 }, { 0, FLAGS, 90 }, { 0, PEOPLE, 70 }, { 150, FLARES, 2 }, { 500, FLAGS, 50 }, END } } },
    { "slow", 3, {
        { { 0, BANNERS, 100 }, { 0, PEOPLE, 25 }, { 150, FLAGS, 25 }, { 600, FLAGS, 60 }, { 650, PEOPLE, 55 }, { 900, STREAMERS, 100 },
          { 1000, FLARES, 2 }, { 1500, STREAMERS, 0 }, END },
        { { 0, BANNERS, 100 }, { 0, FLAGS, 80 }, { 0, PEOPLE, 60 }, { 600, FLAGS, 45 }, END } } },
    { "short", 2, {
        { { 0, FLAGS, 90 }, { 0, PEOPLE, 85 }, { 0, STREAMERS, 100 }, { 250, STREAMERS, 0 }, { 280, BANNERS, 100 }, { 320, FLAGS, 45 },
          { 320, PEOPLE, 50 }, END },
        { { 0, BANNERS, 100 }, { 0, FLAGS, 90 }, { 0, PEOPLE, 70 }, { 0, STREAMERS, 100 }, { 250, STREAMERS, 0 }, { 500, FLAGS, 45 }, END } } },
    { "hot", 2, {
        { { 0, PEOPLE, 95 }, { 0, FLAGS, 100 }, { 150, FLARES, 4 }, { 300, BANNERS, 100 }, { 500, FLAGS, 50 }, { 500, PEOPLE, 55 }, END },
        { { 0, BANNERS, 100 }, { 0, PEOPLE, 60 }, { 0, TIFO, 100 }, { 100, TIFO, 0 }, { 130, FLAGS, 80 }, { 150, FLARES, 2 }, END } } },
};
enum { SCRIPTS = (int32_t)(sizeof kScripts / sizeof kScripts[0]) };

/* ---- the ends ---- */

enum { WORLD_W = 672, BAND = 80, SET = 256 };       /* an end's canvas: its rows from y0 */
typedef struct { char text[25]; int16_t x, w; uint8_t back; } Banner;
typedef struct { int16_t x, y; uint8_t kind, order; float phase, up; } Flag;
typedef struct {
    int32_t top, y0, team;                          /* 0 / 1, as ModApi_MatchKit's side */
    const Script *script;
    int32_t half, next, clock, seen, begun, idle, tifoSeen, waited;
    float to[LEVELS], level[LEVELS], phones, phonesTo;
    int32_t party, sad, partyLeft, sadLeft;         /* frames in the picture; and at most */
    float t;                                        /* the cloths' time */
    float beat;                                     /* the song's */
    Banner banner[N_SLOTS];
    Flag flag[N_FLAGS];
    char name[25];
    uint8_t a, b, ink, pole, dark, white, tifo;     /* palette entries; the tifo's drawing */
    uint16_t pix[BAND][WORLD_W];                    /* SET | palette entry; 0: the pitch as it is */
    uint8_t shade[BAND][WORLD_W];
    int32_t drawn;                                  /* its canvas is on this frame */
    int32_t painted;                                /* ... or for the 3D view */
} End;
static End s_end[2];
static int32_t s_on[LEVELS], s_phones, s_ready, s_wanted, s_test, s_halfTime;
static struct { int32_t people[2], flags[2], banners[2], streamers[2], tifo[2], phones, stairs; } s_t;

static int32_t s_x0, s_x1;                          /* the canvas' columns in the picture */

static int32_t stairs(int32_t x0, int32_t x1) { return (x1 > 192 && x0 < 208) || (x1 > 464 && x0 < 480); }

/* ---- the people: who is who in a pair of tiles ---- */

static uint8_t s_man[FAN_TILES / 2][256];           /* 0: the same in both */
static uint8_t s_men[FAN_TILES / 2];

static const uint8_t *fan_tile(int32_t pair, int32_t up) { return _pitchChunkyBuffer + (size_t)(pair * 2 + 1 + up) * 256; }

static void part_pair(int32_t p)
{
    const uint8_t *sit = fan_tile(p, 0), *up = fan_tile(p, 1);
    uint8_t part[256] = { 0 }, size[256] = { 0 }, to[256] = { 0 };
    int32_t n = 0, men = 0;
    for (int32_t i = 0; i < 256; i++) {             /* pixels that touch */
        if (part[i] || sit[i] == up[i] || n == 255)
            continue;
        uint8_t stack[256];
        int32_t left = 1, count = 0;
        stack[0] = (uint8_t)i;
        part[i] = (uint8_t)++n;
        while (left) {
            const int32_t at = stack[--left], x = at & 15, y = at >> 4;
            count++;
            for (int32_t v = y - 1; v <= y + 1; v++)
                for (int32_t u = x - 1; u <= x + 1; u++) {
                    const int32_t k = v * 16 + u;
                    if (u < 0 || v < 0 || u > 15 || v > 15 || part[k] || sit[k] == up[k])
                        continue;
                    part[k] = (uint8_t)n;
                    stack[left++] = (uint8_t)k;
                }
        }
        size[n] = (uint8_t)(count > 255 ? 255 : count);
    }
    for (int32_t k = 1; k <= n; k++)                /* a man each big one */
        if (size[k] >= 12)
            to[k] = (uint8_t)++men;
    for (int32_t k = 1; k <= n; k++) {              /* and a hand by itself is the nearest one's */
        int32_t best = 1 << 20;
        if (to[k] && size[k] >= 12)
            continue;
        to[k] = 1;
        for (int32_t i = 0; i < 256 && men; i++)
            for (int32_t j = 0; part[i] == k && j < 256; j++)
                if (part[j] && size[part[j]] >= 12) {
                    const int32_t dx = (i & 15) - (j & 15), dy = (i >> 4) - (j >> 4), d = dx * dx + dy * dy;
                    if (d < best) {
                        best = d;
                        to[k] = to[part[j]];
                    }
                }
    }
    if (!men && n)
        men = 1;
    s_men[p] = (uint8_t)men;
    for (int32_t i = 0; i < 256; i++)
        s_man[p][i] = part[i] ? to[part[i]] : 0;
}

static void draw_people(End *e)
{
    const int32_t first = s_x0 / TILE;
    const float share = e->level[PEOPLE];
    for (int32_t r = e->top ? 1 : 51; r < (e->top ? 4 : 55); r++)
        for (int32_t c = first; c < COLS && c * TILE < s_x1; c++) {
            const uint8_t *tile = _s_pitchFullPtrs[r * COLS + c];
            const ptrdiff_t i = tile ? (tile - _pitchChunkyBuffer) / 256 : 0;
            if (i < 1 || i > FAN_TILES)
                continue;
            const int32_t p = (int32_t)(i - 1) / 2;
            const uint8_t *sit = fan_tile(p, 0), *up = fan_tile(p, 1);
            uint8_t is[256] = { 0 };
            if (!stairs(c * TILE, c * TILE + TILE))
                for (int32_t m = 1; m <= s_men[p]; m++) {
                    const uint32_t h = mix((uint32_t)(r * COLS + c) * 64u + (uint32_t)m);
                    if ((float)(h & 1023) / 1024.0f >= share)
                        continue;
                    /* (in time with the song, a little after the man on his left, each a bit his own) */
                    const float at = e->beat + (float)((h >> 10) & 255) * (0.35f / 256.0f) - (float)c * 0.064f;
                    is[m] = at - floorf(at) < 0.5f;
                    s_t.people[e->top] += is[m];
                }
            else
                s_t.stairs += i % 2 == 0;           /* (the engine's flip, taken back) */
            uint16_t *row = &e->pix[r * TILE - e->y0][c * TILE];
            for (int32_t y = 0; y < TILE; y++, row += WORLD_W)
                for (int32_t x = 0; x < TILE; x++) {
                    const uint8_t m = s_man[p][y * TILE + x];
                    row[x] = (uint16_t)(SET | (m && is[m] ? up[y * TILE + x] : sit[y * TILE + x]));
                }
        }
}

/* ---- letters: 5 rows, 3 wide or as wide as they need ---- */

static const struct { char c; uint8_t w, row[5]; } kLetter[] = {
    { 'A', 3, { 2, 5, 7, 5, 5 } }, { 'B', 3, { 6, 5, 6, 5, 6 } }, { 'C', 3, { 3, 4, 4, 4, 3 } }, { 'D', 3, { 6, 5, 5, 5, 6 } },
    { 'E', 3, { 7, 4, 6, 4, 7 } }, { 'F', 3, { 7, 4, 6, 4, 4 } }, { 'G', 3, { 3, 4, 5, 5, 3 } }, { 'H', 3, { 5, 5, 7, 5, 5 } },
    { 'I', 1, { 1, 1, 1, 1, 1 } }, { 'J', 3, { 1, 1, 1, 5, 2 } }, { 'K', 3, { 5, 5, 6, 5, 5 } }, { 'L', 3, { 4, 4, 4, 4, 7 } },
    { 'M', 5, { 17, 27, 21, 17, 17 } }, { 'N', 4, { 9, 13, 11, 9, 9 } }, { 'O', 3, { 7, 5, 5, 5, 7 } }, { 'P', 3, { 6, 5, 6, 4, 4 } },
    { 'Q', 3, { 7, 5, 5, 7, 1 } }, { 'R', 3, { 6, 5, 6, 5, 5 } }, { 'S', 3, { 3, 4, 2, 1, 6 } }, { 'T', 3, { 7, 2, 2, 2, 2 } },
    { 'U', 3, { 5, 5, 5, 5, 7 } }, { 'V', 3, { 5, 5, 5, 5, 2 } }, { 'W', 5, { 17, 17, 21, 21, 10 } }, { 'X', 3, { 5, 5, 2, 5, 5 } },
    { 'Y', 3, { 5, 5, 2, 2, 2 } }, { 'Z', 3, { 7, 1, 2, 4, 7 } }, { '0', 3, { 7, 5, 5, 5, 7 } }, { '1', 2, { 1, 3, 1, 1, 1 } },
    { '2', 3, { 7, 1, 7, 4, 7 } }, { '3', 3, { 7, 1, 3, 1, 7 } }, { '4', 3, { 5, 5, 7, 1, 1 } }, { '5', 3, { 7, 4, 7, 1, 7 } },
    { '6', 3, { 7, 4, 7, 5, 7 } }, { '7', 3, { 7, 1, 1, 2, 2 } }, { '8', 3, { 7, 5, 7, 5, 7 } }, { '9', 3, { 7, 5, 7, 1, 7 } },
    { '.', 1, { 0, 0, 0, 0, 1 } }, { '\'', 1, { 1, 1, 0, 0, 0 } }, { '!', 1, { 1, 1, 1, 0, 1 } }, { '-', 2, { 0, 0, 3, 0, 0 } },
};

/* `row` of the text, its column x: lit? Its width with row -1. */
static int32_t text_at(const char *s, int32_t x, int32_t row)
{
    int32_t at = 0;
    for (; *s; s++) {
        int32_t w = 2;
        for (uint32_t i = 0; i < sizeof kLetter / sizeof kLetter[0]; i++)
            if (kLetter[i].c == *s) {
                w = kLetter[i].w;
                if (row >= 0 && x >= at && x < at + w)
                    return kLetter[i].row[row] >> (w - 1 - (x - at)) & 1;
                break;
            }
        at += w + 1;
    }
    return row < 0 && at ? at - 1 : 0;
}
static int32_t text_width(const char *s) { return text_at(s, 0, -1); }

/* ---- the cloths ---- */

static float light_of(uint8_t c)
{
    uint8_t r, g, b;
    ModApi_PaletteColour(c, &r, &g, &b);
    return 0.30f * (float)r + 0.59f * (float)g + 0.11f * (float)b;
}

static inline void put(End *e, int32_t x, int32_t y, uint8_t c, float shade)
{
    y -= e->y0;
    if (x < s_x0 || x >= s_x1 || y < 0 || y >= BAND)
        return;
    e->pix[y][x] = (uint16_t)(SET | c);
    e->shade[y][x] = (uint8_t)(shade * 255.0f);
}

static void draw_flag(End *e, Flag *f)
{
    enum { FW = 17, FH = 10, POLE = 21 };
    if (f->up < 0.05f || f->x + FW + 8 < s_x0 || f->x - 8 >= s_x1)
        return;
    const float swing = sinf(e->t * 0.16f + f->phase) * 4.5f;
    const int32_t down = (int32_t)((1.0f - f->up) * (POLE + 1));        /* (lowered among the people) */
    for (int32_t i = down; i < POLE; i++)
        put(e, f->x + (int32_t)lrintf(swing * (float)i / POLE), f->y - i + down, e->pole, 1.0f);
    for (int32_t i = 1; i <= FW; i++) {
        const float q = (float)i * 0.62f - e->t * 0.5f + f->phase;
        const int32_t wave = (int32_t)lrintf(1.3f * sinf(q) * fminf(1.0f, (float)i / 6.0f));
        const float shade = cosf(q) < -0.45f ? 0.74f : 1.0f;
        for (int32_t j = 0; j < FH; j++) {
            const int32_t y = f->y - POLE + 1 + j + wave + down;
            int32_t b;
            switch (f->kind) {
            case 0: b = j >= FH / 2; break;                             /* halves */
            case 1: b = j >= 3 && j < 7; break;                         /* a band */
            case 2: b = ((i - 1) / 4) % 2 == 0; break;                  /* stripes */
            case 3: b = abs((i - 1) * FH / FW - j) < 2; break;          /* a sash */
            default: b = (2 * i - FW) * (2 * i - FW) + (2 * j - FH + 1) * (2 * j - FH + 1) < 36; break;     /* a disc */
            }
            if (y <= f->y)
                put(e, f->x + (int32_t)lrintf(swing * (float)(POLE - j) / POLE) + i, y, b ? e->b : e->a, shade);
        }
    }
    s_t.flags[e->top]++;
}

static int32_t banner_sag(const Banner *b, int32_t i) { return (int32_t)lrintf(1.2f * sinf(3.14159f * (float)i / (float)(b->w - 1))); }
static float banner_fold(const End *e, int32_t i) { return sinf((float)i * 0.35f + e->t * 0.12f) < -0.6f ? 0.88f : 1.0f; }

static void draw_banner(End *e, const Banner *b)
{
    enum { BH = 9 };
    const int32_t h = (int32_t)(e->level[BANNERS] * BH + 0.5f), y0 = e->top ? 62 : 816;
    if (h < 1 || b->x + b->w < s_x0 || b->x >= s_x1)
        return;
    const uint8_t ground = b->back ? e->b : e->a, edge = b->back ? e->a : e->b, ink = b->back == 0 ? e->ink >> 4 : e->ink & 15;
    const uint8_t letters = ink == 0 ? edge : ink == 1 ? e->dark : e->white;
    for (int32_t i = 0; i < b->w; i++) {
        const int32_t sag = banner_sag(b, i);
        const float shade = banner_fold(e, i);
        for (int32_t j = 0; j < h; j++)
            put(e, b->x + i, y0 + j + sag, j == 0 || j == BH - 1 || (!b->text[0] && (i / 6) % 2) ? edge : ground, shade);
    }
    int32_t at = (b->w - text_width(b->text)) / 2;
    for (const char *c = b->text; *c; c++) {        /* (each letter hangs whole) */
        const char one[2] = { *c, 0 };
        const int32_t w = text_width(one), sag = banner_sag(b, at + w / 2);
        for (int32_t i = 0; i < w; i++)
            for (int32_t j = 2; j < 7 && j < h; j++)
                if (text_at(one, i, j - 2))
                    put(e, b->x + at + i, y0 + j + sag, letters, banner_fold(e, at + i));
        at += w + 1;
    }
    s_t.banners[e->top]++;
}

static const int16_t kStreamer[N_STREAMERS] = { 24, 66, 108, 150, 216, 250, 284, 318, 352, 386, 420, 452, 510, 580 };

static void draw_streamers(End *e)
{
    const int32_t from = e->top ? 16 : 879, dir = e->top ? 1 : -1, len = e->top ? 47 : 64;
    for (int32_t n = 0; n < N_STREAMERS; n++) {
        const float open = fminf(1.0f, fmaxf(0.0f, e->level[STREAMERS] * 1.6f - (float)(mix((uint32_t)n) & 7) * 0.08f));
        if (open <= 0.0f || kStreamer[n] + 8 < s_x0 || kStreamer[n] - 2 >= s_x1)
            continue;
        for (int32_t i = 0; i < (int32_t)(open * (float)len); i++) {
            const int32_t y = from + dir * i;
            const float q = (float)y * 0.22f - e->t * 0.18f + (float)n * 1.7f;
            const int32_t x = kStreamer[n] + (int32_t)lrintf(sinf(q));
            for (int32_t k = 0; k < 5; k++)
                put(e, x + k, y, k == 2 ? e->b : e->a, cosf(q) < -0.4f ? 0.8f : 1.0f);
        }
        s_t.streamers[e->top]++;
    }
}

/* The tifo: over the stand behind the goal, from stairway to stairway. Its top hem is at the stand's top row;
 * the other comes down the people towards the pitch (down the picture at the top end, up it at the bottom one). */
/* (Drawn in the game's own hand: folds, hem and the way down by blocks of two pixels, and moving every few
 * frames, as its people do, not every one.) */
static void draw_tifo(End *e)
{
    const float t = floorf(e->t / 1.68f) * 1.68f;       /* (six frames) */
    enum { X0 = 212, X1 = 460 };
    const int32_t from = e->top ? 16 : 879, dir = e->top ? 1 : -1, len = e->top ? 46 : 62;
    const int32_t open = (int32_t)(e->level[TIFO] * (float)len * 0.5f + 0.5f) * 2;
    if (open < 1)
        return;
    const int32_t tw = text_width(e->name), k = tw * 4 < X1 - X0 - 16 ? 4 : tw * 3 < X1 - X0 - 8 ? 3 : 2;
    const int32_t tx = (X0 + X1 - tw * k) / 2, ty = (e->top ? 41 : 834) - k * 5 / 2;
    const float la = light_of(e->a), lb = light_of(e->b);
    const uint8_t plate = fmaxf(la, lb) < 150.0f ? 0 : fminf(la, lb) > 150.0f ? e->dark : la < lb ? e->a : e->b;
    /* the name as it is drawn, once a frame: 2 its letters, 1 the line round them */
    static uint8_t name[5 * 4 + 2][X1 - X0];
    const int32_t nw = tw * k + 2, nh = 5 * k + 2;
    memset(name, 0, sizeof name);
    for (int32_t v = 0; v < 5; v++)
        for (int32_t u = 0; u < tw; u++)
            if (text_at(e->name, u, v))
                for (int32_t y = v * k; y < v * k + k + 2; y++)
                    for (int32_t x = u * k; x < u * k + k + 2 && x < X1 - X0; x++) {
                        const int32_t in = y > v * k && y <= v * k + k && x > u * k && x <= u * k + k;
                        if (name[y][x] < 1 + in)
                            name[y][x] = (uint8_t)(1 + in);
                    }
    for (int32_t x = X0 > s_x0 ? X0 : s_x0; x < X1 && x < s_x1; x++) {
        const int32_t i = x - X0, hem = 2 * (int32_t)lrintf(0.8f * sinf((float)(i & ~3) * 0.20f - t * 0.22f + 0.8f));
        const int32_t rows = open + hem < len + 1 ? open + hem : len + 1;
        for (int32_t n = 0; n < rows; n++) {
            const int32_t y = from + dir * n, j = e->top ? n : len - 1 - n;     /* (j: rows down the picture) */
            int32_t b;
            switch (e->tifo) {
            case 0: b = (i / 16) % 2; break;
            case 1: b = j >= len * 3 / 10 && j < len * 7 / 10; break;
            case 2: b = i >= (X1 - X0) / 2; break;
            default: b = ((i + j) / 24) % 2; break;
            }
            uint8_t c = b ? e->b : e->a;
            if (plate && y >= ty - 4 && y < ty + 5 * k + 4)     /* (white letters: not over white) */
                c = plate;
            if (i == 0 || i == X1 - X0 - 1 || n == 0 || n >= rows - 1)
                c = e->dark;
            if (y >= ty - 1 && y < ty - 1 + nh && x >= tx - 1 && x < tx - 1 + nw) {
                const uint8_t l = name[y - ty + 1][x - tx + 1];
                c = l == 2 ? e->white : l ? e->dark : c;
            }
            /* (a fold: where the sine of its angle is under -0.72) */
            const float turn = ((float)(i & ~1) * 0.20f - t * 0.22f + (float)(j & ~1) * 0.10f) * 0.1591549f, part = turn - floorf(turn);
            put(e, x, y, c, part > 0.628f && part < 0.872f ? 0.86f : 1.0f);
        }
    }
    s_t.tifo[e->top]++;
}

/* ---- the picture ---- */

static int32_t in_picture(const End *e)             /* enough of it to be looked at */
{
    const int32_t y = Render_CameraY();
    if (ModApi_PitchTilted())                       /* (it sees further up the pitch) */
        return e->top ? y < 150 : y + _screen_height > 838;
    return e->top ? y < 42 : y + _screen_height > 838;
}

static int32_t here(void)
{
    extern uint16_t _pitchNumberAndType;
    ModMatchTeam t;
    return s_ready && (_pitchNumberAndType >> 8) != 5 && !ModHooks_PitchTiles() && !ModHooks_PitchBare() && ModApi_MatchTeam(0, &t);
}

static inline uint8_t *frame_at(int32_t x, int32_t y)
{
    return (uint8_t *)_frontbufferBasePtr + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x;
}

static void draw_ends(void)
{
    const int32_t tilted = ModApi_PitchTilted();
    s_end[0].drawn = s_end[1].drawn = s_end[0].painted = s_end[1].painted = 0;
    if (!_frontbufferBasePtr || !here())
        return;
    const int32_t camX = Render_CameraX(), camY = Render_CameraY();
    for (int32_t n = 0; n < 2; n++) {
        End *e = &s_end[n];
        if (tilted ? (e->top ? camY > 420 : camY + _screen_height < 760)
                   : camY >= e->y0 + BAND || camY + _screen_height <= e->y0)
            continue;
        s_x0 = camX > 0 ? camX : 0;
        s_x1 = camX + _screen_width < WORLD_W ? camX + _screen_width : WORLD_W;
        if (tilted)
            s_x0 = 0, s_x1 = WORLD_W;
        if (s_x1 <= s_x0)
            continue;
        for (int32_t y = 0; y < BAND; y++) {
            memset(&e->pix[y][s_x0], 0, (size_t)(s_x1 - s_x0) * sizeof e->pix[0][0]);
            memset(&e->shade[y][s_x0], 255, (size_t)(s_x1 - s_x0));
        }
        if (s_on[PEOPLE])
            draw_people(e);
        draw_streamers(e);
        for (int32_t i = 0; i < N_FLAGS; i++)
            draw_flag(e, &e->flag[i]);
        draw_tifo(e);
        for (int32_t i = 0; i < N_SLOTS; i++)
            draw_banner(e, &e->banner[i]);
        if (tilted) {
            e->painted = 1;
            continue;
        }
        for (int32_t y = 0; y < BAND; y++) {
            const int32_t sy = e->y0 + y - camY;
            if (sy < 0 || sy >= _screen_height || e->y0 + y >= 880)
                continue;
            for (int32_t x = s_x0; x < s_x1; x++)
                if (e->pix[y][x])
                    *frame_at(x - camX, sy) = (uint8_t)e->pix[y][x];
        }
        e->drawn = 1;
    }
}

/* a phone's place on its stand; 0: not lit now */
static int32_t phone_at(const End *e, int32_t n, int32_t i, int32_t *x, int32_t *y)
{
    const int32_t tick = (int32_t)(ModApi_MatchFrames() / 20);
    const uint32_t h = mix((uint32_t)i * 977u + (uint32_t)n);
    *x = (int32_t)(h % WORLD_W);
    *y = e->top ? 18 + (int32_t)(h >> 12) % 42 : 820 + (int32_t)(h >> 12) % 56;
    return !((float)((h >> 20) & 255) / 256.0f >= e->phones || ((uint32_t)tick + h) % 9 == 0 || stairs(*x, *x + 1) ||
             (e->top && *y > 30 && *y < 40));
}

/* the 3D view's: the canvases in true colour, folds and all */
static void hi_tint(uint8_t *rgba, int32_t w, int32_t h)
{
    uint8_t pal[256][3];
    if (w != WORLD_W || !(s_end[0].painted || s_end[1].painted))
        return;
    for (int32_t i = 0; i < 256; i++)
        ModApi_PaletteColour((uint8_t)i, &pal[i][0], &pal[i][1], &pal[i][2]);
    for (int32_t n = 0; n < 2; n++) {
        const End *e = &s_end[n];
        for (int32_t y = 0; e->painted && y < BAND && e->y0 + y < h; y++)
            for (int32_t x = 0; x < WORLD_W; x++)
                if (e->pix[y][x]) {
                    uint8_t *p = rgba + ((size_t)(e->y0 + y) * WORLD_W + x) * 4;
                    for (int32_t k = 0; k < 3; k++)
                        p[k] = (uint8_t)(pal[e->pix[y][x] & 255][k] * e->shade[y][x] / 255);
                }
    }
}

static void phones_3d(void)
{
    static const uint8_t kCore[4] = { 240, 245, 255, 235 }, kGlow[4] = { 200, 215, 255, 90 };
    for (int32_t n = 0; n < 2; n++)
        for (int32_t i = 0, x, y; s_end[n].painted && s_end[n].phones >= 0.02f && i < 150; i++)
            if (phone_at(&s_end[n], n, i, &x, &y)) {
                View3D_Dot((float)x + 0.5f, (float)y + 0.5f, 1.0f, 5.0f, 5.0f, kGlow, DOT_PAINTED | DOT_GLOWS | DOT_PUFF);
                View3D_Dot((float)x + 0.5f, (float)y + 0.5f, 1.0f, 1.0f, 1.0f, kCore, DOT_PAINTED | DOT_GLOWS);
                s_t.phones++;
            }
}

/* the folds, and the phones' lights: on the light layer, once the sprites are drawn */
static void light_ends(void)
{
    int32_t lw, lh;
    if (ModApi_PitchTilted()) {
        phones_3d();
        return;
    }
    if (!ModApi_LightSize(&lw, &lh))
        return;
    const int32_t camX = Render_CameraX(), camY = Render_CameraY();
    for (int32_t n = 0; n < 2; n++) {
        End *e = &s_end[n];
        if (!e->drawn)
            continue;
        e->drawn = 0;
        for (int32_t y = 0; y < BAND; y++) {
            const int32_t sy = e->y0 + y - camY;
            if (sy < 0 || sy >= _screen_height || e->y0 + y >= 880)
                continue;
            for (int32_t x = s_x0; x < s_x1; x++)
                if (e->shade[y][x] != 255 && *frame_at(x - camX, sy) == (uint8_t)e->pix[y][x]) {
                    const float k = (float)e->shade[y][x] / 255.0f;
                    ModApi_LightShadePixel(x - camX, sy, k, k, k);
                }
        }
        if (e->phones < 0.02f)
            continue;
        for (int32_t i = 0; i < 150; i++) {
            int32_t x, y;
            if (!phone_at(e, n, i, &x, &y))
                continue;
            for (int32_t u = -1; u <= 1; u++) {
                const float g = u ? 0.22f : 0.85f;
                ModApi_LightGlowPixel(x + u - camX, y - camY, g * 0.94f, g * 0.96f, g);
            }
            s_t.phones++;
        }
    }
}

/* ---- as the match goes ---- */

static float toward(float v, float to, float by) { return v < to ? fminf(v + by, to) : fmaxf(v - by, to); }

/* its next step has to wait: for somebody to see it, or to have seen the tifo that it takes away */
static int32_t waits(End *e, const Step *s)
{
    if (s->what == TIFO && !s->to)
        return s_on[TIFO] && e->tifoSeen < 75 && e->waited++ < 700;
    return !e->seen && (s->what == TIFO || s->what == FLARES || (s->what == STREAMERS && s->to));
}

static void steps(End *e)
{
    e->begun |= e->seen;
    for (; e->next < 12; e->next++) {
        const Step *s = &e->script->half[e->half][e->next];
        if (s->at < 0)
            break;
        if (s->at > e->clock) {
            e->clock += e->begun;
            return;
        }
        if (waits(e, s))
            return;
        if (s->what < LEVELS)
            e->to[s->what] = (float)s->to / 100.0f;
        else if (Matchday_Flares)
            Matchday_Flares(e->team, s->to, 1100);
    }
    if (e->idle++ % 1500 == 0) {                    /* the script is over: now more, now less */
        if (e->idle > 1) {
            e->to[PEOPLE] = 0.25f + (float)pick(50) / 100.0f;
            e->to[FLAGS] = 0.25f + (float)pick(45) / 100.0f;
            e->to[STREAMERS] = pick(6) == 0 ? 1.0f : 0.0f;
        }
        e->phonesTo = pick(5) < 2 ? 0.7f : 0.0f;
    }
}

static void run_end(End *e)
{
    int16_t goals[2] = { 0, 0 };
    float to[LEVELS];
    e->seen = in_picture(e);
    if (!s_halfTime)
        steps(e);
    if (e->seen) {
        e->tifoSeen += e->level[TIFO] > 0.8f;
        e->party -= e->party > 0;
        e->sad -= e->sad > 0;
    }
    if (e->partyLeft > 0 && --e->partyLeft == 0) e->party = 0;
    if (e->sadLeft > 0 && --e->sadLeft == 0) e->sad = 0;
    memcpy(to, e->to, sizeof to);
    float speed = 1.0f;
    ModApi_Score(goals);
    const int32_t ahead = goals[e->team] - goals[!e->team];
    if (e->sad) {
        to[PEOPLE] = to[FLAGS] = to[STREAMERS] = to[TIFO] = 0.0f;
    } else if (e->party) {
        to[PEOPLE] = to[FLAGS] = to[STREAMERS] = 1.0f;
        speed = 1.6f;
    } else if (s_halfTime) {
        to[PEOPLE] = 0.12f;
        to[FLAGS] = to[STREAMERS] = to[TIFO] = 0.0f;
    } else if (ahead <= -3) {
        to[PEOPLE] *= 0.3f;
        to[FLAGS] = fminf(to[FLAGS], 0.15f);
    } else if (ahead > 0 && ModApi_MatchMinute() >= 80) {
        to[PEOPLE] = 0.95f;
        to[FLAGS] = fmaxf(to[FLAGS], 0.7f);
    }
    static const float kBy[LEVELS] = { 0.02f, 0.03f, 0.04f, 0.022f, 0.013f };
    for (int32_t i = 0; i < LEVELS; i++)
        if (i != TIFO || e->seen || to[i] <= 0.0f)  /* (let down only to be seen) */
            e->level[i] = toward(e->level[i], s_on[i] ? to[i] : 0.0f, kBy[i] * (i == PEOPLE ? speed * 1.5f : speed));
    const float night = Floodlights_Sun ? 1.0f - Floodlights_Sun() : 0.0f;
    e->phones = toward(e->phones, s_phones && night > 0.5f && !e->party && !e->sad ? e->phonesTo : 0.0f, 0.01f);
    for (int32_t i = 0; i < N_FLAGS; i++)
        e->flag[i].up = toward(e->flag[i].up, (float)e->flag[i].order < e->level[FLAGS] * N_FLAGS - 0.5f ? 1.0f : 0.0f, 0.035f);
    e->t += 0.28f * speed;
    e->beat += (1.0f / 56.0f) * speed;
    if (e->beat > 4096.0f)
        e->beat -= 4096.0f;
}

/* ---- what the banners say: phrases.txt ---- */

typedef struct { char line[12][25]; int32_t n; char local[25]; } Said;

static void clean(char *out, const char *in, int32_t len)       /* capitals, and nothing it cannot write */
{
    int32_t n = 0;
    for (int32_t i = 0; i < len && in[i] && n < 24; i++) {
        const char c = in[i] >= 'a' && in[i] <= 'z' ? (char)(in[i] - 32) : in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || strchr(" .'!-%", c))
            out[n++] = c;
    }
    while (n && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

/* One file, the lines of the best section for the team: its own name's, its country's, everybody's. */
static void read_phrases(const char *path, const char *name, int32_t country, Said *out)
{
    char *text = (char *)ModApi_ReadFile(path, NULL);
    int32_t best = 0, now = 0;
    if (!text)
        return;
    for (char *l = text; *l;) {
        char *end = l + strcspn(l, "\r\n");
        const char *next = end + strspn(end, "\r\n");
        *end = 0;
        while (*l == ' ' || *l == '\t')
            l++;
        if (*l == '[') {
            char local[25] = "";
            now = 0;
            for (char *k = l + 1; *k && *k != ']';) {
                char *stop = k + strcspn(k, ",]");
                const char was = *stop;
                *stop = 0;
                while (*k == ' ')
                    k++;
                int32_t fits = 0;
                if (*k == '*') {
                    fits = 1;
                } else if (*k == '=') {
                    char who[25];
                    const int32_t len = (int32_t)strcspn(k + 1, ":");
                    clean(who, k + 1, len);
                    if (strcmp(who, name) == 0) {
                        fits = 3;
                        if (k[1 + len] == ':')
                            clean(local, k + 2 + len, 24);
                    }
                } else if (atoi(k) == country && *k >= '0' && *k <= '9') {
                    fits = 2;
                }
                if (fits > now)
                    now = fits;
                if (!was)
                    break;
                k = stop + 1;
                if (was == ']')
                    break;
            }
            if (now > best) {
                best = now;
                out->n = 0;
                snprintf(out->local, sizeof out->local, "%s", local);
            } else {
                now = 0;
            }
        } else if (*l && *l != '#' && now && out->n < 12) {
            clean(out->line[out->n], l, 24);
            out->n += out->line[out->n][0] != 0;
        }
        l = (char *)next;
    }
    free(text);
}

static void say(End *e, int32_t country)
{
    static Said said;
    char path[600];
    const char *dir = ModApi_DataDir(SLUG);
    memset(&said, 0, sizeof said);
    snprintf(path, sizeof path, "%s/phrases.txt", dir ? dir : ".");
    read_phrases(path, e->name, country, &said);
    if (!said.n && (dir = ModApi_ModDir(SLUG)) != NULL) {
        snprintf(path, sizeof path, "%s/phrases.txt", dir);
        read_phrases(path, e->name, country, &said);
    }
    if (said.local[0])
        snprintf(e->name, sizeof e->name, "%s", said.local);
    /* where they hang: clear of the stairways, and of the policemen before the top rail */
    static const int16_t kSlot[2][N_SLOTS][2] = {
        { { 4, 92 }, { 98, 92 }, { 210, 82 }, { 294, 82 }, { 378, 84 }, { 482, 90 }, { 576, 92 } },
        { { 2, 56 }, { 78, 108 }, { 206, 84 }, { 292, 84 }, { 398, 64 }, { 482, 74 }, { 560, 72 } },
    };
    int32_t used = 0, first = pick(3);
    for (int32_t i = 0; i < N_SLOTS; i++) {
        Banner *b = &e->banner[i];
        const int32_t room = kSlot[e->top][i][1] - 2;
        memset(b, 0, sizeof *b);
        if ((i + first) % 3 != 0) {                 /* two phrases, and the name; out of phrases, its colours alone */
            for (int32_t tries = 0; tries < 12 && said.n && !b->text[0]; tries++) {
                const int32_t k = pick(said.n);
                char line[60] = "";
                if (used >> k & 1)
                    continue;
                const char *at = strchr(said.line[k], '%');
                if (at)
                    snprintf(line, sizeof line, "%.*s%s%s", (int)(at - said.line[k]), said.line[k], e->name, at + 1);
                else
                    snprintf(line, sizeof line, "%s", said.line[k]);
                if (strlen(line) > 24 || text_width(line) + 6 > room)
                    continue;
                snprintf(b->text, sizeof b->text, "%.24s", line);
                used |= 1 << k;
            }
        } else if (text_width(e->name) + 6 <= room) {
            snprintf(b->text, sizeof b->text, "%s", e->name);
        }
        const int32_t w = b->text[0] ? text_width(b->text) + 8 + pick(6) : 30 + pick(24);
        b->w = (int16_t)(w < room ? w : room);
        b->x = (int16_t)(kSlot[e->top][i][0] + pick(room - b->w + 1));
        b->back = (uint8_t)(i & 1);
    }
}

/* ---- the match ---- */

/* The people's colours: their club's first kit, also when it plays in the other one (setting `colours`:
 * first, or match). The game keeps it by the one worn (TeamGame's sec*, set from the team's first:
 * game_init.c). 0: the one worn it is, or the mod is off. */
int32_t Hinchada_Kit(int32_t side, int32_t *type, int32_t *shirt, int32_t *stripes, int32_t *shorts)
{
    extern TeamGame _topTeamInGame, _bottomTeamInGame;
    const TeamGame *g = side ? &_bottomTeamInGame : &_topTeamInGame;
    if (!Mods_IsOn(SLUG) || strcmp(ModApi_Setting(SLUG, "colours", "first"), "match") == 0)
        return 0;
    if (g->secShirtType == g->prShirtType && g->secShirtCol == g->prShirtCol && g->secStripesCol == g->prStripesCol && g->secShortsCol == g->prShortsCol)
        return 0;
    *type = g->secShirtType;
    *shirt = g->secShirtCol;
    *stripes = g->secStripesCol;
    *shorts = g->secShortsCol;
    return 1;
}
int32_t Hinchada_Colours(int32_t side, uint16_t *shirt, uint16_t *stripes)      /* (the crowd's two: pitch.c) */
{
    int32_t type, a, b, c;
    if (!Hinchada_Kit(side, &type, &a, &b, &c))
        return 0;
    *shirt = (uint16_t)a;
    *stripes = (uint16_t)b;
    fprintf(stderr, "[hinchada] side %d plays in its other kit: its people in %d/%d, its first\n", (int)side, (int)a, (int)b);
    return 1;
}

static int32_t alike(uint8_t c, uint8_t d)
{
    uint8_t r[2], g[2], b[2];
    ModApi_PaletteColour(c, &r[0], &g[0], &b[0]);
    ModApi_PaletteColour(d, &r[1], &g[1], &b[1]);
    return abs(r[0] - r[1]) + abs(g[0] - g[1]) + abs(b[0] - b[1]) < 90;
}

static uint8_t ink_on(const End *e, uint8_t ground, uint8_t want)       /* 0 the edge's colour, 1 dark, 2 white */
{
    (void)e;
    return fabsf(light_of(ground) - light_of(want)) > 95.0f ? 0 : light_of(ground) > 120.0f ? 1 : 2;
}

/* The match's palette is up (its third frame): the colours, and who the people are. */
static void get_ready(void)
{
    extern uint16_t _fansSidesSwapped;
    char force[2][25] = { "", "" };
    int32_t country[2] = { -1, -1 };
    const char *env = getenv("SWOS_HINCHADA_TEAMS"), *want = getenv("SWOS_HINCHADA_SCRIPT");
    if (env)
        sscanf(env, "%24[^,],%d,%24[^,],%d", force[0], &country[0], force[1], &country[1]);
    if (!want)
        want = ModApi_Setting(SLUG, "script", "random");
    for (int32_t p = 0; p < FAN_TILES / 2; p++)
        part_pair(p);
    for (int32_t n = 0; n < 2; n++) {
        End *e = &s_end[n];
        ModMatchTeam t;
        int32_t type = 0, shirt = 0, stripes = 0, shorts = 0, odds = 0;
        memset(e, 0, sizeof *e);
        e->top = n == 0;
        e->y0 = e->top ? 0 : 808;
        /* (the top stand's people are the second team's, unless the game has swapped them: pitch.c) */
        e->team = e->top == (_fansSidesSwapped == 0);
        if (!ModApi_MatchTeam(e->team, &t) || !ModApi_MatchKit(e->team, &type, &shirt, &stripes, &shorts))
            return;
        Hinchada_Kit(e->team, &type, &shirt, &stripes, &shorts);
        clean(e->name, force[e->team][0] ? force[e->team] : t.name, 17);
        e->white = ModApi_NearestColour(248, 248, 248);
        e->dark = ModApi_NearestColour(20, 22, 40);
        e->pole = ModApi_NearestColour(70, 42, 18);
        e->a = (uint8_t)shirt;
        e->b = (uint8_t)(type && !alike(e->a, (uint8_t)stripes) ? stripes : shorts);
        if (alike(e->a, e->b))
            e->b = light_of(e->a) > 120.0f ? e->dark : e->white;
        e->ink = (uint8_t)(ink_on(e, e->a, e->b) << 4 | ink_on(e, e->b, e->a));
        e->tifo = (uint8_t)(type == 2 ? 0 : type == 3 ? 1 : pick(4));
        say(e, country[e->team] >= 0 ? country[e->team] : t.country);
        /* the script: the player's, or by lot */
        e->script = NULL;
        for (int32_t i = 0; i < SCRIPTS; i++) {
            odds += kScripts[i].odds;
            if (strcmp(want, kScripts[i].name) == 0)
                e->script = &kScripts[i];
        }
        for (int32_t i = 0, lot = pick(odds); !e->script; lot -= kScripts[i++].odds)
            if (lot < kScripts[i].odds)
                e->script = &kScripts[i];
        static const int16_t kFlagX[N_FLAGS] = { 20, 62, 106, 152, 216, 256, 300, 344, 390, 432, 490, 536, 582, 634 };
        for (int32_t i = 0; i < N_FLAGS; i++) {
            Flag *f = &e->flag[i];
            f->x = (int16_t)(kFlagX[i] + pick(8));
            f->y = (int16_t)(e->top ? 48 + pick(13) : 839 + pick(16));
            f->kind = (uint8_t)(type == 2 && pick(2) ? 2 : pick(5));
            f->phase = (float)pick(628) / 100.0f;
            f->order = (uint8_t)i;
        }
        for (int32_t i = N_FLAGS - 1; i > 0; i--) { /* (which go up first: here and there) */
            const int32_t j = pick(i + 1);
            const uint8_t o = e->flag[i].order;
            e->flag[i].order = e->flag[j].order;
            e->flag[j].order = o;
        }
        fprintf(stderr, "[hinchada] the %s end: %s (country %d), %s\n", e->top ? "top" : "bottom", e->name, (int)t.country, e->script->name);
    }
    for (int32_t n = 0; s_test && n < 2; n++)
        for (int32_t i = 0; i < N_SLOTS; i++)
            fprintf(stderr, "[hinchada] %s banner %d: \"%s\" at %d, %d wide\n", n ? "bottom" : "top", (int)i, s_end[n].banner[i].text,
                    (int)s_end[n].banner[i].x, (int)s_end[n].banner[i].w);
    s_ready = 1;
}

static void goal(int32_t team)
{
    for (int32_t n = 0; n < 2; n++) {
        End *e = &s_end[n];
        const int32_t ours = e->team == team;
        e->party = ours ? 350 : 0;
        e->partyLeft = ours ? 1500 : 0;
        e->sad = ours ? 0 : 350;
        e->sadLeft = ours ? 0 : 1200;
    }
}

static uint32_t s_newest;

static void hi_event(const ModMatchEvent *ev)
{
    if (ModApi_InReplay() || ev->frame < s_newest)
        return;                                     /* (a re-simulated frame's: seen before) */
    s_newest = ev->frame;
    switch (ev->kind) {
    case MODEVENT_GOAL:
    case MODEVENT_OWN_GOAL:
    case MODEVENT_PENALTY_GOAL:
        if (ev->team >= 0)
            goal(ev->team);
        break;
    case MODEVENT_HALF_TIME:
        s_halfTime = 1;
        break;
    case MODEVENT_SECOND_HALF:
        s_halfTime = 0;
        for (int32_t n = 0; n < 2; n++) {
            End *e = &s_end[n];
            e->half = e->begun;                     /* (nobody saw its first show: now) */
            e->next = e->clock = e->idle = e->begun = e->tifoSeen = e->waited = 0;
            e->to[TIFO] = e->to[STREAMERS] = 0.0f;
        }
        break;
    default:
        break;
    }
}

/* ---- the test ---- */

static void test_frame(void)
{
    extern Sprite _ballSprite;
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    extern void Platform_CapturePresentTo(const char *path);
    enum { FROM = 60, EACH_END = 1400, GOAL_AT = 1000 };
    static int32_t frames, closed[2];
    const int32_t f = frames++ - FROM, n = f / EACH_END, t = f % EACH_END;
    if (f < 0)
        return;
    if (n < 2) {
        /* (out of the pitch, behind the line: in the goalkeeper's reach the engine loses its man) */
        _topTeamData.playerHasBall = _bottomTeamData.playerHasBall = 0;
        _ballSprite.x.raw = 336 << 16;
        _ballSprite.y.raw = (n ? 806 : 94) << 16;
        _ballSprite.z.raw = 60 << 16;
        _ballSprite.deltaZ.raw = 0;
        _ballSprite.speed = 0;
        s_halfTime = 0;                             /* (the match's half time comes in the middle of it) */
        if (t == 0) {
            s_end[n].sad = s_end[n].half = s_end[n].next = s_end[n].clock = s_end[n].idle = s_end[n].begun = s_end[n].tifoSeen = s_end[n].waited = 0;
            memset(s_end[n].to, 0, sizeof s_end[n].to);
        }
        if (t == GOAL_AT) {
            closed[n] = s_end[n].level[TIFO] <= 0.0f && s_t.tifo[!n] > 0;
            goal(s_end[n].team);
            if (Matchday_Flares)
                Matchday_Flares(s_end[n].team, 7, 900);
        }
        const char *dir = getenv("SWOS_SCREENSHOT_DIR");
        if (dir && (t % 100 == 50)) {
            char path[600];
            snprintf(path, sizeof path, "%s/hin_%s_%04d.png", dir, n ? "bottom" : "top", (int)t);
            Platform_CapturePresentTo(path);
        }
        return;
    }
    int32_t ok = closed[0] && closed[1];
    for (int32_t k = 0; k < 2; k++)
        ok = ok && s_t.people[k] > 1000 && s_t.flags[k] > 100 && s_t.banners[k] > 100 && s_t.streamers[k] > 100 && s_t.tifo[k] > 100;
    fprintf(stdout, "HINCHADA TEST %s: top / bottom: arms up %d / %d, flags %d / %d, banners %d / %d, streamers %d / %d, "
            "tifo frames %d / %d, drawn back %d %d; phones %d; the engine's flips on the stairs taken back %d\n", ok ? "PASS" : "FAIL",
            (int)s_t.people[1], (int)s_t.people[0], (int)s_t.flags[1], (int)s_t.flags[0], (int)s_t.banners[1], (int)s_t.banners[0],
            (int)s_t.streamers[1], (int)s_t.streamers[0], (int)s_t.tifo[1], (int)s_t.tifo[0], (int)closed[0], (int)closed[1],
            (int)s_t.phones, (int)s_t.stairs);
    exit(ok ? 0 : 1);
}

/* ---- the hooks ---- */

static void hi_start(void)
{
    static const char *const kKey[LEVELS] = { "people", "flags", "banners", "streamers", "tifo" };
    s_phones = strcmp(ModApi_Setting(SLUG, "phones", "on"), "off") != 0;
    for (int32_t i = 0; i < LEVELS; i++)
        s_on[i] = strcmp(ModApi_Setting(SLUG, kKey[i], "on"), "off") != 0;
    s_rng = mix((uint32_t)SDL_GetPerformanceCounter() ^ (uint32_t)time(NULL)) | 1u;
    s_ready = s_halfTime = 0;
    s_newest = 0;
    s_wanted = 1;
}

/* Is the match's palette up, and not black (a replay asked for before the kick-off fades it)? */
static int32_t lit(void)
{
    uint8_t r, g, b;
    ModApi_PaletteColour(ModApi_NearestColour(248, 248, 248), &r, &g, &b);
    return r + g + b > 450 || ModApi_MatchFrames() > 1500;
}

static void hi_frame(void)
{
    if (s_wanted && !s_ready && ModApi_MatchFrames() > 2 && lit()) {
        s_wanted = 0;
        get_ready();
    }
    if (!s_ready)
        return;
    if (s_test)
        test_frame();
    run_end(&s_end[0]);
    run_end(&s_end[1]);
}

static void hi_replay(int32_t first, int32_t fresh)
{
    (void)first; (void)fresh;
    draw_ends();
}

static void hi_init(void) { s_test = getenv("SWOS_HINCHADA_TEST") != NULL; }

/* The matchday mod: the flares at the start are the scripts' to light. */
int32_t Mods_IsOn(const char *slug);
int32_t Hinchada_LightsFlares(void) { return Mods_IsOn(SLUG) != 0; }

const ModDef ModDef_hinchada = {
    .slug = SLUG,
    .init = hi_init,
    .matchStart = hi_start,
    .matchFrame = hi_frame,
    .matchEvent = hi_event,
    .spritesBegin = draw_ends,
    .spritesEnd = light_ends,
    .replayFrameBegin = hi_replay,
    .pitchTint = hi_tint,
};
#endif
