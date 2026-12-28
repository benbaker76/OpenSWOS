/*
 * probe_bench.inc -- is this Amiga fast enough to play online? (det_probe.c, PROBE_BENCH)
 *
 * No network and no second machine: the scripted match, a state saved every frame, and every
 * tenth frame the worst rollback there can be -- eight frames back, all eight played again.
 * The frame played again must end where it did. SPEED.TXT says what each part took and how many
 * frames were late. For a real 68060 or a PiStorm: an emulator's times mean nothing here.
 */
#include "game_loop.h"
#include "sim_only.h"
#include "endian_helpers.h"
#include "amiga_bsd.h"
#include <stdlib.h>

#define BACK  8
#ifndef EVERY
#define EVERY 10                        /* a rollback every so many frames */
#endif
#define PAL_FRAME_US 20000u

void DetProbe_AfterFrame(void);
extern uint16_t _inSubstitutesMenu;

typedef struct { uint32_t n, us, worst, at; } Timing;       /* us: well under 2^32 for a minute */
static Timing   s_tShown, s_tBench, s_tSave, s_tLoad, s_tAgain, s_tSum, s_tBack;
static uint32_t s_pic, s_wrong, s_long, s_longBench, s_began;
static int32_t  s_resim, s_open;
static uint8_t *s_states[BACK];
static MatchPlayerInput s_sticks[16][MATCH_PLAYERS];
static char     s_text[1024];
static uint32_t s_textLen;

/* SLOW.BIN (PROBE_SLOWEST): each frame's work, 32-bit big-endian microseconds: shown, then played again. */
#ifdef PROBE_SLOWEST
static uint32_t s_work[2][PROBE_FRAMES];
#endif

static uint32_t took(Timing *t, uint32_t from)
{
    const uint32_t us = Bsd_Microseconds() - from;
    t->n++;
    t->us += us;
    if (us > t->worst) { t->worst = us; t->at = s_frame; }
    return us;
}

static void say(const char *s) { while (*s && s_textLen < sizeof s_text) s_text[s_textLen++] = *s++; }
static void say_n(uint32_t v)
{
    char d[12];
    int32_t i = 11;
    d[i] = 0;
    do d[--i] = (char)('0' + v % 10); while (v /= 10);
    say(d + i);
}
static void say_ms(uint32_t us)                         /* to a hundredth */
{
    say_n(us / 1000); say("."); say(us % 1000 < 100 ? "0" : ""); say_n(us % 1000 / 10);
}
static void say_timing(const char *name, const Timing *t)
{
    say(name); say_ms(t->n ? t->us / t->n : 0); say(" ms, worst "); say_ms(t->worst); say(" at frame "); say_n(t->at); say("\n");
}

static void bench_report(void)
{
    const uint32_t wall = Bsd_Microseconds() - s_began;
    const uint16_t cpu = *(uint16_t *)(*(uint32_t *)4 + 296);
    say("OpenSWOS online speed test\nCPU: ");
    say(cpu & 0x80 ? "68060" : cpu & 8 ? "68040" : cpu & 4 ? "68030" : "68020"); say("\n");
    say_timing("Frame shown:            ", &s_tShown);
    say_timing("  with the bench open:  ", &s_tBench);     /* (its menus are slow in any match) */
    say_timing("State saved:            ", &s_tSave);
    say_timing("Sync check, 1 in 8:     ", &s_tSum);
    say_timing("State loaded:           ", &s_tLoad);
    say_timing("Frame played again:     ", &s_tAgain);
    say_timing("Worst rollback, 8 back: ", &s_tBack);
    say("Work longer than a frame (20 ms): "); say_n(s_long); say(" of "); say_n(s_tShown.n);
    say(" frames, bench open "); say_n(s_longBench); say(" of "); say_n(s_tBench.n); say("\n");
    say("Frames a second: "); say_ms((uint32_t)((double)s_frame * 1000000000.0 / (double)wall)); say(" (50 is full speed)\n");
    say("Rollbacks that ended wrong: "); say_n(s_wrong); say("\n");
    say("Sounds: "); say_n(g_sfxAgain.played); say(", repeats kept silent "); say_n(g_sfxAgain.repeats);
    say(", late "); say_n(g_sfxAgain.late); say("\n");
    WriteFile((uint8_t *)"SPEED.TXT", (uint8_t *)s_text, s_textLen);
#ifdef PROBE_SLOWEST
    WriteFile((uint8_t *)"SLOW.BIN", (uint8_t *)s_work, sizeof s_work);
#endif
    Bsd_Close();
    finish();
}

