/*
 * mod_goalnet.c -- the goalnet mod (bin/mods/goalnet): the goals' nets as thin threads that move.
 *
 * The game's net is a two-pixel dither, in the pitch's tiles and again in the goals' sprites (1091,
 * 1092): a grey block, near black on snow. This mod
 *   - takes the goal out of the drawn pitch (its tiles compared with the plain grass of the same rows;
 *     only pixels still as the tile has them: footprints and the like stay) and leaves the goals'
 *     sprites out, drawing the posts and the bar itself;
 *   - draws the net on the light layer, a thread a pixel wide and see-through, so the night, a stand's
 *     shadow and the men in front of it are right. `mesh`: squares, diamonds, tight (small diamonds),
 *     honeycomb, or random, a match's own;
 *   - moves it: a cloth of springs hung from the bar and the posts and pegged to the ground, pushed
 *     where the ball hits it, as fast as the ball came (ball_physics.c slows it to an eighth at the
 *     back of the net), from inside or outside. Worked out only while it moves; still in a replay.
 *
 * Under the 3D view the goals stand up on its pitch: it draws them from GoalNet_Lines (include/goalnet.h).
 *
 * SDL builds; cosmetic (it reads the ball, never writes the match), online too. Not on a map or a
 * bare pitch of another mod's.
 *
 * SWOS_GOALNET_TEST=1 (with SWOS_MOD_MATCH_TEST=1): balls into both nets, slow and fast, and one from
 * behind (SWOS_SCREENSHOT_DIR: pictures); PASS when each moved its net, the fast ones more, and it came to rest. SWOS_GOALNET_MESH: the mesh.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "mod_hooks.h"
#include "game_types.h"
#include "display.h"
#include "platform_sdl.h"
#include "mods.h"
#include "goalnet.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SLUG "goalnet"
#define SPR_GOAL_TOP 1091
#define SPR_GOAL_BOTTOM 1092
#define TILE 16
#define COLS 42

extern Sprite _ballSprite;
extern volatile uintptr_t _frontbufferBasePtr;
extern int _screen_width, _screen_height;
extern uint8_t *_s_pitchFullPtrs[];
extern float Floodlights_Sun(void) __attribute__((weak));
extern float Floodlights_SunCast(float h, float *vx, float *vy) __attribute__((weak));

/* ---- the goals ---- */

enum { W = 70, POST = 18, DEEP = 10, BACK = 13 };   /* between the posts; the bar's height; how deep; the back's height */
enum { BW = 128, BH = 80, OX = 16, OY = 28 };       /* a goal's box, its bar's left end at OX, OY of it */

typedef struct { uint8_t x, y, was, now; } Fix;     /* a tile's goal pixel, in the box, and the grass for it */
typedef struct {
    int32_t x, bar, line, top;                      /* world: the left post, the bar's row, the goal line's */
    Fix fix[BW * BH];
    int32_t nFix;
    uint8_t ground[BH][BW], front[BH][BW];          /* the picture before the sprites, and as the goal was drawn */
    uint8_t lay[BH][BW];                            /* the threads now */
    int32_t grounded, drawn, stale;
} Goal;
static Goal s_goal[2];
static int32_t s_ready, s_due, s_white_ground, s_test, s_left;
static uint32_t s_tilesSum;
static uint8_t s_white;

static uint8_t art(int32_t x, int32_t y)
{
    const uint8_t *t = _s_pitchFullPtrs[y / TILE * COLS + x / TILE];
    return t ? t[(y % TILE) * TILE + x % TILE] : 0;
}

/* The bar in the pitch's own drawing: a run of 72 whites between these rows. 0 when it has none. */
static int32_t find_goal(Goal *g, int32_t y0, int32_t y1)
{
    for (int32_t y = y0; y < y1; y++)
        for (int32_t x = 290, run = 0; x < 385; x++) {
            run = art(x, y) == s_white ? run + 1 : 0;
            if (run >= 66 && art(x + 1, y) != s_white) {
                if (run > 74)
                    break;                          /* (a line of the pitch) */
                g->bar = y;
                g->x = 300;
                return 1;
            }
        }
    return 0;
}

/* The goals' pixels in the tiles, against the grass of the same rows: columns 208..271, between the two
 * boxes' lines. */
static void read_pitch(void)
{
    uint8_t r, g, b;
    s_ready = 0;
    ModApi_PaletteColour(2, &r, &g, &b);
    if (r < 0xF0 || g < 0xF0 || b < 0xF0)
        return;                                     /* (the match's palette is not up yet) */
    s_white = 2;
    for (int32_t i = 0; i < 2; i++) {
        Goal *o = &s_goal[i];
        o->top = i == 0;
        if (!find_goal(o, i ? 744 : 100, i ? 762 : 118))
            return;
        o->line = o->bar + (o->top ? POST : POST + 1);
        o->nFix = 0;
        uint8_t grass[256] = { 0 }, mouth[256] = { 0 };     /* (mouth: the rows of the goal's mouth alone, no men or things behind it) */
        for (int32_t y = o->bar - 4; y < o->bar + 34; y++)
            for (int32_t x = 208; x < 272; x++)
                if (y < o->line - 1 || y > o->line + 1)
                    grass[art(x, y)] = 1, mouth[art(x, y)] |= y < o->line;
        grass[s_white] = mouth[s_white] = 0;
        for (int32_t y = o->bar - 6; y < o->bar + 36; y++)
            for (int32_t x = o->x - 4; x < o->x + 98; x++) {
                const uint8_t was = art(x, y), now = art(208 + (x & 63), y);
                if (was == now || (y <= o->line + 1 ? mouth : grass)[was] || (!grass[now] && now != s_white))
                    continue;
                if (was == s_white && x > o->x + W + 4)
                    continue;                       /* (the goal area's line) */
                o->fix[o->nFix++] = (Fix){ (uint8_t)(x - o->x + OX), (uint8_t)(y - o->bar + OY), was, now };
            }
        if (o->nFix < 600)
            return;
    }
    s_ready = 1;
}

