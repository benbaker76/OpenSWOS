/*
 * mod_view3d.c -- the 3D view mod (bin/mods/view3d; docs/MODS.md): a match from a tilted camera.
 * SDL builds, either presenter.
 *
 * The pitch lies down in perspective and the players, the ball, the goals and the flags stand up on
 * it, facing the camera, with long shadows. Drawing only: the match, its camera, recordings and an
 * online game are as without it, and "changes" is "cosmetic".
 *
 * How: the game draws its pitch as ever. spritesBegin keeps a copy of that frame; spriteDraw takes
 * each world sprite out of the picture and keeps its pixels and its place on the ground
 * (replaySpriteDraw in a replay). When the frame is shown, frameUnder draws the whole view over it:
 * the pitch from its tiles (all of it, not only the part in the frame: the tilted camera sees
 * further), the shadows, the sprites, then what the game drew over its match -- the pixels that
 * are not the copy's (the statistics, the bench's lists) and the HUD layer -- flat, as they were.
 *
 * The ground: y goes down the screen, z up. The camera looks at the frame's middle from D pixels
 * away, turned by the angle from straight above; at the middle a pixel is a pixel. A row of the
 * screen is one distance away all along, so the ground is drawn a row at a time, exactly.
 */
#ifdef SWOS_SDL_BUILD
#include "mod_api.h"
#include "game_types.h"
#include "gfx.h"
#include "platform_sdl.h"
#include "mod_hooks.h"         /* ModHooks_PitchTiles */
#include "pitch_walls.h"
#include "floodlights.h"
#include "goalnet.h"
#include "weather_fog.h"
#include "turf.h"
#include "mods.h"
#include "view3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SLUG      "view3d"
#define GRID_COLS 42                    /* the pitch's tiles (pitch.c) */
#define GRID_ROWS 55
#define TILE      16
#define PITCH_W   (GRID_COLS * TILE)
#define PITCH_H   (GRID_ROWS * TILE)
#define TOP_Y     TILE                  /* the first row is the crowd's own tiles, not a picture */
#define ATLAS_W   1024
#define ATLAS_H   512
#define MAX_ITEMS 160
#define MAX_W     1024
#define MAX_H     320
#define SHADOW    8                     /* the shadow in an outfield player's picture (a keeper's
                                         * jersey has it too, so he keeps his own) */
#define GOAL_TOP    1091                /* the goals' pictures (highlight.c REPLAY_GOAL_*) */
#define GOAL_BOTTOM 1092
#define BALL_SHADOW 1069                /* ball_physics.c SPR_BALL_SHADOW, _ballMovingFrameIndices */
#define BALL_FIRST  1065
#define BALL_LAST   1068
#define ADVERT_FIRST 113                /* a changing board's strips (adverts.c) */
#define ADVERT_LAST  136
#define MAX_DOTS  6000                  /* View3D_Dot */
#define HUD_Z     8000                  /* sprites.c HUD_LAYER_Z_MIN */

extern uint8_t *_s_pitchFullPtrs[];
extern void    *_spriteGraphicsPtr;

typedef struct {
    int16_t ax, ay, w, h;               /* in the atlas */
    float   gx, gy;                     /* the ground under its hot spot (world) */
    float   left, top;                  /* its corner from the hot spot, top with the height z */
    float   key;                        /* the order it is drawn in, as the game's own */
    uint8_t shadow, flat, ballShadow;               /* casts one; lies on the ground */
} Item;

typedef struct {                        /* one frame as the game drew it (it draws two in turn) */
    const uint8_t *frame;
    int32_t camX, camY, w, h, n;
    int32_t shelfX, shelfY, shelfH;
    Item    item[MAX_ITEMS];
    uint8_t clean[MAX_W * MAX_H];
    uint8_t atlas[ATLAS_W * ATLAS_H];
    uint8_t mud[ATLAS_W * ATLAS_H];     /* 1: mud there (the turf mod) */
    int32_t dots;
    struct { float x, y, z, w, h; uint8_t rgba[4]; uint8_t flags; } dot[MAX_DOTS];
} View;

static View       s_view[2];
static View      *s_cur;
static int32_t    s_off;                /* F8 */
static GfxTexture *s_pitchTex, *s_atlasTex, *s_overTex;
static int32_t    s_overW, s_overH;
static uint32_t   s_rgba[PITCH_W * PITCH_H];

static int32_t long_shadows(void) { return SDL_strcasecmp(ModApi_Setting(SLUG, "shadows", "on"), "off") != 0; }
static void forget(void) { s_view[0].frame = s_view[1].frame = NULL; s_cur = NULL; }

static void view_begin(void)
{
    int32_t stride, w, h;
    int16_t cx, cy;
    const uint8_t *fb = ModApi_Frame(&stride);
    s_cur = NULL;
    ModApi_ScreenSize(&w, &h);
    if (s_off || !fb || w > MAX_W || h > MAX_H)
        return;
    View *v = s_view[0].frame == fb || (!s_view[0].frame && s_view[1].frame != fb) ? &s_view[0]
            : s_view[1].frame == fb || !s_view[1].frame ? &s_view[1] : NULL;
    if (!v) {                           /* a third buffer: start again */
        forget();
        v = &s_view[0];
    }
    ModApi_Camera(&cx, &cy);
    v->frame = fb;
    v->camX = cx, v->camY = cy, v->w = w, v->h = h;
    v->n = v->shelfX = v->shelfY = v->shelfH = v->dots = 0;
    for (int32_t y = 0; y < h; y++)
        memcpy(v->clean + y * w, fb + y * stride, (size_t)w);
    s_cur = v;
}

/* A sprite with its hot spot over the world's (gx, gy), its corner at left, top from it. */
static int32_t view_add(const SpriteGraphics *g, float gx, float gy, float left, float top, float key,
                        int32_t shadow)
{
    View *v = s_cur;
    const int32_t w = g ? g->pixWidth : 0, h = g ? g->nlines : 0, stride = g ? g->wquads * 16 : 0;
    if (v && g && (g->ordinal == GOAL_TOP || g->ordinal == GOAL_BOTTOM) && GoalNet_Shown())
        return 1;                       /* (the goalnet mod's stands there instead: draw_goal) */
    if (!v || !g || !g->sprData || w <= 0 || h <= 0 || stride <= 0 || w > 512 || h > ATLAS_H - 1)
        return 0;
    if (v->shelfX + w + 1 > ATLAS_W) {
        v->shelfY += v->shelfH + 1;
        v->shelfX = v->shelfH = 0;
    }
    if (v->n >= MAX_ITEMS || v->shelfY + h + 1 > ATLAS_H)
        return 0;                       /* (no room: the game draws it flat) */
    Item *it = &v->item[v->n++];
    *it = (Item){ .ax = (int16_t)v->shelfX, .ay = (int16_t)v->shelfY, .w = (int16_t)w, .h = (int16_t)h,
                  .gx = gx, .gy = gy, .left = left, .top = top, .key = key, .shadow = (uint8_t)shadow,
                  /* the rest of a goal is painted on the pitch: its picture lies there with it */
                  .flat = g->ordinal == GOAL_TOP || g->ordinal == GOAL_BOTTOM };
    for (int32_t y = 0; y < h; y++) {
        uint8_t *d = v->atlas + (it->ay + y) * ATLAS_W + it->ax;
        memcpy(d, g->sprData + y * stride, (size_t)w);
        memset(v->mud + (it->ay + y) * ATLAS_W + it->ax, 0, (size_t)w);
        for (int32_t x = 0; shadow && x < w; x++)   /* (the small one painted in his picture) */
            if (d[x] == SHADOW) d[x] = 0;
    }
    v->shelfX += w + 1;
    if (h > v->shelfH) v->shelfH = h;
    return 1;
}

