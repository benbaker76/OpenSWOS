/*
 * det_probe.c -- does the Amiga play the same match as the PC? (docs/AMIGA_NETPLAY.md)
 *
 * Built with -DSWOS_DET_PROBE (both targets: `make ... EXTRA_CFLAGS=-DSWOS_DET_PROBE` on the
 * Amiga), the game skips its front end and plays one fixed friendly -- two national teams, both
 * CPU, the Amiga's gameplay with every option pinned, a fixed pitch, no replays -- owning the
 * clock as a netplay step does (one tick a frame, never the vertical-blank interrupt), and
 * records the simulation state's checksum after every frame (SimState_Hash, the registry's
 * PORTABLE encoding: typed fields big-endian, pointers as identities -- what two netplay peers
 * compare). After PROBE_FRAMES frames it writes them to PROBE.BIN in the save folder (big-endian
 * 64-bit words) and quits. scripts/amiga/det_probe.sh runs it on both and names the first frame
 * that differs.
 *
 * An Amiga netplay peer needs the PC's simulation bit for bit: this is the go / no-go for it.
 */
#include "swos_types.h"

#ifdef SWOS_DET_PROBE

#include "game_types.h"
#include "sim_state.h"
#include "display.h"
#include "teams.h"
#include "match_step.h"
#include "sfx_again.h"
#include <string.h>

#ifndef PROBE_FRAMES
#define PROBE_FRAMES 3000           /* a minute of match at 50 frames a second */
#endif
#ifndef PROBE_TEAM1
#define PROBE_TEAM1 0x500B          /* team file 0x50, ordinal 0x0B (the netplay tests' pair) */
#endif
#ifndef PROBE_TEAM2
#define PROBE_TEAM2 0x5202
#endif

extern TeamFileEx _selectedTeams[];
extern uint16_t   _numSelectedTeams;
extern uint8_t    _teamFileBuffer[];
extern uint16_t   _gameLength, _friendlyPitchType, _pitchType, _pitchTypeOrSeason, _friendlySeason;
extern uint16_t   _minSubstitutes, _maxSubstitutes, _autoReplays, _autoSaveHighlights;
extern uint16_t   _allPlayerTeamsEqual, _gameType, _trainingGame, _isCareer;
extern uint16_t   _exitGameFlag, _twoPlayers, _pl1Coach, _pl2Coach;
extern uint16_t   _team1SelectedPlayerIndex, _team2SelectedPlayerIndex;
extern uint16_t   _topTeamPlayerNo, _topTeamCoachNo, _bottomTeamPlayerNo, _bottomTeamCoachNo;
extern uint16_t   _pl1Tactics, _pl2Tactics;
extern volatile uint16_t _currentGameTick, _paused;
extern uint16_t   _currentTick, _lastGameTick;
extern uint16_t   _showingUserStats;
extern int        _gDosGameplay, _gOriginalFireHoldLockout, _gContestOwnRatings;
extern uint16_t   _menuBGImageCmdStream[];
extern uint8_t   *_menuImageStreamBaseEnd;
extern void       InitAndPlayGame(TeamFileEx *team1, TeamFileEx *team2);
extern void       InitUserTactics(void);
extern void       InitTeams(void);
extern void       ProcessImageCommandStream(const uint16_t *cmdBuffer, uint8_t *workBuffer);
extern int16_t    WriteFile(uint8_t *filename, uint8_t *src, uint32_t size);
extern uint8_t    _seed, _randXorIndex, _randXorKey, _seed2, _randXorIndex2, _randXorKey2;
extern uint16_t   _randomSeed, _currentSeasonShowing;
extern uint8_t    _newRandomSeedCopy, _viewRandomPhase;
#ifdef SWOS_SDL_BUILD
extern int32_t    _sim_draw_width;
#endif

static int32_t  s_on, s_first, s_owns;   /* the probe's match; its first frame to come; the clock ours */
static uint32_t s_frame;
#ifdef SWOS_OS_ALIVE
#include "amiga_os_alive.h"
static int32_t  s_testRc;
#endif
static uint8_t  s_out[PROBE_FRAMES * 8];