/* another match's pitch, or its palette come up: read again */
static void keep_pitch(void)
{
    uint32_t sum = 2166136261u;
    uint8_t r, g, b;
    for (int32_t i = 0; i < 8; i++) {
        ModApi_PaletteColour(art(208 + i, 180), &r, &g, &b);
        sum = (sum ^ ((uint32_t)r << 16 | (uint32_t)g << 8 | b)) * 16777619u;
    }
    ModApi_PaletteColour(2, &r, &g, &b);
    sum = (sum ^ r) * 16777619u;
    for (int32_t y = 96; y < 816; y += TILE)
        for (int32_t x = 288; x < 400; x += TILE)
            if (y < 144 || y >= 736)
                for (int32_t k = 0; k < 4; k++)
                    sum = (sum ^ art(x + k * 4 + 1, y + k * 4 + 1)) * 16777619u;
    if (sum != s_tilesSum) {
        s_tilesSum = sum;
        read_pitch();
    }
}

static int32_t here(void)
{
    return s_ready && !ModHooks_PitchTiles() && !ModHooks_PitchBare();
}

/* ---- the meshes ---- */

enum { M_SQUARES, M_DIAMONDS, M_TIGHT, M_HONEYCOMB, MESHES, M_RANDOM = MESHES };
static const char *const kMesh[MESHES + 1] = { "squares", "diamonds", "tight", "honeycomb", "random" };
static const float kSeen[MESHES] = { 0.40f, 0.48f, 0.44f, 0.44f };      /* how much of the grass a thread covers */
static int32_t s_mesh;

/* A thread is a run of points: `u` across the goal, `f` down the net in the picture's own rows as it
 * hangs still (so each lands on whole pixels), the roof first. */
typedef struct { uint8_t u, f; } Knot;
static struct { Knot k[8192]; int32_t n; int16_t from[1024]; int32_t threads; } s_thread[2];
static int32_t s_threadsOf = -1;

static int32_t roof_rows(int32_t top) { return top ? POST - BACK : DEEP + POST - BACK; }

static void knot(int32_t t, int32_t u, int32_t f)
{
    if (s_thread[t].n < (int32_t)(sizeof s_thread[t].k / sizeof s_thread[t].k[0]))
        s_thread[t].k[s_thread[t].n++] = (Knot){ (uint8_t)u, (uint8_t)f };
}

static void end_thread(int32_t t)
{
    const int32_t from = s_thread[t].from[s_thread[t].threads];
    if (s_thread[t].n - from < 2) {                 /* (one point: none) */
        s_thread[t].n = from;
        return;
    }
    if (s_thread[t].threads < 1022)
        s_thread[t].from[++s_thread[t].threads] = (int16_t)s_thread[t].n;
}

static void make_threads(void)
{
    for (int32_t t = 0; t < 2; t++) {               /* t 1: the top goal's */
        const int32_t R = roof_rows(t), F = R + BACK;
        s_thread[t].n = s_thread[t].threads = 0;
        s_thread[t].from[0] = 0;
        if (s_mesh == M_SQUARES) {
            for (int32_t u = 3 - 1; u < W; u += 3) {
                for (int32_t f = 0; f <= F; f++)
                    knot(t, u, f);
                end_thread(t);
            }
            for (int32_t f = R % 3 ? R % 3 : 3; f < F; f += 3) {
                for (int32_t u = 0; u <= W; u++)
                    knot(t, u, f);
                end_thread(t);
            }
        } else if (s_mesh == M_DIAMONDS || s_mesh == M_TIGHT) {
            const int32_t d = s_mesh == M_TIGHT ? 4 : 6;
            for (int32_t u0 = 3 - 6 * d; u0 < W + 36; u0 += d)
                for (int32_t s = -1; s <= 1; s += 2) {
                    for (int32_t f = 0; f <= F; f++)
                        if (u0 + s * f >= 0 && u0 + s * f <= W)
                            knot(t, u0 + s * f, f);
                    end_thread(t);
                }
        } else {                                    /* cells 4 wide, a row each 3: /-\ and its two legs */
            static const int8_t arc[5] = { 1, 0, 0, 0, 1 };
            for (int32_t row = 0, f0 = -1; f0 < F + 1; row++, f0 += 3)
                for (int32_t u = -4 + (row & 1) * 2; u < W + 4; u += 4) {
                    for (int32_t i = 0; i < 5; i++)
                        if (u + i >= 0 && u + i <= W && f0 + arc[i] >= 0 && f0 + arc[i] <= F)
                            knot(t, u + i, f0 + arc[i]);
                    end_thread(t);
                    for (int32_t f = f0 + 1; f <= f0 + 3; f++)
                        if (u >= 0 && u <= W && f >= 0 && f <= F)
                            knot(t, u, f);
                    end_thread(t);
                }
        }
    }
    s_threadsOf = s_mesh;
    s_goal[0].stale = s_goal[1].stale = 1;
}

/* ---- the cloth ---- */

enum { NX = 36, ROOF = 11, NV = ROOF + BACK + 1 };  /* knots across (2 pixels), and down: the roof's, the back's */
typedef struct { float u, d, z; } P3;               /* across, away from the goal line, up */
static P3 s_rest[NV][NX];
static float s_lenU[NV][NX], s_lenV[NV][NX];
static struct {
    P3 p[NV][NX], q[NV][NX];
    int32_t awake;
    float hitU, hitZ, pushU, pushD, pushZ;
    int32_t since;
} s_cloth[2];                                       /* 0 the top goal's */

static float apart(const P3 *a, const P3 *b)
{
    const float u = b->u - a->u, d = b->d - a->d, z = b->z - a->z;
    return sqrtf(u * u + d * d + z * z);
}