static int32_t the_walls(PitchWall *w);
#define MAX_WALLS 64

/* A strip of a board that is changing, painted at the world's x, y: on the wall painted there. */
static int32_t view_advert(const SpriteGraphics *g, int32_t x, int32_t y)
{
    PitchWall w[MAX_WALLS];
    const int32_t n = SDL_strcasecmp(ModApi_Setting(SLUG, "walls", "on"), "off") != 0 ? the_walls(w) : 0;
    const float gx = (float)x + (float)g->pixWidth / 2.0f;
    int32_t foot = y + g->nlines, flat = 1;
    for (int32_t i = 0; i < n; i++)
        if (!w[i].tier && w[i].w >= w[i].h && y >= w[i].y - 2 && y < w[i].y + w[i].h &&
            gx >= (float)w[i].x && gx < (float)(w[i].x + w[i].w))
            foot = w[i].y + w[i].h, flat = 0;
    if (!view_add(g, gx, (float)foot, (float)x - gx, (float)(y - foot), (float)foot, 0))
        return 0;
    s_cur->item[s_cur->n - 1].flat = (uint8_t)flat;
    return 1;
}

/* A player with what the other mods draw on him (the hair mod: playerDrawn), in a picture of his own. */
static int32_t view_player(const struct Sprite *s, const SpriteGraphics *g, const SpriteGraphics *his, float gx, float gy, float left,
                           float top, float key, int32_t shadow)
{
    enum { M = 8, W = 64, H = 64 };
    static uint8_t own[W * H];
    const int32_t stride = g->wquads * 16, off = g->centerX - his->centerX;     /* (a pose's picture is wider than the frame under it) */
    if (!g->sprData || g->pixWidth <= 0 || g->nlines <= 0 || g->pixWidth > W - 2 * M || g->nlines > H - 2 * M)
        return view_add(g, gx, gy, left, top, key, shadow);
    memset(own, 0, sizeof own);
    for (int32_t y = 0; y < g->nlines; y++)
        memcpy(own + (y + M) * W + M, g->sprData + y * stride, (size_t)g->pixWidth);
    ModApi_LendFrame(own, W, W, H);
    ModHooks_PlayerDrawn(s, his, (int16_t)(M + off), M);
    ModApi_LendFrame(NULL, 0, 0, 0);
    const SpriteGraphics with = { .sprData = own, .pixWidth = (int16_t)(g->pixWidth + 2 * M),
                                  .nlines = (int16_t)(g->nlines + 2 * M), .wquads = W / 16 };
    if (!view_add(&with, gx, gy, left - M, top - M, key, shadow))
        return 0;
    const Item *it = &s_cur->item[s_cur->n - 1];
    if (Mods_IsOn("turf") && !ModApi_InReplay())
        Turf_Mud(s, his, s_cur->mud + (it->ay + M) * ATLAS_W + it->ax + M + off, ATLAS_W);
    return 1;
}

void View3D_Dot(float x, float y, float z, float w, float h, const uint8_t rgba[4], int32_t flags)
{
    if (!s_cur || s_cur->dots >= MAX_DOTS)
        return;
    const int32_t i = s_cur->dots++;
    s_cur->dot[i].x = x, s_cur->dot[i].y = y, s_cur->dot[i].z = z, s_cur->dot[i].w = w, s_cur->dot[i].h = h;
    memcpy(s_cur->dot[i].rgba, rgba, 4);
    s_cur->dot[i].flags = (uint8_t)flags;
}

void View3D_Figure(const struct SpriteGraphics *g, float x, float y, float z, int32_t shadow)
{
    (void)view_add(g, x, y, (float)-g->centerX, (float)-g->centerY - z, y, shadow && long_shadows());
}

void View3D_Man(const struct Sprite *s, const struct SpriteGraphics *g, float x, float y, float z, float key,
                int32_t shadow, const struct SpriteGraphics *his)
{
    const float left = (float)-g->centerX, top = (float)-g->centerY - z;
    if (!s_cur)
        return;
    if (his)
        (void)view_player(s, g, his, x, y, left, top, key, shadow && long_shadows());
    else
        (void)view_add(g, x, y, left, top, key, shadow && long_shadows());
}

static int32_t view_sprite(const struct Sprite *s, const struct SpriteGraphics *g, int16_t *x, int16_t *y)
{
    extern int _menu_draw_x_offset;
    if (!s_cur || !g || s->z.s.i >= HUD_Z)
        return 0;
    if (g->ordinal >= ADVERT_FIRST && g->ordinal <= ADVERT_LAST)
        return view_advert(g, *x + _menu_draw_x_offset + s_cur->camX, *y + s_cur->camY);
    /* (a height below the ground only sorts it -- the ball's shadow, -10: it lies there) */
    const float z = s->z.s.i > 0 ? (float)s->z.s.i : 0.0f;
    const float left = (float)-g->centerX, top = (float)-g->centerY - z;
    const float gx = (float)(*x + _menu_draw_x_offset + s_cur->camX) - left, gy = (float)(*y + s_cur->camY) - top;
    if (s->teamNumber == 1 || s->teamNumber == 2)
        return view_player(s, g, g, gx, gy, left, top, (float)s->y.s.i, s->playerOrdinal != 1 && long_shadows());
    return view_add(g, gx, gy, left, top, (float)s->y.s.i, 0);
}

static void view_outside(const struct Sprite *s, const struct SpriteGraphics *g, int16_t x, int16_t y)
{
    (void)view_sprite(s, g, &x, &y);
}

static int32_t view_camera_sprite(const struct SpriteGraphics *g, int16_t x, int16_t y)
{
    extern int _menu_draw_x_offset;
    if (!s_cur || !g)
        return 0;
    return view_add(g, (float)(x + _menu_draw_x_offset + s_cur->camX + g->centerX),
                    (float)(y + s_cur->camY + g->nlines), (float)-g->centerX, (float)-g->nlines,
                    (float)(y + s_cur->camY + g->nlines), 0);
}

static void view_replay_begin(int32_t first, int32_t fresh) { (void)first; (void)fresh; view_begin(); }

