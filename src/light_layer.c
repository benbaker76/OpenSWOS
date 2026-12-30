/*
 * light_layer.c -- a layer of light over the match's picture (include/light_layer.h,
 * docs/RENDERING.md "The light layer"): the mods' ModApi_Light* (include/mod_api.h) and what the
 * presenters (platform_sdl.c, gpu_present.c) and the captures read.
 *
 * Two pairs of images: the BACK pair the mods write while a frame's sprites are drawn, and the
 * FRONT pair the presenters read, copied over at spritesEnd under a lock (the timer thread can
 * present meanwhile). Shade is kept as 16-bit light per channel while it is written (65535 =
 * full) so shadows that cross multiply without stepping, and packed to bytes at the copy.
 *
 * A back pixel is four 16-bit values, B, G, R and one unused (the order of the front pair's words
 * in memory), so SSE2 -- in every 64-bit PC -- works on one or two whole pixels at a time. The
 * plain C beside each SSE2 block, for the other hosts, gives the same bits.
 */
#ifdef SWOS_SDL_BUILD

#include <math.h>
#define MOD_FASTMATH_NAMES       /* (fminf & co inline: the per-pixel loops; include/mod_fastmath.h) */
#include "mod_fastmath.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#ifdef __SSE2__
#include <emmintrin.h>
#endif
#ifdef __AVX2__
#include <immintrin.h>
#endif

#include "light_layer.h"
#include "mod_api.h"
#include "game_types.h"
#include "display.h"

extern int32_t GameLoop_Active(void);

extern int _screen_width, _screen_height;

static struct {
    int32_t w, h;
    uint16_t *shade;            /* back: B, G, R, unused per pixel, 65535 = full light */
    uint16_t *glow;             /* back: B, G, R, unused per pixel, added, 65535 = white */
    int32_t open;               /* between spritesBegin and spritesEnd */
    int32_t shaded, glowed;     /* this frame: a mod wrote shade / glow */
    float amb[3];               /* this frame's ambient light (ModApi_LightAmbient) */
    uint32_t *fShade, *fGlow;   /* front: 0xAARRGGBB */
    int32_t fw, fh, fOn, fGlowOn;
    uint32_t serial;
    int16_t camX, camY;         /* the camera of the frame the front layer lit */
    SDL_mutex *mtx;
    uint8_t *ground;            /* the frame before anything stood on it (Light_GroundKeep) */
    uint8_t *man;               /* 1: a sprite's pixel is over the ground there (Light_SpriteOver) */
    int32_t gw, gh, kept;       /* their size; this frame's is there */
    int32_t only;               /* ModApi_LightGroundOnly */
    int32_t recent;             /* frames left to keep the ground for: a mod lit one lately */
    uint8_t *dim;               /* 1: a stand keeps the sun from there (ModApi_LightSun), w x h */
    int32_t sun, dimmed;        /* its mode; this frame has some */
} L;

enum { PX = 4 };                /* a back pixel's values */
#define CH(c) (2 - (c))         /* r, g, b (0, 1, 2): its place among them */

#ifdef __SSE2__
/* v x m / 65536, eight channels at a time, m 0..65536: `m16` its low 16 bits, `full` all ones
 * where it is 65536 (v as it is). */
static inline __m128i mul_down(__m128i v, __m128i m16, __m128i full)
{
    return _mm_or_si128(_mm_mulhi_epu16(v, m16), _mm_and_si128(v, full));
}
/* ... to the nearest: (v x m + 32768) >> 16 */
static inline __m128i mul_near(__m128i v, __m128i m16, __m128i full)
{
    return _mm_add_epi16(mul_down(v, m16, full), _mm_srli_epi16(_mm_mullo_epi16(v, m16), 15));
}
/* four 32-bit factors (0..65536) as mul_near's pair */
static inline __m128i low16(__m128i a, __m128i b)
{
    return _mm_packs_epi32(_mm_srai_epi32(_mm_slli_epi32(a, 16), 16), _mm_srai_epi32(_mm_slli_epi32(b, 16), 16));
}
static inline __m128i is_full(__m128i a, __m128i b)
{
    const __m128i one = _mm_set1_epi32(65536);
    return _mm_packs_epi32(_mm_cmpeq_epi32(a, one), _mm_cmpeq_epi32(b, one));
}
/* to8, eight at a time: (v x 255 + 32767) / 65535 is (v + 128) / 257 */
static inline __m128i to8_x8(__m128i v)
{
    return _mm_srli_epi16(_mm_mulhi_epu16(_mm_adds_epu16(v, _mm_set1_epi16(128)), _mm_set1_epi16((int16_t)65281)), 8);
}
#endif

