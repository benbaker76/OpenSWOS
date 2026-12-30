/*
 * weather_wind.c -- the Weather mod's wind (`wind`: on / strong / off), for the pitches nothing falls on.
 *
 * Each match has its own: from the left or the right, a light one or a fresh one, in gusts that cross the
 * pitch. It carries leaves and grass on a normal pitch, dust and straw on a dry or a hard one: a leaf lies,
 * is picked up by a gust, tumbles and comes down again; dust goes by in low clouds as a gust does.
 *
 * They are round the camera only: the place of each is on the pitch, and one that leaves the picture's
 * surroundings comes in at the other side, so a few dozen are enough and there are always as many.
 *
 * Drawing only: its own dice, the clock on the wall. In a replay too.
 *
 * SWOS_WIND_TEST=leaves / dust (with SWOS_MOD_MATCH_TEST=1): those, whatever the pitch; PASS when things flew, lay, and went the wind's way.
 */
#ifdef SWOS_SDL_BUILD
#include "weather_wind.h"
#include "mod_api.h"
#include "view3d.h"

#include <math.h>
#define MOD_FASTMATH_NAMES
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint16_t _trainingGame;
extern int32_t ModHooks_PitchBare(void);

enum { BITS = 170, DUST = 44, FLAT_BITS = 84, FLAT_DUST = 26,      /* (the 3D view sees more of the pitch) */
       ROUND = 90 };      /* ROUND: so far about the picture they go */
typedef struct { float x, y, z, vz, phase; uint8_t colour; } Bit;
static Bit s_bit[BITS], s_dust[DUST];
static float s_dirX = 1.0f, s_dirY = 0.12f, s_force, s_time;
static int32_t s_kind, s_wanted = 1, s_calm, s_test;     /* kind: 0 nothing, 1 leaves and grass, 2 dust and straw */
static uint32_t s_rng = 0x51F15EEDu, s_last;
static uint8_t s_rgb[2][4][4] = {
    { { 200, 92, 28, 255 }, { 232, 178, 48, 255 }, { 150, 60, 24, 255 }, { 176, 196, 60, 255 } },
    { { 232, 206, 122, 255 }, { 206, 170, 92, 255 }, { 150, 112, 54, 255 }, { 222, 190, 104, 255 } },
};
static struct { int32_t frames, flew, lay, dust; float way; } s_t;

static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFFFF) / 16777216.0f;
}

void WeatherWind_Way(float *x, float *y) { *x = s_dirX; *y = s_dirY; }

/* 0..1: how hard it blows on one now. The gusts cross the pitch faster than anything they carry (else it
 * would all gather in the calm between two), and not on every leaf alike. */
static float gust(const Bit *b)
{
    const float u = (b->x * s_dirX + 60.0f * sinf((float)b->colour * 2.0f + b->y * 0.02f)) / 210.0f - s_time * 1.5f;
    const float g = 0.5f + 0.34f * sinf(u) + 0.16f * sinf(u * 2.3f + 1.7f);
    return g * g * (3.0f - 2.0f * g);
}

static void choose(void)
{
    const char *want = ModApi_Setting("weather", "wind", "on");
    const int32_t pitch = ModApi_PitchType();
    s_rng ^= ModApi_Ticks() * 2654435761u | 1u;
    s_dirX = rnd() < 0.5f ? -1.0f : 1.0f;
    s_dirY = 0.35f * (rnd() - 0.5f);
    s_force = (0.55f + 0.45f * rnd()) * (strcmp(want, "strong") == 0 ? 1.8f : 1.0f);
    s_kind = strcmp(want, "off") == 0 || _trainingGame || ModHooks_PitchBare() ? 0 : pitch == 4 ? 1 : pitch >= 5 ? 2 : 0;
    if (s_test)
        s_kind = s_test;
    s_time = rnd() * 60.0f;
    for (int32_t i = 0; i < BITS + DUST; i++) {
        Bit *b = i < BITS ? &s_bit[i] : &s_dust[i - BITS];
        memset(b, 0, sizeof *b);
        b->x = rnd() * 2000.0f;                 /* (brought about the picture by the first move) */
        b->y = rnd() * 2000.0f;
        b->phase = rnd() * 6.28f;
        b->colour = (uint8_t)(rnd() * 4.0f);
    }
}