static int32_t view_replay_sprite(uint16_t image, int16_t left, int16_t top, int16_t screenX, int16_t screenY)
{
    (void)left; (void)top;
    if (!s_cur || !_spriteGraphicsPtr)
        return 0;
    const SpriteGraphics *g = ((SpriteGraphics **)_spriteGraphicsPtr)[image];
    if (!g)
        return 0;
    if (image >= ADVERT_FIRST && image <= ADVERT_LAST)
        return view_advert(g, screenX + s_cur->camX, screenY + s_cur->camY);
    /* (drawn in the recording's order; it has no heights: a player stands where his feet are) */
    const float gx = (float)(screenX + s_cur->camX + g->centerX), y = (float)(screenY + s_cur->camY);
    if (image != BALL_SHADOW && (image < BALL_FIRST || image > BALL_LAST))
        return view_add(g, gx, y + (float)g->nlines, (float)-g->centerX, (float)-g->nlines, (float)s_cur->n, 0);
    float gy = y + (float)g->centerY, z = 0.0f;
    if (image != BALL_SHADOW)           /* the ball: its shadow is z / 4 + 1 below its place (ball_physics.c) */
        for (int32_t i = 0; i < s_cur->n; i++)
            if (s_cur->item[i].ballShadow && s_cur->item[i].gy - 1.0f > gy)
                z = (s_cur->item[i].gy - 1.0f - gy) * 0.8f;
    const int32_t taken = view_add(g, gx, gy + z, (float)-g->centerX, (float)-g->centerY - z, (float)s_cur->n, 0);
    if (taken)
        s_cur->item[s_cur->n - 1].ballShadow = image == BALL_SHADOW;
    return taken;
}

/* ---- a map's own pictures (pitch_walls.h) ---- */

int32_t View3D_Active(void) { return s_cur != NULL; }

void View3D_Instead(const uint8_t *pixels, int32_t stride, int32_t w, int32_t h, int32_t x, int32_t y)
{
    if (!s_cur || s_cur->n <= 0)
        return;
    const Item was = s_cur->item[--s_cur->n];
    if (!pixels)
        return;
    const SpriteGraphics g = { .sprData = (uint8_t *)pixels, .pixWidth = (int16_t)w, .nlines = (int16_t)h,
                               .wquads = (int16_t)(stride / 16) };
    if (view_add(&g, was.gx, was.gy, (float)x - was.gx, (float)y - was.gy, was.key, 0))
        s_cur->item[s_cur->n - 1].flat = was.flat;
}

void View3D_Stand(const uint8_t *pixels, int32_t stride, int32_t w, int32_t h, int32_t x, int32_t y, int32_t footY,
                  int32_t sortY)
{
    const SpriteGraphics g = { .sprData = (uint8_t *)pixels, .pixWidth = (int16_t)w, .nlines = (int16_t)h,
                               .wquads = (int16_t)(stride / 16) };
    const float gx = (float)x + (float)w / 2.0f;
    (void)view_add(&g, gx, (float)footY, (float)x - gx, (float)(y - footY), (float)sortY - 0.5f, 0);
}

/* ---- the picture ---- */

/* ---- what stands up from the ground: the stands and the fences ---- */

/* The game's pitches 1-5, which share them (their DAT files' cells there are the same). */
static const PitchWall k_walls[] = {
    { 0, 64, PITCH_W, 7, 0, 0 },        /* the far stand: its barrier, */
    { 0, 38, PITCH_W, 26, 0, 1 },       /* the front crowd, */
    { 0, 32, PITCH_W, 6, 0, 0 },        /* the wall over them */
    { 0, TOP_Y, PITCH_W, 32 - TOP_Y, 0, 1 },            /* and the back crowd */
    { 53, 89, 572, 8, 0, 0 },           /* the far fence and its boards */
    { 49, 96, 3, 269, 0, 0 }, { 49, 544, 3, 256, 0, 0 },
    { 625, 96, 3, 301, 0, 0 }, { 625, 496, 3, 304, 0, 0 },
    { 55, 800, 569, 8, 0, 0 },          /* the near fence */
    /* (not the near stand: seen from behind and above, it is as painted) */
};
#define GRASS_Y   250                   /* clean grass on every pitch, between the lines */

static int32_t the_walls(PitchWall *w)
{
    extern uint16_t _pitchNumberAndType;
    int32_t n = PitchMap_Walls(w, MAX_WALLS);
    if (n >= 0)
        return n;
    if ((_pitchNumberAndType >> 8) == 5)        /* (the training ground: none) */
        return 0;
    memcpy(w, k_walls, sizeof k_walls);
    return (int32_t)(sizeof k_walls / sizeof k_walls[0]);
}

typedef struct { float s, c, D, midX, midY, scale, x0, y0, camX, camY; } Cam;

/* The world's ground point, z above it, on the output; its size there. */
static float project(const Cam *k, float wx, float wy, float z, float *x, float *y)
{
    const float dx = wx - k->camX, dy = wy - k->camY;
    const float depth = k->D - dy * k->s - z * k->c;
    const float f = k->D / (depth < 1.0f ? 1.0f : depth);
    *x = k->x0 + (k->midX + dx * f) * k->scale;
    *y = k->y0 + (k->midY + (dy * k->c - z * k->s) * f) * k->scale;
    return f;
}

/* The light there (the floodlights mod's; white without it): what a picture's colours are times. */
static int32_t s_lit;
static SDL_Color light_at(float wx, float wy)
{
    float k[3] = { 1.0f, 1.0f, 1.0f };
    if (s_lit)
        Floodlights_LightAt(wx, wy, k);
    return (SDL_Color){ (Uint8)(k[0] * 255.0f + 0.5f), (Uint8)(k[1] * 255.0f + 0.5f), (Uint8)(k[2] * 255.0f + 0.5f), 255 };
}
static SDL_Color times(SDL_Color a, SDL_Color b)
{
    return (SDL_Color){ (Uint8)(a.r * b.r / 255), (Uint8)(a.g * b.g / 255), (Uint8)(a.b * b.b / 255), a.a };
}

static uint32_t rgba_of(uint8_t index)
{
    uint8_t p[4] = { 0, 0, 0, 255 };
    uint32_t out;
    ModApi_PaletteColour(index, &p[0], &p[1], &p[2]);
    memcpy(&out, p, 4);
    return out;
}

static void quad(GfxTexture *t, const float p[4][2], float u0, float v0, float u1, float v1, SDL_Color c)
{
    const GfxVertex v[4] = { { { p[0][0], p[0][1] }, c, { u0, v0 } }, { { p[1][0], p[1][1] }, c, { u1, v0 } },
                             { { p[2][0], p[2][1] }, c, { u1, v1 } }, { { p[3][0], p[3][1] }, c, { u0, v1 } } };
    static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
    Gfx_Geometry(t, v, 4, idx, 6);
}