extern volatile uintptr_t _frontbufferBasePtr;
#define SHADOW_COLOUR 8         /* (a sprite's own drop shadow: on the ground) */
#define HUD_Z 8000              /* (src/sprites.c HUD_LAYER_Z_MIN: not in the world) */

/* Before a frame's first sprite, live or a replay's: the pitch as drawn, to tell the ground from
 * what is drawn on it afterwards. */
void Light_GroundKeep(void)
{
    const int32_t w = _screen_width, h = _screen_height;
    const uint8_t *fb = (const uint8_t *)_frontbufferBasePtr;
    L.kept = L.only = 0;
    if (!L.recent || !fb || w <= 0 || h <= 0)     /* (no mod lights: no cost) */
        return;
    if (L.gw != w || L.gh != h || !L.ground || !L.man) {
        free(L.ground);
        free(L.man);
        L.ground = (uint8_t *)malloc((size_t)w * h);
        L.man = (uint8_t *)malloc((size_t)w * h);
        L.gw = w;
        L.gh = h;
        if (!L.ground || !L.man)
            return;
    }
    for (int32_t y = 0; y < h; y++)
        memcpy(L.ground + (size_t)y * w, fb + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES, (size_t)w);
    memset(L.man, 0, (size_t)w * h);
    L.kept = 1;
}

/* A sprite about to be drawn at screen x, y: its pixels are over the ground, whatever their colour
 * (a white shirt on a white line is no change in the frame). */
void Light_SpriteOver(const Sprite *spr, const SpriteGraphics *g, int32_t x, int32_t y)
{
    if (!L.kept || !g || !g->sprData || spr->z.s.i >= HUD_Z)
        return;
    x += _menu_draw_x_offset;
    const int32_t pitch = g->wquads * 16;
    for (int32_t r = 0; r < g->nlines; r++) {
        if (y + r < 0 || y + r >= L.gh)
            continue;
        for (int32_t c = 0; c < g->pixWidth && c < pitch; c++) {
            const uint8_t p = g->sprData[r * pitch + c];
            if (p && p != SHADOW_COLOUR && x + c >= 0 && x + c < L.gw)
                L.man[(size_t)(y + r) * L.gw + x + c] = 1;
        }
    }
}

/* May light be written at x, y (in the layer)? Always, but for ModApi_LightGroundOnly's. */
static inline int32_t lit_here(int32_t x, int32_t y)
{
    if (!L.only || !L.kept || x >= L.gw || y >= L.gh)
        return 1;
    const size_t at = (size_t)y * L.gw + x;
    return !L.man[at] &&
           ((const uint8_t *)_frontbufferBasePtr)[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x] == L.ground[at];
}

static int32_t ensure(void)
{
    const int32_t w = _screen_width, h = _screen_height;
    if (w <= 0 || h <= 0)
        return 0;
    if (L.shade && L.w == w && L.h == h)
        return 1;
    free(L.shade);
    free(L.glow);
    free(L.dim);
    L.shade = (uint16_t *)malloc((size_t)w * h * PX * sizeof(uint16_t));
    L.glow = (uint16_t *)malloc((size_t)w * h * PX * sizeof(uint16_t));
    L.dim = (uint8_t *)malloc((size_t)w * h);
    L.w = L.shade && L.glow && L.dim ? w : 0;
    L.h = L.shade && L.glow && L.dim ? h : 0;
    L.shaded = L.glowed = L.dimmed = 1;     /* (new: clear_back blanks them) */
    return L.w > 0;
}

