/*
 * mod_floodlights.c -- the floodlights mod (bin/mods/floodlights): a night match under four
 * floodlight towers, one off each corner of the pitch. SDL builds; cosmetic (the picture only),
 * so online too. Drawn on the light layer (src/light_layer.c, docs/RENDERING.md "The light
 * layer"): smooth, in true colour, on either presenter, and under retrotv's or paletteq's shader.
 *
 * - SHADOWS. Every player's frame carries his drop shadow in colour 8 at his feet (one sun, high to
 *   the left). It is taken out of the frame as it is drawn (spriteDraw: the pixels set to 0, put
 *   back once the frame is drawn, as the booked mod does) and in its place each tower casts one:
 *   a soft shade from his feet straight AWAY from that tower, longer the farther he is from it (a
 *   man under a tower has a short shadow from it, long ones from the other three), lighter for the
 *   far towers. Where two cross the ground is darker again. The ball's shadow sprite (1069), four
 *   small ones.
 * - NIGHT. The picture shaded by where each pixel is on the ground: the pitch lit (a little
 *   darker and cooler than day, more light near each tower), beyond its lines -- the track, the
 *   stands -- dark; white (lines, nets, the adverts' letters) keeping its light, as painted lines
 *   glow under floodlights.
 * - THE TIME OF DAY (`time`): night; day (the sun's one soft shadow in place of the game's hard
 *   one); sunset (golden light, long shadows, the towers on); cycle -- the match's own clock: the
 *   afternoon sun at kick-off swinging round and down, golden by half time, the towers switching on
 *   one by one with a flicker, dusk, and night in the second half (extra time stays night).
 * - 0.4: the goals (posts and crossbar), the corner flags and the referee cast shadows too; the
 *   stands' shadow takes a STADIUM's shape (stands()).
 * Settings: `time` night / day / sunset / cycle / random; `shadows` light / normal / dark; `stands`; `stadium`
 * classic / sansiro / maracana / bombonera / wembley / azteca / random (SWOS_FLOODLIGHTS_STADIUM for a
 * run). (0.1's `night` off reads as day.) SWOS_FLOODLIGHTS_TIME=...: to look at one.
 *
 * 0.7: `style` pixel / smooth: the shadows in flat tones with a hard edge, or soft as they were.
 *
 * SWOS_FLOODLIGHTS_TEST=1 (with SWOS_MOD_MATCH_TEST=1): after a minute, PASS when shadows were cast
 * from every tower and no colour-8 shadow pixel was left in a drawn frame. SWOS_SCREENSHOT_DIR +
 * SWOS_SCREENSHOT_INTERVAL to see it (the captures carry the light layer).
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"
#include "display.h"
#include "mods.h"
#include "floodlights.h"

#include <SDL.h>

#include <math.h>
#define MOD_FASTMATH_NAMES       /* (fminf & co inline: the per-pixel loops; include/mod_fastmath.h) */
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SLUG "floodlights"
#define SHADOW_COLOUR 8
#define NET_SHADOW 3                    /* (the match palette's black: the goal net's shadow) */
#define SPR_BALL_SHADOW 1069
#define SPR_CORNER_FLAG0 1070           /* (src/adverts.c: the flag's frames from here) */
#define SPR_GOAL_TOP 1091               /* the goals' fronts: at the left post's foot on the goal line */
#define SPR_GOAL_BOTTOM 1092

extern volatile uintptr_t _frontbufferBasePtr;
extern int _menu_draw_x_offset, _screen_width, _screen_height;

/* The towers, in pitch coordinates (the lines: x 81..590, y 129..769), and the lit ground. */
static const float kTower[4][2] = { { 50, 95 }, { 622, 95 }, { 50, 803 }, { 622, 803 } };
#define LIT_X0 73.0f
#define LIT_X1 598.0f
#define LIT_Y0 121.0f
#define LIT_Y1 777.0f

enum { TIME_NIGHT, TIME_DAY, TIME_SUNSET, TIME_CYCLE };
static int32_t s_time = TIME_NIGHT, s_timeRandom;
static float s_shadow = 0.30f;          /* one tower's shadow at its darkest: the ground times 1 - this */
static int32_t s_stands = 1;            /* the stands' shadow on the pitch (in the sun) */

/* The ground's shape for the stands' shadow (`stadium`): the stand's height round the pitch, and
 * towers. The picture's stands are the game's; only the shadow they cast takes the shape. */
enum { ST_CLASSIC, ST_SANSIRO, ST_MARACANA, ST_BOMBONERA, ST_WEMBLEY, ST_AZTECA, ST_COUNT, ST_RANDOM = ST_COUNT };
static int32_t s_stadiumSet = ST_CLASSIC, s_stadium = ST_CLASSIC;
static const char *const kStadium[ST_COUNT + 1] = { "classic", "sansiro", "maracana", "bombonera", "wembley",
                                                     "azteca", "random" };

/* The light now: the sun (its shadows' direction on the ground, length and strength), the
 * ambient's colour by day, how far into night (N: 0 day .. 1 night) and the towers' lamps (F: 0
 * off .. 1 full). Set each frame drawn by the time of day (sky()), eased so a change is smooth. */
static struct { float dirX, dirY, len, sun, amb[3], N, F; } S;
static int32_t s_eased;
static int32_t s_test;
static struct { int32_t shadows, leftover, frames, lit; } s_testR;

/* The frame whose shadow pixels are 0 now, to put back. */
/* the grass's own colours (the match palette's greens) */
static int32_t is_turf(uint8_t c)       /* the grass's own colours (the match palette's greens) */
{
    uint8_t r, g, b;
    ModApi_PaletteColour(c, &r, &g, &b);
    return g > 100 && g >= r && b < 60;
}

/* this frame's sprites' rectangles (picture), for untile_goal_shadows to leave alone */
static struct { int16_t x, y, w, h; } s_rects[96];
static int32_t s_nRects;
static struct { SpriteGraphics *g; uint16_t at[2048]; int32_t n; } s_taken, s_takenBlack;

static void put_back(void)
{
    if (s_takenBlack.g) {
        for (int32_t i = 0; i < s_takenBlack.n; i++)
            s_takenBlack.g->sprData[s_takenBlack.at[i]] = NET_SHADOW;
        s_takenBlack.g = NULL;
        s_takenBlack.n = 0;
    }
    if (s_taken.g) {
        for (int32_t i = 0; i < s_taken.n; i++)
            s_taken.g->sprData[s_taken.at[i]] = SHADOW_COLOUR;
        s_taken.g = NULL;
        s_taken.n = 0;
    }
}

/* `style` pixel: the shadows as a pixel artist would draw them -- flat tones with a hard edge, a
 * second, darker one where two cross, on the ground alone and never over a man. Gathered while the
 * sprites are drawn, put on the picture once everyone is in it. */
static int32_t s_pixel = 1;
#define PXW 1024
#define PXH 400
enum { BY_LAMP, BY_SUN, BALL_BY_SUN, CROSSED };  /* a pixel's four: the darkest of each, 1/255, and ... */
static uint8_t s_tone[PXH][PXW][4];     /* ... CROSSED: 1 more than one there, 2 more than one lamp's */
/* Inside a stand's shadow no sun is left to cast another: a man's stops at its edge, only what
 * reaches past it onto the lit grass is seen. The ball keeps this much of its own, which tells how
 * high it is; so does everything in `style` smooth, whose shadows are not cut a pixel at a time. */
