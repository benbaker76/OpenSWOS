/*
 * amiga_net_match.c -- an online match on the Amiga (docs/AMIGA_NETPLAY.md): what
 * netplay_match.c is on the PC, without its corpora, recordings and reports. The same interface
 * (include/netplay_match.h), the same session (netplay.c), and the same frame, so the other
 * player may be on either.
 *
 * What differs from the PC's: AmigaDOS runs under the match (amiga_os_alive.c); the vertical
 * blank paces the frames and does its own work, once a displayed frame; a frame played again is
 * simulated and not drawn (sim_only.h); and only the SIM tier is saved, which the match is.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "animated_patterns.h"
#include "amiga_bsd.h"
#include "amiga_os_alive.h"
#include "game_loop.h"
#include "match_step.h"
#include "net_clock.h"
#include "netplay.h"
#include "netplay_match.h"
#include "sfx_again.h"
#include "sim_only.h"
#include "sim_state.h"

enum {
    MAX_PREDICTION = 8,                 /* as netplay_match.c's, all four */
    FPS            = 50,
    TIMEOUT_MS     = 10000,
    LINGER_MS      = 3000,
    ARRIVE_MS      = 30000,             /* the other game may still be loading its match */
    POOL           = MAX_PREDICTION + 4,
    OVER_RING      = 64,
    INPUTS_SIZE    = MATCH_PLAYERS * MATCH_INPUT_SIZE,
    FRAME_US       = 1000000 / FPS,
};

extern volatile uint16_t _playGame[1];
extern uint16_t _overlayActiveFlag;
extern volatile uint16_t _currentGameTick, _currentTick;
extern uint16_t          _lastGameTick, _lastFrameTicks, _quitToDos;
extern volatile uint16_t _keyCount;

static struct {
    int32_t  live, prepared, running, player, delay;
    int32_t  peerGone, endFrame, endScan, saved;
    uint32_t lastProgressMs, lingerMs;
    int32_t  lastConfirmed;
    int32_t  paceUs, paceLeft, biasUs, owedUs;  /* the time sync's wait: a frame's share, frames left, */
    uint32_t stateSize;                         /* the learned part; owed to whole vertical blanks */
    const char *abortWhy;
    NetplaySession *session;
    uint8_t *pool[POOL];
    int32_t  pooled;
    uint8_t  over[OVER_RING];           /* per saved frame: the match was over at its start */
    uint32_t frames, loads, resims, waits;
    uint16_t sum;                       /* the last step's frame_checksum */
} s_net;

static int32_t s_outcome, s_resimulating, s_switches = -1, s_hasKey;
static char    s_why[64];
static uint8_t s_key[16];

int32_t NetplayMatch_Enabled(void)      { return s_net.live; }
int32_t NetplayMatch_IsLive(void)       { return s_net.live; }
int32_t NetplayMatch_IsP2P(void)        { return s_net.live; }
/* From the first frame to the last (the screens before it wait on the clock the interrupt runs). */
int32_t NetplayMatch_OwnsClock(void)    { return s_net.live && s_net.prepared; }
int32_t NetplayMatch_Resimulating(void) { return s_resimulating; }
int32_t NetplayMatch_HostSwitches(void) { return s_switches; }
void    NetplayMatch_SetHostSwitches(int32_t switches) { s_switches = switches; }

int32_t NetplayMatch_LiveOutcome(const char **why)
{
    if (why) *why = s_why;
    return s_outcome;
}

void NetplayMatch_SetPacketKey(const uint8_t *key)
{
    s_hasKey = key != NULL;
    if (key) memcpy(s_key, key, sizeof s_key);
}

/* ---- the frame ---- */

static void clock_at_kickoff(void)      /* (netplay_match.c says why, StartLive and p2pFrame) */
{
    _currentGameTick = 0;
    _currentTick = 0;
    _lastGameTick = 0xFFFF;
}

/* The two games' check on each other: netplay_match.c's, taken at the same point of the frame. */
static uint16_t frame_checksum(int32_t frame)
{
    const uint32_t h = (uint32_t)frame % SIM_CHECKSUM_EVERY ? 0 : SimState_Checksum(SIM_TIER_SIM);
    return (uint16_t)(h ^ (h >> 16));
}

