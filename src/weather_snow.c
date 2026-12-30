/*
 * weather_snow.c -- the Weather mod's snow (`falls = pitch`, a frozen pitch): it comes down ON the pitch.
 *
 * Each flake has its place on the pitch and its height: it drifts down (a small shadow under it), lands
 * where it lands, lies there under who runs over it, and melts -- smaller and fainter till it is gone,
 * in 5 to 11 seconds. Then it is another one, up in the air somewhere else.
 *
 * As the wind's leaves (weather_wind.c) they are round the camera only: one that leaves the picture's
 * surroundings comes in at the other side. One that lies never moves while it can be seen.
 *
 * Drawing only: its own dice, the clock on the wall. In a replay too.
 *
 * SWOS_SNOW_TEST=1 (with SWOS_MOD_MATCH_TEST=1): snow whatever the pitch; PASS when flakes fell, landed,
 * melted away, and none that lay moved but round the picture.
 */
#ifdef SWOS_SDL_BUILD
#include "weather_snow.h"
#include "weather_wind.h"
#include "mod_api.h"
#include "view3d.h"

#include <math.h>
#define MOD_FASTMATH_NAMES
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int32_t ModHooks_PitchBare(void);

enum { FLAKES = 1000, FLAT_FLAKES = 520,    /* at full intensity (the 3D view sees more of the pitch) */
       ROUND = 90 };                        /* so far about the picture they go */
typedef struct { float x, y, z, fall, phase, melt, life, born; uint8_t big, up; } Flake;   /* up: 0 not yet one */
static Flake s_flake[FLAKES];
static float s_how = 0.8f;
static int32_t s_wanted = 1, s_on, s_test;
static uint32_t s_rng = 0x5E0F1A4Eu, s_last;
static struct { int32_t frames, air, lay, landed, gone, moved; } s_t;

static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFFFF) / 16777216.0f;
}

void WeatherSnow_Intensity(float how) { s_how = how; }
void WeatherSnow_MatchStart(void) { s_wanted = 1; }
int32_t WeatherSnow_OnPitch(void) { return strcmp(ModApi_Setting("weather", "falls", "pitch"), "screen") != 0; }

/* a new one, up there */
static void flake_new(Flake *f, float x0, float y0, float w, float h)
{
    f->x = x0 + rnd() * w;
    f->y = y0 + rnd() * h;
    f->z = 80.0f + 60.0f * rnd();
    f->big = rnd() < 0.35f;
    f->fall = (f->big ? 0.72f : 0.50f) + 0.22f * rnd();     /* (the big ones faster) */
    f->phase = rnd() * 6.28f;
    f->life = 250.0f + 300.0f * rnd();
    f->melt = f->born = 0.0f;
    f->up = 1;
}

/* v within lo .. lo + size, round and round */
static float round_about(float v, float lo, float size)
{
    return v >= lo && v < lo + size ? v : v - size * (float)fm_floori((v - lo) / size);
}

static int32_t many(void)
{
    const float how = s_how < 0.0f ? 0.0f : s_how > 1.0f ? 1.0f : s_how;
    return (int32_t)((float)(ModApi_PitchTilted() ? FLAKES : FLAT_FLAKES) * how);
}

static void move(void)
{
    int32_t w, h;
    int16_t cx, cy;
    float wx, wy;
    const int32_t n = many();
    const uint32_t now = ModApi_Ticks(), d = now - s_last;
    s_last = now;
    const float dt = (float)(d < 100u ? d : 20u) / 20.0f;   /* (in fiftieths; still while nothing is drawn) */
    ModApi_ScreenSize(&w, &h);
    ModApi_Camera(&cx, &cy);
    WeatherWind_Way(&wx, &wy);
    const float x0 = (float)cx - ROUND, y0 = (float)cy - ROUND, ww = (float)w + 2 * ROUND, hh = (float)h + 2 * ROUND;
    for (int32_t i = 0; i < FLAKES; i++) {
        Flake *f = &s_flake[i];
        if (!f->up) {
            if (i < n)
                flake_new(f, x0, y0, ww, hh);
            continue;
        }
        const float x = f->x, y = f->y;
        if (f->z > 0.0f) {
            f->born += dt;
            f->phase += 0.045f * dt;
            f->x += (0.16f * wx + 0.24f * sinf(f->phase)) * dt;
            f->y += (0.16f * wy + 0.10f * sinf(f->phase * 0.7f + 2.0f)) * dt;
            f->z -= f->fall * dt;
            s_t.air++;
            if (f->z <= 0.0f) {
                f->z = 0.0f;
                s_t.landed++;
            }
        } else {
            f->melt += dt;
            s_t.lay++;
            s_t.moved += f->x != x || f->y != y;
            if (f->melt >= f->life) {
                s_t.gone++;
                f->up = 0;                  /* (the next frame's, if it snows as hard still) */
                continue;
            }
        }
        f->x = round_about(f->x, x0, ww);
        f->y = round_about(f->y, y0, hh);
    }
}

/* How much of it there is to see, 0..1: it comes out of the haze up there, and melts. */
static float seen(const Flake *f, float most)
{
    if (f->z > 0.0f)
        return most * fminf(f->born / 25.0f, 1.0f);
    const float m = f->melt / f->life;
    return most * (m < 0.25f ? 1.0f : 1.0f - (m - 0.25f) / 0.75f);
}