#define IN_SHADE 0.25f
static struct { int32_t x0, y0, x1, y1; } s_toned = { PXW, PXH, -1, -1 };
static int32_t s_late;                  /* spritesEnd has been: a figure drawn after it has its own turn */

/* One flat shadow from ax, ay to bx, by, `r` its half width: a pole's (round ends) or a man's (an
 * oval). Its ends on whole pixels, so it holds still while he does. */
static void tone_line(float ax, float ay, float bx, float by, float r, int32_t oval, float k, int32_t from)
{
    bx = ax + roundf(bx - ax);
    by = ay + roundf(by - ay);
    const float vx = bx - ax, vy = by - ay, l2 = vx * vx + vy * vy, l = sqrtf(l2);
    const float cx = (ax + bx) * 0.5f, cy = (ay + by) * 0.5f, ux = l > 0.0f ? vx / l : 1.0f, uy = l > 0.0f ? vy / l : 0.0f;
    const uint8_t tone = (uint8_t)(fminf(roundf(k * 20.0f) / 20.0f, 0.9f) * 255.0f);    /* (in twentieths) */
    int32_t x0 = (int32_t)floorf(fminf(ax, bx) - r), x1 = (int32_t)ceilf(fmaxf(ax, bx) + r);
    int32_t y0 = (int32_t)floorf(fminf(ay, by) - r), y1 = (int32_t)ceilf(fmaxf(ay, by) + r);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > _screen_width - 1) x1 = _screen_width - 1;
    if (y1 > _screen_height - 1) y1 = _screen_height - 1;
    if (x1 > PXW - 1) x1 = PXW - 1;
    if (y1 > PXH - 1) y1 = PXH - 1;
    if (x0 > x1 || y0 > y1 || !tone)
        return;
    for (int32_t y = y0; y <= y1; y++)
        for (int32_t x = x0; x <= x1; x++) {
            const float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float u = dx * ux + dy * uy, v = dy * ux - dx * uy;
            if (oval) {
                u /= l * 0.5f + r;
                v /= r;
                if (u * u + v * v >= 1.0f)
                    continue;
            } else {
                u = fmaxf(fabsf(u) - l * 0.5f, 0.0f);
                if (u * u + v * v >= r * r)
                    continue;
            }
            uint8_t *t = s_tone[y][x];
            if (t[BY_LAMP] | t[BY_SUN] | t[BALL_BY_SUN])
                t[CROSSED] |= from == BY_LAMP && t[BY_LAMP] ? 3 : 1;
            if (tone > t[from])
                t[from] = tone;
        }
    if (x0 < s_toned.x0) s_toned.x0 = x0;
    if (y0 < s_toned.y0) s_toned.y0 = y0;
    if (x1 > s_toned.x1) s_toned.x1 = x1;
    if (y1 > s_toned.y1) s_toned.y1 = y1;
}

/* (tunnel_roof.c: the tunnel's roof, over who goes in, and over his shadow) */
extern int32_t TunnelRoof_At(int32_t x, int32_t y) __attribute__((weak));
extern void TunnelRoof_Over(void) __attribute__((weak));
static void tones_out(void)
{
    ModApi_LightGroundOnly(1);
    for (int32_t y = s_toned.y0; y <= s_toned.y1; y++)
        for (int32_t x = s_toned.x0; x <= s_toned.x1; x++) {
            uint8_t *t = s_tone[y][x];
            uint32_t any;
            if (x + 3 <= s_toned.x1) {          /* (most of it is bare: four at a time) */
                uint64_t four[2];
                memcpy(four, t, 16);
                if (!(four[0] | four[1])) {
                    x += 3;
                    continue;
                }
            }
            memcpy(&any, t, 4);
            if (!any)
                continue;
            const float lamp = (float)t[BY_LAMP] / 255.0f, man = (float)t[BY_SUN] / 255.0f, ball = (float)t[BALL_BY_SUN] / 255.0f;
            const int32_t crossed = t[CROSSED];
            memset(t, 0, 4);
            float k;
            if (ModApi_LightSunBlocked(x, y))
                k = fmaxf(fminf(lamp * (crossed & 2 ? 1.6f : 1.0f), 0.8f), ball * IN_SHADE);
            else
                k = fminf(fmaxf(lamp, fmaxf(man, ball)) * (crossed ? 1.6f : 1.0f), 0.8f);
            if (k > 0.0f && !(TunnelRoof_At && TunnelRoof_At(x, y)))
                ModApi_LightShadePixel(x, y, 1.0f - k, 1.0f - k, 1.0f - k * 0.85f);
        }
    ModApi_LightGroundOnly(0);
    s_toned.x0 = PXW;
    s_toned.y0 = PXH;
    s_toned.x1 = s_toned.y1 = -1;
}

/* What is left of the sun's shadow of what stands at picture px, py, `style` smooth (pixel: tones_out,
 * a pixel at a time). */
float Floodlights_StandShade(float x, float y);
static float in_shade(float px, float py)
{
    float ox, oy;
    if (s_pixel)
        return 1.0f;
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    return 1.0f - (1.0f - IN_SHADE) * Floodlights_StandShade(px - ox, py - oy);
}

/* Four shadows from a point on the ground at picture px, py: `len` the shadow of a man (scaled by
 * each tower's distance), `wide` its half width, `sunBy` BY_SUN or the ball's. */
static void cast(float px, float py, float len, float wide, int32_t sunBy)
{
    if (S.sun > 0.01f) {                /* the sun's: one, long when it is low */
        const float l = len * S.len, k = s_shadow * 1.25f * S.sun * in_shade(px, py);
        if (s_pixel)
            tone_line(px, py, px + S.dirX * l, py + S.dirY * l, fmaxf(wide * 0.8f, 0.8f), wide > 1.0f, k, sunBy);
        else
            ModApi_LightShadeEllipse(px + S.dirX * l * 0.5f, py + S.dirY * l * 0.5f, l * 0.5f + wide, wide,
                                 atan2f(S.dirY, S.dirX), 0.7f, 1.0f - k, 1.0f - k * 0.95f, 1.0f - k * 0.8f);
    }
    if (S.F < 0.01f)
        return;
    for (int32_t t = 0; t < 4; t++) {
        float tx, ty;
        ModApi_LightFromWorld(kTower[t][0], kTower[t][1], &tx, &ty);
        float vx = px - tx, vy = py - ty;
        const float d = sqrtf(vx * vx + vy * vy);
        if (d < 1.0f)
            continue;
        vx /= d;
        vy /= d;
        const float l = len * fminf(fmaxf(0.45f + d / 420.0f, 0.45f), 2.2f);
        const float k = s_shadow * (1.15f - 0.45f * fminf(d / 750.0f, 1.0f)) * S.F * (0.35f + 0.65f * S.N);
        if (s_pixel) {
            const float in = wide > 1.0f ? 0.85f : 1.0f;   /* (four of them, hard: each a little less) */
            tone_line(px, py, px + vx * l * in, py + vy * l * in, fmaxf(wide * 0.62f, 0.8f), wide > 1.0f, k * 0.8f, BY_LAMP);
            continue;
        }
        ModApi_LightShadeEllipse(px + vx * l * 0.5f, py + vy * l * 0.5f, l * 0.5f + wide, wide,
                                 atan2f(vy, vx), 0.7f, 1.0f - k, 1.0f - k, 1.0f - k * 0.85f);
    }
}

/* What is level and off the ground, between picture points px[0], py[0] and px[1], py[1]: a light's
 * shadow of a point h up is at the end of the shadow of a pole h high, `len` cast()'s. `r` its half
 * width, `dark` how dark beside a man's. */