static GameFrameResult step(const uint8_t *inputs, int32_t frame, int32_t present)
{
    MatchPlayerInput in[MATCH_PLAYERS];
    GameFrameResult r;
    if (_playGame[0] == 0) {            /* past the end, on a guess or before a correction */
        s_net.sum = frame_checksum(frame);
        return GAME_FRAME_MATCH_OVER;
    }
    for (int32_t p = 0; p < MATCH_PLAYERS; p++)
        MatchStep_UnpackInput(&in[p], inputs + p * MATCH_INPUT_SIZE);
    MatchStep_ApplyInput(in, -1);
    r = GameLoop_Frame();
    s_net.sum = frame_checksum(frame);
    if (r != GAME_FRAME_DONE && r != GAME_FRAME_HELD)
        return r;
    MatchStep_AdvanceClock();
    GameLoop_EndFrame(present);
    return GAME_FRAME_DONE;
}

/* ---- GGPO's callbacks ---- */

static int32_t cb_save(void *ctx, uint8_t **state, int32_t *len, int32_t *sum, int32_t frame)
{
    uint8_t *buf = s_net.pooled ? s_net.pool[--s_net.pooled] : (uint8_t *)malloc(s_net.stateSize);
    (void)ctx;
    if (!buf)
        return 0;
    SimState_Save(buf, SIM_TIER_SIM);
    memcpy(buf + s_net.stateSize - sizeof g_crowdCell, g_crowdCell, sizeof g_crowdCell);
    *state = buf;
    *len = (int32_t)s_net.stateSize;
    *sum = 0;
    if (frame >= 0) {
        s_net.over[frame % OVER_RING] = _playGame[0] == 0;
        if (frame > s_net.saved) s_net.saved = frame;
    }
    return 1;
}

static int32_t cb_load(void *ctx, const uint8_t *state, int32_t len, int32_t back)
{
    (void)ctx; (void)back;
    if ((uint32_t)len != s_net.stateSize)
        return 0;
    SimOnly_BeforeLoad();
    SimState_Load(state, SIM_TIER_SIM);
    memcpy(g_crowdCell, state + s_net.stateSize - sizeof g_crowdCell, sizeof g_crowdCell);
    SimOnly_AfterLoad();
    s_net.loads++;
    return 1;
}

static void cb_free(void *ctx, uint8_t *state)
{
    (void)ctx;
    if (!state)
        return;
    if (s_net.pooled < POOL) s_net.pool[s_net.pooled++] = state;
    else free(state);
}

static int32_t cb_advance(void *ctx)
{
    uint8_t in[INPUTS_SIZE];
    int32_t gone = 0, frame = 0;
    (void)ctx;
    if (Netplay_SyncInput(s_net.session, in, &gone) != NETPLAY_OK)
        return 0;
    Netplay_CurrentFrame(s_net.session, &frame);
    SfxAgain_Begin(frame, 1);
    s_resimulating = 1;
    g_simOnly = 1;
    step(in, frame, 0);
    g_simOnly = 0;
    s_resimulating = 0;
    SfxAgain_End();
    s_net.resims++;
    Netplay_AdvanceFrame(s_net.session, s_net.sum);
    return 1;
}