#if defined(PROBE_PEER) || defined(PROBE_BENCH)     /* the frames are played from here, not by the match loop */
#define PROBE_STEPPED 1
#endif

/* PROBE_REGION_FRAME (or, on SDL, DET_PROBE_REGIONS=<frame> in the environment): at that
 * frame's end, PROBEREG.BIN -- each SIM registry entry's bytes as hashed
 * (SimState_DumpHashed) -- so two runs' files name the entries that differ. */
#ifndef PROBE_REGION_FRAME
#define PROBE_REGION_FRAME -1
#endif
#ifndef PROBE_DUMPS
#define PROBE_DUMPS 64              /* consecutive frames dumped, from PROBE_REGION_FRAME */
#endif
#define DUMP_BYTES 24576u
static uint8_t  s_regions[PROBE_DUMPS * DUMP_BYTES];
static uint32_t s_dumps;
extern uint32_t SimState_DumpHashed(uint8_t *dst, uint32_t cap, uint32_t tiers);

static int32_t region_frame(void)
{
#ifdef SWOS_SDL_BUILD
    extern char *getenv(const char *);
    extern int atoi(const char *);
    const char *e = getenv("DET_PROBE_REGIONS");
    if (e && *e)
        return atoi(e);
#endif
    return PROBE_REGION_FRAME;
}

int32_t DetProbe_OwnsClock(void) { return s_owns; }

static int32_t load_team(uint16_t id, TeamFileEx *out)
{
    const uint8_t file = (uint8_t)(id >> 8), ordinal = (uint8_t)id;
    uint16_t count, i;
    TeamFileEx *rec;
    if (LoadTeamFile(file) != 0)
        return 1;
    count = *(uint16_t *)_teamFileBuffer;       /* host-native count, then the records */
    rec = (TeamFileEx *)(_teamFileBuffer + 2);
    for (i = 0; i < count; i++)
        if (rec[i].team.countryNumber == file && rec[i].team.teamOrdinal == ordinal) {
            memcpy(out, &rec[i], sizeof *out);
#ifdef PROBE_HUMANS
            out->team.teamControls = 2;         /* TEAM_PLAYER_COACH */
#else
            out->team.teamControls = 1;         /* TEAM_COMPUTER */
#endif
            return 0;
        }
    return 1;
}

/* SetupPlayers, while the probe runs: both teams the computer's, no one asked. */
int32_t DetProbe_SetupPlayers(void)
{
    if (!s_on)
        return 0;
    _isCareer = 0;
    _exitGameFlag = 0;
    _team1SelectedPlayerIndex = 0xFFFF;
    _team2SelectedPlayerIndex = 0xFFFF;
    _twoPlayers = 0;
    _pl1Coach = _pl2Coach = 0;
    _topTeamPlayerNo = _topTeamCoachNo = _bottomTeamPlayerNo = _bottomTeamCoachNo = 0;
#ifdef PROBE_HUMANS
    _twoPlayers = 1;
    _topTeamPlayerNo = 1;
    _bottomTeamPlayerNo = 2;
#endif
    _pl1Tactics = (uint16_t)(int16_t)(int8_t)_selectedTeams[0].team.tactics;
    _pl2Tactics = (uint16_t)(int16_t)(int8_t)_selectedTeams[1].team.tactics;
    return 1;
}

/* Before a frame of the match: the first one starts the clock from kick-off (replay_test.c
 * applyFirstFrameSetup, and why the last tick starts one behind). */
#ifndef PROBE_SCRIPT
#define PROBE_SCRIPT 0x1D872B41u
#endif
#ifdef PROBE_HUMANS
/* Two players and a script for their sticks: the same on every machine. Directions held for
 * 4-35 frames, fire for 1-12, the bench called now and then, as an online match's inputs are:
 * through match_step.c. */