static void make_cloth(void)
{
    for (int32_t j = 0; j < NV; j++)
        for (int32_t i = 0; i < NX; i++) {
            P3 *p = &s_rest[j][i];
            p->u = (float)i * 2.0f;
            p->d = j < ROOF ? (float)(j * DEEP) / ROOF : (float)DEEP;
            p->z = j < ROOF ? (float)POST - (float)(j * (POST - BACK)) / ROOF : (float)(BACK - (j - ROOF));
        }
    for (int32_t j = 0; j < NV; j++)
        for (int32_t i = 0; i < NX; i++) {
            s_lenU[j][i] = i + 1 < NX ? apart(&s_rest[j][i], &s_rest[j][i + 1]) * 1.05f : 0.0f;
            s_lenV[j][i] = j + 1 < NV ? apart(&s_rest[j][i], &s_rest[j + 1][i]) * 1.05f : 0.0f;
        }
    for (int32_t c = 0; c < 2; c++) {
        memcpy(s_cloth[c].p, s_rest, sizeof s_rest);
        memcpy(s_cloth[c].q, s_rest, sizeof s_rest);
        s_cloth[c].awake = 0;
    }
}

/* a thread between two knots: slack it does nothing, stretched it pulls both */
static inline void pull(P3 *a, P3 *b, float len)
{
    const float u = b->u - a->u, d = b->d - a->d, z = b->z - a->z, l2 = u * u + d * d + z * z;
    if (l2 <= len * len)
        return;
    const float l = __builtin_sqrtf(l2), k = (l - len) / l * 0.275f;
    a->u += u * k; a->d += d * k; a->z += z * k;
    b->u -= u * k; b->d -= d * k; b->z -= z * k;
}

static inline int32_t held(int32_t j, int32_t i) { return j == 0 || j == NV - 1 || i == 0 || i == NX - 1; }

/* a match's frame of it: two steps */
static void swing(int32_t c)
{
    if (!s_cloth[c].awake)
        return;
    P3 (*p)[NX] = s_cloth[c].p, (*q)[NX] = s_cloth[c].q;
    const float g = (float)s_cloth[c].since++, in = g < 6.0f ? 1.0f - g / 6.0f : 0.0f;
    float most = 0.0f;
    for (int32_t step = 0; step < 2; step++) {
        most = 0.0f;
        for (int32_t j = 1; j < NV - 1; j++)
            for (int32_t i = 1; i < NX - 1; i++) {
                const P3 *r = &s_rest[j][i];
                const P3 now = p[j][i];
                float vu = (now.u - q[j][i].u) * 0.95f + (r->u - now.u) * 0.04f;
                float vd = (now.d - q[j][i].d) * 0.95f + (r->d - now.d) * 0.04f;
                float vz = (now.z - q[j][i].z) * 0.95f + (r->z - now.z) * 0.04f;
                if (in > 0.0f) {
                    const float du = r->u - s_cloth[c].hitU, dz = r->z - s_cloth[c].hitZ;
                    const float w = in * expf(-(du * du / 60.0f + dz * dz / 45.0f));
                    vu += s_cloth[c].pushU * w;
                    vd += s_cloth[c].pushD * w;
                    vz += s_cloth[c].pushZ * w;
                }
                q[j][i] = now;
                p[j][i] = (P3){ now.u + vu, now.d + vd, now.z + vz };
                most = fmaxf(most, fabsf(p[j][i].d - r->d) + fabsf(p[j][i].z - r->z) + fabsf(p[j][i].u - r->u) +
                             fabsf(vu) + fabsf(vd) + fabsf(vz));
            }
        for (int32_t n = 0; n < 6; n++) {
            for (int32_t j = 1; j < NV - 1; j++)
                for (int32_t i = 0; i + 1 < NX; i++)
                    pull(&p[j][i], &p[j][i + 1], s_lenU[j][i]);
            for (int32_t j = 0; j + 1 < NV; j++)
                for (int32_t i = 1; i < NX - 1; i++)
                    pull(&p[j][i], &p[j + 1][i], s_lenV[j][i]);
            for (int32_t j = 0; j < NV; j++)
                for (int32_t i = 0; i < NX; i += held(j, 1) ? 1 : NX - 1)
                    p[j][i] = s_rest[j][i];
        }
    }
    s_goal[c].stale = 1;
    if (in <= 0.0f && most < 0.35f) {               /* (less than half a pixel: still) */
        memcpy(p, s_rest, sizeof s_rest);
        memcpy(q, s_rest, sizeof s_rest);
        s_cloth[c].awake = 0;
    }
}

/* Where thread point u, f hangs: across, away from the line, up. */
static P3 hangs(const Goal *g, int32_t c, int32_t u, int32_t f)
{
    const int32_t R = roof_rows(g->top);
    const float v = f < R ? (float)(f * ROOF) / (float)R : (float)(ROOF + f - R);
    const int32_t j = v >= (float)(NV - 1) ? NV - 2 : (int32_t)v, i = u >= W ? NX - 2 : u / 2;
    const float a = v - (float)j, b = (float)u * 0.5f - (float)i;
    const P3 *p = &s_cloth[c].p[j][i], *q = &s_cloth[c].p[j + 1][i];
    const float pu = (p[0].u * (1 - b) + p[1].u * b) * (1 - a) + (q[0].u * (1 - b) + q[1].u * b) * a;
    const float pd = (p[0].d * (1 - b) + p[1].d * b) * (1 - a) + (q[0].d * (1 - b) + q[1].d * b) * a;
    const float pz = (p[0].z * (1 - b) + p[1].z * b) * (1 - a) + (q[0].z * (1 - b) + q[1].z * b) * a;
    return (P3){ pu, pd, pz };
}