static void cb_event(void *ctx, const NetplayEvent *ev)
{
    (void)ctx;
    switch (ev->code) {
    case NETPLAY_EVENT_RUNNING:
        s_net.running = 1;
        break;
    case NETPLAY_EVENT_DESYNC:
        fprintf(stderr, "[netplay] desync at frame %d (%04X, %04X)\n", (int)ev->desyncFrame,
                ev->localChecksum, ev->remoteChecksum);
        if (!s_net.abortWhy) s_net.abortWhy = "THE TWO GAMES WENT OUT OF STEP";
        break;
    case NETPLAY_EVENT_DISCONNECTED:
        s_net.peerGone = 1;
        if (s_net.endFrame < 0 && !s_net.abortWhy) s_net.abortWhy = "THE OTHER PLAYER LEFT";
        break;
    case NETPLAY_EVENT_NETWORK_ERROR:
        if (!s_net.abortWhy) s_net.abortWhy = "A NETWORK ERROR ENDED THE MATCH";
        break;
    case NETPLAY_EVENT_TIMESYNC:        /* netplay_match.c's pacing, the same figures */
        s_net.paceUs = s_net.paceLeft = 0;
        if (ev->timeSyncPeriod > 0 && (ev->framesAheadMilli > 250 || ev->framesAheadMilli < -250)) {
            const int32_t close = FRAME_US / 10 * ev->framesAheadMilli / 100 / ev->timeSyncPeriod;
            s_net.biasUs += close / 2;
            if (s_net.biasUs < 0) s_net.biasUs = 0;
            if (s_net.biasUs > FRAME_US / 10) s_net.biasUs = FRAME_US / 10;
            if (close > 0) { s_net.paceUs = close; s_net.paceLeft = ev->timeSyncPeriod; }
        }
        break;
    default:
        break;
    }
}

/* ---- the session ---- */

int32_t NetplayMatch_StartLive(int32_t localPlayer, const char *peerIp, uint16_t peerPort,
                               uint16_t localPort, int32_t delay, int32_t simWidth)
{
    NetplayCallbacks cb;
    NetplayConfig cfg;
    int32_t rc;

    if ((localPlayer != 1 && localPlayer != 2) || !peerIp || !peerIp[0])
        return 1;
    (void)simWidth;                     /* (this display's: P2PLink_AgreedSimWidth) */
    clock_at_kickoff();
    MatchStep_Reset();
    memset(&s_net, 0, sizeof s_net);
    s_outcome = NETPLAY_LIVE_NONE;
    s_why[0] = '\0';
    s_net.player = localPlayer;
    s_net.delay = delay < 0 ? 0 : delay > MAX_PREDICTION - 1 ? MAX_PREDICTION - 1 : delay;
    s_net.endFrame = s_net.lastConfirmed = s_net.saved = -1;
    /* (the crowd's bytes after the registry's: in it, the two games' layouts would differ) */
    s_net.stateSize = SimState_Size(SIM_TIER_SIM) + sizeof g_crowdCell;
    for (int32_t i = 0; i < POOL; i++) {        /* all of them now: no allocation in the match */
        uint8_t *b = (uint8_t *)malloc(s_net.stateSize);
        if (!b) {
            fprintf(stderr, "[netplay] no memory for the rollback states\n");
            while (s_net.pooled) free(s_net.pool[--s_net.pooled]);
            return 1;
        }
        s_net.pool[s_net.pooled++] = b;
    }

    memset(&cb, 0, sizeof cb);
    cb.saveState = cb_save;  cb.loadState = cb_load;  cb.freeState = cb_free;
    cb.advanceFrame = cb_advance;  cb.onEvent = cb_event;
    memset(&cfg, 0, sizeof cfg);
    cfg.localPort = localPort;
    cfg.localPlayer = localPlayer;
    snprintf(cfg.remoteAddress, sizeof cfg.remoteAddress, "%s", peerIp);
    cfg.remotePort = peerPort;
    cfg.inputSize = MATCH_INPUT_SIZE;
    cfg.frameDelay = s_net.delay;
    cfg.maxPrediction = MAX_PREDICTION;
    cfg.fps = FPS;
    cfg.disconnectTimeoutMs = TIMEOUT_MS;
    cfg.disconnectNotifyMs = 1000;
    cfg.hasPacketKey = s_hasKey;
    memcpy(cfg.packetKey, s_key, sizeof cfg.packetKey);
    rc = Netplay_StartP2P(&s_net.session, &cfg, &cb);
    if (rc != NETPLAY_OK) {
        fprintf(stderr, "[netplay] starting the session: %s\n", Netplay_ErrorName(rc));
        while (s_net.pooled) free(s_net.pool[--s_net.pooled]);
        return 1;
    }
    Netplay_SetKickoffPrediction(s_net.session, s_switches < 0 || (s_switches & NETPLAY_SW_KICKOFF_SYNC));
    SfxAgain_Reset(NULL);
    Audio_SetSfxFilter(SfxAgain_Filter);
    s_net.live = 1;
    return 0;
}