static void bar_shadow(const float px[2], const float py[2], float len, float r, float dark)
{
    for (int32_t L = 0; L < 5; L++) {
        float vx, vy, l, k;
        if (L == 0) {
            if (S.sun <= 0.01f)
                continue;
            vx = S.dirX;
            vy = S.dirY;
            l = len * S.len;
            k = s_shadow * 1.25f * S.sun * in_shade((px[0] + px[1]) * 0.5f, py[0]);
        } else {
            if (S.F < 0.01f)
                continue;
            float tx, ty;
            ModApi_LightFromWorld(kTower[L - 1][0], kTower[L - 1][1], &tx, &ty);
            const float mx = (px[0] + px[1]) * 0.5f, my = (py[0] + py[1]) * 0.5f;
            vx = mx - tx;
            vy = my - ty;
            const float d = sqrtf(vx * vx + vy * vy);
            if (d < 1.0f)
                continue;
            vx /= d;
            vy /= d;
            l = len * fminf(fmaxf(0.45f + d / 420.0f, 0.45f), 2.2f);
            k = s_shadow * (1.15f - 0.45f * fminf(d / 750.0f, 1.0f)) * S.F * (0.35f + 0.65f * S.N);
        }
        const float ax = px[0] + vx * l, ay = py[0] + vy * l, bx = px[1] + vx * l, by = py[1] + vy * l;
        if (s_pixel) {
            tone_line(ax, ay, bx, by, r, 0, k * dark, L == 0 ? BY_SUN : BY_LAMP);
            continue;
        }
        const float n = fmaxf(fabsf(bx - ax), fabsf(by - ay));
        const float ang = atan2f(by - ay, bx - ax);
        ModApi_LightShadeEllipse((ax + bx) * 0.5f, (ay + by) * 0.5f, n * 0.5f + r, r + 0.1f, ang, 0.5f,
                                 1.0f - k * dark, 1.0f - k * dark * 0.95f, 1.0f - k * dark * 0.8f);
    }
}

/* A goal's shadow: its two posts' and, between their tips, the crossbar's -- for each light, the
 * bar `GOAL_H` up lands where a man's head's shadow would (at the end of his). World x0 (the left
 * post) and the goal line's y. */
#define GOAL_W 72.0f
#define GOAL_H 20.0f
#define GOAL_LINE_BOTTOM 769.0f
static void goal_shadow(float x0, float lineY, int32_t top)
{
    const float len = GOAL_H * 0.5f;    /* (cast(): a man 15 high is 7.5) */
    if (!top)
        lineY = GOAL_LINE_BOTTOM;       /* (that sprite's own y is behind its net) */
    float px[2], py[2];
    for (int32_t i = 0; i < 2; i++) {
        ModApi_LightFromWorld(x0 + 1.0f + (float)i * (GOAL_W - 2.0f), lineY, &px[i], &py[i]);
        cast(px[i], py[i], len, 0.8f, BY_SUN);
    }
    bar_shadow(px, py, len, 0.8f, 0.8f);
}

extern int32_t BallBoys_HideBall(void) __attribute__((weak));   /* (the Matchday mod's, when it is in the build) */
extern Sprite _refereeSprite;
static int32_t fl_sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    put_back();                         /* (the frame before is drawn by now) */
    if (ModApi_PitchTilted())
        return 0;                       /* (the 3D view draws him, and Floodlights_Shadows) */
    if (!ModApi_InMatch() || !gfx || !gfx->sprData)
        return 0;
    SpriteGraphics *g = (SpriteGraphics *)gfx;
    if (s_nRects < (int32_t)(sizeof s_rects / sizeof s_rects[0]) && spr->imageIndex != SPR_GOAL_TOP &&
        spr->imageIndex != SPR_GOAL_BOTTOM) {
        s_rects[s_nRects].x = (int16_t)(*x + _menu_draw_x_offset);
        s_rects[s_nRects].y = *y;
        s_rects[s_nRects].w = g->pixWidth;
        s_rects[s_nRects].h = g->nlines;
        s_nRects++;
    }
    const float fx = (float)(*x + _menu_draw_x_offset), fy = (float)*y;
    if (spr->imageIndex == SPR_BALL_SHADOW) {
        if (BallBoys_HideBall && BallBoys_HideBall())
            return 1;                   /* (the ball is out of the picture: in a ball boy's arms) */
        cast(fx + g->centerX + 0.5f, fy + g->centerY + 0.5f, 3.0f, 1.6f, BALL_BY_SUN);
        if (s_test)
            s_testR.shadows++;
        return 1;                       /* (its four instead of it) */
    }
    if (spr->imageIndex >= SPR_CORNER_FLAG0 && spr->imageIndex < SPR_CORNER_FLAG0 + 8) {
        cast(fx + g->centerX + 0.5f, fy + g->centerY + 0.5f, 6.0f, 0.7f, BY_SUN);    /* (the pole: its flag's frame) */
        return 0;
    }
    if (spr->imageIndex == SPR_GOAL_TOP || spr->imageIndex == SPR_GOAL_BOTTOM) {
        goal_shadow((float)spr->x.s.i, (float)spr->y.s.i, spr->imageIndex == SPR_GOAL_TOP);
        /* the goal's own shadow in its picture (black at night: the steps beside it, the stripes
         * in the net) out for the game's draw, as the tiles' are (untile_goal_shadows) */
        const int32_t pitch = g->wquads * 16;
        s_taken.g = g;
        for (int32_t r = 0; r < g->nlines; r++)
            for (int32_t c = 0; c < g->pixWidth; c++) {
                const int32_t at = r * pitch + c;
                if (g->sprData[at] == SHADOW_COLOUR && s_taken.n < (int32_t)(sizeof s_taken.at / sizeof s_taken.at[0])) {
                    s_taken.at[s_taken.n++] = (uint16_t)at;
                    g->sprData[at] = 0;
                }
            }
        /* and its net's shadow: black rows with nothing above and below them in the picture */
        s_takenBlack.g = g;
        s_takenBlack.n = 0;
        for (int32_t r = 1; r + 1 < g->nlines; r++)
            for (int32_t c = 0; c < g->pixWidth; c++) {
                const int32_t at = r * pitch + c;
                const uint8_t up = g->sprData[at - pitch], dn = g->sprData[at + pitch];
                if (g->sprData[at] == NET_SHADOW && (!up || is_turf(up)) && (!dn || is_turf(dn)) &&
                    s_takenBlack.n < (int32_t)(sizeof s_takenBlack.at / sizeof s_takenBlack.at[0]))
                    s_takenBlack.at[s_takenBlack.n++] = (uint16_t)at;
            }
        /* (the row above's colour: its grass, or nothing -- the tiles' grass under it) */
        for (int32_t i = s_takenBlack.n - 1; i >= 0; i--) {
            const int32_t at = s_takenBlack.at[i];
            const uint8_t up = g->sprData[at - pitch];
            g->sprData[at] = up == NET_SHADOW ? 0 : up;
        }
        return 0;
    }
    if (spr->teamNumber != 1 && spr->teamNumber != 2 && spr != &_refereeSprite)
        return 0;
    /* his own shadow out of the frame for the game's draw */
    const int32_t pitch = g->wquads * 16;
    s_taken.g = g;
    for (int32_t r = 0; r < g->nlines; r++)
        for (int32_t c = 0; c < g->pixWidth; c++) {
            const int32_t at = r * pitch + c;
            if (g->sprData[at] == SHADOW_COLOUR && s_taken.n < (int32_t)(sizeof s_taken.at / sizeof s_taken.at[0])) {
                s_taken.at[s_taken.n++] = (uint16_t)at;
                g->sprData[at] = 0;
            }
        }
    cast(fx + g->centerX + 0.5f, fy + g->centerY + 0.5f, 7.5f, 2.4f, BY_SUN);
    if (s_test) {
        s_testR.shadows++;
        for (int32_t i = 0; i < pitch * g->nlines; i++)
            s_testR.leftover += g->sprData[i] == SHADOW_COLOUR;
    }
    return 0;
}

