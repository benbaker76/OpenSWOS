/*
 * weather_fog.c -- the Weather mod's fog and lightning, from gabmartini's Fog and Lightning mod. SDL.
 *
 * - FOG (`fog`: sometimes / always / off): some matches on a soft or a dry pitch, more of them at night,
 *   are played in it: a veil over everything and thicker banks in it that drift with the wind, thickest in
 *   the stands and thin about the ball, so the play is always seen. A replay shows its match's; a
 *   recording from the menus has it when it is `always`.
 * - LIGHTNING (`lightning`: off / soft / on): under rain the picture lights up for a moment, never twice
 *   within APART frames; soft: one slow glow, no flicker.
 *
 * On the light layer; the 3D view asks WeatherFog_At and lays it over itself. How thick it is changes
 * slowly from place to place, so it is worked out CELL pixels apart and filled in between.
 *
 * SWOS_FOG_TEST=fog / storm (with SWOS_MOD_MATCH_TEST=1): it is on whatever the pitch; PASS when it was
 * drawn, never thicker than MOST, thinner at the ball, or never two flashes too close.
 */
#ifdef SWOS_SDL_BUILD
#include "weather_fog.h"
#include "weather_wind.h"
#include "mod_api.h"
#include "game_types.h"

#include <math.h>
#define MOD_FASTMATH_NAMES
#include "mod_fastmath.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL 8
#define WIDEST 1024
#define MOST 0.66f
#define APART 900

extern uint16_t _trainingGame;
extern int32_t ModHooks_PitchBare(void);
extern int GameLoop_Active(void);
extern float Floodlights_Sun(void) __attribute__((weak));

static int32_t s_fog, s_storm, s_soft, s_test, s_wanted, s_shown;
static float s_x, s_y, s_phase, s_thick;    /* the wind's way so far; its coming and going */
static float s_ballX, s_ballY;
static uint32_t s_rng = 0x7A3D1E95u, s_seed, s_last, s_next, s_struck;
static struct { int32_t frames, drawn, flashes, early; float most, ball, all; } s_t;

static float rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return (float)(s_rng & 0xFFFFFF) / 16777216.0f;
}

static float at(int32_t a, int32_t b)
{
    uint32_t h = (uint32_t)a * 374761393u + (uint32_t)b * 668265263u + s_seed;
    h = (h ^ h >> 13) * 1274126177u;
    return (float)((h ^ h >> 16) & 0xFFFF) / 65535.0f;
}

static float noise(float x, float y)
{
    const int32_t i = fm_floori(x), j = fm_floori(y);
    const float u = x - (float)i, v = y - (float)j;
    const float sx = u * u * (3.0f - 2.0f * u), sy = v * v * (3.0f - 2.0f * v);
    const float a = at(i, j), b = at(i + 1, j), c = at(i, j + 1), d = at(i + 1, j + 1);
    return (a + (b - a) * sx) * (1.0f - sy) + (c + (d - c) * sx) * sy;
}

/* ---- fog ---- */
int32_t WeatherFog_Shown(float rgb[3])
{
    const float sun = Floodlights_Sun ? Floodlights_Sun() : 1.0f;
    rgb[0] = 0.40f + 0.42f * sun;
    rgb[1] = 0.44f + 0.40f * sun;
    rgb[2] = 0.51f + 0.34f * sun;
    return s_shown;
}

float WeatherFog_At(float wx, float wy)
{
    const float X = wx - s_x, Y = wy - s_y;
    const float n = 0.68f * noise(X / 150.0f, Y / 70.0f) + 0.32f * noise(X / 52.0f + 31.0f, Y / 27.0f);
    const float bank = fminf(fmaxf((n - 0.36f) / 0.34f, 0.0f), 1.0f);
    const float stand = wy < 64.0f ? fminf((64.0f - wy) / 64.0f, 1.0f) : wy > 810.0f ? fminf((wy - 810.0f) / 64.0f, 1.0f) : 0.0f;
    const float ex = (wx - s_ballX) / 130.0f, ey = (wy - s_ballY) / 95.0f, far = fminf(ex * ex + ey * ey, 1.0f);
    return fminf((0.27f + 0.36f * bank * bank * (3.0f - 2.0f * bank) + 0.12f * stand) * s_thick * (0.42f + 0.58f * far), MOST);
}