static void upload_pitch(const uint32_t pal[256], const PitchWall *wall, int32_t walls)
{
    static uint8_t ground[PITCH_W * PITCH_H], tiles[PITCH_W * PITCH_H];
    const ModPitchTileFn mapTile = ModHooks_PitchTiles();   /* (the pitchmaps mod's picture) */
    for (int32_t gy = 0; gy < GRID_ROWS; gy++)
        for (int32_t gx = 0; gx < GRID_COLS; gx++) {
            const uint8_t *t = _s_pitchFullPtrs[gy * GRID_COLS + gx];
            if (mapTile) t = mapTile(gy * GRID_COLS + gx, t);
            for (int32_t y = 0; y < TILE; y++) {
                uint8_t *d = tiles + (gy * TILE + y) * PITCH_W + gx * TILE;
                if (t) memcpy(d, t + y * TILE, TILE);
                else   memset(d, 0, TILE);
            }
        }
    memcpy(ground, tiles, sizeof ground);
    ModHooks_PitchPaint(ground, PITCH_W, PITCH_W, PITCH_H);     /* the mud and the splashes: the weather mod */
    for (int32_t i = 0; i < walls; i++)                         /* (not on what stands up) */
        for (int32_t y = wall[i].y < 0 ? 0 : wall[i].y; y < wall[i].y + wall[i].h && y < PITCH_H; y++) {
            const int32_t x0 = wall[i].x < 0 ? 0 : wall[i].x;
            const int32_t x1 = wall[i].x + wall[i].w > PITCH_W ? PITCH_W : wall[i].x + wall[i].w;
            if (x1 > x0) memcpy(ground + y * PITCH_W + x0, tiles + y * PITCH_W + x0, (size_t)(x1 - x0));
        }
    for (int32_t i = 0; i < PITCH_W * PITCH_H; i++)
        s_rgba[i] = pal[ground[i]];
    ModHooks_PitchTint((uint8_t *)s_rgba, PITCH_W, PITCH_H);    /* (the turf mod's worn grass) */
    Gfx_UpdateTexture(s_pitchTex, s_rgba, PITCH_W * 4);
}

/* A strip of quads, 2 points a step. */
#define STRIP_MAX 520
typedef struct { GfxVertex v[STRIP_MAX * 2]; int idx[STRIP_MAX * 6]; int32_t n, ni; } Strip;
static Strip s_strip;

static void strip_add(const Cam *k, const float a[3], const float b[3], float ua, float va, float ub, float vb, SDL_Color c)
{
    Strip *s = &s_strip;
    float x, y;
    /* (behind the camera, or almost: the strip starts again) */
    if (k->D - (a[1] - k->camY) * k->s - a[2] * k->c < 0.3f * k->D ||
        k->D - (b[1] - k->camY) * k->s - b[2] * k->c < 0.3f * k->D || s->n >= STRIP_MAX) {
        return;
    }
    project(k, a[0], a[1], a[2], &x, &y);
    s->v[s->n * 2] = (GfxVertex){ { x, y }, times(c, light_at(a[0], a[1])), { ua / PITCH_W, va / PITCH_H } };
    project(k, b[0], b[1], b[2], &x, &y);
    s->v[s->n * 2 + 1] = (GfxVertex){ { x, y }, times(c, light_at(b[0], b[1])), { ub / PITCH_W, vb / PITCH_H } };
    if (s->n) {
        const int p = (s->n - 1) * 2;
        const int q[6] = { p, p + 1, p + 3, p, p + 3, p + 2 };
        memcpy(s->idx + s->ni, q, sizeof q);
        s->ni += 6;
    }
    s->n++;
}

static void strip_draw(void)
{
    if (s_strip.ni)
        Gfx_Geometry(s_pitchTex, s_strip.v, s_strip.n * 2, s_strip.idx, s_strip.ni);
    s_strip.n = s_strip.ni = 0;
}

/* Where a wall stands: its foot and its top, the way back (y) and up (z). One whose painted bottom
 * edge touches another's top edge stands on that one. */
typedef struct { float footY, footZ, topY, topZ; int32_t stand; } Stood;

static int32_t is_side(const PitchWall *w) { return w->h > w->w; }

static void stand_up(const PitchWall *w, int32_t n, Stood *s)
{
    int32_t done[MAX_WALLS] = { 0 };
    for (int32_t round = 0; round < n; round++)
        for (int32_t i = 0; i < n; i++) {
            int32_t under = -1;
            if (done[i]) continue;
            for (int32_t j = 0; j < n && under < 0 && !is_side(&w[i]); j++)
                if (j != i && !is_side(&w[j]) && w[j].y == w[i].y + w[i].h &&
                    w[j].x < w[i].x + w[i].w && w[i].x < w[j].x + w[j].w)
                    under = j;
            if (under >= 0 && !done[under] && round < n - 1) continue;
            s[i].footY = under >= 0 ? s[under].topY : (float)(w[i].y + w[i].h);
            s[i].footZ = under >= 0 ? s[under].topZ : 0.0f;
            const float up = w[i].up > 0 ? (float)w[i].up : is_side(&w[i]) ? 8.0f
                           : w[i].tier ? 0.8f * (float)w[i].h : (float)w[i].h;
            s[i].topZ = s[i].footZ + up;
            s[i].topY = s[i].footY - (w[i].tier ? 0.6f * (float)w[i].h : 0.0f);
            if (under >= 0) s[i].stand = s[under].stand = 1;
            done[i] = 1;
        }
}

/* The grass where a wall's picture lies on the ground; under a stand, in shade. */
static void draw_under_wall(const Cam *k, const PitchWall *w, const Stood *s)
{
    const int32_t side = is_side(w);
    const uint8_t g = s->stand || w->tier ? 100 : 255;
    for (int32_t y = 0; y <= w->h; y += side ? 4 : 1) {
        const float wy = (float)(w->y + y), x0 = (float)w->x, x1 = (float)(w->x + w->w);
        const float a[3] = { x0, wy, 0 }, b[3] = { x1, wy, 0 };
        const float sx = side ? 9.0f : 0.0f, sy = side ? wy : (float)(GRASS_Y + y);
        strip_add(k, a, b, x0 + sx, sy, x1 + sx, sy, (SDL_Color){ g, g, g, 255 });
    }
    strip_draw();
}

static void draw_wall(const Cam *k, const PitchWall *w, const Stood *s)
{
    const SDL_Color white = { 255, 255, 255, 255 };
    const float x0 = (float)w->x, x1 = (float)(w->x + w->w), y0 = (float)w->y;
    if (is_side(w))                     /* along the touchline: its strip, stood on edge */
        for (int32_t y = 0; y <= w->h; y += 4) {
            const float wy = y0 + (float)y, x = (x0 + x1) / 2.0f;
            const float a[3] = { x, wy, s->topZ }, b[3] = { x, wy, 0 };
            strip_add(k, a, b, x0 + 0.1f, wy, x1 - 0.1f, wy, white);
        }
    else
        for (int32_t i = 0; i <= w->h; i++) {
            const float t = (float)i / (float)w->h;
            const float wy = s->topY + t * (s->footY - s->topY), z = s->topZ + t * (s->footZ - s->topZ);
            const float a[3] = { x0, wy, z }, b[3] = { x1, wy, z };
            strip_add(k, a, b, x0, y0 + (float)i, x1, y0 + (float)i, white);
        }
    strip_draw();
}

/* The ground. `between`: once more, half seen, from halfway to the next row where a row of the
 * screen passes over most of a texel -- else the far lines, a pixel thick, come and go. */