static void script_next(MatchPlayerInput in[MATCH_PLAYERS])
{
    static uint32_t r = PROBE_SCRIPT;
#ifdef SWOS_SDL_BUILD
    static int32_t asked;               /* PROBE_SCRIPT=<n> in the environment: another script, unbuilt */
    extern char *getenv(const char *);
    extern int atoi(const char *);
    if (!asked++ && getenv("PROBE_SCRIPT")) r = (uint32_t)atoi(getenv("PROBE_SCRIPT"));
#endif
    static uint8_t  hold[2], fire[2], dir[2];
    static const uint8_t k_dir[9] = { 0, MATCH_UP, MATCH_UP | MATCH_RIGHT, MATCH_RIGHT,
        MATCH_RIGHT | MATCH_DOWN, MATCH_DOWN, MATCH_DOWN | MATCH_LEFT, MATCH_LEFT, MATCH_LEFT | MATCH_UP };
    for (int32_t p = 0; p < 2; p++) {
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        if (hold[p]) hold[p]--;
        else { hold[p] = (uint8_t)(4 + (r & 31)); dir[p] = k_dir[(r >> 8) % 9]; }
        if (fire[p]) fire[p]--;
        else if (((r >> 16) & 31) == 0) fire[p] = (uint8_t)(1 + ((r >> 21) % 12));
        in[p].controls = (uint8_t)(dir[p] | (fire[p] ? MATCH_FIRE : 0) | (((r >> 25) & 127) == 0 ? MATCH_BENCH : 0));
        in[p].key = 0;
    }
}

#ifndef PROBE_DELAY
#define PROBE_DELAY 0           /* the input delay the peers play with: the plain run's to match */
#endif
static void scripted_input(void)
{
    static MatchPlayerInput late[16][MATCH_PLAYERS];
    static uint32_t n;
    script_next(late[(n + PROBE_DELAY) & 15]);
    MatchStep_ApplyInput(late[n++ & 15], (int32_t)s_frame);
}
#endif

#ifdef AUDIO_SFX_FILTERED
static void sound_heard(int32_t frame, uint8_t kind, uint8_t channel, uint16_t id, int32_t late);
#endif
static void frame_start(void)
{
#if defined(PROBE_HUMANS) && !defined(PROBE_STEPPED)
    if (s_on && !s_first)
        scripted_input();
#endif
    if (!s_on || !s_first)
        return;
    s_first = 0;
#ifdef AUDIO_SFX_FILTERED
    SfxAgain_Reset(sound_heard);
    Audio_SetSfxFilter(SfxAgain_Filter);
#endif
#ifdef SWOS_OS_ALIVE
    OsAlive_Enter();
#ifndef PROBE_STEPPED
    s_testRc = OsAlive_TestStart();
#endif
#endif
    s_owns = 1;                         /* (from kick-off: before it the interrupt's, as ever) */
#ifdef SWOS_SDL_BUILD
    {   /* Only the frame step writes game memory from here (docs/ROLLBACK.md, "How the rig
         * plays a match"): the timer thread stops; the interrupt's work runs once a frame,
         * after it (DetProbe_AfterFrame), as on the Amiga and in a netplay step. */
        extern void Platform_QuiesceTimerThread(void);
        Platform_QuiesceTimerThread();
    }
#endif
    _currentGameTick = 0;
    _currentTick = 0;
    _lastGameTick = 0xFFFF;
#ifdef PROBE_HUMANS
    {
        extern int32_t _gFrameStepInput;
        _gFrameStepInput = 1;           /* (a screen that waits for input: a pass a frame) */
#ifndef SWOS_SDL_BUILD
        g_stepInput = 1;
#endif
        MatchStep_Reset();
        MatchStep_ResetControls();
#ifndef PROBE_STEPPED
        scripted_input();
#endif
    }
#endif
}

void DetProbe_FrameStart(void)
{
    frame_start();
#if defined(AUDIO_SFX_FILTERED) && !defined(PROBE_STEPPED)
    if (s_on) SfxAgain_Begin((int32_t)s_frame, 0);
#endif
}

/* After a frame: SimState_Checksum above, the full hash below, both in the record: two proofs. */
static uint32_t frame_hash(uint32_t frame)
{
    const uint64_t h = (uint64_t)SimState_Checksum(SIM_TIER_SIM) << 32 | (uint32_t)SimState_Hash(SIM_TIER_SIM);
    if (frame < PROBE_FRAMES)
        for (int32_t i = 0; i < 8; i++)
            s_out[frame * 8 + i] = (uint8_t)(h >> (56 - 8 * i));
    return (uint32_t)h;
}