/* ... on the picture, from the bar's left end. */
static void place(const Goal *g, int32_t c, int32_t u, int32_t f, int32_t *x, int32_t *y)
{
    const P3 p = hangs(g, c, u, f);
    *x = (int32_t)floorf(p.u + 0.5001f);
    *y = (int32_t)floorf((float)(g->line - g->bar) + (g->top ? -p.d : p.d) - p.z + 0.5001f);
}

/* ---- the picture ---- */

enum { T_NONE, T_ROOF, T_BACK, T_SIDE };

static void dot(Goal *g, int32_t x, int32_t y, uint8_t kind)
{
    if (x >= -OX && y >= -OY && x < BW - OX && y < BH - OY)
        g->lay[y + OY][x + OX] = kind;
}

static void line(Goal *g, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint8_t kind)
{
    const int32_t dx = abs(x1 - x0), dy = abs(y1 - y0), n = dx > dy ? dx : dy;
    dot(g, x0, y0, kind);
    for (int32_t t = 1; t <= n; t++)
        dot(g, (int32_t)floorf((float)x0 + (float)((x1 - x0) * t) / (float)n + 0.5001f),
            (int32_t)floorf((float)y0 + (float)((y1 - y0) * t) / (float)n + 0.5001f), kind);
}

static void lay_threads(Goal *g, int32_t c)
{
    if (s_threadsOf != s_mesh)
        make_threads();
    memset(g->lay, 0, sizeof g->lay);
    const int32_t t = g->top, R = roof_rows(t);
    for (int32_t i = 0; i < s_thread[t].threads; i++) {
        int32_t px = 0, py = 0;
        for (int32_t k = s_thread[t].from[i]; k < s_thread[t].from[i + 1]; k++) {
            int32_t x, y;
            const Knot n = s_thread[t].k[k];
            place(g, c, n.u, n.f, &x, &y);
            if (k > s_thread[t].from[i])
                line(g, px, py, x, y, n.f <= R ? T_ROOF : T_BACK);
            px = x;
            py = y;
        }
    }
    for (int32_t s = 0; s <= W; s += W)             /* its two sides: from above, a line each */
        for (int32_t f = 0; f <= R + BACK; f++) {
            int32_t x, y;
            place(g, c, s, f, &x, &y);
            dot(g, x, y, T_SIDE);
        }
    for (int32_t x = -OX; x < BW - OX; x++)         /* (the bar is the bar's) */
        g->lay[OY][x + OX] = T_NONE;
    g->stale = 0;
}

static int32_t box_at(const Goal *g, int32_t *x, int32_t *y)
{
    *x = g->x - OX - Render_CameraX();
    *y = g->bar - OY - Render_CameraY();
    return *x < _screen_width && *y < _screen_height && *x + BW > 0 && *y + BH > 0;
}

static inline uint8_t *at(int32_t x, int32_t y)
{
    return x < 0 || y < 0 || x >= _screen_width || y >= _screen_height ? NULL :
           (uint8_t *)_frontbufferBasePtr + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x;
}

static void keep(const Goal *g, uint8_t to[BH][BW])
{
    int32_t x0, y0;
    if (!box_at(g, &x0, &y0))
        return;
    for (int32_t y = 0; y < BH; y++)
        for (int32_t x = 0; x < BW; x++) {
            const uint8_t *p = at(x0 + x, y0 + y);
            to[y][x] = p ? *p : 0;
        }
}

/* the pitch is drawn: its goals out of it */
static void clear_goals(void)
{
    s_due = 0;
    if (!_frontbufferBasePtr)
        return;
    keep_pitch();
    s_goal[0].grounded = s_goal[1].grounded = s_goal[0].drawn = s_goal[1].drawn = 0;
    if (!here())
        return;
    s_due = 1;
    for (int32_t i = 0; i < 2; i++) {
        int32_t x0, y0;
        if (!box_at(&s_goal[i], &x0, &y0))
            continue;
        for (int32_t k = 0; k < s_goal[i].nFix; k++) {
            const Fix *f = &s_goal[i].fix[k];
            uint8_t *p = at(x0 + f->x, y0 + f->y);
            if (p && *p == f->was)
                *p = f->now;
        }
    }
}

/* before the frame's first sprite: the ground, what the other mods left on it too */
static void keep_ground(void)
{
    if (!s_due || s_goal[0].grounded)
        return;
    for (int32_t i = 0; i < 2; i++) {
        keep(&s_goal[i], s_goal[i].ground);
        s_goal[i].grounded = 1;
        for (int32_t k = 0; s_test && k < s_goal[i].nFix; k++)
            s_left += s_goal[i].ground[s_goal[i].fix[k].y][s_goal[i].fix[k].x] == s_goal[i].fix[k].was;
    }
}

/* the bar and the posts, in the goal's turn among the sprites (`late`: it had none, so under them) */
static void draw_frame(Goal *g, int32_t late)
{
    int32_t x0, y0;
    if (g->drawn)
        return;
    g->drawn = 1;
    if (box_at(g, &x0, &y0)) {
        const int32_t h = g->line - g->bar;
        for (int32_t y = 0; y <= h; y++)
            for (int32_t x = 0; x <= W; x += y ? W : 1) {
                uint8_t *p = at(x0 + OX + x, y0 + OY + y);
                if (p && (!late || *p == g->ground[OY + y][OX + x]))
                    *p = s_white;
            }
    }
    keep(g, g->front);
}

static int32_t goal_turn(int32_t image)
{
    if (ModApi_PitchTilted())
        return 0;                                   /* (the 3D view stands it up) */
    keep_ground();
    if (!s_due || (image != SPR_GOAL_TOP && image != SPR_GOAL_BOTTOM))
        return 0;
    draw_frame(&s_goal[image == SPR_GOAL_BOTTOM], 0);
    return 1;
}