static void draw_ground(GfxTexture *tex, const Cam *k, int32_t rows, int32_t between)
{
    static GfxVertex v[4096 * 2];
    static int idx[4096 * 6];
    const SDL_Color white = { 255, 255, 255, (Uint8)(between ? 128 : 255) };
    int32_t n = 0, ni = 0;
    if (rows > 4095) rows = 4095;
    for (int32_t i = 0; i <= rows; i++) {
        const float Y = (float)i * (2.0f * k->midY) / (float)rows - k->midY;
        const float den = k->D * k->c + Y * k->s;
        if (den < 1.0f) continue;                           /* (the sky) */
        const float dy = Y * k->D / den, wy = k->camY + dy;
        if (wy < (float)TOP_Y || wy > (float)PITCH_H) continue;
        const float f = k->D / (k->D - dy * k->s);
        const float xl = k->x0 + (k->midX - k->camX * f) * k->scale;
        const float xr = k->x0 + (k->midX + ((float)PITCH_W - k->camX) * f) * k->scale;
        const float y = k->y0 + (k->midY + Y) * k->scale;
        const float step = 2.0f * k->midY / (float)rows * k->D * k->D * k->c / (den * den);  /* texels a row */
        const float v_ = (wy + (!between ? 0.0f : step >= 1.0f ? step / 2.0f
                                : step > 0.6f ? (step - 0.6f) * 1.25f : 0.0f)) / PITCH_H;
        v[n * 2]     = (GfxVertex){ { xl, y }, white, { 0.0f, v_ } };
        v[n * 2 + 1] = (GfxVertex){ { xr, y }, white, { 1.0f, v_ } };
        if (n) {
            const int a = (n - 1) * 2;
            const int q[6] = { a, a + 1, a + 3, a, a + 3, a + 2 };
            memcpy(idx + ni, q, sizeof q);
            ni += 6;
        }
        n++;
    }
    if (ni)
        Gfx_Geometry(tex, v, n * 2, idx, ni);
}

/* The floodlights mod's light over the ground: a small picture of it, smooth between its points,
 * laid down as the pitch is, that the pitch is multiplied by. */
static void light_ground(const Cam *k, int32_t rows)
{
    enum { CELL = 4, W = PITCH_W / CELL, H = PITCH_H / CELL };
    static GfxTexture *tex;
    static uint32_t px[W * H];
    if (!tex && !(tex = Gfx_CreateTexture(W, H, 1)))
        return;
    for (int32_t y = 0; y < H; y++)
        for (int32_t x = 0; x < W; x++) {
            const SDL_Color c = light_at(((float)x + 0.5f) * CELL, ((float)y + 0.5f) * CELL);
            const uint8_t b[4] = { c.r, c.g, c.b, 255 };
            memcpy(&px[y * W + x], b, 4);
        }
    Gfx_UpdateTexture(tex, px, W * 4);
    Gfx_SetBlend(GFX_BLEND_MOD);
    draw_ground(tex, k, rows, 0);
}

/* The walls not drawn yet whose foot is above y (a side wall: all along it, so at once). */
static void draw_walls(const Cam *k, const PitchWall *w, const Stood *s, int32_t n, uint64_t *done, float y)
{
    for (int32_t i = 0; i < n; i++)
        if (!(*done >> i & 1) && (is_side(&w[i]) || s[i].footY <= y)) {
            draw_wall(k, &w[i], &s[i]);
            *done |= 1ull << i;
        }
}

/* ---- the goalnet mod's goals: posts, a bar and a net that stand on the pitch ---- */

typedef struct { float key; int32_t goal, part; } GoalPiece;
enum { GOAL_PIECES = 8, LINES = 6000 };
static float s_line[LINES][6];

/* A point of a goal: over its place on the ground by its whole height, as the men and the ball are drawn
 * (a ball under the bar in the match is under it here). */
static float stand(const Cam *k, float wx, float wy, float z, float *x, float *y)
{
    const float f = project(k, wx, wy, 0, x, y);
    *y -= z * f * k->scale;
    return f;
}

/* Lines as thin quads, `wide` game pixels (at least one of the screen's), all of one colour in the light
 * where each stands. `cast`: their shadow on the ground, along that vector a pixel of height. */
static void draw_lines(const Cam *k, int32_t n, float wide, SDL_Color c, const float *cast)
{
    enum { AT_ONCE = 512 };
    static GfxVertex v[AT_ONCE * 4];
    static int idx[AT_ONCE * 6];
    int32_t q = 0;
    for (int32_t i = 0; i < n; i++) {
        const float *l = s_line[i];
        float x0, y0, x1, y1;
        const float f0 = cast ? project(k, l[0] + cast[0] * l[2], l[1] + cast[1] * l[2], 0, &x0, &y0)
                              : stand(k, l[0], l[1], l[2], &x0, &y0);
        const float f1 = cast ? project(k, l[3] + cast[0] * l[5], l[4] + cast[1] * l[5], 0, &x1, &y1)
                              : stand(k, l[3], l[4], l[5], &x1, &y1);
        const float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy);
        if (len < 0.01f)
            continue;
        float half = wide * k->scale * (f0 + f1) * 0.25f;
        if (half < 0.5f) half = 0.5f;
        const float nx = -dy / len * half, ny = dx / len * half;
        const SDL_Color lit = cast ? c : times(c, light_at(l[0], l[1]));
        const float p[4][2] = { { x0 + nx, y0 + ny }, { x1 + nx, y1 + ny }, { x1 - nx, y1 - ny }, { x0 - nx, y0 - ny } };
        for (int32_t j = 0; j < 4; j++)
            v[q * 4 + j] = (GfxVertex){ { p[j][0], p[j][1] }, lit, { 0, 0 } };
        const int b = q * 4, t[6] = { b, b + 1, b + 2, b, b + 2, b + 3 };
        memcpy(idx + q * 6, t, sizeof t);
        if (++q == AT_ONCE) {
            Gfx_Geometry(NULL, v, q * 4, idx, q * 6);
            q = 0;
        }
    }
    if (q)
        Gfx_Geometry(NULL, v, q * 4, idx, q * 6);
}

/* In the picture at all? (a goal's box and its shadow) */
static int32_t goal_seen(const Cam *k, int32_t goal)
{
    float y, deep, sx, top, bottom;
    GoalNet_Place(goal, &y, &deep);
    if (k->D - (y + 40.0f - k->camY) * k->s < 0.3f * k->D)
        return 0;                       /* (at the camera's feet, or behind it) */
    project(k, k->camX, y - 40.0f, 20.0f, &sx, &top);
    project(k, k->camX, y + 40.0f, 0.0f, &sx, &bottom);
    return bottom > k->y0 && top < k->y0 + 2.0f * k->midY * k->scale;
}

static void goal_shadow(const Cam *k, int32_t goal)
{
    float y, deep, cast[5][3] = { { -0.95f, -0.45f, 90.0f / 255.0f } };
    GoalNet_Place(goal, &y, &deep);
    const int32_t n = GoalNet_Lines(goal, NET_FRAME, s_line, LINES);
    if (n < 2)
        return;
    const float x0 = s_line[0][0], x1 = s_line[1][0], high = s_line[0][5];
    const int32_t casts = s_lit ? Floodlights_Shadows((x0 + x1) * 0.5f, y, cast) : long_shadows() ? 1 : 0;
    for (int32_t c = -1; c < casts; c++) {          /* (-1: the little there is right under the net) */
        const float vx = c < 0 ? 0.0f : cast[c][0] * high * 0.8f, vy = c < 0 ? 0.0f : cast[c][1] * high * 0.8f;
        const float g[4][2] = { { x0, y }, { x1, y }, { x1, y + deep }, { x0, y + deep } };
        GfxVertex v[4];
        const SDL_Color dark = { 0, 0, 0, (Uint8)(c < 0 ? 20 : cast[c][2] * 255.0f * 0.3f) };
        for (int32_t i = 0; i < 4; i++) {
            float x, sy;
            project(k, g[i][0] + vx, g[i][1] + vy, 0, &x, &sy);
            v[i] = (GfxVertex){ { x, sy }, dark, { 0, 0 } };
        }
        static const int idx[6] = { 0, 1, 2, 0, 2, 3 };
        Gfx_Geometry(NULL, v, 4, idx, 6);
        if (c >= 0)
            draw_lines(k, n, 1.6f, (SDL_Color){ 0, 0, 0, (Uint8)(cast[c][2] * 255.0f) }, cast[c]);
    }
}