/* The game's own goal shadow (and the dark dither of its net) is in the pitch's tiles, in the
 * shadow colour: under the mod's own goal shadow it was a second one, the old one (tester, round
 * 2). On the frame as drawn (spritesEnd: the tiles are blitted in after spritesBegin, a buffer at a
 * time), around each goal every shadow-coloured pixel outside the sprites takes its neighbour's colour,
 * and the net's black shadow rows the grass's: the old shadow gone, the net lighter. */


static int32_t in_sprite(int32_t x, int32_t y)
{
    for (int32_t i = 0; i < s_nRects; i++)
        if (x >= s_rects[i].x && y >= s_rects[i].y && x < s_rects[i].x + s_rects[i].w && y < s_rects[i].y + s_rects[i].h)
            return 1;
    return 0;
}

static void untile_goal_shadows(void)
{
    uint8_t *fb = (uint8_t *)_frontbufferBasePtr;
    /* (between the hoardings, y 89..95 and 809..815: their black is no shadow) */
    static const float box[2][4] = { { 286.0f, 97.0f, 452.0f, 140.0f }, { 286.0f, 758.0f, 452.0f, 808.0f } };
    for (int32_t g = 0; g < 2; g++) {
        float ax, ay, bx, by;
        ModApi_LightFromWorld(box[g][0], box[g][1], &ax, &ay);
        ModApi_LightFromWorld(box[g][2], box[g][3], &bx, &by);
        const int32_t x0 = ax < 0 ? 0 : (int32_t)ax, y0 = ay < 0 ? 0 : (int32_t)ay;
        const int32_t x1 = bx > _screen_width ? _screen_width : (int32_t)bx, y1 = by > _screen_height ? _screen_height : (int32_t)by;
        for (int32_t y = y0; y < y1; y++) {
            uint8_t *row = fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
            for (int32_t x = x0; x < x1; x++) {
                if ((row[x] == NET_SHADOW || row[x] == SHADOW_COLOUR) && in_sprite(x, y))
                    continue;           /* (a man, the ball: theirs) */
                if (row[x] == NET_SHADOW && y > 0 && y + 1 < _screen_height) {
                    /* the net's shadow: black rows between rows of grass (the posts' and the bar's
                     * black edges have black or the net beside them, and stay) */
                    const uint8_t up = row[x - FRONTBUFFER_ROW_STRIDE_BYTES], dn = row[x + FRONTBUFFER_ROW_STRIDE_BYTES];
                    if (is_turf(up))
                        ModApi_LightGroundPaint(x, y, up);
                    else if (is_turf(dn))
                        ModApi_LightGroundPaint(x, y, dn);
                    continue;
                }
                if (row[x] != SHADOW_COLOUR || y == 0 || y + 1 >= _screen_height)
                    continue;
                /* the grass beside it, never anything else (a left neighbour taken blindly carried a
                 * post's black along the whole row) */
                const uint8_t up = row[x - FRONTBUFFER_ROW_STRIDE_BYTES], dn = row[x + FRONTBUFFER_ROW_STRIDE_BYTES];
                const uint8_t rt = x + 1 < _screen_width ? row[x + 1] : SHADOW_COLOUR, lf = x > 0 ? row[x - 1] : SHADOW_COLOUR;
                if (is_turf(up))
                    ModApi_LightGroundPaint(x, y, up);
                else if (is_turf(dn))
                    ModApi_LightGroundPaint(x, y, dn);
                else if (is_turf(rt))
                    ModApi_LightGroundPaint(x, y, rt);
                else if (is_turf(lf))
                    ModApi_LightGroundPaint(x, y, lf);
            }
        }
    }
}

/* A figure another mod draws itself, out of the sprites' draw (the Referee mod's officials): its
 * shadow taken out of its picture and the lights' cast instead, as for the players -- Begin before
 * the mod draws it, End after (tester, round 2: the referee kept the old shadow). Wx, wy: his feet. */
static struct { SpriteGraphics *g; uint16_t at[160]; int32_t n; } s_fig;

void Floodlights_FigureEnd(void)
{
    if (s_fig.g) {
        for (int32_t i = 0; i < s_fig.n; i++)
            s_fig.g->sprData[s_fig.at[i]] = SHADOW_COLOUR;
        s_fig.g = NULL;
    }
    if (s_late)                         /* (he is in the picture now: his shadow round him) */
        tones_out();
}

int32_t Floodlights_FigureBegin(SpriteGraphics *g, float wx, float wy)
{
    Floodlights_FigureEnd();
    if (!Mods_IsOn(SLUG) || !ModApi_InMatch() || !g || !g->sprData)
        return 0;
    const int32_t pitch = g->wquads * 16;
    s_fig.g = g;
    s_fig.n = 0;
    for (int32_t r = 0; r < g->nlines; r++)
        for (int32_t c = 0; c < g->pixWidth; c++) {
            const int32_t at = r * pitch + c;
            if (g->sprData[at] == SHADOW_COLOUR && s_fig.n < (int32_t)(sizeof s_fig.at / sizeof s_fig.at[0])) {
                s_fig.at[s_fig.n++] = (uint16_t)at;
                g->sprData[at] = 0;
            }
        }
    float px, py;
    ModApi_LightFromWorld(wx, wy, &px, &py);
    cast(px + 0.5f, py + 0.5f, 7.5f, 2.4f, BY_SUN);
    if (s_nRects < (int32_t)(sizeof s_rects / sizeof s_rects[0])) {     /* (untile_goal_shadows leaves him alone) */
        s_rects[s_nRects].x = (int16_t)(px + 0.5f - (float)g->centerX);
        s_rects[s_nRects].y = (int16_t)(py + 0.5f - (float)g->centerY);
        s_rects[s_nRects].w = g->pixWidth;
        s_rects[s_nRects].h = g->nlines;
        s_nRects++;
    }
    return 1;
}

/* The same for a ball another mod draws (Matchday's ball boys'): 1, its shadows cast; 0, not on. */
int32_t Floodlights_BallShadow(float wx, float wy)
{
    if (!Mods_IsOn(SLUG) || !ModApi_InMatch())
        return 0;
    float px, py;
    ModApi_LightFromWorld(wx, wy, &px, &py);
    cast(px + 0.5f, py + 0.5f, 3.0f, 1.6f, BALL_BY_SUN);
    return 1;
}

/* And for a flat thing another mod carries or lays on the grass (Medics' stretcher): `half` its half
 * length, level, `lift` pixels up, over world wx, wy. */
int32_t Floodlights_BoardShadow(float wx, float wy, float half, float lift)
{
    if (!Mods_IsOn(SLUG) || !ModApi_InMatch())
        return 0;
    float px[2], py[2];
    ModApi_LightFromWorld(wx - half, wy, &px[0], &py[0]);
    ModApi_LightFromWorld(wx + half, wy, &px[1], &py[1]);
    bar_shadow(px, py, lift * 0.5f, 3.0f, 1.0f);
    if (s_nRects < (int32_t)(sizeof s_rects / sizeof s_rects[0])) {     /* (untile_goal_shadows leaves it alone) */
        s_rects[s_nRects].x = (int16_t)(px[0] - 5.0f);
        s_rects[s_nRects].y = (int16_t)(py[0] - 12.0f);
        s_rects[s_nRects].w = (int16_t)(2.0f * half + 10.0f);
        s_rects[s_nRects].h = 16;
        s_nRects++;
    }
    return 1;
}

