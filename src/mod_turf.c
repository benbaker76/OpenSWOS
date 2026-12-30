/*
 * mod_turf.c -- the turf mod (bin/mods/turf): the grass flies. SDL builds; cosmetic (the picture
 * only: nothing here is match state, and its dice are its own), so online too.
 *
 * - A SLIDING TACKLE throws up turf: while a man slides (playerState PL_TACKLING, moving) bits of
 *   grass and earth fly from his feet, back and up, fall and land; and it leaves a SCAR on the
 *   pitch, a darker streak along his slide on the light layer (src/light_layer.c), which fades
 *   over a few minutes of play.
 * - A HARD KICK (DOS_EV_KICK with the ball leaving fast) kicks up a little burst where the ball
 *   was; a shot more than a pass.
 * Bits are drawn into the frame once its sprites are (spritesEnd): each the pitch's own green from
 * where it was torn up, tinted on the light layer to earth, dark or light grass (the palette has no
 * browns of its own to spare), a pixel of shade under it on the ground while it flies. They move
 * once a frame drawn, and only when the match moved on (a pause holds them where they are). A
 * re-simulated frame's kick (GGPO) is not kicked up again; a .SRP replay shows none.
 * - WEAR (0.2): the pitch wears as it is played on -- where the men run most (the goalmouths, the
 *   centre) the grass goes worn and brown over the match, patchy; on the light layer, only where
 *   the frame shows grass (the men and the lines keep their colours).
 * - MUD (0.2): on a muddy, wet or soft pitch a man who slides, falls or dives gets dirty -- blotches
 *   of mud on his kit (the light layer, only on his pixels) that stay for the match.
 * Under the 3D view the same goes to it: the bits as dots (View3D_Dot), wear and scars into the ground it
 * lays down (pitchTint), the mud as a mask over each man (Turf_Mud, include/turf.h).
 * Settings: `amount` low / normal / lots; `scars` on / off; `wear` off / normal / fast; `mud` on / off.
 *
 * SWOS_TURF_TEST=1 (with SWOS_MOD_MATCH_TEST=1): after a minute (five at most, if
 * the match had few tackles), PASS when tackles and kicks threw up bits that flew and landed, and the scars were drawn.
 */
#ifdef SWOS_SDL_BUILD
#include "festejos.h"
#include "mod_api.h"
#include "game_types.h"
#include "display.h"
#include "dos_sound.h"
#include "sprites.h"
#include "player_looks.h"
#include "turf.h"
#include "view3d.h"

#include <math.h>
#define MOD_FASTMATH_NAMES       /* (fminf & co inline: the per-pixel loops; include/mod_fastmath.h) */
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG "turf"
#define MAX_BITS 384
#define MAX_SCARS 48

extern volatile uintptr_t _frontbufferBasePtr;
extern int _screen_width, _screen_height;
extern Sprite _ballSprite;

typedef struct { float x, y, z, vx, vy, vz; int16_t life; uint8_t colour, tone, wide, landed; } Bit;
typedef struct { float x0, y0, x1, y1; uint32_t born; } Scar;

static Bit s_bit[MAX_BITS];
static int32_t s_nBits;
static Scar s_scar[MAX_SCARS];
static int32_t s_scarNext;
static float s_amount = 1.0f;
static int32_t s_scars = 1, s_test;
static uint32_t s_rng = 0x2545F491u, s_lastFrame, s_newestKick;
static struct { int32_t slideBits, kickBits, landed, scars, frames; uint32_t shotAt; int32_t shots; } s_testR;
extern void Platform_RequestScreenshot(void);
/* each sliding man's scar so far (by team and ordinal) */
static struct { int16_t team, ord; int32_t scar; uint32_t last; } s_slide[8];
/* the wear: a grid over the ground (8 world pixels a cell) */
#define WCELL 8
#define WW 88
#define WH 116
static float s_wear[WH][WW];
static float s_wearRate = 1.0f;
static int32_t s_mudOn = 1, s_heavy;
static float s_mud[2][11];              /* each man's mud, 0..1 (by team, the spritesTable slot) */
static uint8_t s_grassLut[256];
static int32_t s_wornStale = 1;

