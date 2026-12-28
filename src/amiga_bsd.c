/*
 * amiga_bsd.c -- what GGPO-X's platform code asks of a POSIX machine, on the Amiga: the
 * socket calls on bsdsocket.library (Roadshow, AmiTCP_NG, an emulator's own...), the clock on
 * timer.device's EClock, operator new (docs/AMIGA_NETPLAY.md). Built with NETPLAY=1 only.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <stdlib.h>
#include <stdarg.h>
#include "amiga_bsd.h"
#include "amiga_os_alive.h"

#define SYSBASE (*(uint32_t *)4)
#define U(p)    ((uint32_t)(p))
#define CALL(base, lvo, ...) OsAlive_Call((uint32_t)(base), lvo, &(const OsRegs){ __VA_ARGS__ })

static uint32_t s_sock, s_timerIo, s_timerPort, s_timerBase, s_ticksPerSec;
static uint32_t s_t0[2];

int32_t Bsd_HaveFpu(void)
{
    return (*(uint16_t *)(SYSBASE + 296) & 0x70) != 0;      /* AttnFlags: 68881, 68882, FPU40 */
}

int32_t Bsd_OpenClock(void)
{
    if (!Bsd_HaveFpu())
        return 1;
    s_timerPort = CALL(SYSBASE, -666, 0);                   /* CreateMsgPort, CreateIORequest */
    s_timerIo = CALL(SYSBASE, -654, .a0 = s_timerPort, .d0 = 40);
    if (!s_timerIo)
        return 2;
    if (CALL(SYSBASE, -444, .a0 = U("timer.device"), .d0 = 0, .a1 = s_timerIo, .d1 = 0)) {
        CALL(SYSBASE, -660, .a0 = s_timerIo);
        CALL(SYSBASE, -672, .a0 = s_timerPort);
        s_timerIo = 0;
        return 2;
    }
    s_timerBase = *(uint32_t *)(s_timerIo + 20);            /* io_Device */
    s_ticksPerSec = CALL(s_timerBase, -60, .a0 = U(s_t0));  /* ReadEClock */
    return 0;
}

int32_t Bsd_Open(void)
{
    const int32_t rc = Bsd_OpenClock();
    if (rc)
        return rc;
    s_sock = CALL(SYSBASE, -552, .a1 = U("bsdsocket.library"), .d0 = 0);
    if (!s_sock) {
        Bsd_Close();
        return 3;
    }
    return 0;
}

void Bsd_Close(void)
{
    if (s_sock) CALL(SYSBASE, -414, .a1 = s_sock);
    s_sock = 0;
    if (s_timerIo) {
        CALL(SYSBASE, -450, .a1 = s_timerIo);
        CALL(SYSBASE, -660, .a0 = s_timerIo);               /* DeleteIORequest, DeleteMsgPort */
        CALL(SYSBASE, -672, .a0 = s_timerPort);
    }
    s_timerIo = 0;
}

/* Ticks (709379 a second, PAL) since Bsd_Open, as a double: 53 bits, and the FPU divides. */
static double ticks(void)
{
    uint32_t t[2];
    CALL(s_timerBase, -60, .a0 = U(t));
    return ((double)t[0] - (double)s_t0[0]) * 4294967296.0 + ((double)t[1] - (double)s_t0[1]);
}

uint32_t Bsd_Microseconds(void)
{
    double us = ticks() * 1000000.0 / (double)s_ticksPerSec;
    while (us >= 4294967296.0) us -= 4294967296.0;
    return us < 2147483648.0 ? (uint32_t)(int32_t)us : (uint32_t)(int32_t)(us - 2147483648.0) + 0x80000000u;
}

/* net_clock.h: the link's and the lobby's milliseconds. The library or the clock not open: 0. */
uint32_t SDL_GetTicks(void)
{
    double ms;
    if (!s_timerIo)
        return 0;
    ms = ticks() * 1000.0 / (double)s_ticksPerSec;
    while (ms >= 4294967296.0) ms -= 4294967296.0;
    return ms < 2147483648.0 ? (uint32_t)(int32_t)ms : (uint32_t)(int32_t)(ms - 2147483648.0) + 0x80000000u;
}
void SDL_Delay(uint32_t ms)
{
    const uint32_t t = SDL_GetTicks();
    if (s_timerIo)
        while (SDL_GetTicks() - t < ms) ;
}
uint64_t SDL_GetPerformanceCounter(void)
{
    uint32_t t[2] = { 0, 0 };
    if (s_timerIo)
        CALL(s_timerBase, -60, .a0 = U(t));
    return (uint64_t)t[0] << 32 | t[1];
}

struct timespec { long tv_sec, tv_nsec; };
int clock_gettime(int id, struct timespec *ts)
{
    const double s = ticks() / (double)s_ticksPerSec;
    (void)id;
    ts->tv_sec = (long)s;
    ts->tv_nsec = (long)((s - (double)ts->tv_sec) * 1000000000.0);
    ts->tv_sec += 1;        /* (never 0: platform_linux.cpp takes 0 for "not read yet") */
    return 0;
}