/* a pixel that white, in the light there is */
static void dab(int32_t x, int32_t y, float a)
{
    float shade[3], glow[3];
    ModApi_LightAt(x, y, shade, glow);
    ModApi_LightShadePixel(x, y, 1.0f - a, 1.0f - a, 1.0f - a);
    ModApi_LightGlowPixel(x, y, 0.94f * a * shade[0], 0.97f * a * shade[1], a * shade[2]);
}

static void draw_flat(float most)
{
    int32_t w, h;
    float ox, oy;
    if (!ModApi_LightSize(&w, &h))
        return;
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    const int32_t cx = -fm_floori(ox + 0.5f), cy = -fm_floori(oy + 0.5f);
    for (int32_t lying = 1; lying >= 0; lying--) {          /* (those that fall over those that lie) */
        ModApi_LightGroundOnly(1);                          /* (under who stands there; the shadows too) */
        for (int32_t i = 0; i < FLAKES; i++) {
            const Flake *f = &s_flake[i];
            if (!f->up || (f->z <= 0.0f) != lying)
                continue;
            const int32_t x = fm_floori(f->x) - cx, g = fm_floori(f->y) - cy, y = g - (int32_t)f->z;
            if (x < -1 || x >= w || g < -1 || y >= h)
                continue;
            const float a = seen(f, most);
            if (lying) {        /* two or three pixels of it, then two, then one */
                const float m = f->melt / f->life;
                dab(x, g, a);
                if (m < 0.75f)
                    dab(x + 1, g, a * 0.85f);
                if (f->big && m < 0.45f)
                    dab(x, g + 1, a * 0.7f);
                continue;
            }
            if (f->z < 60.0f)
                ModApi_LightShadePixel(x, g, 0.80f, 0.80f, 0.80f);
            ModApi_LightGroundOnly(0);
            dab(x, y, a);
            if (f->big) {
                dab(x + 1, y, a);
                dab(x, y + 1, a);
                dab(x + 1, y + 1, a * 0.8f);
            }
            ModApi_LightGroundOnly(1);
        }
    }
    ModApi_LightGroundOnly(0);
}

static void draw_3d(float most)
{
    for (int32_t i = 0; i < FLAKES; i++) {
        const Flake *f = &s_flake[i];
        if (!f->up)
            continue;
        const float a = seen(f, most);
        const uint8_t c[4] = { 240, 247, 255, (uint8_t)(255.0f * a) };
        if (f->z <= 0.0f) {                                 /* flat on the grass, smaller and smaller */
            const float s = (f->big ? 2.6f : 1.9f) * (1.0f - 0.55f * f->melt / f->life);
            View3D_Dot(f->x, f->y, 0.0f, s, s * 0.75f, c, 0);
            continue;
        }
        const float s = f->big ? 1.9f : 1.3f;
        View3D_Dot(f->x, f->y, f->z, s, s, c, 0);
        if (f->z < 60.0f) {
            const uint8_t dark[4] = { 0, 0, 0, (uint8_t)(70.0f * (1.0f - f->z / 60.0f)) };
            View3D_Dot(f->x, f->y, 0.0f, 1.4f, 0.9f, dark, 0);
        }
    }
}

void WeatherSnow_SpritesEnd(void)
{
    static int32_t type = -1;
    if (!ModApi_InMatch() && !ModApi_InReplay())
        return;
    if (s_wanted || type != ModApi_PitchType()) {           /* (a recording from the menus: its own pitch) */
        s_wanted = 0;
        type = ModApi_PitchType();
        s_on = s_test || (type == 0 && !ModHooks_PitchBare());
        s_rng ^= ModApi_Ticks() * 2654435761u | 1u;
        memset(s_flake, 0, sizeof s_flake);
        int32_t w, h;
        int16_t cx, cy;
        ModApi_ScreenSize(&w, &h);
        ModApi_Camera(&cx, &cy);
        for (int32_t i = 0; s_on && i < many(); i++) {      /* it has been snowing a while: some up, most down */
            Flake *f = &s_flake[i];
            flake_new(f, (float)cx - ROUND, (float)cy - ROUND, (float)w + 2 * ROUND, (float)h + 2 * ROUND);
            f->born = 25.0f;
            if (rnd() < 0.25f)
                f->z *= rnd();
            else {
                f->z = 0.0f;
                f->melt = f->life * rnd();
            }
        }
    }
    if (!s_on || !WeatherSnow_OnPitch())
        return;
    move();
    const float most = strcmp(ModApi_Setting("weather", "snow", "soft"), "full") == 0 ? 1.0f : 0.8f;
    if (ModApi_PitchTilted())
        draw_3d(most);
    else
        draw_flat(most);
}

void WeatherSnow_MatchFrame(void)
{
    if (!s_test || ++s_t.frames < 3000)
        return;
    const int32_t ok = s_t.air > 1000 && s_t.lay > 1000 && s_t.landed > 200 && s_t.gone > 200 && !s_t.moved;
    fprintf(stdout, "SNOW TEST %s: in the air %d, lying %d, landed %d, melted %d, moved as they lay %d\n", ok ? "PASS" : "FAIL",
            (int)s_t.air, (int)s_t.lay, (int)s_t.landed, (int)s_t.gone, (int)s_t.moved);
    exit(ok ? 0 : 1);
}

void WeatherSnow_Init(void) { s_test = getenv("SWOS_SNOW_TEST") != NULL; }
#endif
