/*
 * amiga_int64.c -- 64-bit multiply and divide for a build made for the 68060 too
 * (AMIGA_CPU=-m68020-60, docs/AMIGA_NETPLAY.md): the 68060 has no 32x32=64 multiply and no 64/32
 * divide, so GCC calls libgcc's routines, which -nostdlib leaves out. Empty in any other build.
 */
#include "swos_types.h"

#ifdef SWOS_AMIGA_060

typedef union { int64_t v; uint64_t u; struct { uint32_t hi, lo; } w; } Wide;

__attribute__((used)) int64_t __muldi3(int64_t a, int64_t b)
{
    const Wide x = { a }, y = { b };
    Wide r;
    const uint32_t al = x.w.lo & 0xFFFF, ah = x.w.lo >> 16, bl = y.w.lo & 0xFFFF, bh = y.w.lo >> 16;
    const uint32_t ll = al * bl, lh = al * bh, hl = ah * bl;
    const uint32_t mid = (ll >> 16) + (lh & 0xFFFF) + (hl & 0xFFFF);
    r.w.lo = (mid << 16) | (ll & 0xFFFF);
    r.w.hi = ah * bh + (lh >> 16) + (hl >> 16) + (mid >> 16) + x.w.hi * y.w.lo + x.w.lo * y.w.hi;
    return r.v;
}

static uint64_t divide(uint64_t n, uint64_t d, uint64_t *rest)
{
    Wide q = { 0 }, r = { 0 }, a, b;
    int32_t i;
    a.u = n;
    b.u = d;
    if (a.w.hi == 0 && b.w.hi == 0 && b.w.lo) {
        q.w.lo = a.w.lo / b.w.lo;
        r.w.lo = a.w.lo % b.w.lo;
        *rest = r.u;
        return q.u;
    }
    for (i = 0; i < 64; i++) {              /* a bit at a time: nothing in a frame divides so wide often */
        r.w.hi = r.w.hi << 1 | r.w.lo >> 31;
        r.w.lo = r.w.lo << 1 | a.w.hi >> 31;
        a.w.hi = a.w.hi << 1 | a.w.lo >> 31;
        a.w.lo <<= 1;
        q.w.hi = q.w.hi << 1 | q.w.lo >> 31;
        q.w.lo <<= 1;
        if (r.u >= b.u) {
            r.u -= b.u;
            q.w.lo |= 1;
        }
    }
    *rest = r.u;
    return q.u;
}

__attribute__((used)) uint64_t __udivdi3(uint64_t n, uint64_t d) { uint64_t r; return divide(n, d, &r); }
__attribute__((used)) uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; divide(n, d, &r); return r; }
__attribute__((used)) int64_t __divdi3(int64_t n, int64_t d)
{
    uint64_t r;
    const uint64_t q = divide(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
    return (n < 0) != (d < 0) ? -(int64_t)q : (int64_t)q;
}
__attribute__((used)) int64_t __moddi3(int64_t n, int64_t d)
{
    uint64_t r;
    divide(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
    return n < 0 ? -(int64_t)r : (int64_t)r;
}

#endif