static void draw_goal(const Cam *k, const GoalPiece *p)
{
    const int32_t n = GoalNet_Lines(p->goal, p->part, s_line, LINES), dark = GoalNet_Dark();
    if (p->part == NET_FRAME) {
        if (dark)                       /* (an edge, or white on white is not seen) */
            draw_lines(k, n, 2.6f, (SDL_Color){ 0, 0, 0, 255 }, NULL);
        draw_lines(k, n, 1.6f, (SDL_Color){ 255, 255, 255, 255 }, NULL);
        return;
    }
    draw_lines(k, n, 0.4f, dark ? (SDL_Color){ 66, 74, 92, 170 } : (SDL_Color){ 255, 255, 255, (Uint8)(p->part == NET_BACK ? 125 : 105) }, NULL);
}

/* The pieces in the order they stand, from the back of the picture: what is in a goal is behind the net
 * on the camera's side of it, and before the other. */
static int32_t goal_pieces(const Cam *k, GoalPiece *out)
{
    int32_t n = 0;
    for (int32_t goal = 0; goal < 2; goal++) {
        float y, deep;
        if (!goal_seen(k, goal))
            continue;
        GoalNet_Place(goal, &y, &deep);
        const float net = deep < 0.0f ? y : y + deep;
        if (deep < 0.0f)
            out[n++] = (GoalPiece){ y + deep, goal, NET_BACK };
        else
            out[n++] = (GoalPiece){ y, goal, NET_FRAME };
        out[n++] = (GoalPiece){ net, goal, NET_ROOF };
        out[n++] = (GoalPiece){ net, goal, NET_SIDES };
        if (deep < 0.0f)
            out[n++] = (GoalPiece){ y, goal, NET_FRAME };
        else
            out[n++] = (GoalPiece){ net, goal, NET_BACK };
    }
    return n;
}

/* The dots the mods gave (View3D_Dot): those on the ground, or those over it from `*at` on that are no
 * nearer than `y` (they are in that order: sort_dots). */
static int32_t s_dotOrder[MAX_DOTS];
static struct { float x, y, z, key; } s_dotAt[MAX_DOTS];
static int by_depth(const void *a, const void *b)
{
    const float x = s_dotAt[*(const int32_t *)a].key, y = s_dotAt[*(const int32_t *)b].key;
    return x < y ? -1 : x > y;
}

/* (one painted on a stand: where that stands, and drawn after the whole of it) */
static void sort_dots(const View *v, const PitchWall *w, const Stood *s, int32_t walls)
{
    for (int32_t i = 0; i < v->dots; i++) {
        const float x = v->dot[i].x, y = v->dot[i].y;
        s_dotOrder[i] = i;
        s_dotAt[i].x = x, s_dotAt[i].y = s_dotAt[i].key = y, s_dotAt[i].z = v->dot[i].z;
        for (int32_t j = 0; (v->dot[i].flags & DOT_PAINTED) && j < walls; j++) {
            if (!s[j].stand || is_side(&w[j]) || y < (float)w[j].y || y >= (float)(w[j].y + w[j].h) ||
                x < (float)w[j].x || x >= (float)(w[j].x + w[j].w))
                continue;
            const float t = (y - (float)w[j].y) / (float)w[j].h;
            int32_t foot = w[j].y + w[j].h;
            s_dotAt[i].y = s[j].topY + t * (s[j].footY - s[j].topY);
            s_dotAt[i].z += s[j].topZ + t * (s[j].footZ - s[j].topZ) + 0.01f;
            for (int32_t m = 0; m < walls; m++)     /* (down to the lowest it stands on) */
                for (int32_t u = 0; u < walls; u++)
                    if (s[u].stand && w[u].y == foot && w[u].h > 0)
                        foot = w[u].y + w[u].h;
            s_dotAt[i].key = (float)foot + 0.5f;
            break;
        }
    }
    qsort(s_dotOrder, (size_t)v->dots, sizeof s_dotOrder[0], by_depth);
}

static void draw_dots(const Cam *k, const View *v, int32_t ground, int32_t *at, float y)
{
    enum { AT_ONCE = 512, PUFF = 32 };
    static GfxVertex vx[AT_ONCE * 4];
    static int idx[AT_ONCE * 6];
    static GfxTexture *puff;
    GfxTexture *tex = NULL;
    int32_t q = 0;
    if (!puff && (puff = Gfx_CreateTexture(PUFF, PUFF, 0)) != NULL) {
        static uint8_t px[PUFF * PUFF][4];          /* four tones, one dithered into the next */
        for (int32_t j = 0; j < PUFF * PUFF; j++) {
            const float dx = ((float)(j % PUFF) + 0.5f) / (PUFF / 2) - 1.0f, dy = ((float)(j / PUFF) + 0.5f) / (PUFF / 2) - 1.0f;
            const float d = 1.0f - sqrtf(dx * dx + dy * dy), full = d <= 0.0f ? 0.0f : d * d * (3.0f - 2.0f * d);
            const int32_t tone = (int32_t)(full * 5.0f + (((j % PUFF) ^ (j / PUFF)) & 1 ? 0.7f : 0.3f));
            memset(px[j], 255, 3);
            px[j][3] = (uint8_t)(tone > 4 ? 255 : tone * 63);
        }
        Gfx_UpdateTexture(puff, px, PUFF * 4);
    }
    for (; *at < v->dots && s_dotAt[s_dotOrder[*at]].key <= y; ++*at) {
        const int32_t i = s_dotOrder[*at];
        const float wx = s_dotAt[i].x, wy = s_dotAt[i].y, z = s_dotAt[i].z;
        GfxTexture *const his = v->dot[i].flags & DOT_PUFF ? puff : NULL;
        if ((z <= 0.0f) != (ground != 0) || k->D - (wy - k->camY) * k->s - z * k->c < 0.3f * k->D)
            continue;
        float x, sy;
        const float f = project(k, wx, wy, z, &x, &sy) * k->scale;
        const float hw = v->dot[i].w * f * 0.5f, hh = v->dot[i].h * f * 0.5f * (ground ? k->c : 1.0f);
        const uint8_t *c = v->dot[i].rgba;
        SDL_Color col = { c[0], c[1], c[2], c[3] };
        if (q && his != tex) {
            Gfx_Geometry(tex, vx, q * 4, idx, q * 6);
            q = 0;
        }
        tex = his;
        if (!(v->dot[i].flags & DOT_GLOWS))
            col = times(col, light_at(wx, wy));
        vx[q * 4]     = (GfxVertex){ { x - hw, sy - hh }, col, { 0, 0 } };
        vx[q * 4 + 1] = (GfxVertex){ { x + hw, sy - hh }, col, { 1, 0 } };
        vx[q * 4 + 2] = (GfxVertex){ { x + hw, sy + hh }, col, { 1, 1 } };
        vx[q * 4 + 3] = (GfxVertex){ { x - hw, sy + hh }, col, { 0, 1 } };
        const int b = q * 4, t[6] = { b, b + 1, b + 2, b, b + 2, b + 3 };
        memcpy(idx + q * 6, t, sizeof t);
        if (++q == AT_ONCE) {
            Gfx_Geometry(tex, vx, q * 4, idx, q * 6);
            q = 0;
        }
    }
    if (q)
        Gfx_Geometry(tex, vx, q * 4, idx, q * 6);
}