void WeatherWind_MatchStart(void) { s_wanted = 1; }

/* v within lo .. lo + size, round and round; *other: a new place across as it comes in again */
static float round_about(float v, float lo, float size, float *other, float olo, float osize)
{
    if (v >= lo && v < lo + size)
        return v;
    v = lo + (v - lo) - size * (float)fm_floori((v - lo) / size);
    if (other)
        *other = olo + rnd() * osize;
    return v;
}

static void move(void)
{
    int32_t w, h;
    int16_t cx, cy;
    const int32_t tilted = ModApi_PitchTilted(), bits = tilted ? BITS : FLAT_BITS, dust = tilted ? DUST : FLAT_DUST;
    const uint32_t now = ModApi_Ticks(), d = now - s_last;
    s_last = now;
    const float dt = (float)(d < 100u ? d : 20u) / 20.0f;       /* (in fiftieths; still while nothing is drawn) */
    const float force = s_force * (s_calm ? 0.35f : 1.0f);
    ModApi_ScreenSize(&w, &h);
    ModApi_Camera(&cx, &cy);
    const float x0 = (float)cx - ROUND, y0 = (float)cy - ROUND, ww = (float)w + 2 * ROUND, hh = (float)h + 2 * ROUND;
    s_time += dt / 50.0f;
    for (int32_t i = 0; i < bits; i++) {
        Bit *b = &s_bit[i];
        const float g = gust(b) * force, was = b->x;
        if (b->z <= 0.0f) {
            if (g > 0.42f)                      /* skims along; now and then it is up */
                b->x += s_dirX * (g - 0.42f) * 1.6f * dt;
            if (g > 0.55f && rnd() < 0.02f * dt) {
                b->vz = 0.35f + rnd() * 0.55f;
                b->z = 0.1f;
            }
        } else {
            b->phase += (0.10f + 0.12f * g) * dt;
            b->x += (s_dirX * (0.5f + 2.1f * g) + 0.35f * sinf(b->phase)) * dt;
            b->y += (s_dirY * (0.5f + 2.1f * g) + 0.18f * sinf(b->phase * 0.7f + 2.0f)) * dt;
            b->vz += (0.016f * g - 0.014f + 0.010f * sinf(b->phase * 1.3f)) * dt;
            b->vz = fminf(fmaxf(b->vz, -0.45f), 0.9f);
            b->z = fminf(b->z + b->vz * dt, 46.0f);
            if (b->z <= 0.0f)
                b->z = b->vz = 0.0f;
        }
        s_t.way += (b->x - was) * s_dirX;
        s_t.flew += b->z > 1.0f;
        s_t.lay += b->z <= 0.0f;
        b->x = round_about(b->x, x0, ww, &b->y, y0, hh);
        b->y = round_about(b->y, y0, hh, NULL, 0, 0);
    }
    for (int32_t i = 0; s_kind == 2 && i < dust; i++) {
        Bit *b = &s_dust[i];
        const float g = gust(b) * force;
        b->x += s_dirX * (0.9f + 1.5f * g) * dt;
        b->y += s_dirY * (0.9f + 1.5f * g) * dt;
        b->x = round_about(b->x, x0, ww, &b->y, y0, hh);
        b->y = round_about(b->y, y0, hh, NULL, 0, 0);
    }
}

/* one as it turns, in two pixels by two (bits: the upper two, the lower two): a leaf, a straw */
static const uint8_t kTurns[2][4] = { { 7, 14, 9, 11 }, { 3, 9, 5, 6 } };
static int32_t lies(const Bit *b) { return (int32_t)(b->phase * 1.6f) & 3; }

/* a pixel of that colour, in the light there is */
static void dab(int32_t x, int32_t y, const uint8_t *c)
{
    float shade[3], glow[3];
    ModApi_LightAt(x, y, shade, glow);
    ModApi_LightShadePixel(x, y, 0.0f, 0.0f, 0.0f);
    ModApi_LightGlowPixel(x, y, (float)c[0] / 255.0f * shade[0], (float)c[1] / 255.0f * shade[1], (float)c[2] / 255.0f * shade[2]);
}