static void clear_back(void)
{
    if (L.shaded)
        memset(L.shade, 0xFF, (size_t)L.w * L.h * PX * sizeof(uint16_t));
    if (L.glowed)
        memset(L.glow, 0, (size_t)L.w * L.h * PX * sizeof(uint16_t));
    if (L.dimmed)
        memset(L.dim, 0, (size_t)L.w * L.h);
    L.shaded = L.glowed = L.dimmed = 0;
    L.sun = LIGHT_SUN_ANY;
    L.amb[0] = L.amb[1] = L.amb[2] = 1.0f;
}

void Light_FrameBegin(void)
{
    if (!L.mtx)
        L.mtx = SDL_CreateMutex();
    if (!ensure())
        return;
    clear_back();
    L.open = 1;
}

static inline uint8_t to8(uint32_t v16) { return (uint8_t)((v16 * 255u + 32767u) / 65535u); }

/* A back image x `by` (65536 = 1) into a front one. */
static void pack_front(uint32_t *out, const uint16_t *s, size_t n, const uint32_t by[PX])
{
    size_t i = 0;
#ifdef __SSE2__
    const __m128i m = _mm_loadu_si128((const __m128i *)by), m16 = low16(m, m), full = is_full(m, m);
    const __m128i alpha = _mm_set1_epi32((int32_t)0xFF000000u);
    for (; i + 4 <= n; i += 4) {
        const __m128i a = _mm_loadu_si128((const __m128i *)(s + i * PX));
        const __m128i b = _mm_loadu_si128((const __m128i *)(s + (i + 2) * PX));
        const __m128i v = _mm_packus_epi16(to8_x8(mul_down(a, m16, full)), to8_x8(mul_down(b, m16, full)));
        _mm_storeu_si128((__m128i *)(out + i), _mm_or_si128(v, alpha));
    }
#endif
    for (; i < n; i++) {
        const uint16_t *p = s + i * PX;
        out[i] = 0xFF000000u | ((uint32_t)to8((p[2] * by[2]) >> 16) << 16) |
                 ((uint32_t)to8((p[1] * by[1]) >> 16) << 8) | to8((p[0] * by[0]) >> 16);
    }
}

void Light_FrameOpen(void)
{
    if (!L.open)
        Light_FrameBegin();
}

void Light_FrameEnd(void)
{
    if (!L.open)
        return;
    L.open = 0;
    const int32_t ambient = L.amb[0] < 1.0f || L.amb[1] < 1.0f || L.amb[2] < 1.0f;
    const int32_t on = L.shaded || ambient, glowOn = L.glowed;
    const size_t n = (size_t)L.w * L.h;
    L.recent = on || glowOn ? 100 : L.recent > 0 ? L.recent - 1 : 0;
    Light_Lock();
    if (on || glowOn) {
        if (L.fw != L.w || L.fh != L.h || !L.fShade) {
            free(L.fShade);
            free(L.fGlow);
            L.fShade = (uint32_t *)malloc(n * 4);
            L.fGlow = (uint32_t *)malloc(n * 4);
            L.fw = L.w;
            L.fh = L.h;
        }
    }
    if ((on || glowOn) && L.fShade && L.fGlow) {
        uint32_t am[PX] = { 65536, 65536, 65536, 65536 };
        for (int32_t c = 0; c < 3; c++)
            am[CH(c)] = (uint32_t)(fminf(fmaxf(L.amb[c], 0.0f), 1.0f) * 65536.0f);
        pack_front(L.fShade, L.shade, n, am);           /* (unshaded, it is all full light: clear_back) */
        if (glowOn) {
            static const uint32_t same[PX] = { 65536, 65536, 65536, 65536 };
            pack_front(L.fGlow, L.glow, n, same);
        }
        L.fOn = 1;
        L.fGlowOn = glowOn;
        L.camX = Render_CameraX();
        L.camY = Render_CameraY();
        L.serial++;
    } else {
        L.fOn = 0;
    }
    Light_Unlock();
}

void Light_Reset(void)
{
    Light_Lock();
    L.fOn = 0;
    Light_Unlock();
    L.open = 0;
}