/* The Weather mod's fog, over it all: as thick as over the ground seen there. */
static void draw_fog(const Cam *k, float w, float h)
{
    enum { CELL = 8, MAXW = 1024 / CELL + 2, MAXH = 64 };
    static GfxVertex vx[MAXW * MAXH];
    static int idx[MAXW * MAXH * 6];
    float rgb[3];
    const int32_t cols = (int32_t)w / CELL + 2, rows = (int32_t)h / CELL + 2;
    if (!WeatherFog_Shown(rgb) || cols > MAXW || rows > MAXH)
        return;
    int32_t n = 0;
    for (int32_t j = 0; j < rows; j++)
        for (int32_t i = 0; i < cols; i++) {
            const float x = fminf((float)(i * CELL), w), y = fminf((float)(j * CELL), h);
            const float Y = y - k->midY, dy = Y * k->D / (k->c * k->D + Y * k->s), dx = (x - k->midX) * (k->D - dy * k->s) / k->D;
            const SDL_Color c = { (Uint8)(rgb[0] * 255.0f), (Uint8)(rgb[1] * 255.0f), (Uint8)(rgb[2] * 255.0f),
                                  (Uint8)(WeatherFog_At(k->camX + dx, k->camY + dy) * 255.0f + 0.5f) };
            vx[j * cols + i] = (GfxVertex){ { k->x0 + x * k->scale, k->y0 + y * k->scale }, c, { 0, 0 } };
            if (i + 1 < cols && j + 1 < rows) {
                const int a = j * cols + i, q[6] = { a, a + 1, a + cols + 1, a, a + cols + 1, a + cols };
                memcpy(&idx[n], q, sizeof q);
                n += 6;
            }
        }
    Gfx_Geometry(NULL, vx, rows * cols, idx, n);
}