int32_t NetplayMatch_Finish(void)
{
    s_outcome = NETPLAY_LIVE_NONE;
    return 0;
}

/* The match is over, however it ended: the machine is the menus' again (netplay_match.c liveEnd). */
static GameFrameResult live_end(int32_t outcome, const char *why)
{
    fprintf(stderr, "[netplay] match %s at frame %u%s%s: %u rollbacks, %u frames again, %u waits\n",
            outcome == NETPLAY_LIVE_FINISHED ? "finished" : "ended early", (unsigned)s_net.frames,
            why ? ": " : "", why ? why : "", (unsigned)s_net.loads, (unsigned)s_net.resims,
            (unsigned)s_net.waits);
#ifdef AMIGA_NET_TEST
    { extern void AmigaNet_TestLog(void); AmigaNet_TestLog(); }
    { extern void AmigaNet_TestEnd(int32_t, const char *, uint32_t, uint32_t, uint32_t);
      AmigaNet_TestEnd(outcome, why, s_net.frames, s_net.loads, s_net.resims); }
#endif
    Netplay_Close(s_net.session);
    Audio_SetSfxFilter(NULL);
    s_net.live = 0;                     /* (before the pool: cb_free is done with) */
    while (s_net.pooled) free(s_net.pool[--s_net.pooled]);
    memset(&s_net, 0, sizeof s_net);
    s_outcome = outcome;
    snprintf(s_why, sizeof s_why, "%s", why ? why : "");
    _gFrameStepInput = 0;
    g_stepInput = 0;
    _keyCount = 0;
    /* A match left before its final whistle is over too, as ESC does it offline (MainKeysCheck):
     * while _playGame is set everything is drawn a scroll margin to the right, and the lobby came
     * back 32 pixels off, its last column outside the picture (Playa's A1200, 2026-12-28). */
    _playGame[0] = 0;
    _overlayActiveFlag = 0;
    return GAME_FRAME_MATCH_OVER;
}

/* This player's controls; ESC leaves. Only the controls are sent (InputSDL_LocalMatchControls):
 * a key of the match's -- a replay, a pause -- leaves its loop, which no session can roll back. */
static uint8_t local_controls(int32_t *leave)
{
    uint8_t in[2];
    OsAlive_ReadInput(in);
    if (in[1] == 0x1B) *leave = 1;
    if (in[1] == 'W') in[0] |= MATCH_BENCH;     /* (the bench's key, for a stick with one button) */
#ifdef AMIGA_NET_TEST
    { extern uint8_t AmigaNet_TestInput(void); in[0] = AmigaNet_TestInput(); }
#endif
    return in[0];
}