static void fl_begin(void)
{
    put_back();
    s_nRects = 0;
    s_late = 0;
}

static inline float smooth01(float a, float b, float v)
{
    float t = (v - a) / (b - a);
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    return t * t * (3.0f - 2.0f * t);
}

/* The pitch's light under the towers on: where a point is, nothing else -- worked out once on a
 * 4-pixel world grid (the costly part: four towers a pixel), each pixel smoothed between. */
enum { G = 4, WX0 = -96, WY0 = -96, WCW = 216, WCH = 264 };
static const float *lamp_grid(void)
{
    static float onW[WCW * WCH];
    static int32_t made;
    if (!made) {
        for (int32_t gy = 0; gy < WCH; gy++)
            for (int32_t gx = 0; gx < WCW; gx++) {
                const float wx = (float)(WX0 + gx * G), wy = (float)(WY0 + gy * G);
                const float inside = fminf(fminf(wx - LIT_X0, LIT_X1 - wx), fminf(wy - LIT_Y0, LIT_Y1 - wy));
                const float lit = smooth01(-10.0f, 6.0f, inside);
                float pool = 0.0f;
                for (int32_t t = 0; t < 4; t++) {
                    const float dx = wx - kTower[t][0], dy = wy - kTower[t][1];
                    const float q = 1.0f / (1.0f + (dx * dx + dy * dy) / (230.0f * 230.0f));
                    pool = q > pool ? q : pool;
                }
                onW[gy * WCW + gx] = 0.34f + (0.62f + 0.22f * pool - 0.34f) * lit;
            }
        made = 1;
    }
    return onW;
}

/* Night, over the whole picture: by where each pixel is on the ground. */
static void night(void)
{
    int32_t w, h;
    if (!ModApi_LightSize(&w, &h))
        return;
    float ox, oy;                       /* the picture's 0,0 on the pitch */
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    ox = -ox;
    oy = -oy;
    if (TunnelRoof_Over)                /* (who is under it: not a white less in it) */
        TunnelRoof_Over();
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    uint8_t lum[256];                   /* the palette's darkest channel: white keeps its light */
    for (int32_t i = 0; i < 256; i++) {
        uint8_t r, g, b;
        ModApi_PaletteColour((uint8_t)i, &r, &g, &b);
        lum[i] = r < g ? (r < b ? r : b) : (g < b ? g : b);
    }
    const float *onW = lamp_grid();
    float whiteOf[256];
    for (int32_t i = 0; i < 256; i++)
        whiteOf[i] = smooth01(184.0f, 235.0f, (float)lum[i]);
    /* A pixel's shade is a + b x its light: the light smooth between the grid's points, so a row is
     * worked out at them and walked between; only a white pixel (a line, a shirt) has its own. */
    const float N = S.N, F = S.F, floorL = 0.30f + 0.62f * F;
    const float a[3] = { S.amb[0] * (1.0f - N), S.amb[1] * (1.0f - N), S.amb[2] * (1.0f - N) };
    const float b[3] = { 0.88f * N, 0.94f * N, 1.04f * N };
    static const float kDither[4][4] = { { 0.31f, 0.56f, 0.38f, 0.63f }, { 0.69f, 0.44f, 0.75f, 0.50f },
                                         { 0.41f, 0.66f, 0.34f, 0.59f }, { 0.78f, 0.53f, 0.72f, 0.47f } };
    const int32_t wx0 = (int32_t)floorf(ox) - WX0, wy0 = (int32_t)floorf(oy) - WY0;    /* (whole pixels) */
    const int32_t n = w < _screen_width ? (w < 1024 ? w : 1024) : (_screen_width < 1024 ? _screen_width : 1024);
    for (int32_t y = 0; y < h && y < _screen_height; y++) {
        const uint8_t *row = fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
        static float out[3 * 1024];
        const int32_t gy = (wy0 + y) >> 2;
        const float fy = (float)((wy0 + y) & (G - 1)) / (float)G;
        const int32_t in = gy >= 0 && gy < WCH - 1;
        const float *c = in ? &onW[gy * WCW] : NULL;
        float *o = out;
        for (int32_t x = 0; x < n; ) {
            const int32_t gx = (wx0 + x) >> 2, at = (wx0 + x) & (G - 1);
            float l0 = 0.34f, l1 = 0.34f;
            if (in && gx >= 0 && gx < WCW - 1) {
                l0 = c[gx] + (c[gx + WCW] - c[gx]) * fy;
                l1 = c[gx + 1] + (c[gx + 1 + WCW] - c[gx + 1]) * fy;
            }
            /* night: the lit pitch (brighter near the towers, by how much they are on) and the
             * dark beyond; the towers off, the pitch as dark as beyond it but for a little sky */
            const float step = (l1 - l0) * F / (float)G;
            float smooth = 0.30f + (l0 - 0.30f) * F + step * (float)at;
            for (int32_t k = at; k < G && x < n; k++, x++, o += 3, smooth += step) {
                const float white = whiteOf[row[x]];
                /* (pixel: where it falls off, round the pitch, it does in flat steps, their edges a
                 * dither fixed to the ground) */
                const float light = s_pixel && smooth < 0.60f ? floorf(smooth * 14.0f + kDither[(wy0 + y) & 3][(wx0 + x) & 3]) / 14.0f : smooth;
                const float v = white > 0.0f ? light + (fmaxf(light, floorL) - light) * white : light;
                o[0] = a[0] + v * b[0];
                o[1] = a[1] + v * b[1];
                o[2] = a[2] + v * b[2];
            }
        }
        ModApi_LightShadeRow(0, y, n, out);
    }
    if (s_test)
        s_testR.lit++;
}

/* The time of day now, 0 (the afternoon's start) .. 1 (night), for a match's minute and frame. */
static float day_time(void)
{
    switch (s_time) {
    case TIME_DAY:    return 0.10f;
    case TIME_SUNSET: return 0.47f;
    case TIME_NIGHT:  return 1.0f;
    default: {
        /* the clock: 0..90 (and extra time, night), the frames between its minutes smoothing it */
        static int32_t lastMinute = -1;
        static uint32_t minuteFrame;
        const int32_t m = ModApi_MatchMinute();
        const uint32_t f = ModApi_MatchFrames();
        if (m != lastMinute) {
            lastMinute = m;
            minuteFrame = f;
        }
        const float within = fminf((float)(f - minuteFrame) / 120.0f, 1.0f);   /* (~a game minute at 5 min) */
        return fminf(((float)m + within) / 90.0f, 1.0f);
    }
    }
}

static float lerpf(float a, float b, float t) { return a + (b - a) * t; }

/* The sun, sky and lamps at time t (day_time):
 *   0.00-0.35 afternoon: the sun from the left and high, swinging round and down; white light
 *   0.35-0.52 golden hour: long shadows, warm light; the towers switch on at ~0.44, one by one
 *   0.52-0.64 dusk: the sun gone, the sky blue and darker
 *   0.64-     night under the towers */