static void view_present(void)
{
    const uint8_t *shown = Platform_FrameShown();
    const View *v = shown && s_view[0].frame == shown ? &s_view[0]
                  : shown && s_view[1].frame == shown ? &s_view[1] : NULL;
    if (!v || s_off || (!ModApi_InMatch() && !ModApi_InReplay()))
        return;

    uint32_t pal[256];
    uint32_t mudPal[256];
    for (int32_t i = 0; i < 256; i++) {
        uint8_t p[4];
        pal[i] = rgba_of((uint8_t)i);
        memcpy(p, &pal[i], 4);
        p[0] = (uint8_t)(p[0] * 0.62f), p[1] = (uint8_t)(p[1] * 0.50f), p[2] = (uint8_t)(p[2] * 0.36f);
        memcpy(&mudPal[i], p, 4);
    }

    if (!s_pitchTex) s_pitchTex = Gfx_CreateTexture(PITCH_W, PITCH_H, 0);
    if (!s_atlasTex) s_atlasTex = Gfx_CreateTexture(ATLAS_W, ATLAS_H, 0);
    if (s_overTex && (s_overW != v->w || s_overH != v->h)) {
        Gfx_DestroyTexture(s_overTex);
        s_overTex = NULL;
    }
    if (!s_overTex) {
        s_overTex = Gfx_CreateTexture(v->w, v->h, 0);
        s_overW = v->w, s_overH = v->h;
    }
    if (!s_pitchTex || !s_atlasTex || !s_overTex)
        return;

    const GfxSpace space = Gfx_Space();
    const GfxBlend blend = Gfx_Blend();
    float px, py, pw, ph;
    int ow, oh;
    Gfx_PictureRect(&px, &py, &pw, &ph);
    Gfx_OutputSize(&ow, &oh);
    Gfx_SetSpace(GFX_SPACE_OUTPUT);

    const float angle = (float)ModApi_SettingInt(SLUG, "angle", 40) * 3.14159265f / 180.0f;
    const Cam k = { .s = sinf(angle), .c = cosf(angle), .D = 1.6f * (float)v->h,
                    .midX = (float)v->w / 2.0f, .midY = (float)v->h / 2.0f, .scale = ph / (float)v->h,
                    .x0 = px, .y0 = py,
                    .camX = (float)v->camX + (float)v->w / 2.0f, .camY = (float)v->camY + (float)v->h / 2.0f };

    s_lit = Floodlights_Lit();
    Gfx_SetBlend(GFX_BLEND_NONE);
    PitchWall wall[MAX_WALLS];
    const int32_t walls = SDL_strcasecmp(ModApi_Setting(SLUG, "walls", "on"), "off") != 0 ? the_walls(wall) : 0;
    upload_pitch(pal, wall, walls);
    {   /* round the pitch and over the stand: its grass, in deep shade */
        uint8_t g[4];
        memcpy(g, &s_rgba[(PITCH_H / 2 + 24) * PITCH_W + PITCH_W / 2], 4);
        Gfx_FillRect(&(SDL_FRect){ px, py, pw, ph },
                     times((SDL_Color){ (uint8_t)(g[0] / 5), (uint8_t)(g[1] / 5), (uint8_t)(g[2] / 5), 255 },
                           light_at(0.0f, 0.0f)));
    }
    draw_ground(s_pitchTex, &k, (int32_t)ph, 0);
    Gfx_SetBlend(GFX_BLEND_ALPHA);
    draw_ground(s_pitchTex, &k, (int32_t)ph, 1);
    if (s_lit)
        light_ground(&k, (int32_t)ph);
    Gfx_SetBlend(GFX_BLEND_NONE);
    Stood stood[MAX_WALLS] = { { 0 } };
    stand_up(wall, walls, stood);
    for (int32_t i = 0; i < walls; i++)
        draw_under_wall(&k, &wall[i], &stood[i]);

    for (int32_t i = 0; i < ATLAS_W * ATLAS_H; i++)
        s_rgba[i] = v->atlas[i] ? !v->mud[i] ? pal[v->atlas[i]] : mudPal[v->atlas[i]] : 0;
    Gfx_UpdateTexture(s_atlasTex, s_rgba, ATLAS_W * 4);
    Gfx_SetBlend(GFX_BLEND_ALPHA);

    int32_t order[MAX_ITEMS];
    for (int32_t i = 0; i < v->n; i++) {
        int32_t j = i;
        for (; j > 0 && v->item[order[j - 1]].key > v->item[i].key; j--)
            order[j] = order[j - 1];
        order[j] = i;
    }
    uint64_t wallDone = 0;
    GoalPiece piece[GOAL_PIECES];
    int32_t pieces = 0, pieceAt = 0;
    if (GoalNet_Shown()) {
        pieces = goal_pieces(&k, piece);
        for (int32_t goal = 0; goal < 2; goal++)
            if (goal_seen(&k, goal))
                goal_shadow(&k, goal);
    }
    int32_t dotAt = 0;
    sort_dots(v, wall, stood, walls);
    draw_dots(&k, v, 1, &dotAt, 1e6f);
    dotAt = 0;
    for (int32_t pass = 0; pass < 2; pass++)
        for (int32_t i = 0; i < v->n; i++) {
            const Item *it = &v->item[order[i]];
            if (pass == 1) {            /* the walls he stands in front of, and the goals' */
                for (; pieceAt < pieces && piece[pieceAt].key <= it->gy; pieceAt++) {
                    draw_walls(&k, wall, stood, walls, &wallDone, piece[pieceAt].key);
                    draw_goal(&k, &piece[pieceAt]);
                }
                draw_walls(&k, wall, stood, walls, &wallDone, it->gy);
                draw_dots(&k, v, 0, &dotAt, it->gy);
            }
            const float u0 = (float)it->ax / ATLAS_W, v0 = (float)it->ay / ATLAS_H;
            const float u1 = (float)(it->ax + it->w) / ATLAS_W, v1 = (float)(it->ay + it->h) / ATLAS_H;
            float p[4][2], x, y;
            if (pass == 0) {
                if (!it->shadow) continue;
                /* laid on the ground, away from a low sun at the near right -- or from each of the
                 * floodlights mod's lights */
                float cast[5][3] = { { -0.95f, -0.45f, 90.0f / 255.0f } };
                const int32_t casts = s_lit ? Floodlights_Shadows(it->gx, it->gy, cast) : 1;
                const float foot = it->top + (float)it->h, up = -it->top, dn = -foot;
                const float l = it->gx + it->left, r = l + (float)it->w;
                for (int32_t c = 0; c < casts; c++) {
                const float lx = cast[c][0], ly = cast[c][1];
                project(&k, l + lx * up, it->gy + ly * up, 0, &p[0][0], &p[0][1]);
                project(&k, r + lx * up, it->gy + ly * up, 0, &p[1][0], &p[1][1]);
                project(&k, r + lx * dn, it->gy + ly * dn, 0, &p[2][0], &p[2][1]);
                project(&k, l + lx * dn, it->gy + ly * dn, 0, &p[3][0], &p[3][1]);
                quad(s_atlasTex, p, u0, v0, u1, v1, (SDL_Color){ 0, 0, 0, (Uint8)(cast[c][2] * 255.0f + 0.5f) });
                }
                continue;
            }
            if (it->flat) {
                const float l = it->gx + it->left, t = it->gy + it->top;
                project(&k, l, t, 0, &p[0][0], &p[0][1]);
                project(&k, l + (float)it->w, t, 0, &p[1][0], &p[1][1]);
                project(&k, l + (float)it->w, t + (float)it->h, 0, &p[2][0], &p[2][1]);
                project(&k, l, t + (float)it->h, 0, &p[3][0], &p[3][1]);
                quad(s_atlasTex, p, u0, v0, u1, v1, light_at(it->gx, it->gy));
                continue;
            }
            const float f = project(&k, it->gx, it->gy, 0, &x, &y) * k.scale;
            const float l = x + it->left * f, t = y + it->top * f;
            const float r = l + (float)it->w * f, b = t + (float)it->h * f;
            p[0][0] = l, p[0][1] = t, p[1][0] = r, p[1][1] = t;
            p[2][0] = r, p[2][1] = b, p[3][0] = l, p[3][1] = b;
            quad(s_atlasTex, p, u0, v0, u1, v1, light_at(it->gx, it->gy));
        }

    for (; pieceAt < pieces; pieceAt++) {
        draw_walls(&k, wall, stood, walls, &wallDone, piece[pieceAt].key);
        draw_goal(&k, &piece[pieceAt]);
    }
    draw_walls(&k, wall, stood, walls, &wallDone, 1e6f);
    draw_dots(&k, v, 0, &dotAt, 1e6f);
    draw_fog(&k, (float)v->w, (float)v->h);

    /* what the game drew over its match, and its HUD: flat */
    const uint8_t *hud = Platform_HudLayerBuffer();
    int32_t stride, any = 0;
    (void)ModApi_Frame(&stride);
    for (int32_t j = 0; j < v->h; j++)
        for (int32_t i = 0; i < v->w; i++) {
            const uint8_t f = shown[j * stride + i], u = hud ? hud[j * v->w + i] : 0;
            const uint32_t c = u ? pal[u] : f != v->clean[j * v->w + i] ? pal[f] : 0;
            s_rgba[j * v->w + i] = c;
            any |= c != 0;
        }
    if (any) {
        Gfx_UpdateTexture(s_overTex, s_rgba, v->w * 4);
        Gfx_DrawTexture(s_overTex, NULL, &(SDL_FRect){ px, py, pw, ph });
    }

    /* the letterbox again, over what leaned out of the picture */
    Gfx_SetBlend(GFX_BLEND_NONE);
    const SDL_Color black = { 0, 0, 0, 255 };
    if (px > 0) {
        Gfx_FillRect(&(SDL_FRect){ 0, 0, px, (float)oh }, black);
        Gfx_FillRect(&(SDL_FRect){ px + pw, 0, (float)ow - px - pw, (float)oh }, black);
    }
    if (py > 0) {
        Gfx_FillRect(&(SDL_FRect){ 0, 0, (float)ow, py }, black);
        Gfx_FillRect(&(SDL_FRect){ 0, py + ph, (float)ow, (float)oh - py - ph }, black);
    }
    Gfx_SetBlend(blend);
    Gfx_SetSpace(space);
}

/* SWOS_VIEW3D_TIME=1: what the view costs a frame, once every 500. */
static void view_frame(void)
{
    static int32_t on = -1, n;
    static Uint64 sum;
    if (on < 0) on = getenv("SWOS_VIEW3D_TIME") != NULL;
    const Uint64 t = SDL_GetPerformanceCounter();
    view_present();
    sum += SDL_GetPerformanceCounter() - t;
    if (++n == 500) {
        if (on) fprintf(stderr, "[view3d] %.2f ms a frame (%s)\n",
                        1000.0 * (double)sum / 500.0 / (double)SDL_GetPerformanceFrequency(), Gfx_IsGpu() ? "GPU" : "SDL");
        n = 0, sum = 0;
    }
}

static void toggle(void) { s_off = !s_off; forget(); }
static void view_init(void) { ModApi_AddHotkey(SLUG, "F8", "the 3D view: on / off", toggle); }

const ModDef ModDef_view3d = {
    .slug = SLUG,
    .init = view_init,
    .spritesBegin = view_begin,
    .spriteDraw = view_sprite,
    .spriteOutside = view_outside,
    .cameraSprite = view_camera_sprite,
    .replayFrameBegin = view_replay_begin,
    .replaySpriteDraw = view_replay_sprite,
    .menuDrawn = forget,
    .frameUnder = view_frame,
};
#endif