/* One frame, first played or again; `us` its work, without the wait for the display. */
static uint32_t bench_step(uint32_t frame, uint32_t *us)
{
    uint32_t t = Bsd_Microseconds(), sum = 0;
    SfxAgain_Begin((int32_t)frame, s_resim);
    MatchStep_ApplyInput(s_sticks[frame & 15], -1);
    GameLoop_Frame();
    SfxAgain_End();
    t = took(s_resim ? &s_tAgain : _inSubstitutesMenu ? &s_tBench : &s_tShown, t);
#ifdef PROBE_SLOWEST
    s_work[s_resim][frame] = t;
#endif
    *us += t;
    if (frame % SIM_CHECKSUM_EVERY == 0) {
        t = Bsd_Microseconds();
        sum = SimState_Checksum(SIM_TIER_SIM);
        *us += took(&s_tSum, t);
    }
#ifndef PROBE_LIGHT
    sum = frame_hash(frame);
#else
    BE_WRITE_U32(s_out + frame * 8, sum);
#endif
    MatchStep_AdvanceClock();
    GameLoop_EndFrame(!s_resim);
    DetProbe_AfterFrame();
    return sum;
}

static void bench_save(uint32_t frame, uint32_t *us)
{
    const uint32_t t = Bsd_Microseconds();
    SimState_Save(s_states[frame % BACK], SIM_TIER_SIM);
    *us += took(&s_tSave, t);
}

GameFrameResult DetProbe_PeerFrame(void)
{
    uint32_t us = 0;
    if (!s_open) {
        s_open = 1;
        if (Bsd_OpenClock()) {
            say("No FPU found. This test needs a 68040, a 68060 (with its 68060.library) or a PiStorm.\n");
            WriteFile((uint8_t *)"SPEED.TXT", (uint8_t *)s_text, s_textLen);
            finish();
        }
        for (int32_t i = 0; i < BACK; i++)
            if (!(s_states[i] = (uint8_t *)malloc(SimState_Size(SIM_TIER_SIM)))) {
                say("Not enough memory.\n");
                WriteFile((uint8_t *)"SPEED.TXT", (uint8_t *)s_text, s_textLen);
                finish();
            }
        s_began = Bsd_Microseconds();
    }
    script_next(s_sticks[(s_frame + PROBE_DELAY) & 15]);
    if (s_frame >= BACK && s_frame % EVERY == EVERY - 1) {
        /* the frames before this one again, from eight back: as when a late input comes in */
        const uint32_t before = SimState_Checksum(SIM_TIER_SIM);
        uint32_t t = Bsd_Microseconds(), again = 0;
        SimOnly_BeforeLoad();
        SimState_Load(s_states[s_frame % BACK], SIM_TIER_SIM);
        SimOnly_AfterLoad();
        again += took(&s_tLoad, t);
        s_resim = 1;
        g_simOnly = 1;
        for (uint32_t f = s_frame - BACK; f < s_frame; f++) {
            if (f != s_frame - BACK) bench_save(f, &again);
            bench_step(f, &again);
        }
        s_resim = 0;
        g_simOnly = 0;
        s_tBack.n++;
        s_tBack.us += again;
        if (again > s_tBack.worst) { s_tBack.worst = again; s_tBack.at = s_frame; }
        us += again;
        if (SimState_Checksum(SIM_TIER_SIM) != before) s_wrong++;
    }
    bench_save(s_frame, &us);
    bench_step(s_frame, &us);
    if (us > PAL_FRAME_US) (*(_inSubstitutesMenu ? &s_longBench : &s_long))++;
    s_pic = ++s_frame;
    if (s_frame == PROBE_FRAMES)
        bench_report();
    return GAME_FRAME_DONE;
}