int32_t NetplayMatch_Frame(void)
{
    uint8_t mine[MATCH_INPUT_SIZE], in[INPUTS_SIZE];
    MatchPlayerInput local = { 0, 0 };
    int32_t frame = 0, confirmed = -1, gone = 0, leave = 0, rc;
    const uint32_t now = SDL_GetTicks();
    GameFrameResult r;

#ifdef AMIGA_NET_TEST
    { extern void AmigaNet_TestLog(void); AmigaNet_TestLog(); }
#endif
    if (!s_net.prepared) {              /* before GGPO saves frame 0 */
        s_net.lastProgressMs = now;
        g_stepInput = 1;
        _gFrameStepInput = 1;
        MatchStep_Reset();
        MatchStep_ResetControls();
        s_net.prepared = 1;             /* (the clock is ours from here) */
        clock_at_kickoff();
        _lastFrameTicks = 1;
    }
    _keyCount = 0;                      /* before Idle: the frames it plays again read it too */
    local.controls = local_controls(&leave);
    if (leave)
        return live_end(NETPLAY_LIVE_ENDED_EARLY, "YOU LEFT THE MATCH");

    Netplay_Idle(s_net.session);
    if (s_net.abortWhy)
        return live_end(NETPLAY_LIVE_ENDED_EARLY, s_net.abortWhy);
    Netplay_CurrentFrame(s_net.session, &frame);
    Netplay_ConfirmedFrame(s_net.session, &confirmed);
    if (confirmed > s_net.lastConfirmed) {
        s_net.lastConfirmed = confirmed;
        s_net.lastProgressMs = now;
    }
    if (now - s_net.lastProgressMs > (uint32_t)(s_net.running ? TIMEOUT_MS : ARRIVE_MS))
        return live_end(NETPLAY_LIVE_ENDED_EARLY, s_net.running ? "THE CONNECTION WENT QUIET"
                                                               : "THE OTHER PLAYER NEVER ARRIVED");
#ifdef AMIGA_NET_TEST
    { extern int32_t g_amigaNetTestFrames;
      if (g_amigaNetTestFrames && s_net.endFrame < 0 && (int32_t)s_net.frames >= g_amigaNetTestFrames)
          s_net.endFrame = frame; }
#endif
    /* The first frame the match is over at, once no rollback can change it. */
    if (s_net.endFrame < 0 && s_net.running) {
        int32_t last = confirmed + 1 < frame ? confirmed + 1 : frame;
        if (last > s_net.saved) last = s_net.saved;
        for (; s_net.endScan <= last && s_net.endFrame < 0; s_net.endScan++)
            if (s_net.over[s_net.endScan % OVER_RING])
                s_net.endFrame = s_net.endScan;
    }
    if (s_net.endFrame >= 0) {          /* until the other game has all our input: it ends there too */
        int32_t unacked = 1;
        if (!s_net.lingerMs) s_net.lingerMs = now ? now : 1;
        if (Netplay_UnackedInputs(s_net.session, 3 - s_net.player, &unacked) != NETPLAY_OK)
            unacked = 1;
        if (unacked == 0 || s_net.peerGone || now - s_net.lingerMs > LINGER_MS)
            return live_end(NETPLAY_LIVE_FINISHED, NULL);
        SDL_Delay(2);
        return GAME_FRAME_DONE;
    }
    if (!s_net.running) {
        SDL_Delay(2);
        return GAME_FRAME_DONE;
    }

    MatchStep_PackInput(&local, mine);
    rc = Netplay_AddLocalInput(s_net.session, s_net.player, mine);
    if (rc != NETPLAY_OK) {
        if (!Netplay_ShouldWait(rc))
            return live_end(NETPLAY_LIVE_ENDED_EARLY, "A NETWORK ERROR ENDED THE MATCH");
        s_net.waits++;                  /* as far ahead of the other's input as is allowed */
        SDL_Delay(2);
        return GAME_FRAME_DONE;
    }
    if (Netplay_SyncInput(s_net.session, in, &gone) != NETPLAY_OK)
        return live_end(NETPLAY_LIVE_ENDED_EARLY, "A NETWORK ERROR ENDED THE MATCH");
    SfxAgain_Begin(frame, 0);
    r = step(in, frame, 1);
    SfxAgain_End();
    if (r == GAME_FRAME_QUIT)
        return live_end(NETPLAY_LIVE_ENDED_EARLY, "YOU CLOSED THE GAME");
    s_net.frames++;
    s_net.lastProgressMs = now;
    Netplay_AdvanceFrame(s_net.session, s_net.sum);

    /* The time sync's wait, in whole vertical blanks: the only ones there are. */
    s_net.owedUs += s_net.biasUs;
    if (s_net.paceLeft > 0) { s_net.paceLeft--; s_net.owedUs += s_net.paceUs; }
    if (s_net.owedUs >= FRAME_US) {
        s_net.owedUs -= FRAME_US;
        SDL_Delay(FRAME_US / 1000);     /* (not WaitForVSync: it waits for the tick the step moves) */
    }
    return GAME_FRAME_DONE;
}

/* ---- what the lobby asks of the PC's input ---- */
int  InputSDL_PressLatch(void)      { return 1; }       /* (input_sdl.c: a tap between two reads) */
void InputSDL_SetPressLatch(int on) { (void)on; }
int  InputSDL_CallBench(int player) { (void)player; return 0; }     /* button or taps */

#endif