static float rnd(void)                  /* 0..1, our own dice: never the game's */
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFFFF) / 16777216.0f;
}

/* A bit's colour: the pitch's own grass where it was torn up (the frame's pixel there, one that is
 * green), tinted on the light layer by its tone -- earth, dark grass, light grass -- so it is the
 * pitch's green whatever the palette, never the palette's nearest to a colour it lacks. */
enum { TONE_EARTH, TONE_DARK, TONE_GRASS, TONE_LIGHT };
static const float kTone[4][3] = { { 0.62f, 0.46f, 0.30f }, { 0.68f, 0.76f, 0.58f }, { 1, 1, 1 }, { 0.10f, 0.12f, 0.04f } };

static int32_t is_grass(uint8_t i)
{
    uint8_t r, g, b;
    ModApi_PaletteColour(i, &r, &g, &b);
    return g > 40 && g >= r && g > b + 20;
}

static uint8_t s_grassSeen;

static uint8_t grass_at(float wx, float wy)
{
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    static const int8_t kTry[9][2] = { { 0, 0 }, { 4, 0 }, { -4, 0 }, { 0, 4 }, { 0, -4 }, { 7, 5 }, { -7, 5 }, { 7, -5 }, { -7, -5 } };
    float px, py;
    ModApi_LightFromWorld(wx, wy, &px, &py);
    for (int32_t i = 0; i < 9; i++) {
        const int32_t x = (int32_t)px + kTry[i][0], y = (int32_t)py + kTry[i][1];
        if (x < 0 || y < 0 || x >= _screen_width || y >= _screen_height)
            continue;
        const uint8_t c = fb[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x];
        if (is_grass(c))
            return s_grassSeen = c;
    }
    return ModApi_PitchTilted() ? s_grassSeen : 0;      /* (the 3D view sees past the frame) */
}

/* `n` bits from world x, y, thrown along dx, dy (a unit vector, or 0: all round) at `speed`. */
static void throw_up(float x, float y, float dx, float dy, int32_t n, float speed, int32_t *count)
{
    n = (int32_t)((float)n * s_amount + rnd());
    const uint8_t grass = grass_at(x, y);
    if (!grass)
        return;                         /* (not on the grass: a line, the goal mouth's mud is the pitch's) */
    for (int32_t i = 0; i < n && s_nBits < MAX_BITS; i++) {
        Bit *b = &s_bit[s_nBits++];
        const float a = rnd() * 6.2832f, spread = 0.55f + rnd() * 0.6f;
        b->x = x + (rnd() - 0.5f) * 3.0f;
        b->y = y + (rnd() - 0.5f) * 2.0f;
        b->z = 0.5f;
        b->vx = (dx * speed + cosf(a) * spread) * (0.6f + rnd() * 0.6f);
        b->vy = (dy * speed + sinf(a) * spread) * (0.6f + rnd() * 0.6f);
        b->vz = 0.9f + rnd() * 1.3f;
        b->life = (int16_t)(60 + rnd() * 50);
        const float t = rnd();
        b->colour = grass;
        b->tone = t < 0.38f ? TONE_EARTH : t < 0.62f ? TONE_DARK : t < 0.85f ? TONE_GRASS : TONE_LIGHT;
        b->wide = rnd() < 0.35f;
        b->landed = 0;
        if (count)
            (*count)++;
    }
}