void Light_Lock(void)   { if (L.mtx) SDL_LockMutex(L.mtx); }
void Light_Unlock(void) { if (L.mtx) SDL_UnlockMutex(L.mtx); }

int32_t Light_Get(const uint32_t **shade, const uint32_t **glow, int32_t *w, int32_t *h, uint32_t *serial)
{
    /* (GameLoop_Active: the match's end too -- its REPLAY / EXIT screen keeps the light it ended in) */
    if (!L.fOn || !(GameLoop_Active() || ModApi_InReplay()) || L.fw != _screen_width || L.fh != _screen_height)
        return 0;
    /* (only over the picture it was made for: a screen after the final whistle that moves the
     * camera without drawing the sprites -- no spritesEnd, no new layer -- left the last frame's
     * puddles and shadows floating over a different picture: tester report, 2026-12-12) */
    if (L.camX != Render_CameraX() || L.camY != Render_CameraY())
        return 0;
    *shade = L.fShade;
    *glow = L.fGlowOn ? L.fGlow : NULL;
    *w = L.fw;
    *h = L.fh;
    *serial = L.serial;
    return 1;
}

void Light_ApplyToArgb(uint32_t *fb, int32_t w, int32_t h, int32_t pitch)
{
    const uint32_t *shade, *glow;
    int32_t lw, lh;
    uint32_t serial;
    Light_Lock();
    if (Light_Get(&shade, &glow, &lw, &lh, &serial) && lw == w && lh == h) {
        for (int32_t y = 0; y < h; y++)
            for (int32_t x = 0; x < w; x++) {
                uint32_t *p = fb + (size_t)y * pitch + x;
                const uint32_t s = shade[(size_t)y * w + x], g = glow ? glow[(size_t)y * w + x] : 0;
                uint32_t out = *p & 0xFF000000u;
                for (int32_t sh = 0; sh <= 16; sh += 8) {
                    uint32_t c = (((*p >> sh) & 0xFF) * ((s >> sh) & 0xFF) + 127) / 255 + ((g >> sh) & 0xFF);
                    out |= (c > 255 ? 255u : c) << sh;
                }
                *p = out;
            }
    }
    Light_Unlock();
}

/* ---- the mods' side (include/mod_api.h) ---- */

static inline int32_t writable(void) { return L.open && L.w > 0; }

void ModApi_LightGroundOnly(int32_t on) { L.only = on; }

void ModApi_LightSun(int32_t how) { L.sun = how; }

int32_t ModApi_LightSunBlocked(int32_t x, int32_t y)
{
    return L.dimmed && L.dim && x >= 0 && y >= 0 && x < L.w && y < L.h && L.dim[(size_t)y * L.w + x];
}

