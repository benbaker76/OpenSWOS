/*
 * probe_peer.inc -- the probe's match played between two machines (det_probe.c, PROBE_PEER=1|2:
 * this one's player). The script's sticks, this player's only sent; GGPO-X predicts the
 * other's and rolls back. Every frame's hash as finally played must be the plain run's
 * (PROBE_HUMANS with the same PROBE_DELAY). docs/AMIGA_NETPLAY.md.
 */
#include "ggponet.h"
#include "game_loop.h"
#include "sim_only.h"
#include "endian_helpers.h"
#ifdef SWOS_SDL_BUILD
#include <stdlib.h>
#include <time.h>
static int32_t  net_open(void)  { return 0; }
static void     net_close(void) { }
static uint32_t net_us(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)((uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u);
}
static void idle_wait(void) { struct timespec t = { 0, 2000000 }; nanosleep(&t, 0); }
#else
#include <stdlib.h>
#include "amiga_bsd.h"
#include "amiga_os_alive.h"
#define net_open  Bsd_Open
#define net_close Bsd_Close
#define net_us    Bsd_Microseconds
static void idle_wait(void) { const uint32_t t = net_us(); while (net_us() - t < 2000u) ; }
#endif

void DetProbe_AfterFrame(void);

#ifndef PROBE_PORT
#define PROBE_PORT 19790                /* player 1's; player 2's is the next */
#endif
/* scripts/amiga/lag_proxy.py stands between them, each port's double 100 up; 0: straight to the other. */
#ifndef PROBE_PROXY
#define PROBE_PROXY 100
#endif
#define PEER_TAIL  60                   /* frames past the last recorded, so both confirm it */
#define PEER_WINDOW 8

static struct {
    uint32_t rc, frames, resims, loads, deepest, stalls, waits, desyncs, gone;
    uint32_t usPlay, usSim, usSave, usLoad, usHash, usNet, bytes, wallMs, usProof, sounds, soundsLate, soundsAgain;
} s_peer;                               /* PEER.BIN */

static GGPOSession     *s_ggpo;
static GGPOPlayerHandle s_me;
static uint32_t         s_since;            /* the last frame played, or the start: a stuck match ends */
#define s_pic s_peer.frames
static int32_t          s_running, s_resim, s_waitFrames;
static uint8_t         *s_free[PEER_WINDOW + 4];
static int32_t          s_frees;

#ifdef PROBE_TRAIL              /* where it is, a datagram to 127.0.0.1:19780 at each step: a crash's last words */
static void trail(uint32_t where, uint32_t v)
{
    extern int socket(int, int, int), sendto(int, const void *, int, int, const void *, int);
    static int32_t fd = -1;
    static const struct { uint8_t len, family; uint16_t port; uint32_t addr, zero[2]; } to = { 16, 2, 19780, 0x7F000001, { 0, 0 } };
    uint32_t m[3] = { where, v, (uint32_t)&m };
    if (fd < 0) fd = socket(2, 2, 0);
    sendto(fd, m, 12, 0, &to, 16);
}
#else
#define trail(a, b) ((void)0)
#endif

static bool cb_begin(void *c, const char *g) { (void)c; (void)g; return true; }

static bool cb_save(void *c, unsigned char **buf, int *len, int *sum, int frame)
{
    const uint32_t t = net_us();
    (void)c; (void)frame;
    *buf = s_frees ? s_free[--s_frees] : (uint8_t *)malloc(s_peer.bytes);
    if (!*buf) return false;
    SimState_Save(*buf, SIM_TIER_SIM);
    *len = (int)s_peer.bytes;
    *sum = 0;
    s_peer.usSave += net_us() - t;
    return true;
}

static bool cb_load(void *c, unsigned char *buf, int len, int back)
{
    const uint32_t t = net_us();
    (void)c; (void)len;
    trail(1, (uint32_t)back);
#ifdef SWOS_AMIGA_NETPLAY
    SimOnly_BeforeLoad();
#endif
    SimState_Load(buf, SIM_TIER_SIM);
#ifdef SWOS_AMIGA_NETPLAY
    SimOnly_AfterLoad();
#endif
    trail(2, 0);
    s_peer.loads++;
    if ((uint32_t)back > s_peer.deepest) s_peer.deepest = (uint32_t)back;
    s_peer.usLoad += net_us() - t;
    return true;
}

static void cb_free(void *c, void *buf)
{
    (void)c;
    if (!buf) return;
    if (s_frees < (int32_t)(sizeof s_free / sizeof s_free[0])) s_free[s_frees++] = (uint8_t *)buf;
    else free(buf);
}

/* INPUT.BIN: both players' input for each frame, as finally played. */
static uint8_t s_inputs[PROBE_FRAMES * MATCH_PLAYERS * MATCH_INPUT_SIZE];