static int32_t gn_sprite(const Sprite *spr, const SpriteGraphics *g, int16_t *x, int16_t *y)
{
    (void)g; (void)x; (void)y;
    return goal_turn(spr->imageIndex);
}

static int32_t gn_replay_sprite(uint16_t image, int16_t left, int16_t top, int16_t sx, int16_t sy)
{
    (void)left; (void)top; (void)sx; (void)sy;
    return goal_turn(image);
}

/* Its shade on the ground: the sun's to the side (the Floodlights mod says how much sun there is), and
 * a little under it always. */
/* is u, v in the box a..b, c..d thrown along vx, vy? */
static int32_t thrown(float u, float v, float a, float b, float c, float d, float vx, float vy)
{
    float from = 0.0f, to = 1.0f;
    const float at[2] = { u, v }, lo[2] = { a, c }, hi[2] = { b, d }, by[2] = { vx, vy };
    for (int32_t i = 0; i < 2; i++) {
        if (fabsf(by[i]) < 0.5f) {
            if (at[i] < lo[i] || at[i] > hi[i])
                return 0;
            continue;
        }
        const float p = (at[i] - hi[i]) / by[i], q = (at[i] - lo[i]) / by[i];
        from = fmaxf(from, fminf(p, q));
        to = fminf(to, fmaxf(p, q));
    }
    return from <= to;
}

static void shade_pixel(const Goal *g, int32_t x0, int32_t y0, int32_t x, int32_t y, float k)
{
    const uint8_t *p = at(x0 + OX + x, y0 + OY + y);
    const int32_t in = x >= -OX && x < BW - OX && y >= -OY && y < BH - OY;
    if (p && y != g->line - g->bar && (!in || *p == g->ground[OY + y][OX + x]))
        ModApi_LightShadePixel(x0 + OX + x, y0 + OY + y, k, k, k);
}

/* By the Floodlights mod's sun: the net's shade falls where the posts' and the men's do, the way and as
 * long as theirs, lighter (one sees through it), and not where a stand keeps the sun off. And what little
 * there is right under it, sun or no sun. */
static void shade_by_sun(const Goal *g, int32_t x0, int32_t y0, float sun, float vx, float vy)
{
    const int32_t line = g->line - g->bar, c = g->top ? line - DEEP : line, d = g->top ? line : line + DEEP;
    const float low = (float)BACK / (float)POST;
    ModApi_LightGroundOnly(1);
    for (int32_t y = c + (int32_t)fminf(vy, 0.0f); y <= d + (int32_t)fmaxf(vy, 0.0f); y++)
        for (int32_t x = (int32_t)fminf(vx, 0.0f); x <= W + (int32_t)fmaxf(vx, 0.0f); x++) {
            const float u = (float)x, v = (float)y;
            const int32_t under = x >= 0 && x <= W && y >= c && y <= d;
            float k = under ? 0.95f : 1.0f;
            if ((thrown(u, v, 0.0f, W, (float)c, (float)d, vx * low, vy * low) || thrown(u, v, 0.0f, W, (float)line, (float)line, vx, vy)) &&
                !ModApi_LightSunBlocked(x0 + OX + x, y0 + OY + y))
                k *= 1.0f - 0.15f * sun;
            if (k < 1.0f)
                shade_pixel(g, x0, y0, x, y, k);
        }
    ModApi_LightGroundOnly(0);
}

static void shade_ground(const Goal *g, int32_t x0, int32_t y0)
{
    float vx, vy;
    const float cast = Floodlights_SunCast && !ModApi_InReplay() ? Floodlights_SunCast(20.0f, &vx, &vy) : 0.0f;
    if (cast > 0.0f) {
        shade_by_sun(g, x0, y0, cast, vx, vy);
        return;
    }
    const float sun = Floodlights_Sun ? Floodlights_Sun() : 1.0f, k = 0.90f - 0.10f * sun;
    const int32_t from = g->top ? POST - DEEP : POST + 2, to = from + (sun > 0.05f ? DEEP + 5 : DEEP) - (g->top ? 0 : 1);
    for (int32_t y = from; y < to; y++) {
        const int32_t t = y - from;
        for (int32_t x = 2 + t / 2; x < W + (sun > 0.05f ? t : 0); x++) {
            const uint8_t *p = at(x0 + OX + x, y0 + OY + y);
            if (p && y != g->line - g->bar && *p == g->ground[OY + y][OX + x])
                ModApi_LightShadePixel(x0 + OX + x, y0 + OY + y, k, k, k);
        }
    }
}

static int32_t s_threadsDrawn;
static float s_colour[256][3];                      /* the palette shown, 0..1 */
static const float kWhite[3] = { 1.0f, 1.0f, 1.0f }, kDark[3] = { 0.26f, 0.29f, 0.36f }, kDarkRoof[3] = { 0.345f, 0.376f, 0.44f };

/* A thread's pixel over `was`: `a` of colour c, in the light that is there. What it takes away can only
 * come off the picture's own colour, not off the glow over it (the Skies mod's snow is one). */
static void thread_pixel(int32_t x, int32_t y, uint8_t was, float a, const float c[3])
{
    float shade[3], glow[3], less[3], more[3];
    ModApi_LightAt(x, y, shade, glow);
    for (int32_t i = 0; i < 3; i++) {
        const float own = s_colour[was][i] * shade[i], now = fminf(own + glow[i], 1.0f);
        const float want = now * (1.0f - a) + c[i] * shade[i] * a;
        less[i] = want < now && own > 0.0f ? fmaxf((want - glow[i]) / own, 0.0f) : 1.0f;
        more[i] = want > now ? want - now : 0.0f;
    }
    ModApi_LightShadePixel(x, y, less[0], less[1], less[2]);
    if (more[0] + more[1] + more[2] > 0.0f)
        ModApi_LightGlowPixel(x, y, more[0], more[1], more[2]);
}