/* ---- sockets ---- */
int Bsd_Errno(void)                 { return (int)CALL(s_sock, -162, 0); }
int close(int s)                    { return (int)CALL(s_sock, -120, .d0 = (uint32_t)s); }
int socket(int f, int t, int p)     { return (int)CALL(s_sock, -30, .d0 = (uint32_t)f, .d1 = (uint32_t)t, .d2 = (uint32_t)p); }
int bind(int s, const void *a, int n) { return (int)CALL(s_sock, -36, .d0 = (uint32_t)s, .a0 = U(a), .d1 = (uint32_t)n); }
int getsockname(int s, void *a, int *n) { return (int)CALL(s_sock, -102, .d0 = (uint32_t)s, .a0 = U(a), .a1 = U(n)); }
int setsockopt(int s, int level, int opt, const void *v, int n)
{
    return (int)CALL(s_sock, -90, .d0 = (uint32_t)s, .d1 = (uint32_t)level, .d2 = (uint32_t)opt, .a0 = U(v), .d3 = (uint32_t)n);
}
int sendto(int s, const void *b, int n, int flags, const void *to, int ton)
{
    return (int)CALL(s_sock, -60, .d0 = (uint32_t)s, .a0 = U(b), .d1 = (uint32_t)n, .d2 = (uint32_t)flags, .a1 = U(to), .d3 = (uint32_t)ton);
}
int recvfrom(int s, void *b, int n, int flags, void *from, int *fromn)
{
    return (int)CALL(s_sock, -72, .d0 = (uint32_t)s, .a0 = U(b), .d1 = (uint32_t)n, .d2 = (uint32_t)flags, .a1 = U(from), .a2 = U(fromn));
}
int fcntl(int s, int cmd, ...)      /* O_NONBLOCK, the one thing asked */
{
    uint32_t on;
    va_list ap;
    if (cmd != 4)
        return 0;
    va_start(ap, cmd);
    on = (va_arg(ap, int) & 4) != 0;
    va_end(ap);
    return (int)CALL(s_sock, -114, .d0 = (uint32_t)s, .d1 = 0x8004667Eu, .a0 = U(&on));     /* FIONBIO */
}
int inet_pton(int family, const char *s, uint32_t *out)
{
    uint32_t v = 0;
    (void)family;
    for (int32_t i = 0; i < 4; i++) {
        uint32_t n = 0;
        if (*s < '0' || *s > '9') return 0;
        while (*s >= '0' && *s <= '9') n = n * 10 + (uint32_t)(*s++ - '0');
        if (n > 255 || (i < 3 && *s++ != '.')) return 0;
        v = v << 8 | n;
    }
    if (*s) return 0;
    *out = v;
    return 1;
}

/* A name's address, asked of the TCP/IP stack (gethostbyname: it may take seconds); 0: none. */
uint32_t Bsd_HostByName(const char *name)
{
    const struct { char *name; char **aliases; int32_t type, length; uint32_t **addresses; } *h =
        (const void *)CALL(s_sock, -210, .a0 = U(name));
    return h && h->type == 2 && h->addresses && h->addresses[0] ? *h->addresses[0] : 0;
}

/* This machine's own address, the one `to` is reached from: a UDP socket "connected" there
 * (nothing is sent) knows it. 0: unknown. */
uint32_t Bsd_LocalAddress(uint32_t to)
{
    struct { uint8_t len, family; uint16_t port; uint32_t addr, zero[2]; } a = { 16, 2, 9, to, { 0, 0 } };
    const int s = socket(2, 2, 0);
    int n = sizeof a;
    if (s < 0)
        return 0;
    if (CALL(s_sock, -54, .d0 = (uint32_t)s, .a0 = U(&a), .d1 = sizeof a) != 0 || getsockname(s, &a, &n) != 0)
        a.addr = 0;
    close(s);
    return a.addr;
}

const char *inet_ntop(int family, const void *in, char *out, int n)
{
    const uint8_t *b = (const uint8_t *)in;
    char *p = out;
    (void)family;
    if (n < 16)
        return 0;
    for (int32_t i = 0; i < 4; i++) {
        const uint32_t v = b[i];
        if (v > 99) *p++ = (char)('0' + v / 100);
        if (v > 9) *p++ = (char)('0' + v / 10 % 10);
        *p++ = (char)('0' + v % 10);
        *p++ = i < 3 ? '.' : 0;
    }
    return out;
}

/* ---- the rest ---- */
int rand(void)
{
    static uint32_t r;
    if (!r) r = Bsd_Microseconds() ^ U(s_sock) ^ 0x9E3779B9u;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    return (int)(r & 0x7FFFFFFF);
}

void *_Znwj(size_t n)               { return malloc(n); }       /* operator new, delete */
void *_Znwm(size_t n)               { return malloc(n); }
void  _ZdlPv(void *p)               { if (p) free(p); }
void  _ZdlPvj(void *p, size_t n)    { (void)n; if (p) free(p); }
void  _ZdlPvm(void *p, size_t n)    { (void)n; if (p) free(p); }

#endif

/* GGPO-X's failed ASSERT and the libraries' last resort: the game's own panic, like any other
 * broken invariant (the text is in _gAmigaLog). Weak: a test build ends its own way. */
#ifdef SWOS_AMIGA_NETPLAY
extern uint16_t _panicReasonCode;
extern void PanicHaltLoop(void);
__attribute__((weak, noreturn)) void exit(int code)
{
    (void)code;
    _panicReasonCode = 0x6670;
    for (;;)
        PanicHaltLoop();
}
__attribute__((weak, noreturn)) void abort(void) { exit(1); }
#endif