/* One frame, first played or played again; its checksum for GGPO's desync check (one frame in
 * SIM_CHECKSUM_EVERY), and its full hash for the record. PROBE_LIGHT: no full hash, which no real
 * match takes -- the record is the checksums alone. */
static uint16_t peer_step(const uint8_t *in)
{
    MatchPlayerInput p[MATCH_PLAYERS];
    int frame = 0;
    uint32_t t = net_us(), h;
    GameFrameResult r;
    ggpo_get_current_frame(s_ggpo, &frame);
    if (frame < PROBE_FRAMES)
        memcpy(s_inputs + (uint32_t)frame * (MATCH_PLAYERS * MATCH_INPUT_SIZE), in, MATCH_PLAYERS * MATCH_INPUT_SIZE);
    SfxAgain_Begin(frame, s_resim);
    for (int32_t i = 0; i < MATCH_PLAYERS; i++)
        MatchStep_UnpackInput(&p[i], in + i * MATCH_INPUT_SIZE);
    MatchStep_ApplyInput(p, -1);
    trail(3, (uint32_t)frame | (uint32_t)s_resim << 16);
    r = GameLoop_Frame();
    trail(4, (uint32_t)r);
    *(s_resim ? &s_peer.usSim : &s_peer.usPlay) += net_us() - t;
    SfxAgain_End();
    t = net_us();
    h = (uint32_t)frame % SIM_CHECKSUM_EVERY ? 0 : SimState_Checksum(SIM_TIER_SIM);
    s_peer.usHash += net_us() - t;
#ifdef PROBE_LIGHT
    if (frame < PROBE_FRAMES)
        BE_WRITE_U32(s_out + (uint32_t)frame * 8, h);
#else
    t = net_us();
    frame_hash((uint32_t)frame);
    s_peer.usProof += net_us() - t;
#endif
    MatchStep_AdvanceClock();
    trail(5, h);
    GameLoop_EndFrame(!s_resim);
    trail(6, 0);
    (void)r;
    DetProbe_AfterFrame();
    return (uint16_t)(h ^ (h >> 16));
}

static bool cb_advance(void *c, int flags)
{
    uint8_t in[MATCH_PLAYERS * MATCH_INPUT_SIZE];
    int gone = 0;
    uint16_t sum;
    (void)c; (void)flags;
    ggpo_synchronize_input(s_ggpo, in, sizeof in, &gone);
    s_resim = 1;
#ifdef SWOS_AMIGA_NETPLAY
    g_simOnly = 1;
#endif
    sum = peer_step(in);
    s_resim = 0;
#ifdef SWOS_AMIGA_NETPLAY
    g_simOnly = 0;
#endif
    s_peer.resims++;
    ggpo_advance_frame(s_ggpo, sum);
    return true;
}

static bool cb_event(void *c, GGPOEvent *e)
{
    (void)c;
    if (e->code == GGPO_EVENTCODE_RUNNING) { s_running = 1; s_since = net_us(); }
    else if (e->code == GGPO_EVENTCODE_DISCONNECTED_FROM_PEER) s_peer.gone = 1;
    else if (e->code == GGPO_EVENTCODE_DESYNC) s_peer.desyncs++;
    else if (e->code == GGPO_EVENTCODE_TIMESYNC && e->u.timesync.frames_ahead > 0.75f)
        s_waitFrames = (int32_t)(e->u.timesync.frames_ahead + 0.25f);
    return true;
}

static void peer_finish(uint32_t rc)
{
    static uint8_t out[sizeof s_peer];
    const uint32_t *v = (const uint32_t *)&s_peer;
    s_peer.rc = rc;
    s_peer.sounds = g_sfxAgain.played; s_peer.soundsLate = g_sfxAgain.late; s_peer.soundsAgain = g_sfxAgain.repeats;
    if (s_ggpo) ggpo_close_session(s_ggpo);
    net_close();
    for (uint32_t i = 0; i < sizeof s_peer / 4; i++)
        for (int32_t b = 0; b < 4; b++)
            out[i * 4 + b] = (uint8_t)(v[i] >> (24 - 8 * b));
    WriteFile((uint8_t *)"PEER.BIN", out, sizeof out);
    WriteFile((uint8_t *)"INPUT.BIN", s_inputs, sizeof s_inputs);
    finish();
}

#ifndef SWOS_SDL_BUILD
/* GGPO-X's failed ASSERT: its text is in the log ring. Out as the game goes. */
extern char _gAmigaLog[];
void exit(int code)
{
    (void)code;
    WriteFile((uint8_t *)"NETFAIL.TXT", (uint8_t *)_gAmigaLog, 2048);
    s_ggpo = 0;
    peer_finish(99);
    __builtin_unreachable();
}
void abort(void) { exit(1); }
#endif