static void fog(int32_t lw, int32_t lh)
{
    static float grid[2][WIDEST / CELL + 3], thick[WIDEST];
    float ox, oy, rgb[3];
    if (lw > WIDEST || lw < 16)
        return;
    WeatherFog_Shown(rgb);
    ModApi_LightFromWorld(0.0f, 0.0f, &ox, &oy);
    /* (the points stay put on the pitch as the camera moves) */
    const int32_t gx = fm_floori(-ox / CELL), gy = fm_floori(-oy / CELL), cols = lw / CELL + 3;
    const int32_t sx = fm_floori(ox + 0.5f) + gx * CELL, sy = fm_floori(oy + 0.5f) + gy * CELL;
    for (int32_t i = 0; i < cols; i++)
        grid[0][i] = WeatherFog_At((float)((gx + i) * CELL), (float)(gy * CELL));
    for (int32_t j = 0; sy + j * CELL < lh; j++) {
        const float *a = grid[j & 1], *b = grid[~j & 1];
        for (int32_t i = 0; i < cols; i++) {
            const float v = WeatherFog_At((float)((gx + i) * CELL), (float)((gy + j + 1) * CELL));
            grid[~j & 1][i] = v;
            s_t.most = fmaxf(s_t.most, v);
        }
        for (int32_t r = 0; r < CELL; r++) {
            const int32_t y = sy + j * CELL + r;
            const float fy = (float)r / CELL;
            if (y < 0 || y >= lh)
                continue;
            for (int32_t i = 0; i + 1 < cols; i++) {
                const float p = a[i] + (b[i] - a[i]) * fy, step = (a[i + 1] + (b[i + 1] - a[i + 1]) * fy - p) / CELL;
                const int32_t x0 = sx + i * CELL;
                for (int32_t c = x0 < 0 ? -x0 : 0; c < CELL && x0 + c < lw; c++)
                    thick[x0 + c] = p + step * (float)c;
            }
            ModApi_LightVeilRow(0, y, lw, thick, rgb);
        }
    }
}

static void fog_frame(void)
{
    const uint32_t now = ModApi_Ticks(), d = now - s_last;
    ModBall b;
    s_last = now;                                           /* (it stands still while nothing is drawn) */
    const float dt = (float)(d < 100u ? d : 20u) / 1000.0f;
    float wayX, wayY;
    WeatherWind_Way(&wayX, &wayY);
    s_x += dt * 7.0f * wayX;
    s_y += dt * 7.0f * wayY;
    s_thick = 0.90f + 0.10f * sinf(s_phase + (float)ModApi_MatchFrames() / 2600.0f);
    if (!ModApi_InReplay() && ModApi_Ball(&b)) {
        s_ballX = (float)b.x;
        s_ballY = (float)b.y;
    }
    s_shown = 1;
    if (s_test) {
        s_t.ball += WeatherFog_At(s_ballX, s_ballY);
        s_t.all += WeatherFog_At(s_ballX < 336.0f ? s_ballX + 200.0f : s_ballX - 200.0f, s_ballY);
    }
    s_t.drawn++;
}

void WeatherFog_ReplayBall(float x, float y)
{
    s_ballX = x;
    s_ballY = y;
}

/* ---- lightning ---- */
static void lightning(int32_t lw, int32_t lh)
{
    static const uint8_t kTwice[24] = { 80, 100, 55, 25, 12, 10, 70, 85, 68, 54, 43, 35, 28, 22, 18, 14, 11, 9, 7, 5, 4, 3, 2, 1 };
    static const float kLight[3] = { 0.80f, 0.86f, 1.0f };
    static float add[WIDEST];
    const uint32_t f = ModApi_MatchFrames();
    if (f >= s_next) {
        s_t.early += s_struck && f - s_struck < APART;
        s_struck = f;
        s_next = f + APART + (uint32_t)(rnd() * 1900.0f);
        s_t.flashes++;
    }
    const uint32_t age = f - s_struck;
    if (!s_struck || age >= (s_soft ? 40u : 24u) || lw > WIDEST)
        return;
    const float k = s_soft ? 0.16f * sinf((float)age / 40.0f * 3.14159f) : 0.34f * (float)kTwice[age] / 100.0f;
    for (int32_t x = 0; x < lw; x++)
        add[x] = k;
    for (int32_t y = 0; y < lh; y++)
        ModApi_LightGlowRow(0, y, lw, add, kLight);
    s_t.drawn++;
}

