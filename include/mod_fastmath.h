/*
 * mod_fastmath.h -- min, max, clamp and floor for the per-pixel loops of the light layer and the
 * picture mods (SDL builds). The game is built with -fno-builtin (Makefile: the m68k port's
 * habit), so fminf / fmaxf / floorf there are calls into libm -- in a loop over every pixel of
 * every frame, most of its cost (measured: SWOS_MOD_PROFILE=1). These are plain C the compiler
 * turns into single instructions. NaN-free inputs only (as every caller's are).
 */
#ifndef MOD_FASTMATH_H
#define MOD_FASTMATH_H

#include <stdint.h>

static inline float fm_min(float a, float b) { return a < b ? a : b; }
static inline float fm_max(float a, float b) { return a > b ? a : b; }
static inline float fm_clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }
static inline float fm_abs(float v) { return v < 0.0f ? -v : v; }
static inline int32_t fm_floori(float v)        /* (floor, as an int) */
{
    const int32_t i = (int32_t)v;
    return (float)i > v ? i - 1 : i;
}

#endif

/* A file whose hot loops use the libm names can take these instead, all through it: include this
 * after <math.h> with MOD_FASTMATH_NAMES defined. */
#ifdef MOD_FASTMATH_NAMES
#undef fminf
#undef fmaxf
#undef fabsf
#undef floorf
#undef sqrtf
#define fminf fm_min
#define fmaxf fm_max
#define fabsf fm_abs
#define floorf(v) ((float)fm_floori(v))
#define sqrtf(v) __builtin_sqrtf(v)
#endif