static void sky(void)
{
    const float t = day_time();
    float az = lerpf(-2.4f, -0.2f, fminf(t / 0.55f, 1.0f));      /* the sun's bearing: shadows the other way */
    float elev = lerpf(50.0f, 4.0f, fminf(t / 0.55f, 1.0f));     /* degrees above the horizon */
    float sun = 1.0f - smooth01(0.48f, 0.58f, t);
    float N = smooth01(0.50f, 0.66f, t);
    float warm = smooth01(0.30f, 0.46f, t) * (1.0f - smooth01(0.52f, 0.60f, t));
    float blue = smooth01(0.50f, 0.62f, t);
    float amb[3];
    amb[0] = lerpf(1.0f, 1.0f, warm) * lerpf(1.0f, 0.62f, blue);
    amb[1] = lerpf(1.0f, 0.86f, warm) * lerpf(1.0f, 0.66f, blue);
    amb[2] = lerpf(1.0f, 0.66f, warm) * lerpf(1.0f, 0.84f, blue);
    /* the lamps: each tower on at its own moment, a flicker as it warms */
    float F = 0.0f;
    if (s_time == TIME_NIGHT || s_time == TIME_SUNSET)
        F = 1.0f;
    else if (s_time == TIME_CYCLE) {
        for (int32_t k = 0; k < 4; k++) {
            const float on = smooth01(0.44f + 0.012f * (float)k, 0.47f + 0.012f * (float)k, t);
            const float flick = on > 0.05f && on < 0.95f && ((ModApi_MatchFrames() >> 2) + (uint32_t)k * 3) % 5 == 0 ? 0.4f : 1.0f;
            F += on * flick * 0.25f;
        }
    }
    if (s_time == TIME_NIGHT) {
        sun = 0.0f;
        N = 1.0f;
        amb[0] = amb[1] = amb[2] = 1.0f;
    }
    const float tanE = tanf(elev * 3.14159265f / 180.0f);
    const float len = fminf(1.0f / fmaxf(tanE, 0.05f) * 0.55f, 3.2f);   /* 1 = the game's own shadow at 60 degrees */
    const float target[9] = { -cosf(az), -sinf(az), len, sun, amb[0], amb[1], amb[2], N, F };
    float *now[9] = { &S.dirX, &S.dirY, &S.len, &S.sun, &S.amb[0], &S.amb[1], &S.amb[2], &S.N, &S.F };
    for (int32_t i = 0; i < 9; i++)     /* eased: no jump at a minute's turn (the lamps' flicker kept) */
        *now[i] = s_eased && i != 8 ? lerpf(*now[i], target[i], 0.08f) : target[i];
    s_eased = 1;
}

/* The stands' shadow: in the sun, a point of the pitch is in shade when, looking from it toward the
 * sun, some part of the ground (a stand, a tower) stands higher than the sun's rays there -- a height
 * field marched along the ray. Each `stadium` its own shape: the game's box (fronts at the surround,
 * ~34 high), San Siro (higher, its four round corner towers), the Maracana (an oval: a curved shadow),
 * La Bombonera (three steep stands and its flat, tall fourth side), old Wembley (rounded ends, the twin
 * towers behind one goal), the Azteca (a steep bowl). Worked out on a 4-pixel grid, smoothed between. */
static int32_t sq_inside(float x, float y, float a, float b, float p)   /* (a superellipse about the centre) */
{
    const float u = fabsf(x - 336.0f) / a, v = fabsf(y - 449.0f) / b;
    return p == 2.0f ? u * u + v * v < 1.0f : powf(u, p) + powf(v, p) < 1.0f;
}

static float tower(float x, float y, float cx, float cy, float r, float h)
{
    const float dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy < r * r ? h : 0.0f;
}

/* The ground's height at world x, y (0 on the pitch and its surround). */
static float ground_h(float x, float y)
{
    const int32_t box = x < 56.0f || x > 616.0f || y < 103.0f || y > 795.0f;
    switch (s_stadium) {
    case ST_SANSIRO: {
        float h = box ? 44.0f : 0.0f;
        static const float c[4][2] = { { 38, 86 }, { 634, 86 }, { 38, 812 }, { 634, 812 } };
        for (int32_t i = 0; i < 4; i++)
            h = fmaxf(h, tower(x, y, c[i][0], c[i][1], 26.0f, 78.0f));
        return h;
    }
    case ST_MARACANA:
        return sq_inside(x, y, 365.0f, 460.0f, 2.0f) ? 0.0f : 36.0f;
    case ST_BOMBONERA:
        if (x > 616.0f)
            return 74.0f;               /* (the flat side: boxes, sheer and tall) */
        return box ? 50.0f : 0.0f;
    case ST_WEMBLEY: {
        float h = sq_inside(x, y, 290.0f, 362.0f, 3.2f) ? 0.0f : 30.0f;
        h = fmaxf(h, tower(x, y, 290.0f, 62.0f, 13.0f, 96.0f));
        h = fmaxf(h, tower(x, y, 382.0f, 62.0f, 13.0f, 96.0f));
        return h;
    }
    case ST_AZTECA:
        return sq_inside(x, y, 300.0f, 390.0f, 4.0f) ? 0.0f : 56.0f;
    default:
        return box ? 34.0f : 0.0f;
    }
}

/* ground_h by 4-pixel squares, made once a ground (a curve's powf at every step of every ray was most
 * of the march's cost): a square's height, or EDGE where its corners differ -- there ground_h itself
 * is asked. And the highest there is: no shadow is longer than its. */
enum { HX0 = -440, HY0 = -440, HW = 390, HH = 446, EDGE = 255 };
static uint8_t s_height[HW * HH];
static float s_highest;
static int32_t s_heightOf = -1;

static void make_heights(void)
{
    static uint8_t rows[2][HW + 1];     /* the corners above and below */
    s_highest = 0.0f;
    for (int32_t j = 0; j <= HH; j++) {
        uint8_t *now = rows[j & 1];
        const uint8_t *up = rows[!(j & 1)];
        for (int32_t i = 0; i <= HW; i++) {
            now[i] = (uint8_t)ground_h((float)(HX0 + i * 4), (float)(HY0 + j * 4));
            s_highest = fmaxf(s_highest, (float)now[i]);
        }
        for (int32_t i = 0; j > 0 && i < HW; i++)
            s_height[(j - 1) * HW + i] = up[i] == up[i + 1] && up[i] == now[i] && up[i] == now[i + 1] ? up[i] : EDGE;
    }
    s_heightOf = s_stadium;
}

static inline float height_at(float x, float y)
{
    const int32_t i = (int32_t)((x - (float)HX0) * 0.25f), j = (int32_t)((y - (float)HY0) * 0.25f);
    if (x < (float)HX0 || y < (float)HY0 || i >= HW || j >= HH || s_height[j * HW + i] == EDGE)
        return ground_h(x, y);
    return (float)s_height[j * HW + i];
}

/* The shade of each 4-pixel cell of the world for one place of the sun: worked out when first
 * looked at and kept. As the sun moves the next one is made a few rows a frame while the last is
 * drawn, then they change places: made at once, it held a frame for as long as a whole one takes. */
enum { SG = 4, SWX0 = -96, SWY0 = -96, SWW = 216, SWH = 264, SLICES = 10 };
typedef struct { float cell[SWW * SWH]; float dirX, dirY, len; } SunMap;
static SunMap s_sunMap[2];
static int32_t s_sunNow, s_sunMade, s_sunRow = -1;

static void sun_map_set(SunMap *m)
{
    m->dirX = S.dirX;
    m->dirY = S.dirY;
    m->len = S.len;
    for (int32_t i = 0; i < SWW * SWH; i++)
        m->cell[i] = -1.0f;
}