#ifdef AUDIO_SFX_FILTERED
/* SOUND.BIN: every effect heard -- its frame, kind, channel, id, big-endian -- to compare a match
 * with rollbacks to a plain one. */
#define SOUNDS 2048
static uint8_t  s_sounds[SOUNDS * 6];
static uint32_t s_soundCount;
static void sound_heard(int32_t frame, uint8_t kind, uint8_t channel, uint16_t id, int32_t late)
{
    uint8_t *o = s_sounds + s_soundCount * 6;
    if (s_soundCount == SOUNDS) return;
    s_soundCount++;
    o[0] = (uint8_t)(frame >> 8); o[1] = (uint8_t)frame;
    o[2] = (uint8_t)(kind | (late ? 0x80 : 0)); o[3] = channel;
    o[4] = (uint8_t)(id >> 8); o[5] = (uint8_t)id;
}
#endif

static void finish(void)
{
    int16_t r;
#ifdef AUDIO_SFX_FILTERED
    if (s_soundCount)
        WriteFile((uint8_t *)"SOUND.BIN", s_sounds, s_soundCount * 6);
#endif
#if defined(SWOS_OS_ALIVE) && !defined(PROBE_STEPPED)
    {
        static uint32_t n[9];
        memcpy(n, OsAlive_TestEnd(), 32);
        n[8] = (uint32_t)s_testRc;
        WriteFile((uint8_t *)"ALIVE.BIN", (uint8_t *)n, sizeof n);
    }
#endif
    if (s_dumps)
        WriteFile((uint8_t *)"PROBEREG.BIN", s_regions, s_dumps * DUMP_BYTES);
    r = WriteFile((uint8_t *)"PROBE.BIN", s_out, s_frame * 8);
#ifdef SWOS_SDL_BUILD
    {
        extern int printf(const char *, ...);
        extern void exit(int);
        printf("[probe] %u frames, PROBE.BIN %s\n", (unsigned)s_frame, r ? "NOT written" : "written");
        exit(r ? 1 : 0);
    }
#else
    {
        (void)r;
        /* Out as the game goes, from startShim (platform_amiga_stubs.c): ExitToDos RETURNS, so
         * called from here the match ran on with the machine given back -- a guru. */
        __asm__ volatile ("jmp probe_leave");
        __builtin_unreachable();
    }
#endif
}

/* After a frame: its checksum, then the clock, once (match_step.c MatchStep_AdvanceClock). */
void DetProbe_FrameEnd(void)
{
    uint32_t h;
    if (!s_on || s_frame >= PROBE_FRAMES)
        return;
    h = frame_hash(s_frame);
    {
#ifdef PROBE_AT                     /* a list of frames to dump, instead of a run of them */
        static const int16_t at[] = { PROBE_AT };
        if (s_dumps < sizeof at / sizeof at[0] && (int32_t)s_frame == at[s_dumps])
#else
        const int32_t from = region_frame();
        if (from >= 0 && (int32_t)s_frame >= from && s_dumps < PROBE_DUMPS)
#endif
            SimState_DumpHashed(s_regions + DUMP_BYTES * s_dumps++, DUMP_BYTES, SIM_TIER_SIM);
    }
#ifdef SWOS_OS_ALIVE
    OsAlive_TestFrame(s_frame, h);
#endif
    (void)h;
    s_frame++;
    _currentTick++;
    if (_paused == 0 && (_gDosGameplay || _showingUserStats == 0))
        _currentGameTick++;
    if (s_frame == PROBE_FRAMES)
        finish();
}

#if defined(PROBE_PIC) && !defined(SWOS_SDL_BUILD)
/* PROBE_PIC=n: the shown screen every n frames, PICxxxx.BIN -- the camera, its place in the
 * buffer, then the window's 272 rows: a match with rollbacks must show what a plain one does. */