/* ---- the Weather mod's hooks ---- */
void WeatherFog_MatchStart(void)
{
    s_wanted = 1;
    s_fog = s_storm = s_shown = 0;
}

/* What this match has (once it is on: the floodlights have their hour by then). */
static void choose(void)
{
    const char *fogs = ModApi_Setting("weather", "fog", "sometimes"), *light = ModApi_Setting("weather", "lightning", "off");
    const int32_t pitch = ModApi_PitchType();
    s_rng ^= ModApi_Ticks() * 2654435761u | 1u;
    s_seed = s_rng;
    const float night = Floodlights_Sun && Floodlights_Sun() < 0.5f ? 0.25f : 0.14f, die = rnd(), die2 = rnd();
    s_soft = strcmp(light, "soft") == 0;
    s_fog = s_storm = 0;
    s_x = rnd() * 4000.0f;
    s_y = rnd() * 4000.0f;
    s_phase = rnd() * 6.28f;
    s_struck = 0;
    s_next = ModApi_MatchFrames() + 200 + (uint32_t)(rnd() * 900.0f);
    if (_trainingGame || ModHooks_PitchBare())
        return;
    s_fog = strcmp(fogs, "always") == 0 || (strcmp(fogs, "off") != 0 && pitch >= 3 && die < night);
    s_storm = strcmp(light, "off") != 0 && ((pitch == 1 && die2 < 0.7f) || (pitch == 2 && die2 < 0.3f));
    if (s_test) {
        s_fog = s_test == 1;
        s_storm = s_test == 2;
    }
    if (s_fog || s_storm)
        fprintf(stderr, "[weather] this match: %s\n", s_fog ? "fog" : "lightning");
}

void WeatherFog_SpritesEnd(void)
{
    static int32_t recording;
    int32_t lw, lh;
    const int32_t replay = ModApi_InReplay(), alone = replay && !GameLoop_Active();
    s_shown = 0;
    if (!replay && !ModApi_InMatch())
        return;
    if (alone && !recording) {              /* a recording from the menus */
        choose();
        s_fog = strcmp(ModApi_Setting("weather", "fog", "sometimes"), "always") == 0;
        s_storm = 0;
    } else if (s_wanted && !alone) {
        s_wanted = 0;
        choose();
    }
    recording = alone;
    if (s_fog)
        fog_frame();
    if (ModApi_PitchTilted() || !ModApi_LightSize(&lw, &lh))
        return;
    if (s_fog)
        fog(lw, lh);
    if (s_storm && !replay)
        lightning(lw, lh);
}

void WeatherFog_MatchFrame(void)
{
    if (!s_test || ++s_t.frames < 3000)
        return;
    const int32_t ok = s_test == 1 ? s_t.drawn > 1000 && s_t.most <= MOST && s_t.ball < 0.7f * s_t.all
                                   : s_t.drawn > 10 && s_t.flashes >= 1 && !s_t.early;
    fprintf(stdout, "FOG TEST %s: %s, drawn %d, thickest %.2f of %.2f, at the ball %.2f, away from it %.2f, flashes %d, too soon %d\n",
            ok ? "PASS" : "FAIL", s_test == 1 ? "fog" : "storm", (int)s_t.drawn, s_t.most, MOST,
            s_t.ball / (float)(s_t.drawn ? s_t.drawn : 1), s_t.all / (float)(s_t.drawn ? s_t.drawn : 1), (int)s_t.flashes, (int)s_t.early);
    exit(ok ? 0 : 1);
}

void WeatherFog_Init(void)
{
    const char *t = getenv("SWOS_FOG_TEST");
    s_test = !t ? 0 : t[0] == 's' ? 2 : 1;
}
#endif