static void slide(const Sprite *s)
{
    const float x = (float)s->x.raw / 65536.0f, y = (float)s->y.raw / 65536.0f;
    float dx = (float)s->deltaX.raw / 65536.0f, dy = (float)s->deltaY.raw / 65536.0f;
    const float sp = sqrtf(dx * dx + dy * dy);
    if (sp < 0.3f)
        return;
    dx /= sp;
    dy /= sp;
    /* turf from his feet, back the way he came and up */
    if ((ModApi_MatchFrames() & 1) == 0)
        throw_up(x - dx * 2.0f, y - dy * 2.0f, -dx, -dy, 3, 0.9f, s_test ? &s_testR.slideBits : NULL);
    if (!s_scars)
        return;
    /* the scar: one per slide, its far end following him */
    const uint32_t f = ModApi_MatchFrames();
    int32_t slot = -1, free_ = -1;
    for (int32_t i = 0; i < 8; i++) {
        if (s_slide[i].team == s->teamNumber && s_slide[i].ord == s->playerOrdinal && f - s_slide[i].last < 6)
            slot = i;
        else if (free_ < 0 && f - s_slide[i].last >= 6)
            free_ = i;
    }
    if (slot < 0) {
        if (free_ < 0)
            return;
        slot = free_;
        Scar *sc = &s_scar[s_scarNext];
        s_slide[slot].scar = s_scarNext;
        s_scarNext = (s_scarNext + 1) % MAX_SCARS;
        sc->x0 = sc->x1 = x;
        sc->y0 = sc->y1 = y;
        sc->born = f;
        s_slide[slot].team = s->teamNumber;
        s_slide[slot].ord = s->playerOrdinal;
        if (s_test) {
            s_testR.scars++;
            if (!s_testR.shotAt)
                s_testR.shotAt = f + 10;        /* (a picture of it, SWOS_SCREENSHOT_DIR) */
        }
    }
    s_slide[slot].last = f;
    s_scar[s_slide[slot].scar].x1 = x;
    s_scar[s_slide[slot].scar].y1 = y;
}

static int32_t turf_sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    (void)gfx; (void)x; (void)y;
    if (ModApi_InMatch() && !ModApi_InReplay() && (spr->teamNumber == 1 || spr->teamNumber == 2) &&
        spr->playerState == PL_TACKLING && ModApi_MatchFrames() != s_lastFrame)
        slide(spr);
    return 0;
}