static void peer_start(void)
{
    GGPOSessionCallbacks cb;
    GGPOPlayer p;
    GGPOPlayerHandle h;
    int32_t rc = net_open();
    if (rc)
        peer_finish(10 + (uint32_t)rc);
    s_peer.bytes = SimState_Size(SIM_TIER_SIM);
    memset(&cb, 0, sizeof cb);
    cb.begin_game = cb_begin; cb.save_game_state = cb_save; cb.load_game_state = cb_load;
    cb.free_buffer = cb_free; cb.advance_frame = cb_advance; cb.on_event = cb_event;
    if (ggpo_start_session(&s_ggpo, &cb, "openswos", 2, MATCH_INPUT_SIZE, PROBE_PORT + PROBE_PEER - 1,
                           PEER_WINDOW, 50.0f) != GGPO_OK)
        peer_finish(20);
    ggpo_set_disconnect_timeout(s_ggpo, 20000);
    for (int32_t i = 1; i <= 2; i++) {
        memset(&p, 0, sizeof p);
        p.size = sizeof p;
        p.player_num = i;
        p.type = i == PROBE_PEER ? GGPO_PLAYERTYPE_LOCAL : GGPO_PLAYERTYPE_REMOTE;
        if (i != PROBE_PEER) {
            memcpy(p.u.remote.ip_address, "127.0.0.1", 10);
            p.u.remote.port = (unsigned short)(PROBE_PORT + PROBE_PROXY + i - 1);
        }
        if (ggpo_add_player(s_ggpo, &p, &h) != GGPO_OK)
            peer_finish(21);
        if (i == PROBE_PEER) s_me = h;
    }
    ggpo_set_frame_delay(s_ggpo, s_me, PROBE_DELAY);
}

/* In place of a pass of the match loop: the next frame, when GGPO lets it be played. */
GameFrameResult DetProbe_PeerFrame(void)
{
    static MatchPlayerInput script[MATCH_PLAYERS];
    static uint32_t scripted;
    uint8_t mine[MATCH_INPUT_SIZE], in[MATCH_PLAYERS * MATCH_INPUT_SIZE];
    uint32_t t, sim;
    int gone = 0, confirmed = -1;
    if (!s_ggpo) {
        peer_start();
        s_since = net_us();
    }
    if (scripted == s_peer.frames) {
        script_next(script);
        scripted++;
    }
#if defined(PROBE_STICK) && !defined(SWOS_SDL_BUILD)
    OsAlive_ReadInput(mine);            /* the real stick, buttons and keys, not the script */
#else
    MatchStep_PackInput(&script[PROBE_PEER - 1], mine);
#endif
    for (;;) {
        t = net_us(); sim = s_peer.usSim + s_peer.usHash + s_peer.usProof + s_peer.usSave + s_peer.usLoad;
        ggpo_idle(s_ggpo);
        s_peer.usNet += net_us() - t - (s_peer.usSim + s_peer.usHash + s_peer.usProof + s_peer.usSave + s_peer.usLoad - sim);
        if (net_us() - s_since > (s_running ? 20u : 120u) * 1000000u)
            peer_finish(s_running ? 31 : 30);       /* stuck, or nobody came */
        ggpo_get_confirmed_frame(s_ggpo, &confirmed);
        if (s_peer.gone || s_peer.frames >= PROBE_FRAMES + PEER_TAIL) {
            s_frame = PROBE_FRAMES;
            peer_finish(confirmed >= PROBE_FRAMES ? 0 : 32);
        }
        if (s_running && s_waitFrames > 0) {        /* ahead of the other: let it come up */
            s_waitFrames--;
            s_peer.waits++;
            for (t = net_us(); net_us() - t < 18000u; ) idle_wait();
            continue;
        }
        if (s_running && ggpo_add_local_input(s_ggpo, s_me, mine, sizeof mine) == GGPO_OK &&
            ggpo_synchronize_input(s_ggpo, in, sizeof in, &gone) == GGPO_OK)
            break;
        if (s_running) s_peer.stalls++;
        idle_wait();
    }
#ifdef SWOS_SDL_BUILD
    {   /* PROBE_SLOW=ms: a slower PC, so that the Amiga is the one playing ahead */
        const char *slow = getenv("PROBE_SLOW");
        const uint32_t from = net_us();
        while (slow && net_us() - from < (uint32_t)atoi(slow) * 1000u) idle_wait();
    }
#endif
    if (s_peer.frames == 0) s_peer.wallMs = net_us() / 1000u;
    s_since = net_us();
    {
        const uint16_t sum = peer_step(in);
        s_peer.frames++;
        if (s_peer.frames == PROBE_FRAMES) s_peer.wallMs = net_us() / 1000u - s_peer.wallMs;
        ggpo_advance_frame(s_ggpo, sum);
    }
    return GAME_FRAME_DONE;
}