static void draw_flat(void)
{
    int32_t w, h;
    float ox, oy;
    if (!ModApi_LightSize(&w, &h))
        return;
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    const int32_t cx = -fm_floori(ox + 0.5f), cy = -fm_floori(oy + 0.5f);
    for (int32_t i = 0; i < FLAT_BITS; i++) {
        const Bit *b = &s_bit[i];
        const int32_t x = fm_floori(b->x) - cx, g = fm_floori(b->y) - cy, y = g - (int32_t)b->z, air = b->z > 1.0f;
        const int32_t turn = kTurns[s_kind - 1][lies(b)];
        if (x < -1 || x >= w || g < 0 || y >= h)
            continue;
        ModApi_LightGroundOnly(1);              /* (its shadow, and one that lies: under who stands there) */
        if (air)
            ModApi_LightShadePixel(x, g, 0.70f, 0.70f, 0.70f);
        ModApi_LightGroundOnly(!air);
        for (int32_t k = 0; k < 4; k++)
            if (turn >> k & 1)
                dab(x + (k & 1), y + (k >> 1), s_rgb[s_kind - 1][b->colour]);
    }
    ModApi_LightGroundOnly(0);
    for (int32_t i = 0; s_kind == 2 && i < FLAT_DUST; i++) {
        const Bit *b = &s_dust[i];
        const float a = 0.38f * gust(b) * (s_calm ? 0.3f : 1.0f), big = 1.0f + 0.4f * sinf(b->phase);
        const float x = b->x + ox, y = b->y + oy - 6.0f;
        if (a < 0.02f)
            continue;
        ModApi_LightShadeEllipse(x, y, 46.0f * big, 15.0f * big, 0.0f, 1.0f, 1.0f - a, 1.0f - a, 1.0f - a);
        ModApi_LightGlowEllipse(x, y, 46.0f * big, 15.0f * big, 0.0f, 1.0f, 0.80f * a, 0.66f * a, 0.42f * a);
    }
}

static void draw_3d(void)
{
    static const uint8_t kShadow[4] = { 0, 0, 0, 70 };
    for (int32_t i = 0; i < BITS; i++) {
        const Bit *b = &s_bit[i];
        const int32_t l = lies(b);
        View3D_Dot(b->x, b->y, b->z > 1.0f ? b->z : 0.0f, l == 1 ? 1.0f : 2.0f, l == 0 ? 1.0f : s_kind == 1 ? 2.0f : 1.0f,
                   s_rgb[s_kind - 1][b->colour], 0);
        if (b->z > 1.0f)
            View3D_Dot(b->x, b->y, 0.0f, 1.5f, 1.0f, kShadow, 0);
    }
    for (int32_t i = 0; s_kind == 2 && i < DUST; i++) {
        const Bit *b = &s_dust[i];
        const uint8_t c[4] = { 205, 170, 108, (uint8_t)(125.0f * gust(b) * (s_calm ? 0.3f : 1.0f)) };
        const float big = 1.0f + 0.4f * sinf(b->phase);
        View3D_Dot(b->x, b->y, 6.0f, 92.0f * big, 30.0f * big, c, DOT_PUFF);
    }
}

void WeatherWind_SpritesEnd(int32_t calm)
{
    static int32_t type = -1;
    if (!ModApi_InMatch() && !ModApi_InReplay())
        return;
    if (s_wanted || type != ModApi_PitchType()) {       /* (a recording from the menus: its own pitch) */
        s_wanted = 0;
        type = ModApi_PitchType();
        choose();
    }
    if (!s_kind)
        return;
    s_calm = calm;
    move();
    s_t.dust += s_kind == 2;
    if (ModApi_PitchTilted())
        draw_3d();
    else
        draw_flat();
}

void WeatherWind_MatchFrame(void)
{
    if (!s_test || ++s_t.frames < 3000)
        return;
    const int32_t ok = s_t.flew > 1000 && s_t.lay > 1000 && s_t.way > 0.0f;
    fprintf(stdout, "WIND TEST %s: %s, in the air %d, lying %d, with the wind %.0f, dust %d\n", ok ? "PASS" : "FAIL",
            s_kind == 2 ? "dust and straw" : "leaves and grass", (int)s_t.flew, (int)s_t.lay, s_t.way, (int)s_t.dust);
    exit(ok ? 0 : 1);
}

void WeatherWind_Init(void) { const char *t = getenv("SWOS_WIND_TEST"); s_test = !t ? 0 : t[0] == 'd' ? 2 : 1; }
#endif