static float sun_shade(SunMap *m, int32_t gx, int32_t gy)
{
    if (gx < 0 || gy < 0 || gx >= SWW || gy >= SWH)
        return 0.0f;
    float *memo = &m->cell[gy * SWW + gx];
    if (*memo >= 0.0f)
        return *memo;
    const float wx = (float)(SWX0 + gx * SG), wy = (float)(SWY0 + gy * SG);
    const float soft = 6.0f, step = 3.0f, reach = s_highest * m->len + soft * 0.5f;
    float in = 0.0f;
    if (ground_h(wx, wy) <= 0.0f)       /* (on a stand: the game's own picture) */
        for (float d = step; d <= reach; d += step) {
            const float hh = height_at(wx - m->dirX * d, wy - m->dirY * d);
            if (hh > 0.0f) {
                in = fmaxf(in, fminf((hh * m->len - d) / soft + 0.5f, 1.0f));
                if (in >= 1.0f)
                    break;
            }
        }
    *memo = in;
    return in;
}

static void stands(void)
{
    if (S.sun < 0.02f || !s_stands)
        return;
    int32_t w, h;
    if (!ModApi_LightSize(&w, &h))
        return;
    enum { MAXC = 200 };
    const int32_t gw = w / SG + 2, gh = h / SG + 2;
    if (gw > MAXC || gh > MAXC)
        return;
    if (s_heightOf != s_stadium) {
        make_heights();
        s_sunMade = 0;
    }
    if (!s_sunMade || !s_eased) {       /* (a new match: its own sun from its first frame) */
        sun_map_set(&s_sunMap[s_sunNow]);
        s_sunMade = 1;
        s_sunRow = -1;
    }
    float ox, oy;                       /* (world 0, 0 on the picture) */
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    /* the grid's first point: the world's cell at or before the picture's corner */
    const int32_t wx = -(int32_t)floorf(ox) - SWX0, wy = -(int32_t)floorf(oy) - SWY0;
    const int32_t gx0 = wx >> 2, gy0 = wy >> 2;
    SunMap *now = &s_sunMap[s_sunNow], *next = &s_sunMap[!s_sunNow];
    if (s_sunRow < 0 && (fabsf(now->dirX - S.dirX) > 0.004f || fabsf(now->dirY - S.dirY) > 0.004f ||
                         fabsf(now->len - S.len) > 0.004f)) {
        sun_map_set(next);
        s_sunRow = 0;
    }
    if (s_sunRow >= 0) {
        for (int32_t r = 0; r < gh / SLICES + 1 && s_sunRow < gh; r++, s_sunRow++)
            for (int32_t cx = 0; cx < gw; cx++)
                sun_shade(next, gx0 + cx, gy0 + s_sunRow);
        if (s_sunRow >= gh) {
            s_sunRow = -1;
            s_sunNow = !s_sunNow;
            now = next;
        }
    }
    static float grid[MAXC * MAXC * 3];
    const float k = s_shadow * 1.15f * S.sun;
    if (s_pixel) {                      /* (a hard edge: in the shade or out of it) */
        static const float tint[3] = { 1.0f, 0.95f, 0.8f };
        for (int32_t cy = 0; cy < gh; cy++)
            for (int32_t cx = 0; cx < gw; cx++)
                grid[cy * gw + cx] = k * sun_shade(now, gx0 + cx, gy0 + cy);
        ModApi_LightSun(LIGHT_SUN_BLOCKS);      /* (no cloud's shadow in it: Skies) */
        ModApi_LightShadeBands(SG, gx0 * SG - wx, gy0 * SG - wy, gw, gh, grid, k, tint, 1);
        ModApi_LightSun(LIGHT_SUN_ANY);
        return;
    }
    int32_t any = 0;
    for (int32_t cy = 0; cy < gh; cy++) {
        float *g = grid + cy * gw * 3;
        for (int32_t cx = 0; cx < gw; cx++, g += 3) {
            const float m = k * sun_shade(now, gx0 + cx, gy0 + cy);
            any |= m > 0.0f;
            g[0] = 1.0f - m;
            g[1] = 1.0f - m * 0.95f;
            g[2] = 1.0f - m * 0.8f;
        }
    }
    if (any)
        ModApi_LightShadeGrid(SG, gx0 * SG - wx, gy0 * SG - wy, gw, gh, grid);
}

/* The sun's strength now, 0 (night) .. 1, for what it lights in other mods (Skies' clouds); 1 with
 * this mod off: the game's own afternoon. */
float Floodlights_Sun(void)
{
    return Mods_IsOn(SLUG) && s_eased ? S.sun : 1.0f;
}

/* Where the sun throws what is `h` px off the ground, and how strongly, 0 .. 1: 0 with no sun, or with
 * this mod off (the Goal Nets' shade, to fall as the posts'). */
float Floodlights_SunCast(float h, float *vx, float *vy)
{
    if (!Mods_IsOn(SLUG) || !s_eased || S.sun < 0.02f)
        return 0.0f;
    *vx = roundf(S.dirX * S.len * h * 0.5f);
    *vy = roundf(S.dirY * S.len * h * 0.5f);
    return S.sun;
}

/* How much of the sun a stand keeps from world x, y now, 0 .. 1: no cloud's shadow falls there (Skies). */
float Floodlights_StandShade(float x, float y)
{
    if (!Mods_IsOn(SLUG) || !s_stands || !s_eased || !s_sunMade || S.sun < 0.02f)
        return 0.0f;
    return sun_shade(&s_sunMap[s_sunNow], ((int32_t)floorf(x) - SWX0) >> 2, ((int32_t)floorf(y) - SWY0) >> 2);
}

/* ---- the 3D view (include/floodlights.h): the same light on a pitch another mod lays down ---- */
static int32_t s_tilted;                /* this frame: the 3D view's, sky() and its sun map made for it */

/* The stands' shade, all of the pitch's (stands() makes the picture's part), as many rows a frame. */
static void tilted_stands(void)
{
    if (S.sun < 0.02f || !s_stands)
        return;
    if (s_heightOf != s_stadium) {
        make_heights();
        s_sunMade = 0;
    }
    if (!s_sunMade) {
        sun_map_set(&s_sunMap[s_sunNow]);
        s_sunMade = 1;
        s_sunRow = -1;
    }
    const SunMap *now = &s_sunMap[s_sunNow];
    if (s_sunRow < 0 && (fabsf(now->dirX - S.dirX) > 0.004f || fabsf(now->dirY - S.dirY) > 0.004f ||
                         fabsf(now->len - S.len) > 0.004f)) {
        sun_map_set(&s_sunMap[!s_sunNow]);
        s_sunRow = 0;
    }
    if (s_sunRow < 0)
        return;
    for (int32_t r = 0; r < 8 && s_sunRow < SWH; r++, s_sunRow++)
        for (int32_t gx = 0; gx < SWW; gx++)
            sun_shade(&s_sunMap[!s_sunNow], gx, s_sunRow);
    if (s_sunRow >= SWH) {
        s_sunRow = -1;
        s_sunNow = !s_sunNow;
    }
}

int32_t Floodlights_Lit(void) { return Mods_IsOn(SLUG) && s_tilted && s_eased; }