void ModApi_LightGroundPaint(int32_t x, int32_t y, uint8_t colour)
{
    if (x < 0 || y < 0 || x >= _screen_width || y >= _screen_height)
        return;
    ((uint8_t *)_frontbufferBasePtr)[(size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES + x] = colour;
    if (L.kept && x < L.gw && y < L.gh)
        L.ground[(size_t)y * L.gw + x] = colour;
}

void ModApi_LightAmbient(float r, float g, float b)
{
    if (!writable())
        return;
    L.amb[0] = r;
    L.amb[1] = g;
    L.amb[2] = b;
}

static inline void touch_shade(void) { L.shaded = 1; }   /* (clear_back left it white) */

void ModApi_LightShadePixel(int32_t x, int32_t y, float r, float g, float b)
{
    if (!writable() || x < 0 || y < 0 || x >= L.w || y >= L.h || !lit_here(x, y))
        return;
    touch_shade();
    uint16_t *s = L.shade + ((size_t)y * L.w + x) * PX;
    const float k[3] = { b, g, r };
    for (int32_t c = 0; c < 3; c++) {
        const float m = fminf(fmaxf(k[c], 0.0f), 1.0f);
        s[c] = (uint16_t)((float)s[c] * m + 0.5f);
    }
}

void ModApi_LightAt(int32_t x, int32_t y, float shade[3], float glow[3])
{
    const int32_t in = writable() && x >= 0 && y >= 0 && x < L.w && y < L.h;
    const size_t at = in ? ((size_t)y * L.w + x) * PX : 0;
    for (int32_t c = 0; c < 3; c++) {
        shade[c] = in ? (float)L.shade[at + CH(c)] / 65535.0f * L.amb[c] : 1.0f;
        glow[c] = in && L.glowed ? (float)L.glow[at + CH(c)] / 65535.0f : 0.0f;
    }
}

void ModApi_LightShadeRow(int32_t x, int32_t y, int32_t n, const float *rgb)
{
    if (!writable() || y < 0 || y >= L.h || n <= 0)
        return;
    if (x < 0) {
        rgb -= 3 * x;
        n += x;
        x = 0;
    }
    if (x + n > L.w)
        n = L.w - x;
    if (n <= 0)
        return;
    touch_shade();
    uint16_t *s = L.shade + ((size_t)y * L.w + x) * PX;
    int32_t i = 0;
#ifdef __AVX2__                      /* (four pixels at a time; a build for older PCs: the loop below) */
    const __m256 one = _mm256_set1_ps(1.0f), half = _mm256_set1_ps(0.5f);
    const __m256i bgr = _mm256_setr_epi32(2, 1, 0, 0, 5, 4, 3, 3);      /* (two pixels' r, g, b to b, g, r, any) */
    for (; i + 4 < n; i += 4) {     /* (fourteen floats are read: not the last pixel) */
        __m256i o[2];
        for (int32_t h = 0; h < 2; h++) {
            const __m256 k = _mm256_permutevar8x32_ps(_mm256_loadu_ps(rgb + (i + 2 * h) * 3), bgr);
            const __m256 m = _mm256_min_ps(_mm256_max_ps(k, _mm256_setzero_ps()), one);
            const __m128i v = _mm_loadu_si128((const __m128i *)(s + (i + 2 * h) * PX));
            o[h] = _mm256_cvttps_epi32(_mm256_add_ps(_mm256_mul_ps(_mm256_cvtepi32_ps(_mm256_cvtepu16_epi32(v)), m), half));
        }
        _mm256_storeu_si256((__m256i *)(s + i * PX), _mm256_permute4x64_epi64(_mm256_packus_epi32(o[0], o[1]), 0xD8));
    }
#endif
    for (; i < n; i++)
        for (int32_t c = 0; c < 3; c++) {
            const float m = fminf(fmaxf(rgb[i * 3 + c], 0.0f), 1.0f);
            uint16_t *v = s + i * PX + CH(c);
            *v = (uint16_t)((float)*v * m + 0.5f);
        }
}

void ModApi_LightShadeGrid(int32_t cell, int32_t x0, int32_t y0, int32_t gw, int32_t gh, const float *rgb)
{
    enum { MAXW = 512 };
    static uint32_t line[MAXW * 3];     /* the grid at this picture row: light x 65536 x cell */
    int32_t sh = 0;
    while (sh < 5 && (1 << sh) < cell)
        sh++;
    if (!writable() || (1 << sh) != cell || sh > 4 || gw < 2 || gh < 2 || gw > MAXW)
        return;
    const uint32_t full = 65536u << sh;
    const int32_t yEnd = y0 + (gh - 1) * cell < L.h ? y0 + (gh - 1) * cell : L.h;
    for (int32_t y = y0 > 0 ? y0 : 0; y < yEnd; y++) {
        const int32_t j = (y - y0) >> sh, f = (y - y0) & (cell - 1);
        const float *a = rgb + (size_t)j * gw * 3, *b = a + gw * 3;
        for (int32_t i = 0; i < gw * 3; i++)
            line[i] = (uint32_t)(fm_clamp01(a[i]) * 65536.0f) * (uint32_t)(cell - f) +
                      (uint32_t)(fm_clamp01(b[i]) * 65536.0f) * (uint32_t)f;
        for (int32_t i = 0; i + 1 < gw; i++) {
            const uint32_t *l = line + i * 3, *r = l + 3;
            if ((l[0] & l[1] & l[2] & r[0] & r[1] & r[2]) == full)
                continue;               /* (full light: nothing to do there) */
            const int32_t px = x0 + i * cell;
            const int32_t from = px < 0 ? -px : 0, to = px + cell > L.w ? L.w - px : cell;
            uint16_t *s = L.shade + ((ptrdiff_t)y * L.w + px + from) * PX;
            int32_t k = from;
#ifdef __SSE2__
            /* the light at k (x 65536 << 2 sh), and what each pixel adds to it */
            const __m128i step = _mm_set_epi32(0, (int32_t)(r[0] - l[0]), (int32_t)(r[1] - l[1]), (int32_t)(r[2] - l[2]));
            uint32_t at[3];
            for (int32_t c = 0; c < 3; c++)
                at[c] = l[c] * (uint32_t)(cell - k) + r[c] * (uint32_t)k;
            __m128i v = _mm_set_epi32(0, (int32_t)at[0], (int32_t)at[1], (int32_t)at[2]);
            for (; k < to; k++, s += PX) {
                const __m128i m = _mm_srli_epi32(v, 2 * sh);
                _mm_storel_epi64((__m128i *)s, mul_near(_mm_loadl_epi64((const __m128i *)s), low16(m, m), is_full(m, m)));
                v = _mm_add_epi32(v, step);
            }
#else
            for (; k < to; k++, s += PX)
                for (int32_t c = 0; c < 3; c++) {
                    const uint32_t m = (l[c] * (uint32_t)(cell - k) + r[c] * (uint32_t)k) >> (2 * sh);
                    s[CH(c)] = (uint16_t)((s[CH(c)] * m + 32768u) >> 16);
                }
#endif
            touch_shade();
        }
    }
}

void ModApi_LightShadeBands(int32_t cell, int32_t x0, int32_t y0, int32_t gw, int32_t gh, const float *dark,
                            float step, const float tint[3], int32_t chunk)
{
    enum { LEVELS = 32 };
    uint32_t mul[LEVELS][3];
    if (!writable() || cell <= 0 || gw < 2 || gh < 2 || step <= 0.0f || chunk < 1)
        return;
    for (int32_t i = 0; i < LEVELS; i++)
        for (int32_t c = 0; c < 3; c++)
            mul[i][c] = (uint32_t)(fm_clamp01(1.0f - step * (float)i * tint[c]) * 65536.0f);
#ifdef __SSE2__
    __m128i m16[LEVELS], full[LEVELS];
    for (int32_t i = 0; i < LEVELS; i++) {
        const __m128i m = _mm_set_epi32(65536, (int32_t)mul[i][0], (int32_t)mul[i][1], (int32_t)mul[i][2]);
        m16[i] = low16(m, m);
        full[i] = is_full(m, m);
    }
#endif
    const float per = 1.0f / step, inv = 1.0f / (float)cell;
    for (int32_t j = 0; j + 1 < gh; j++)
        for (int32_t i = 0; i + 1 < gw; i++) {
            const float *q = dark + j * gw + i;
            const float a = q[0] * per + 0.5f, b = q[1] * per + 0.5f, c = q[gw] * per + 0.5f, d = q[gw + 1] * per + 0.5f;
            if (a < 1.0f && b < 1.0f && c < 1.0f && d < 1.0f)
                continue;
            const int32_t px = x0 + i * cell, py = y0 + j * cell;
            for (int32_t y = py < 0 ? -py : 0; y < cell && py + y < L.h; y++) {
                const float fy = ((float)(y / chunk * chunk) + 0.5f * (float)chunk) * inv, l = a + (c - a) * fy, r = b + (d - b) * fy;
                const int32_t xEnd = px + cell > L.w ? L.w - px : cell;
                for (int32_t x = px < 0 ? -px : 0; x < xEnd; ) {     /* (a chunk at a time: one level) */
                    const int32_t x0c = x / chunk * chunk, to = x0c + chunk < xEnd ? x0c + chunk : xEnd;
                    int32_t lev = (int32_t)(l + (r - l) * ((float)x0c + 0.5f * (float)chunk) * inv);
                    if (lev <= 0) {
                        x = to;
                        continue;
                    }
                    if (lev >= LEVELS)
                        lev = LEVELS - 1;
                    uint16_t *s = L.shade + ((size_t)(py + y) * L.w + px + x) * PX;
                    if (L.sun != LIGHT_SUN_ANY) {
                        uint8_t *dim = L.dim + (size_t)(py + y) * L.w + px + x;
                        if (L.sun == LIGHT_SUN_BLOCKS) {
                            memset(dim, 1, (size_t)(to - x));
                            L.dimmed = 1;
                        } else if (L.dimmed && memchr(dim, 1, (size_t)(to - x))) {
                            for (; x < to; x++, s += PX)    /* (the shadow's edge: a pixel at a time) */
                                for (int32_t k = 0; k < 3 && !L.dim[(size_t)(py + y) * L.w + px + x]; k++)
                                    s[CH(k)] = (uint16_t)((s[CH(k)] * (uint64_t)mul[lev][k] + 32768u) >> 16);
                            touch_shade();
                            continue;
                        }
                    }
#ifdef __SSE2__
                    for (; x + 2 <= to; x += 2, s += 2 * PX)
                        _mm_storeu_si128((__m128i *)s, mul_near(_mm_loadu_si128((const __m128i *)s), m16[lev], full[lev]));
                    if (x < to)
                        _mm_storel_epi64((__m128i *)s, mul_near(_mm_loadl_epi64((const __m128i *)s), m16[lev], full[lev]));
#else
                    for (; x < to; x++, s += PX)
                        for (int32_t k = 0; k < 3; k++)
                            s[CH(k)] = (uint16_t)((s[CH(k)] * (uint64_t)mul[lev][k] + 32768u) >> 16);
#endif
                    x = to;
                    touch_shade();
                }
            }
        }
}

static void glow_row(int32_t x, int32_t y, int32_t n, const float *amount, const float rgb[3], int32_t veil)
{
    if (!writable() || y < 0 || y >= L.h)
        return;
    if (x < 0) {
        amount -= x;
        n += x;
        x = 0;
    }
    if (x + n > L.w)
        n = L.w - x;
    if (n <= 0)
        return;
    if (veil)
        touch_shade();
    L.glowed = 1;
    uint16_t *s = L.shade + ((size_t)y * L.w + x) * PX, *g = L.glow + ((size_t)y * L.w + x) * PX;
    float add[PX] = { 0 };
    for (int32_t c = 0; c < 3; c++)
        add[CH(c)] = fmaxf(rgb[c], 0.0f) * 65535.0f;
    for (int32_t i = 0; i < n; i++) {
        const float a = amount[i], m = veil ? 1.0f - a : 1.0f;
        for (int32_t c = 0; c < PX; c++) {
            const float v = (float)g[i * PX + c] * m + add[c] * a;
            g[i * PX + c] = (uint16_t)(int32_t)(v > 65535.0f ? 65535.0f : v);
        }
        if (veil)
            for (int32_t c = 0; c < PX; c++)
                s[i * PX + c] = (uint16_t)(int32_t)((float)s[i * PX + c] * m + 0.5f);
    }
}
void ModApi_LightGlowRow(int32_t x, int32_t y, int32_t n, const float *amount, const float rgb[3]) { glow_row(x, y, n, amount, rgb, 0); }
void ModApi_LightVeilRow(int32_t x, int32_t y, int32_t n, const float *amount, const float rgb[3]) { glow_row(x, y, n, amount, rgb, 1); }

void ModApi_LightGlowPixel(int32_t x, int32_t y, float r, float g, float b)
{
    if (!writable() || x < 0 || y < 0 || x >= L.w || y >= L.h || !lit_here(x, y))
        return;
    L.glowed = 1;
    uint16_t *s = L.glow + ((size_t)y * L.w + x) * PX;
    const float k[3] = { b, g, r };
    for (int32_t c = 0; c < 3; c++) {
        const float v = (float)s[c] + fmaxf(k[c], 0.0f) * 65535.0f;
        s[c] = (uint16_t)(v > 65535.0f ? 65535.0f : v);
    }
}

/* An ellipse's weight at a pixel: 1 inside its core, falling to 0 at its edge over `soft` (0..1 of
 * the radius), the ellipse turned `angle` radians. Calls fn(x, y, weight) for every pixel it
 * touches. */
static inline __attribute__((always_inline))    /* (fn is one of two, known here: inlined too) */
void ellipse(float cx, float cy, float rx, float ry, float angle, float soft,
                    void (*fn)(int32_t, int32_t, float, const float *), const float *arg)
{
    if (rx <= 0.0f || ry <= 0.0f)
        return;
    const float ca = cosf(angle), sa = sinf(angle);
    const float ex = sqrtf(rx * rx * ca * ca + ry * ry * sa * sa), ey = sqrtf(rx * rx * sa * sa + ry * ry * ca * ca);
    int32_t x0 = (int32_t)floorf(cx - ex), x1 = (int32_t)ceilf(cx + ex);
    int32_t y0 = (int32_t)floorf(cy - ey), y1 = (int32_t)ceilf(cy + ey);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > L.w - 1) x1 = L.w - 1;
    if (y1 > L.h - 1) y1 = L.h - 1;
    soft = fminf(fmaxf(soft, 0.001f), 1.0f);
    /* (the same weights as before, worked out with the divisions and the root taken out of the
     * loop where they are not needed: the clouds' and the puddles' ellipses cover the picture) */
    const float aux = ca / rx, auy = sa / rx, avx = -sa / ry, avy = ca / ry, isoft = 1.0f / soft;
    for (int32_t y = y0; y <= y1; y++) {
        const float dy = (float)y + 0.5f - cy;
        for (int32_t x = x0; x <= x1; x++) {
            const float dx = (float)x + 0.5f - cx;
            const float u = dx * aux + dy * auy, v = dx * avx + dy * avy;
            const float d2 = u * u + v * v;
            if (d2 >= 1.0f || !lit_here(x, y))
                continue;
            float wgt = (1.0f - __builtin_sqrtf(d2)) * isoft;
            if (wgt > 1.0f) wgt = 1.0f;
            wgt = wgt * wgt * (3.0f - 2.0f * wgt);
            fn(x, y, wgt, arg);
        }
    }
}