static void turf_sound(uint8_t event, uint16_t arg)
{
    (void)arg;
    if (event != DOS_EV_KICK || !ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    if (f < s_newestKick)               /* (a re-simulated frame's: kicked up before) */
        return;
    s_newestKick = f;
    if (_ballSprite.z.raw > (4 << 16))  /* (a volley: no turf) */
        return;
    float dx = (float)_ballSprite.destX - (float)_ballSprite.x.raw / 65536.0f;
    float dy = (float)_ballSprite.destY - (float)_ballSprite.y.raw / 65536.0f;
    const float d = sqrtf(dx * dx + dy * dy);
    const int32_t speed = _ballSprite.speed;
    if (s_test && getenv("SWOS_TURF_SPEEDS"))
        fprintf(stderr, "[turf] kick speed %d z %d\n", (int)speed, (int)(_ballSprite.z.raw >> 16));
    if (speed < 1500 || d < 1.0f)
        return;                         /* (a soft pass: the grass stays) */
    /* (kick speeds: passes ~1,600-2,050, shots ~2,200) */
    const int32_t n = speed >= 2150 ? 7 : speed >= 1900 ? 3 : 1;
    if (s_test && n == 7 && !s_testR.shotAt)
        s_testR.shotAt = f + 5;
    throw_up((float)_ballSprite.x.raw / 65536.0f, (float)_ballSprite.y.raw / 65536.0f,
             -dx / d, -dy / d, n, 0.6f, s_test ? &s_testR.kickBits : NULL);
}

static void move_bits(void)
{
    int32_t w = 0;
    for (int32_t i = 0; i < s_nBits; i++) {
        Bit *b = &s_bit[i];
        if (!b->landed) {
            b->x += b->vx;
            b->y += b->vy;
            b->z += b->vz;
            b->vz -= 0.16f;
            b->vx *= 0.96f;
            b->vy *= 0.96f;
            if (b->z <= 0.0f) {
                b->z = 0.0f;
                b->landed = 1;
                if (s_test)
                    s_testR.landed++;
            }
        }
        if (--b->life > 0)
            s_bit[w++] = *b;
    }
    s_nBits = w;
}

extern TeamGeneralInfo _topTeamData, _bottomTeamData;

static void wear_add(float wx, float wy, float k)
{
    const int32_t cx = (int32_t)(wx / WCELL), cy = (int32_t)(wy / WCELL);
    for (int32_t dy = -1; dy <= 1; dy++)
        for (int32_t dx = -1; dx <= 1; dx++) {
            const int32_t x = cx + dx, y = cy + dy;
            if (x < 0 || y < 0 || x >= WW || y >= WH)
                continue;
            float *w = &s_wear[y][x];
            *w += k * (dx || dy ? 0.25f : 1.0f);
            if (*w > 1.5f)
                *w = 1.5f;
        }
}

/* Once a new match frame: the men's feet wear the ground; the heavy pitch's mud gets on them. */
static void wear_step(void)
{
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    for (int32_t t = 0; t < 2; t++) {
        Sprite **spr = (Sprite **)teams[t]->spritesTable;
        for (int32_t i = 0; spr && i < 11; i++) {
            const Sprite *m = spr[i];
            if (!m || !m->visible)
                continue;
            float wx = (float)m->x.raw / 65536.0f, wy = (float)m->y.raw / 65536.0f;
            Festejos_Feet(m, &wx, &wy);
            const int32_t st = m->playerState;
            if (s_wearRate > 0.0f)
                wear_add(wx, wy, s_wearRate * (st == PL_TACKLING ? 0.012f : m->isMoving ? 0.0016f : 0.00025f));
            if (s_mudOn && s_heavy) {
                const float k = st == PL_TACKLING ? 0.020f : st == PL_TACKLED || st == PL_DOWN ? 0.012f :
                                st == PL_GOALIE_DIVING_HIGH || st == PL_GOALIE_DIVING_LOW ? 0.025f : 0.0f;
                const int32_t ti = teams[t]->teamNumber == 2 ? 1 : 0;
                s_mud[ti][i] = fminf(s_mud[ti][i] + k * (s_heavy == 1 ? 1.0f : 0.6f), 1.0f);
            }
        }
    }
}

static float hash01(int32_t x, int32_t y)
{
    uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

static void draw_wear(int32_t lw, int32_t lh)
{
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    for (int32_t i = 0; i < 256; i++)
        s_grassLut[i] = (uint8_t)is_grass((uint8_t)i);
    float ox, oy;
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    const int32_t w = lw < _screen_width ? lw : _screen_width, h = lh < _screen_height ? lh : _screen_height;
    /* the picture's corner on the pitch (whole pixels), moved half a cell: each square between four
     * cells' middles is smooth between them, and one with no wear at its corners is passed over at
     * once -- most of the pitch */
    const int32_t wx0 = -(int32_t)floorf(ox), wy0 = -(int32_t)floorf(oy);
    enum { HALF = WCELL / 2 };
    for (int32_t y = 0; y < h; y++) {
        const int32_t wy = wy0 + y, j = (wy - HALF) >> 3;
        if (wy < 0 || wy >= WH * WCELL)
            continue;
        const uint8_t *row = fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
        const float fy = (float)((wy - HALF) & (WCELL - 1)) / (float)WCELL;
        const float *up = j >= 0 ? s_wear[j] : NULL, *down = j + 1 < WH ? s_wear[j + 1] : NULL;
        for (int32_t x = wx0 < 0 ? -wx0 : 0; x < w && wx0 + x < WW * WCELL; ) {
            const int32_t i = (wx0 + x - HALF) >> 3, at = (wx0 + x - HALF) & (WCELL - 1);
            const int32_t end = x + WCELL - at < w ? x + WCELL - at : w;
            const int32_t l = i >= 0, r = i + 1 < WW;
            const float v0 = (up && l ? up[i] : 0.0f) * (1.0f - fy) + (down && l ? down[i] : 0.0f) * fy;
            const float v1 = (up && r ? up[i + 1] : 0.0f) * (1.0f - fy) + (down && r ? down[i + 1] : 0.0f) * fy;
            if (v0 < 0.04f && v1 < 0.04f) {
                x = end;
                continue;
            }
            const float step = (v1 - v0) / (float)WCELL;
            float v = v0 + step * (float)at;
            for (; x < end && wx0 + x < WW * WCELL; x++, v += step) {
                if (v < 0.04f || !s_grassLut[row[x]])
                    continue;
                /* patchy: worn tufts, by the ground's own two-pixel grain */
                const float k = fminf(v * (0.55f + 0.9f * hash01((wx0 + x) >> 1, wy >> 1)), 1.0f) * 0.55f;
                ModApi_LightShadePixel(x, y, 1.0f - 0.22f * k, 1.0f - 0.38f * k, 1.0f - 0.62f * k);
                ModApi_LightGlowPixel(x, y, 0.07f * k, 0.035f * k, 0.0f);
            }
        }
    }
}

/* is he dirty there? (dx, dy from his feet; `man` his place, `t` his side) */
static int32_t muddy(int32_t man, int32_t t, float mud, int32_t dx, int32_t dy)
{
    const float low = (float)(dy + 12) / 12.0f;               /* 0 top .. 1 feet */
    return hash01(man * 31 + dx + t * 977, dy * 7 + (int32_t)(mud * 3.0f)) <= mud * (0.35f + 0.65f * low);
}

int32_t Turf_Mud(const Sprite *m, const SpriteGraphics *g, uint8_t *mask, int32_t stride)
{
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    int32_t n = 0;
    if (!s_mudOn || !s_heavy || !g || !g->sprData)
        return 0;
    for (int32_t t = 0; t < 2; t++) {
        Sprite **spr = (Sprite **)teams[t]->spritesTable;
        const int32_t ti = teams[t]->teamNumber == 2 ? 1 : 0;
        for (int32_t i = 0; spr && i < 11; i++) {
            if (spr[i] != m || s_mud[ti][i] < 0.05f)
                continue;
            for (int32_t dy = -11; dy <= 0; dy++)
                for (int32_t dx = -4; dx <= 4; dx++) {
                    const int32_t col = dx + g->centerX, row = dy + g->centerY;
                    if (col < 0 || row < 0 || col >= g->pixWidth || row >= g->nlines)
                        continue;
                    const uint8_t his = g->sprData[row * g->wquads * 16 + col];
                    if (his && his != 8 && muddy(i, t, s_mud[ti][i], dx, dy)) {
                        mask[row * stride + col] = 1;
                        n++;
                    }
                }
        }
    }
    return n;
}

/* (the Free kick carrier mod's: where it draws him, when not where he is) */
extern int32_t FreeKick_Where(const Sprite *s, float *x, float *y) __attribute__((weak));
extern volatile uintptr_t _spriteGraphicsPtr;
extern int32_t TunnelRoof_At(int32_t x, int32_t y) __attribute__((weak));     /* (tunnel_roof.c: under it) */
static void draw_mud(int32_t lw, int32_t lh)
{
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    TeamGeneralInfo *teams[2] = { &_topTeamData, &_bottomTeamData };
    for (int32_t t = 0; t < 2; t++) {
        Sprite **spr = (Sprite **)teams[t]->spritesTable;
        const int32_t ti = teams[t]->teamNumber == 2 ? 1 : 0;
        for (int32_t i = 0; spr && i < 11; i++) {
            const Sprite *m = spr[i];
            const float mud = s_mud[ti][i];
            if (!m || !m->visible || mud < 0.05f)
                continue;
            float px, py, mx = (float)m->x.raw / 65536.0f, my = (float)m->y.raw / 65536.0f;
            if (FreeKick_Where)
                FreeKick_Where(m, &mx, &my);
            const SpriteGraphics *g = m->imageIndex > 0 ? PlayerLooks_Graphics(m, ((SpriteGraphics **)_spriteGraphicsPtr)[m->imageIndex]) : NULL;
            int32_t dir;
            if (Festejos_Where(m, &mx, &my)) {
                g = Festejos_Frame(m, &dir);
                my += (float)m->z.raw / 65536.0f;
            }
            if (!g || !g->sprData)
                continue;
            ModApi_LightFromWorld(mx, my - (float)m->z.raw / 65536.0f, &px, &py);
            /* the legs, the shorts, the shirt's hem: dirtier lower down */
            for (int32_t dy = -11; dy <= 0; dy++)
                for (int32_t dx = -4; dx <= 4; dx++) {
                    const int32_t x = (int32_t)px + dx, y = (int32_t)py + dy;
                    if (x < 0 || y < 0 || x >= lw || y >= lh || x >= _screen_width || y >= _screen_height)
                        continue;
                    /* (his own pixels, seen: told by his picture, not by the grass, which is brown on a muddy pitch) */
                    const int32_t col = dx + g->centerX, row = dy + g->centerY;
                    const uint8_t his = col >= 0 && row >= 0 && col < g->pixWidth && row < g->nlines ? g->sprData[row * g->wquads * 16 + col] : 0;
                    if (!his || his == 8 || his != fb[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x]
                        || (TunnelRoof_At && TunnelRoof_At(x, y)))
                        continue;
                    if (!muddy(i, t, mud, dx, dy))
                        continue;
                    ModApi_LightShadePixel(x, y, 0.62f, 0.50f, 0.36f);
                }
        }
    }
}

/* ---- the 3D view ---- */

enum { GW = 672, GH = 880 };                        /* the whole pitch, as it lays it down */

static void tint(uint8_t *p, float r, float g, float b, float more)
{
    p[0] = (uint8_t)fminf((float)p[0] * r + 255.0f * 0.07f * more, 255.0f);
    p[1] = (uint8_t)fminf((float)p[1] * g + 255.0f * 0.035f * more, 255.0f);
    p[2] = (uint8_t)((float)p[2] * b);
}

/* the wear (worked out anew a band of rows a frame: it comes slowly) and the scars */
static void turf_tint(uint8_t *rgba, int32_t w, int32_t h)
{
    static uint8_t worn[GH][GW];
    static int32_t band;
    enum { BANDS = 16, HALF = WCELL / 2 };
    if (w != GW || h != GH || ModApi_InReplay())
        return;
    if (s_wearRate > 0.0f) {
        const int32_t all = s_wornStale;
        s_wornStale = 0;
        for (int32_t y = all ? 0 : band; y < GH; y += all ? 1 : BANDS) {
            const int32_t j = (y - HALF) >> 3;
            const float fy = (float)((y - HALF) & (WCELL - 1)) / (float)WCELL;
            const float *up = s_wear[j < 0 ? 0 : j], *down = s_wear[j + 1 < WH ? j + 1 : WH - 1];
            for (int32_t x = 0; x < GW; x++) {
                const int32_t i = (x - HALF) >> 3, l = i < 0 ? 0 : i, r = i + 1 < WW ? i + 1 : WW - 1;
                const float fx = (float)((x - HALF) & (WCELL - 1)) / (float)WCELL;
                const float v = (up[l] * (1 - fx) + up[r] * fx) * (1 - fy) + (down[l] * (1 - fx) + down[r] * fx) * fy;
                worn[y][x] = v < 0.04f ? 0 : (uint8_t)(fminf(v * (0.55f + 0.9f * hash01(x >> 1, y >> 1)), 1.0f) * 0.55f * 255.0f);
            }
        }
        band = (band + 1) % BANDS;
        for (int32_t y = 0; y < GH; y++)
            for (int32_t x = 0; x < GW; x++) {
                uint8_t *p = rgba + ((size_t)y * GW + x) * 4;
                if (!worn[y][x] || p[1] <= 40 || p[1] < p[0] || p[1] <= p[2] + 20)      /* (is_grass) */
                    continue;
                const float k = (float)worn[y][x] / 255.0f;
                tint(p, 1.0f - 0.22f * k, 1.0f - 0.38f * k, 1.0f - 0.62f * k, k);
            }
    }
    const uint32_t f = ModApi_MatchFrames();
    for (int32_t i = 0; s_scars && i < MAX_SCARS; i++) {
        const Scar *sc = &s_scar[i];
        if (!sc->born || f - sc->born > 9000)
            continue;
        const float vx = sc->x1 - sc->x0, vy = sc->y1 - sc->y0, len = sqrtf(vx * vx + vy * vy);
        if (len < 2.0f)
            continue;
        const float k = 0.20f * (1.0f - (float)(f - sc->born) / 9000.0f), a = len * 0.5f + 1.5f;
        const float cx = (sc->x0 + sc->x1) * 0.5f, cy = (sc->y0 + sc->y1) * 0.5f + 1.0f;
        for (int32_t y = (int32_t)(cy - a - 2); y <= (int32_t)(cy + a + 2); y++)
            for (int32_t x = (int32_t)(cx - a - 2); x <= (int32_t)(cx + a + 2); x++) {
                const float ux = (((float)x - cx) * vx + ((float)y - cy) * vy) / len / a;
                const float uy = (((float)y - cy) * vx - ((float)x - cx) * vy) / len / 2.2f;
                if (x >= 0 && y >= 0 && x < GW && y < GH && ux * ux + uy * uy <= 1.0f)
                    tint(rgba + ((size_t)y * GW + x) * 4, 1.0f - k * 0.9f, 1.0f - k, 1.0f - k * 1.2f, 0.0f);
            }
    }
}

static void bits_3d(void)
{
    for (int32_t i = 0; i < s_nBits; i++) {
        const Bit *b = &s_bit[i];
        uint8_t c[4] = { 0, 0, 0, 255 };
        static const uint8_t kShade[4] = { 0, 0, 0, 64 };
        ModApi_PaletteColour(b->colour, &c[0], &c[1], &c[2]);
        for (int32_t j = 0; j < 3; j++)
            c[j] = b->tone == TONE_LIGHT ? (uint8_t)fminf((float)c[j] + 255.0f * kTone[TONE_LIGHT][j], 255.0f)
                                         : (uint8_t)((float)c[j] * kTone[b->tone][j]);
        if (b->z > 0.5f)
            View3D_Dot(b->x, b->y, 0.0f, 1.0f, 1.0f, kShade, 0);
        View3D_Dot(b->x, b->y, b->z, b->wide ? 2.0f : 1.0f, 1.0f, c, 0);
    }
}

static void draw(void)
{
    if (ModApi_PitchTilted()) {
        bits_3d();
        return;
    }
    int32_t lw, lh;
    const int32_t light = ModApi_LightSize(&lw, &lh);
    const uint32_t f = ModApi_MatchFrames();
    /* the scars, under everything: a darker streak, fading over ~3 minutes of play */
    if (light && s_wearRate > 0.0f)
        draw_wear(lw, lh);
    if (light && s_mudOn && s_heavy)
        draw_mud(lw, lh);
    if (light && s_scars)
        for (int32_t i = 0; i < MAX_SCARS; i++) {
            const Scar *sc = &s_scar[i];
            if (!sc->born || f - sc->born > 9000)
                continue;
            float ax, ay, bx, by;
            ModApi_LightFromWorld(sc->x0, sc->y0, &ax, &ay);
            ModApi_LightFromWorld(sc->x1, sc->y1, &bx, &by);
            const float vx = bx - ax, vy = by - ay, len = sqrtf(vx * vx + vy * vy);
            if (len < 2.0f || ax < -60 || ay < -60 || ax > lw + 60 || ay > lh + 60)
                continue;
            const float k = 0.20f * (1.0f - (float)(f - sc->born) / 9000.0f);
            ModApi_LightShadeEllipse((ax + bx) * 0.5f, (ay + by) * 0.5f + 1.0f, len * 0.5f + 1.5f, 2.2f,
                                     atan2f(vy, vx), 0.8f, 1.0f - k * 0.9f, 1.0f - k, 1.0f - k * 1.2f);
        }
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    for (int32_t i = 0; i < s_nBits; i++) {
        const Bit *b = &s_bit[i];
        float gx, gy;
        ModApi_LightFromWorld(b->x, b->y, &gx, &gy);
        const int32_t sx = (int32_t)floorf(gx), sy = (int32_t)floorf(gy - b->z);
        if (light && b->z > 0.5f)
            ModApi_LightShadePixel((int32_t)floorf(gx), (int32_t)floorf(gy), 0.75f, 0.75f, 0.78f);
        for (int32_t k = 0; k <= b->wide; k++) {
            const int32_t px = sx + k;
            if (px < 0 || sy < 0 || px >= _screen_width || sy >= _screen_height)
                continue;
            fb[(size_t)sy * FRONTBUFFER_ROW_STRIDE_BYTES + px] = b->colour;
            if (!light)
                continue;
            if (b->tone == TONE_LIGHT)
                ModApi_LightGlowPixel(px, sy, kTone[TONE_LIGHT][0], kTone[TONE_LIGHT][1], kTone[TONE_LIGHT][2]);
            else if (b->tone != TONE_GRASS)
                ModApi_LightShadePixel(px, sy, kTone[b->tone][0], kTone[b->tone][1], kTone[b->tone][2]);
        }
    }
}

static void turf_end(void)
{
    if (!ModApi_InMatch() || ModApi_InReplay())
        return;
    const uint32_t f = ModApi_MatchFrames();
    if (f != s_lastFrame) {             /* (the match moved on: a pause holds them) */
        s_lastFrame = f;
        move_bits();
        wear_step();
        if (s_test && s_testR.shotAt && f >= s_testR.shotAt) {
            s_testR.shotAt = 0;
            if (s_testR.shots++ < 12)
                Platform_RequestScreenshot();
        }
    }
    draw();
}

static void turf_start(void)
{
    const char *a = ModApi_Setting(SLUG, "amount", "normal");
    s_amount = strcmp(a, "low") == 0 ? 0.5f : strcmp(a, "lots") == 0 ? 2.0f : 1.0f;
    s_scars = strcmp(ModApi_Setting(SLUG, "scars", "on"), "off") != 0;
    const char *w = ModApi_Setting(SLUG, "wear", "normal");
    s_wearRate = strcmp(w, "off") == 0 ? 0.0f : strcmp(w, "fast") == 0 ? 3.0f : 1.0f;
    if (getenv("SWOS_TURF_WEAR_FAST"))
        s_wearRate = 12.0f;
    s_mudOn = strcmp(ModApi_Setting(SLUG, "mud", "on"), "off") != 0;
    const int32_t pt = ModApi_PitchType();          /* 1 muddy, 2 wet, 3 soft */
    s_heavy = pt == 1 ? 1 : pt == 2 || pt == 3 ? 2 : 0;
    if (getenv("SWOS_TURF_MUDDY"))
        s_heavy = 1;
    memset(s_wear, 0, sizeof s_wear);
    s_wornStale = 1;
    memset(s_mud, 0, sizeof s_mud);
    s_nBits = 0;
    memset(s_scar, 0, sizeof s_scar);
    memset(s_slide, 0, sizeof s_slide);
    s_scarNext = 0;
    s_lastFrame = s_newestKick = 0;
}

/* the man coming on is clean (the mud is kept by his place in the team) */
static void turf_event(const ModMatchEvent *e)
{
    if (e->kind == MODEVENT_SUBSTITUTION && (e->team == 0 || e->team == 1) && e->player >= 0 && e->player < 11)
        s_mud[e->team][e->player] = 0.0f;
}

/* (the test: it goes, and only his) */
static int32_t test_substitution(void)
{
    ModMatchEvent e;
    memset(&e, 0, sizeof e);
    e.kind = MODEVENT_SUBSTITUTION;
    e.team = 1;
    e.player = 4;
    s_mud[1][4] = s_mud[1][5] = s_mud[0][4] = 0.5f;
    turf_event(&e);
    return s_mud[1][4] == 0.0f && s_mud[1][5] == 0.5f && s_mud[0][4] == 0.5f;
}

static void turf_frame(void)
{
    if (!s_test)
        return;
    /* (a minute at least; then till there were tackles enough, five minutes at most) */
    if (++s_testR.frames < 3000)
        return;
    const int32_t seen = s_testR.slideBits > 8 && s_testR.kickBits > 20 && s_testR.landed > 40 && s_testR.scars > 0;
    if (seen || s_testR.frames >= 15000) {
        const int32_t subs = test_substitution();
        const int32_t ok = seen && subs;
        fprintf(stdout, "TURF TEST %s: %d bits from slides, %d from kicks, %d landed, %d scars, a substitution %s\n",
                ok ? "PASS" : "FAIL", (int)s_testR.slideBits, (int)s_testR.kickBits, (int)s_testR.landed,
                (int)s_testR.scars, subs ? "right" : "WRONG");
        exit(ok ? 0 : 1);
    }
}

static void turf_init(void)
{
    s_test = getenv("SWOS_TURF_TEST") != NULL;
}

const ModDef ModDef_turf = {
    .slug = SLUG,
    .init = turf_init,
    .matchStart = turf_start,
    .matchFrame = turf_frame,
    .matchEvent = turf_event,
    .soundEvent = turf_sound,
    .spriteDraw = turf_sprite,
    .spritesEnd = turf_end,
    .pitchTint = turf_tint,
};
#endif