void Floodlights_LightAt(float wx, float wy, float rgb[3])
{
    int32_t gx = (int32_t)floorf((wx - (float)WX0) / (float)G), gy = (int32_t)floorf((wy - (float)WY0) / (float)G);
    gx = gx < 0 ? 0 : gx >= WCW ? WCW - 1 : gx;
    gy = gy < 0 ? 0 : gy >= WCH ? WCH - 1 : gy;
    const float v = 0.30f + (lamp_grid()[gy * WCW + gx] - 0.30f) * S.F;     /* (night()'s) */
    const float k = s_shadow * 1.15f * S.sun * Floodlights_StandShade(wx, wy);
    static const float lamp[3] = { 0.88f, 0.94f, 1.04f }, tint[3] = { 1.0f, 0.95f, 0.8f };
    for (int32_t c = 0; c < 3; c++)
        rgb[c] = fm_clamp01((S.amb[c] * (1.0f - S.N) + v * lamp[c] * S.N) * (1.0f - k * tint[c]));
}

int32_t Floodlights_Shadows(float wx, float wy, float out[5][3])
{
    int32_t n = 0;
    if (S.sun > 0.01f) {                /* (cast()'s: a man 15 high has one 7.5 long, times the light's) */
        out[n][0] = S.dirX * S.len * 0.5f;
        out[n][1] = S.dirY * S.len * 0.5f;
        out[n][2] = s_shadow * 1.25f * S.sun * (1.0f - Floodlights_StandShade(wx, wy));
        n += out[n][2] > 0.01f;
    }
    for (int32_t t = 0; t < 4 && S.F >= 0.01f; t++) {
        const float vx = wx - kTower[t][0], vy = wy - kTower[t][1], d = sqrtf(vx * vx + vy * vy);
        if (d < 1.0f)
            continue;
        const float l = 0.5f * fminf(0.45f + d / 420.0f, 2.2f);
        out[n][0] = vx / d * l;
        out[n][1] = vy / d * l;
        out[n][2] = s_shadow * 0.8f * (1.15f - 0.45f * fminf(d / 750.0f, 1.0f)) * S.F * (0.35f + 0.65f * S.N);
        n++;
    }
    return n;
}

static void fl_end(void)
{
    put_back();
    s_late = 1;
    s_tilted = ModApi_PitchTilted();
    if (s_tilted) {                     /* (its picture is made when it is shown: Floodlights_LightAt) */
        sky();
        tilted_stands();
        return;
    }
    if (!ModApi_InMatch() && !ModApi_InReplay()) {
        tones_out();
        return;                         /* (a replay: its night and sky too; the game's own shadows) */
    }
    if (_frontbufferBasePtr && ModApi_InMatch())
        untile_goal_shadows();          /* (on the frame as drawn: the tiles come in after spritesBegin) */
    sky();
    stands();
    tones_out();                        /* (after the stands: none of the sun's in their shade) */
    if (S.N > 0.001f || S.amb[0] < 0.999f || S.amb[1] < 0.999f || S.amb[2] < 0.999f || S.F > 0.001f)
        night();
}

static void read_settings(void)
{
    const char *k = ModApi_Setting(SLUG, "shadows", "normal");
    s_shadow = strcmp(k, "light") == 0 ? 0.20f : strcmp(k, "dark") == 0 ? 0.42f : 0.30f;
    const char *t = getenv("SWOS_FLOODLIGHTS_TIME");
    if (!t)
        t = ModApi_Setting(SLUG, "time", "random");
    s_timeRandom = strcmp(t, "random") == 0;     /* (drawn at the kick-off; a replay from VIEW: night) */
    s_time = strcmp(t, "day") == 0 ? TIME_DAY : strcmp(t, "sunset") == 0 ? TIME_SUNSET :
             strcmp(t, "cycle") == 0 ? TIME_CYCLE : TIME_NIGHT;
    /* (the 0.1 setting: night off was day) */
    if (strcmp(ModApi_Setting(SLUG, "night", "on"), "off") == 0 && s_time == TIME_NIGHT)
        s_time = TIME_DAY;
    s_stands = strcmp(ModApi_Setting(SLUG, "stands", "on"), "off") != 0;
    s_pixel = strcmp(ModApi_Setting(SLUG, "style", "pixel"), "smooth") != 0;
    const char *st = getenv("SWOS_FLOODLIGHTS_STADIUM");
    if (!st)
        st = ModApi_Setting(SLUG, "stadium", "random");
    s_stadiumSet = ST_CLASSIC;
    for (int32_t i = 0; i <= ST_COUNT; i++)
        if (strcmp(st, kStadium[i]) == 0)
            s_stadiumSet = i;
    s_stadium = s_stadiumSet == ST_RANDOM ? ST_CLASSIC : s_stadiumSet;
    s_eased = 0;
}

/* 0 .. n - 1, a match's own: the picture only, so the clock will do. (Mixed: the clock's own top bits are
 * the same for a minute after the game starts, and the first match was always the same one.) */
static uint32_t dice(uint32_t n)
{
    static uint32_t s;
    uint32_t h = (s += 0x9e3779b9u) ^ (uint32_t)SDL_GetPerformanceCounter() ^ (uint32_t)time(NULL);
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return (h ^ (h >> 16)) % n;
}

static void fl_start(void)
{
    read_settings();
    if (s_timeRandom && !s_test) {      /* (the test: at night) */
        static const int32_t kDry[8] = { TIME_NIGHT, TIME_NIGHT, TIME_NIGHT, TIME_DAY, TIME_DAY, TIME_SUNSET, TIME_CYCLE, TIME_CYCLE };
        /* (no sun through the rain or the snow: a pitch that has them is played under the towers) */
        s_time = ModApi_PitchType() >= 0 && ModApi_PitchType() <= 3 ? TIME_NIGHT : kDry[dice(8)];
    }
    if (s_stadiumSet == ST_RANDOM) {
        s_stadium = (int32_t)dice(ST_COUNT);
    }
    fprintf(stderr, "[floodlights] this match: time %s, stadium %s\n", s_time == TIME_DAY ? "day" : s_time == TIME_SUNSET ?
            "sunset" : s_time == TIME_CYCLE ? "cycle" : "night", kStadium[s_stadium]);
    s_taken.g = NULL;
    s_taken.n = 0;
}

static void fl_frame(void)
{
    if (!s_test)
        return;
    static int32_t until;
    if (!until) {
        const char *v = getenv("SWOS_FLOODLIGHTS_TEST_FRAMES");
        until = v && atoi(v) > 0 ? atoi(v) : 3000;
    }
    if (++s_testR.frames == until) {
        const int32_t ok = s_testR.shadows > until / 3 && s_testR.leftover == 0 && (s_time == TIME_DAY || s_testR.lit > until / 3);
        fprintf(stdout, "FLOODLIGHTS TEST %s: %d shadows cast four ways, %d shadow pixels left in a drawn frame, "
                "%d frames lit at night\n", ok ? "PASS" : "FAIL", (int)s_testR.shadows, (int)s_testR.leftover,
                (int)s_testR.lit);
        exit(ok ? 0 : 1);
    }
}

static void fl_ended(const ModMatchResult *r)
{
    (void)r;
    put_back();
}

static void fl_init(void)
{
    s_test = getenv("SWOS_FLOODLIGHTS_TEST") != NULL;
    read_settings();                    /* (a replay from VIEW has no kick-off) */
}

const ModDef ModDef_floodlights = {
    .slug = SLUG,
    .init = fl_init,
    .matchStart = fl_start,
    .matchFrame = fl_frame,
    .matchEnded = fl_ended,
    .spritesBegin = fl_begin,
    .spriteDraw = fl_sprite,
    .spritesEnd = fl_end,
};
#endif