static inline void shade_fn(int32_t x, int32_t y, float wgt, const float *k)
{
    /* (ModApi_LightShadePixel's arithmetic: the ellipse is clipped to the layer already) */
    L.shaded = 1;
    uint16_t *s = L.shade + ((size_t)y * L.w + x) * PX;
    for (int32_t c = 0; c < 3; c++) {
        const float m = fm_clamp01(1.0f - wgt * (1.0f - k[c]));
        s[c] = (uint16_t)((float)s[c] * m + 0.5f);
    }
}

static inline void glow_fn(int32_t x, int32_t y, float wgt, const float *k)
{
    L.glowed = 1;
    uint16_t *s = L.glow + ((size_t)y * L.w + x) * PX;
    for (int32_t c = 0; c < 3; c++) {
        const float v = (float)s[c] + fmaxf(wgt * k[c], 0.0f) * 65535.0f;
        s[c] = (uint16_t)(v > 65535.0f ? 65535.0f : v);
    }
}

void ModApi_LightShadeEllipse(float cx, float cy, float rx, float ry, float angle, float soft,
                              float r, float g, float b)
{
    if (!writable())
        return;
    const float k[3] = { b, g, r };
    ellipse(cx, cy, rx, ry, angle, soft, shade_fn, k);
}

void ModApi_LightGlowEllipse(float cx, float cy, float rx, float ry, float angle, float soft,
                             float r, float g, float b)
{
    if (!writable())
        return;
    const float k[3] = { b, g, r };
    ellipse(cx, cy, rx, ry, angle, soft, glow_fn, k);
}

void ModApi_LightFromWorld(float wx, float wy, float *x, float *y)
{
    *x = wx - (float)Render_CameraX() + (float)_menu_draw_x_offset;
    *y = wy - (float)Render_CameraY();
}

int32_t ModApi_LightSize(int32_t *w, int32_t *h)
{
    *w = writable() ? L.w : 0;
    *h = writable() ? L.h : 0;
    return writable();
}

#endif /* SWOS_SDL_BUILD */