static void edge_pixel(const Goal *g, int32_t x0, int32_t y0, int32_t x, int32_t y)
{
    const uint8_t *p = at(x0 + OX + x, y0 + OY + y);
    if (p && *p == g->front[OY + y][OX + x])
        ModApi_LightShadePixel(x0 + OX + x, y0 + OY + y, 0.4f, 0.4f, 0.4f);
}

/* Is the ground at the goal white, as it is seen in full light? */
static int32_t white_ground(const Goal *g, int32_t x0, int32_t y0)
{
    float sum = 0.0f, full = 0.0f;
    for (int32_t i = 0; i < 12; i++) {
        const int32_t x = OX + 4 + i * 5, y = OY + g->line - g->bar + (g->top ? 3 : -4);
        float shade[3], glow[3];
        if (!at(x0 + x, y0 + y))
            continue;
        ModApi_LightAt(x0 + x, y0 + y, shade, glow);
        for (int32_t c = 0; c < 3; c++) {
            sum += s_colour[g->ground[y][x]][c] * shade[c] + glow[c];
            full += shade[c];
        }
    }
    if (full > 0.0f)
        s_white_ground = sum > 0.68f * full;
    return s_white_ground;
}

static void gn_end(void)
{
    if (!s_due || !_frontbufferBasePtr || ModApi_PitchTilted())
        return;
    keep_ground();
    s_due = 0;
    int32_t bx, by;
    if (!box_at(&s_goal[0], &bx, &by) && !box_at(&s_goal[1], &bx, &by))
        return;
    for (int32_t i = 0; i < 256; i++) {
        uint8_t r, g, b;
        ModApi_PaletteColour((uint8_t)i, &r, &g, &b);
        s_colour[i][0] = (float)r / 255.0f;
        s_colour[i][1] = (float)g / 255.0f;
        s_colour[i][2] = (float)b / 255.0f;
    }
    for (int32_t i = 0; i < 2; i++) {
        Goal *g = &s_goal[i];
        int32_t x0, y0;
        if (!box_at(g, &x0, &y0))
            continue;
        draw_frame(g, 1);
        if (g->stale || s_threadsOf != s_mesh)
            lay_threads(g, i);
        shade_ground(g, x0, y0);
        const float seen = kSeen[s_mesh];
        const int32_t snow = white_ground(g, x0, y0);
        for (int32_t y = 0; y < BH; y++)
            for (int32_t x = 0; x < BW; x++) {
                const uint8_t kind = g->lay[y][x];
                const uint8_t *p = kind ? at(x0 + x, y0 + y) : NULL;
                /* (the top goal's back hangs behind what is in the goal; the rest is over it) */
                if (!p || *p != g->front[y][x] || (g->top && kind == T_BACK && *p != g->ground[y][x]))
                    continue;
                if (kind == T_SIDE && y >= OY && y <= OY + g->line - g->bar)
                    continue;                       /* (the posts) */
                float a = kind == T_SIDE ? 0.65f : !g->top ? seen : kind == T_ROOF ? seen * 0.62f : seen * 0.85f;
                const float *c = kWhite;
                if (snow) {                         /* (white on white is nothing: dark threads) */
                    c = kind == T_ROOF ? kDarkRoof : kDark;
                    if (kind != T_SIDE)
                        a = seen * (g->top && kind == T_ROOF ? 0.55f : 0.8f);
                }
                thread_pixel(x0 + x, y0 + y, *p, a, c);
                s_threadsDrawn++;
            }
        if (!snow)
            continue;
        /* on white ground a dark edge, or the white frame is not seen: under the bar, and right of each post */
        for (int32_t k = 1; k < W; k++)
            edge_pixel(g, x0, y0, k, 1);
        for (int32_t k = 1; k <= g->line - g->bar; k++) {
            if (k > 1)
                edge_pixel(g, x0, y0, 1, k);
            edge_pixel(g, x0, y0, W + 1, k);
        }
    }
}

static void gn_pitch(void) { clear_goals(); }

/* ---- the 3D view (include/goalnet.h) ---- */

/* the whole pitch, for it to lay down: the goals painted on it out, as clear_goals */
static void gn_paint(uint8_t *pixels, int32_t stride, int32_t w, int32_t h)
{
    if (!here())
        return;
    for (int32_t i = 0; i < 2; i++)
        for (int32_t k = 0; k < s_goal[i].nFix; k++) {
            const Fix *f = &s_goal[i].fix[k];
            const int32_t x = s_goal[i].x - OX + f->x, y = s_goal[i].bar - OY + f->y;
            if (x >= 0 && y >= 0 && x < w && y < h && pixels[y * stride + x] == f->was)
                pixels[y * stride + x] = f->now;
        }
}

int32_t GoalNet_Shown(void) { return Mods_IsOn(SLUG) && here(); }

int32_t GoalNet_Dark(void)
{
    int32_t sum = 0;
    for (int32_t i = 0; i < 8; i++) {
        uint8_t r, g, b;
        ModApi_PaletteColour(art(208 + i * 5, 180), &r, &g, &b);
        sum += r + g + b;
    }
    return sum > 8 * 3 * 173;
}

void GoalNet_Place(int32_t goal, float *lineY, float *deep)
{
    *lineY = (float)s_goal[goal].line;
    *deep = goal ? (float)DEEP : -(float)DEEP;
}