static void probe_pic(uint32_t frame)
{
    extern volatile uintptr_t _frontbufferBaseAltPtr;
    extern FixedPoint _cameraX, _cameraY;
    extern uint16_t _cameraXMod320, _cameraYMod320;
    static uint8_t name[] = "PIC0000.BIN";
    static uint8_t pic[8 + SCREEN_HEIGHT * ROW_STRIDE_BYTES];
    if (frame == 0 || frame % PROBE_PIC || frame >= PROBE_FRAMES)
        return;
    for (uint32_t i = 0, v = frame; i < 4; i++, v /= 10)
        name[6 - i] = (uint8_t)('0' + v % 10);
    ((int16_t *)pic)[0] = _cameraX.s.i;
    ((int16_t *)pic)[1] = _cameraY.s.i;
    ((uint16_t *)pic)[2] = _cameraXMod320;
    ((uint16_t *)pic)[3] = _cameraYMod320;
    memcpy(pic + 8, (const uint8_t *)_frontbufferBaseAltPtr + _cameraYMod320 * ROW_STRIDE_BYTES, sizeof pic - 8);
    WriteFile(name, pic, sizeof pic);
}
#else
#define probe_pic(frame) ((void)(frame))
#endif

#ifdef PROBE_PEER
#include "probe_peer.inc"
#elif defined(PROBE_BENCH)
#include "probe_bench.inc"
#endif

/* After a frame's vertical-blank wait: the interrupt's work, once (SDL; on the Amiga the
 * interrupt itself runs there). Its clock increments are ours, so it does not advance them. */
void DetProbe_AfterFrame(void)
{
#ifdef SWOS_SDL_BUILD
    if (s_owns) {
        extern void _Int3TimerHandler(void);
        _Int3TimerHandler();
    }
#elif defined(PROBE_STEPPED)
    if (!s_resim) probe_pic(s_pic);
#else
    if (s_on && s_frame) probe_pic(s_frame - 1);
#endif
}

/* In place of the front end (SWOS.c): set the match up and play it. */
void DetProbe_Run(void)
{
    _gDosGameplay = 0;                  /* the Amiga's gameplay, every option the Amiga's */
    _gOriginalFireHoldLockout = 0;
    _gContestOwnRatings = 0;
#ifdef SWOS_SDL_BUILD
    _sim_draw_width = 336;              /* (the Amiga's width: the margins' animation is decided for it) */
#endif
    _pitchTypeOrSeason = 0;
    _friendlyPitchType = 0;
    _pitchType = 0;
    _friendlySeason = 0;
    _gameLength = 0;
    _minSubstitutes = 2;
    _maxSubstitutes = 5;
    _autoReplays = 0;
    _autoSaveHighlights = 0;
    _allPlayerTeamsEqual = 0;
    _gameType = 0;
    _trainingGame = 0;
    _isCareer = 0;
    /* The seeds the game takes from the clock, pinned (as a netplay match's setup carries them,
     * netplay_setup.c): the same numbers on every machine and every run. */
    _seed = 0x5A; _randXorIndex = 0x13; _randXorKey = 0x77;
    _seed2 = 0x21; _randXorIndex2 = 0x42; _randXorKey2 = 0x0F;
    _randomSeed = 0x1234;
    _currentSeasonShowing = 0xFFFF;
    _newRandomSeedCopy = 0x5D;
    _viewRandomPhase = 0;
    InitUserTactics();
    if (load_team(PROBE_TEAM1, &_selectedTeams[0]) || load_team(PROBE_TEAM2, &_selectedTeams[1])) {
        s_frame = 0;
        finish();                       /* (an empty PROBE.BIN: the teams did not load) */
    }
    _numSelectedTeams = 2;
    ProcessImageCommandStream(_menuBGImageCmdStream, _menuImageStreamBaseEnd);
    InitTeams();
    s_on = 1;
    s_first = 1;
    s_frame = 0;
    InitAndPlayGame(&_selectedTeams[0], &_selectedTeams[1]);
    finish();                           /* (the match ended before PROBE_FRAMES) */
}

#else

int32_t DetProbe_OwnsClock(void) { return 0; }

#endif /* SWOS_DET_PROBE */