int32_t GoalNet_Lines(int32_t goal, int32_t part, float (*out)[6], int32_t max)
{
    const Goal *g = &s_goal[goal];
    const float x0 = (float)g->x + 0.5f, y0 = (float)g->line, out_ = goal ? 1.0f : -1.0f;
    int32_t n = 0;
#define LINE(u0, d0, z0_, u1, d1, z1_) do {                                                              \
        if (n < max) {                                                                                  \
            out[n][0] = x0 + (u0); out[n][1] = y0 + out_ * (d0); out[n][2] = (z0_);                      \
            out[n][3] = x0 + (u1); out[n][4] = y0 + out_ * (d1); out[n][5] = (z1_);                      \
            n++;                                                                                        \
        }                                                                                               \
    } while (0)
    if (part == NET_FRAME) {
        LINE(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, (float)POST);
        LINE((float)W, 0.0f, 0.0f, (float)W, 0.0f, (float)POST);
        LINE(-0.8f, 0.0f, (float)POST, (float)W + 0.8f, 0.0f, (float)POST);
        return n;
    }
    if (part == NET_SIDES) {                        /* pegged all round: they do not move */
        const float fall = (float)(POST - BACK) / (float)DEEP;
        for (float u = 0.0f; u <= (float)W; u += (float)W) {
            for (float d = 2.5f; d <= (float)DEEP; d += 2.5f)
                LINE(u, d, 0.0f, u, d, (float)POST - d * fall);
            for (float z = 3.0f; z < (float)POST; z += 3.0f)
                LINE(u, 0.0f, z, u, z <= (float)BACK ? (float)DEEP : ((float)POST - z) / fall, z);
            LINE(u, 0.0f, (float)POST, u, (float)DEEP, (float)BACK);
        }
        return n;
    }
    if (s_threadsOf != s_mesh)
        make_threads();
    const int32_t t = g->top, R = roof_rows(t);
    for (int32_t i = 0; i < s_thread[t].threads; i++)
        for (int32_t k = s_thread[t].from[i] + 1; k < s_thread[t].from[i + 1]; k++) {
            const Knot a = s_thread[t].k[k - 1], b = s_thread[t].k[k];
            if ((a.f <= R && b.f <= R) != (part == NET_ROOF))
                continue;
            const P3 p = hangs(g, goal, a.u, a.f), q = hangs(g, goal, b.u, b.f);
            LINE(p.u, p.d, p.z, q.u, q.d, q.z);
        }
    s_threadsDrawn += n;
#undef LINE
    return n;
}

static void gn_replay(int32_t first, int32_t fresh)
{
    (void)first; (void)fresh;
    clear_goals();
}

/* ---- the ball ---- */

static struct { float x, y, z; int32_t speed, have; } s_was;

static void hit(int32_t c, float u, float z, float pu, float pd, float pz)
{
    s_cloth[c].hitU = fminf(fmaxf(u, 6.0f), (float)W - 6.0f);
    s_cloth[c].hitZ = fmaxf(z, 4.0f);
    s_cloth[c].pushU = pu;
    s_cloth[c].pushD = pd;
    s_cloth[c].pushZ = pz;
    s_cloth[c].since = 0;
    s_cloth[c].awake = 1;
}

/* A ball the net stopped this frame (ball_physics.c, the goal area): it was going somewhere (its step is
 * still in deltaX, deltaY) and is left where it was, at an eighth of its speed -- a quarter at the
 * sides, 512 or nothing on the roof. */
static void watch_ball(void)
{
    const Sprite *b = &_ballSprite;
    const float x = (float)b->x.raw / 65536.0f, y = (float)b->y.raw / 65536.0f, z = (float)b->z.raw / 65536.0f;
    const float dx = (float)b->deltaX.raw / 65536.0f, dy = (float)b->deltaY.raw / 65536.0f;
    const int32_t speed = b->speed, had = s_was.have && fabsf(x - s_was.x) < 2.0f && fabsf(y - s_was.y) < 2.0f;
    const float v = fminf(sqrtf(dx * dx + dy * dy), 5.0f), was = (float)s_was.speed;
    if (had && s_was.speed > 200 && speed < s_was.speed / 3 && v > 0.2f && x > 294.0f && x < 376.0f && z < 22.0f) {
        const int32_t c = y < 449.0f ? 0 : 1;
        const float deep = c ? y - 769.0f : 129.0f - y, out = c ? dy : -dy;      /* from the line; away from the pitch */
        if (deep > -2.0f && deep < 20.0f) {
            const float push = 0.20f * v;
            if (z > 10.0f && deep > 4.0f)           /* onto the roof */
                hit(c, x - 300.0f, 16.0f, 0.0f, 0.0f, -0.6f * push);
            else if (fabsf((float)speed - was / 4.0f) < 24.0f && (x < 304.0f || x > 366.0f)) {
                if (deep > 2.0f)                    /* (a post does not give) */
                    hit(c, x - 300.0f, z, dx > 0.0f ? 0.7f * push : -0.7f * push, 0.25f * push, 0.0f);
            } else if (deep > 5.0f)
                hit(c, x - 300.0f, z, 0.0f, out > 0.0f ? push : -0.9f * push, 0.0f);
        }
    }
    s_was.x = x;
    s_was.y = y;
    s_was.z = z;
    s_was.speed = speed;
    s_was.have = 1;
}

/* ---- the test ---- */

typedef struct { float x, y, tx, ty; int16_t speed; int32_t c; } Shot;
enum { SHOTS = 7, EACH_ONE = 150 };                 /* (the first at each goal brings the camera there: not counted) */
static const Shot kShots[SHOTS] = {
    { 330, 126, 332, 100, 900, 0 }, { 330, 126, 332, 100, 900, 0 }, { 340, 126, 344, 100, 2600, 0 },
    { 335, 108, 335, 130, 2000, 0 },
    { 330, 772, 328, 800, 900, 1 }, { 330, 772, 328, 800, 900, 1 }, { 345, 772, 350, 800, 2600, 1 },
};
static float s_moved[SHOTS];
static int32_t s_rested, s_shot, s_from = 300, s_spoiled, s_again;

static void test_frame(void)
{
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    extern uint16_t _gameState;
    extern void Platform_CapturePresentTo(const char *path);
    const int32_t i = s_shot, t = (int32_t)ModApi_MatchFrames() - s_from;
    if (t < 0)
        return;
    const int32_t kept = _gameState == ST_KEEPER_HOLDS_BALL;    /* (never out of a goalkeeper's hands: the engine loses its man) */
    if (t == 0 && kept) {
        s_from++;
        return;
    }
    if (i < SHOTS) {
        const Shot *k = &kShots[i];
        Sprite *b = &_ballSprite;
        if (t < 12 && !kept)                        /* (on its way: nobody takes it) */
            _topTeamData.playerHasBall = _bottomTeamData.playerHasBall = 0;
        if (t == 0) {
            b->x.raw = (int32_t)(k->x * 65536.0f);
            b->y.raw = (int32_t)(k->y * 65536.0f);
            b->z.raw = 5 << 16;
            b->deltaZ.raw = 0;
            b->destX = (int16_t)(k->x + (k->tx - k->x) * 20.0f);
            b->destY = (int16_t)(k->y + (k->ty - k->y) * 20.0f);
            b->speed = k->speed;
            s_was.have = 0;
        } else if (t < 25)                          /* (the match goes on: a kick under way still came to it, or it was put on the centre spot) */
            s_spoiled |= hypotf((float)b->deltaX.raw / 65536.0f, (float)b->deltaY.raw / 65536.0f) > (float)k->speed / 512.0f + 0.3f || (s_was.have && hypotf((float)b->x.raw / 65536.0f - s_was.x, (float)b->y.raw / 65536.0f - s_was.y) > 8.0f);
        const char *dir = getenv("SWOS_SCREENSHOT_DIR");
        if (dir && (t == 3 || t == 6 || t == 9 || t == 12 || t == 16 || t == 22 || t == 30 || t == 60)) {
            char path[600];
            snprintf(path, sizeof path, "%s/net_%d_%02d.png", dir, (int)i, (int)t);
            Platform_CapturePresentTo(path);
            fprintf(stderr, "[goalnet] %s: the bar at %d, %d\n", path, (int)(s_goal[k->c].x - Render_CameraX()),
                    (int)(s_goal[k->c].bar - Render_CameraY()));
        }
        for (int32_t j = 0; j < NV; j++)
            for (int32_t n = 0; n < NX; n++)
                s_moved[i] = fmaxf(s_moved[i], fabsf(s_cloth[k->c].p[j][n].d - s_rest[j][n].d));
        if (t >= EACH_ONE - 1) {
            if (s_spoiled && s_again < 30) {        /* (not the shot meant: once more) */
                s_moved[i] = 0.0f;
                s_again++;
            } else {
                s_rested += !s_cloth[k->c].awake || s_cloth[k->c].since < 90;    /* (or the match put another in since) */
                s_shot++;
            }
            s_spoiled = 0;
            s_from += EACH_ONE;
        }
        return;
    }
    const int32_t ok = s_ready && s_threadsDrawn > 1000 && !s_left && s_rested == SHOTS && s_moved[1] > 0.5f &&
                       s_moved[5] > 0.5f && s_moved[2] > 1.5f * s_moved[1] && s_moved[6] > 1.5f * s_moved[5] && s_moved[3] > 1.0f;
    fprintf(stdout, "GOALNET TEST %s: mesh %s, gave %.1f slow and %.1f fast, %.1f and %.1f, from behind %.1f pixels; %d at rest; "
            "%d of the old net's left; %d thread pixels; %d shots again\n", ok ? "PASS" : "FAIL", kMesh[s_mesh], s_moved[1], s_moved[2], s_moved[5],
            s_moved[6], s_moved[3], (int)s_rested, (int)s_left, (int)s_threadsDrawn, (int)s_again);
    exit(ok ? 0 : 1);
}

/* ---- the match ---- */

/* one of the meshes, a match's own: the picture only, so the clock will do */
static int32_t draw_lots(void)
{
    static uint32_t s;
    uint32_t h = (s += 0x9e3779b9u) ^ (uint32_t)SDL_GetPerformanceCounter() ^ (uint32_t)time(NULL);
    h = (h ^ (h >> 16)) * 0x7feb352du;
    h = (h ^ (h >> 15)) * 0x846ca68bu;
    return (int32_t)((h ^ (h >> 16)) % MESHES);
}

static void choose_mesh(void)
{
    const char *m = getenv("SWOS_GOALNET_MESH");
    if (!m)
        m = ModApi_Setting(SLUG, "mesh", "random");
    s_mesh = M_RANDOM;
    for (int32_t i = 0; i < MESHES; i++)
        if (strcmp(m, kMesh[i]) == 0)
            s_mesh = i;
    if (s_mesh == M_RANDOM)
        s_mesh = draw_lots();
}

static void gn_start(void)
{
    choose_mesh();
    make_cloth();
    s_goal[0].stale = s_goal[1].stale = 1;
    s_tilesSum = 0;
    s_was.have = 0;
    fprintf(stderr, "[goalnet] this match: %s\n", kMesh[s_mesh]);
}

static void gn_frame(void)
{
    if (s_test)
        test_frame();
    watch_ball();
    swing(0);
    swing(1);
}

static void gn_init(void)
{
    s_test = getenv("SWOS_GOALNET_TEST") != NULL;
    choose_mesh();                                  /* (a replay from VIEW has no kick-off) */
    make_cloth();
    s_goal[0].stale = s_goal[1].stale = 1;
}

const ModDef ModDef_goalnet = {
    .slug = SLUG,
    .init = gn_init,
    .matchStart = gn_start,
    .matchFrame = gn_frame,
    .pitchDrawn = gn_pitch,
    .pitchPaint = gn_paint,
    .spriteDraw = gn_sprite,
    .spritesEnd = gn_end,
    .replayFrameBegin = gn_replay,
    .replaySpriteDraw = gn_replay_sprite,
};
#endif
