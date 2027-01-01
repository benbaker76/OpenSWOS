/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
/* game_loop.c — Game Loop, MainKeysCheck, Highlights Playback, AssignFakeGoalsToScorers
 *
 * Chunk 41: 10 functions (7 exported + 2 static + 1 helper)
 */

#include "sim_only.h"
#include "raster_bars.h"     /* -DRASTER_BARS: the frame's phases as colour bands */
#include "game_loop.h"
#include "dos_sound.h"
#include "game_types.h"
#include "display.h"
#include "deterministic.h"
#include "dos_mode.h"        /* _gGameplayStyle (CAMERA_VALID_BY_RULE) */

/* ---- Extern globals (data section, exported from asm/Data.c) ---- */
extern uint16_t _gameCanceled;
extern uint16_t _instantReplayFlag;
extern volatile uint16_t _saveHighlightScene;
extern volatile uint16_t _fadeAndSaveHighlightScene;
extern uint16_t _spaceReplayTimer;
extern uint16_t _subsWriteOnly;
extern volatile uint16_t _playGame;
extern volatile uint16_t _playHighlightFlag;
extern uint16_t _normalReplayRunning;
extern uint16_t _userRequestedReplay;
extern uint16_t _overlayFlagBackup;
extern volatile uint16_t _paused;
extern volatile uint16_t _panicReasonCode;
extern void PanicHaltLoop(void);
extern uint16_t _overlayActiveFlag;
extern volatile uint16_t _currentTick;
extern volatile uint16_t _currentGameTick;
extern volatile uint16_t _currentKey;
extern uint16_t _frameCount;
extern volatile uint16_t _fadeState;
extern volatile uint16_t _fadeInitFlag;
extern volatile uint16_t _goIntoHighlightsLoop;
extern uint16_t _replayState;
extern uint16_t _showingUserStats;
extern uint16_t _trainingGame;
extern uint16_t _inSubstitutesMenu;
extern uint16_t _gameState;
extern uint16_t _gameStatePl;
extern uint16_t _crowdChantsOn;
extern uint16_t _spinBigS;
extern uint16_t _currentPlayerIndicatorPosition;
extern uint16_t _bench1Called;
extern uint16_t _bench2Called;
extern uint16_t _fireBlocked;
extern volatile uint16_t _goalCameraMode;
extern uint16_t _isGameFriendly;
extern uint16_t _replaySelected;
extern uint16_t _team1NumAllowedInjuries;
extern uint16_t _team2NumAllowedInjuries;
extern uint16_t _extraTimeState;
extern uint16_t _penaltiesState;
extern uint16_t _writeOnly01;
extern uint32_t _gameTime;
extern FixedPoint _cameraX;
extern FixedPoint _cameraY;
extern int16_t  _oldCameraX, _oldCameraY;
extern uint16_t _cameraCoordinatesValid;

/* The Amiga AGA match frame overlaps the undraw with the logic (see runFrame's body). */
#if defined(AGA) && !defined(SWOS_SDL_BUILD)
#define MATCH_BACKGROUND_UNDRAW 1
#else
#define MATCH_BACKGROUND_UNDRAW 0
#endif

/* Whether a break may go on (_cameraCoordinatesValid) comes from the frame itself, not from the
 * scroll: on SDL, which has no scroll, and wherever both sides of an online match must agree
 * (from SWOS United 2caee87f, 7299c985). */
#if defined(SWOS_SDL_BUILD) || defined(SWOS_DET_PROBE) || defined(SWOS_AMIGA_NETPLAY)
#define CAMERA_VALID_BY_RULE 1
#else
#define CAMERA_VALID_BY_RULE 0
#endif
/* Where the camera stood on the last two frames, x and y: the last frame's, then the one's before.
 * Match state (sim_state.c). */
int16_t _cameraDrawn[4];
extern FixedPoint _cameraY;
extern volatile int16_t _waitingInterrupt;
extern uint32_t _irqCookieObfuscated;
extern uint16_t _quitToDos;

extern uint8_t _pl1Fire;
extern uint8_t _pl2Fire;
extern TeamGeneralInfo *_teamScoredDataPtr;

extern TeamGame _topTeamInGame;
extern TeamGame _bottomTeamInGame;
extern TeamGeneralInfo _topTeamData;
extern TeamGeneralInfo _bottomTeamData;

extern uint16_t _statsTeam1Goals;
extern uint16_t _statsTeam2Goals;
extern uint16_t _statsTeam1GoalsCopy;
extern uint16_t _statsTeam2GoalsCopy;
extern uint16_t _team1TotalGoals;
extern uint16_t _team2TotalGoals;
extern uint16_t _pl1Tactics;
extern uint16_t _pl2Tactics;
extern void *_playersPositionsByTactics[18];

extern uint16_t _hilSceneNumber;
extern volatile uint16_t _numScenesInHilFile;
extern uint8_t _hilStartOfGoalsBuffer[];
extern uint8_t *_goalBasePtr;
extern uint8_t *_currentHilPtr;
extern uint8_t *_nextGoalPtr;

/* kAbortLossScorerWeightTable is in code section of SWOS2.s — 12 bytes */
extern int8_t _kAbortLossScorerWeightTable[12];

/* ---- Extern function declarations (already ported or asm) ---- */
extern void LoadSfxResources(void);
extern void EnsureSfxLoadedAndStart(void);
extern void SetPitchTypeAndNumber(void);
extern void InitGameSaveTeams(TeamGame *topTeam, TeamGame *bottomTeam);
extern void InitGameRestoreTeams(void);
extern void ApplyPitchPaletteAndFactors(void);
extern uint16_t Rand(void);
extern uint16_t Rand2(void);
extern void ReplayUpdateCameraAndSwapBuffers(int16_t x, int16_t y);
extern void UpdatePlanePtrsAndBlitParams(void);
extern uint16_t ReadTimerDelta(void);   /* real return type — wasm traps on a void-signature indirect call */
extern uint16_t GetKey(void);
extern void ProcessSpriteBlitQueue(void);
extern void BlitterCopyPanelToScreen(void);
extern void FadeOutToBlack(void);
extern void FadeOutAndIn(void);
extern void StopAudioAndClearFlags(void);
extern void SaveHighlightsPointers(void);
extern void RestoreHighlightPointers(void);
extern void FadeAndSaveHighlightScene(void);
extern void SaveHighlightScene(void);
extern void DrawReplayFrame(void);
extern void HandleInstantReplayStateSwitch(void);
extern void RestoreCameraPosition(void);
extern void SaveCoordinatesForHighlights(int16_t marker, uint16_t camX, uint16_t camY);
extern void PlayEnqueuedSamples(void);
extern void UpdateTime(void);
extern void MovePlayers(void);
extern void UpdateReferee(void);
extern void UpdateCornerFlagSprite(void);
extern void SpinBig_S_Sprite(void);
extern void ManageAdvertisements(void);
extern void UpdateControlledPlayerNumbers(void);
extern void MarkPlayer(void);
extern void SetCurrentPlayerName(void);
extern void UpdateBookedPlayerNumberSprite(void);
extern void ShowResult(void);
extern void DrawAnimatedPatterns(void);
extern void BenchCheckControls(void);
extern void DrawBenchAndSubsMenu(void);
#ifdef SWOS_NETPLAY
extern int32_t NetplayMatch_IsLive(void);     /* netplay_match.c */
extern int32_t NetplayMatch_IsP2P(void);
#endif
extern int32_t NetplayMatch_Enabled(void);
extern void UpdateAndDrawStatistics(void);
extern void AllowStatistics(void);
extern void StatisticsOff(void);
extern void TurnCrowdChantsOn(void);
extern void TurnCrowdChantsOff(void);
extern void Player1StatusProc(void);
extern void Player2StatusProc(void);
extern void SetHilFileHeader(void);
extern void AudioFadeCrowdDownThenPulseMusic(void);
extern void ClearAudioActiveFlag(void);
extern void ReplayExitMenuAfterFriendly(void);
extern void CopyTeamsAndHeader(void);
extern void ScrollToCurrent(void);

/* Camera (ported to C) */
extern void MoveCamera(void);
/* Asm functions NOT ported — called via bsr.w in original */
extern void UpdateAndApplyTeamControls(void);
extern void UpdateBall(void);
extern void InjuryUpdateTickGuard(void);
extern void DoGoalkeeperSprites(void);
extern void DrawSprites(void);

/* ---- Helper: VBlank sync with anti-tamper cookie check ----
 * Each loop has its own XOR magic and expected value.
 * The anti-tamper target labels are in asm dead code and never taken.
 */
static void waitVBlankSyncPresent(uint32_t xorMagic, uint32_t expected, int32_t present)
{
    if (SIM_ONLY())
        return;                 /* nothing was drawn: no swap, no wait (sim_only.h) */
    _custom->dmacon = (uint16_t)DMACON_BLT_ON;
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY()) {}
    _custom->dmacon = (uint16_t)DMACON_BLT_OFF;

    /* Anti-tamper cookie check — always passes in normal execution */
    {
        uint32_t d0 = _irqCookieObfuscated ^ xorMagic;
        (void)d0;
        (void)expected;
    }

#ifdef SWOS_SDL_BUILD
    /* The game loop draws the full frame, then enters waitVBlankSync.
     * On Amiga this spun on `waitingInterrupt` until the VBlank ISR
     * cleared it after a buffer-swap. On SDL we run that swap inline
     * (matching `WaitForVSync` in game_utils.c) and hand control to
     * Platform_VBlank, which blits the just-finished frontbuffer to
     * the SDL texture + paces to 50 Hz. Without this, the game-loop
     * branch of `waitVBlankSync` never called Platform_VBlank — the
     * SDL timer thread was the only path that presented frames and it
     * read the frontbuffer mid-draw, tearing sprites every frame. */
    {
        extern void SwapBuffersAndCameraViewState(void);
        extern void SetCameraCoordinates(int16_t x, int16_t y);
        extern int Platform_VBlank(void);
        int16_t cx = _cameraX.s.i;
        int16_t cy = _cameraY.s.i;
        SwapBuffersAndCameraViewState();
        SetCameraCoordinates(cx, cy);
        /* A frame netplay re-simulates still swaps and sets the camera,
         * which the next frame reads, but is never shown. */
        if (present)
            Platform_VBlank();
    }
#else
    (void)present;
#if defined(AGA)
    /* Each blit waits for the one before it, so the frame's LAST blit can still be
     * running here: let it finish before the buffer it draws into is put on screen. */
    (void)(_custom->dmaconr & (1u << 14));
    while (BLIT_BUSY())
        ;
#endif
    RASTER(RASTER_IDLE);
    _waitingInterrupt = 1;
    while (_waitingInterrupt != 0) {}
#endif
}

static void waitVBlankSync(uint32_t xorMagic, uint32_t expected)
{
    waitVBlankSyncPresent(xorMagic, expected, 1);
}

/* ---- Pause spin-wait: waits 1 tick (dbf d1 with d1=0 → 1 iteration) ----
 *
 * Original Amiga: busy-spin on `currentTick`. The Amiga's VBlank ISR
 * advances currentTick AND services keyboard input natively, so a
 * busy spin works.
 *
 * On SDL the `currentTick` advance happens on the SDL_Timer thread
 * but keyboard events are dispatched only when something pumps the
 * SDL event queue. The timer thread CAN do a full event pump when
 * the main thread looks idle (>60ms since last render) but on
 * Linux some setups schedule the busy main thread aggressively
 * enough that the timer thread can starve, locking us in the pause
 * loop forever (Linux tester report: "pause hangs, can't unpause").
 *
 * Replace the busy spin with Platform_VBlank() — it does the
 * 50 Hz pacing via SDL_Delay (which yields to the OS), pumps SDL
 * events on the main thread (so keypresses reliably reach
 * keyBuffer), and runs the throttled ISR housekeeping. The
 * Platform_VBlank path also re-renders the same frontbuffer so
 * the paused frame stays on screen. */
#ifdef SWOS_SDL_BUILD
extern int Platform_VBlank(void);
extern void Platform_KeepFrameFresh(void);
#endif

static void pauseSpinWaitOneTick(void)
{
#ifdef SWOS_SDL_BUILD
    /* The paused frame keeps its HUD and sub-pixel scroll, which otherwise expire
     * when nothing draws (report 0043: the clock and names vanished on P). */
    Platform_KeepFrameFresh();
    Platform_VBlank();
#else
    uint16_t d0;
    /* dbf d1 with d1=0 means 1 iteration */
    d0 = _currentTick;
    while (_currentTick == d0) {}
#endif
}

/* ====================================================================
 * MainKeysCheck — key dispatch during game
 * ==================================================================== */
void __attribute__((used, externally_visible))
MainKeysCheck(uint16_t key)
{
    if (key == 0)
        return;

    /* If paused, only 'P' can unpause */
    if (_paused != 0)
        goto key_p_toggle_pause;

    /* If stats overlay is showing, only 'S' can close it */
    if (_showingUserStats != 0)
        goto key_s_close_statistics;

    /* If viewing highlights, only 'P' works */
    if (_playHighlightFlag != 0)
        goto key_p_toggle_pause;

    /* If normal replay running, only 'P' works */
    if (_normalReplayRunning != 0)
        goto key_p_toggle_pause;

    /* 'R' — instant replay request */
    if (key == 0x52) {
        if (_fadeState == 0)
            return;
        if (_inSubstitutesMenu != 0)
            return;
        if (_gameState == ST_RESULT_AFTER_THE_GAME)
            return;
        if (_gameState == ST_RESULT_ON_HALFTIME)
            return;
        _instantReplayFlag = 1;
        if (_replayState != 0)
            return;
        _userRequestedReplay = 1;
        return;
    }

    /* 'H' — normal replay after match */
    if (key == 0x48) {
        if (_normalReplayRunning != 0)
            return;
        if (_replayState != 0)
            return;
        if (_gameState != ST_RESULT_AFTER_THE_GAME)
            return;
        SaveHighlightsPointers();
        return;
    }

    /* 0x88 — toggle big S spin */
    if (key == 0x88) {
        _spinBigS ^= 1;
        return;
    }

    /* 0x87 — cycle player indicator position */
    if (key == 0x87) {
        _currentPlayerIndicatorPosition += 1;
        if (_currentPlayerIndicatorPosition == 5)
            _currentPlayerIndicatorPosition = 0;
        return;
    }

    /* 0x89 — fade and camera switch, toggle crowd chants */
    if (key == 0x89) {
        FadeOutAndIn();
        if (_crowdChantsOn != 0)
            TurnCrowdChantsOff();
        else
            TurnCrowdChantsOn();
        return;
    }

    /* 0x10 (Amiga 'Q') — request bottom team substitutions */
    if (key == 0x10) {
        if (_replayState != 0)
            return;
        if (_bottomTeamData.playerNumber == 0 &&
            _bottomTeamData.playerCoachNumber == 0)
            return;
#ifdef SWOS_DEBUG_AUTOSKIP
        SWOS_DBG("[bench] HOTKEY 0x10 (Q) -> bench2Called\n");
#endif
        _bench2Called = 1;
        return;
    }

    /* 0x11 (Amiga 'W') — request top team substitutions */
    if (key == 0x11) {
        if (_replayState != 0)
            return;
        if (_topTeamData.playerNumber == 0 &&
            _topTeamData.playerCoachNumber == 0)
            return;
#ifdef SWOS_DEBUG_AUTOSKIP
        SWOS_DBG("[bench] HOTKEY 0x11 (W) -> bench1Called\n");
#endif
        _bench1Called = 1;
        return;
    }

    /* 'S' — open statistics */
    if (key == 0x53) {
        if (_gameStatePl == ST_GAME_IN_PROGRESS)
            return;
        if (_inSubstitutesMenu != 0)
            return;
        if (_replayState != 0)
            return;
        /* bcs: gameState < ST_STARTING_GAME → allow stats */
        if (_gameState >= ST_STARTING_GAME && _gameState <= ST_GAME_ENDED)
            return;
        AllowStatistics();
        return;
    }

    /* 'W' — no-op */
    if (key == 0x57)
        return;

    /* ESC — handle game exit */
    if (key == 0x1B) {
        TeamGeneralInfo *a1, *a2;
        if (_replayState != 0)
            return;
        if (_playGame == 0)
            goto stop_highlight_playback;
#ifdef SWOS_SDL_BUILD
        /* Asked first: QUIT THE MATCH? RESUME / QUIT (src/esc_confirm.c) -- a handheld's
         * trigger is ESC, and easily pressed. Offline only, never under a rig. */
        {
            extern int EscConfirm_Wanted(void);
            extern int EscConfirm_Ask(void);
            const int ends = _gameStatePl == ST_GAME_IN_PROGRESS ||
                             (_gameState != ST_PLAYERS_GOING_TO_SHOWER && _gameState != ST_RESULT_AFTER_THE_GAME);
            if (ends && EscConfirm_Wanted() && !EscConfirm_Ask())
                return;
        }
#endif

        _playGame = 0;
        _overlayActiveFlag = 0;
        _writeOnly01 = 1;

        if (_gameStatePl != ST_GAME_IN_PROGRESS) {
            if (_gameState == ST_PLAYERS_GOING_TO_SHOWER)
                return;
            if (_gameState == ST_RESULT_AFTER_THE_GAME)
                return;
        }

        /* Choose primary team: prefer team with teamNumber == 1 */
        a1 = &_topTeamData;
        a2 = &_bottomTeamData;
        if (a1->teamNumber != 1) {
            TeamGeneralInfo *tmp = a1;
            a1 = a2;
            a2 = tmp;
        }

        /* Check team presence (playerNumber / playerCoachNumber) */
        if (a1->playerNumber == 0) {
            if (a1->playerCoachNumber != 0) {
                /* a1 has coach only — if a2 has no player or coach, assign fake goals to a2's team */
                if (a2->playerNumber != 0)
                    goto esc_cancel_game_clear_extras;
                if (a2->playerCoachNumber != 0)
                    goto esc_cancel_game_clear_extras;
                goto esc_assign_fake_goals_team2;
            }
            /* a1 has no player, no coach */
            if (a2->playerNumber != 0)
                goto esc_assign_fake_goals_team1;
            if (a2->playerCoachNumber != 0)
                goto esc_assign_fake_goals_team1;
            goto esc_cancel_game_clear_extras;
        }

        /* a1 has players */
        if (a2->playerNumber != 0)
            goto esc_cancel_game_clear_extras;
        if (a2->playerCoachNumber != 0)
            goto esc_cancel_game_clear_extras;

    esc_assign_fake_goals_team2:
        if (_gameTime == 0)
            goto esc_cancel_game_clear_extras;
        {
            uint16_t d0_cmp = _team1TotalGoals;
            _statsTeam2Goals += 5;
            _team2TotalGoals += 5;
            while (!(d0_cmp < _team2TotalGoals)) {
                _statsTeam2Goals += 1;
                _team2TotalGoals += 1;
            }
            {
                int16_t goalDiff = (int16_t)(_team2TotalGoals - d0_cmp);
                /* negate: asm does sub + neg, but sub(d0, team2TotalGoals) = team2TotalGoals - d0, neg = d0 - team2TotalGoals...
                 * Actually asm: sub.w team2TotalGoals(pc),d0 → d0 = d0 - team2TotalGoals; neg.w d0 → d0 = team2TotalGoals - d0_original
                 * d0 was loaded as team1TotalGoals originally. So goalDiff = team2TotalGoals - team1TotalGoals */
                goalDiff = (int16_t)(_team2TotalGoals - d0_cmp);
                /* Wait - re-reading the asm: d0 was loaded with team1TotalGoals initially.
                 * After the increment loop: sub.w team2TotalGoals, d0 → d0 = old_d0_value - team2TotalGoals
                 * But d0 changed during the loop? No, d0 was set once before the loop and never changed.
                 * Actually, d0 is team1TotalGoals (loaded at line 15391).
                 * sub.w team2TotalGoals(pc),d0 → d0 = team1TotalGoals_orig - team2TotalGoals_new
                 * neg.w d0 → d0 = team2TotalGoals_new - team1TotalGoals_orig = goalDiff */
                AssignFakeGoalsToScorers(2, (int16_t)(_team2TotalGoals - d0_cmp));
            }
        }
        goto esc_finalize;

    esc_assign_fake_goals_team1:
        if (_gameTime == 0)
            goto esc_cancel_game_clear_extras;
        {
            uint16_t d0_cmp = _team2TotalGoals;
            _statsTeam1Goals += 5;
            _team1TotalGoals += 5;
            while (!(d0_cmp < _team1TotalGoals)) {
                _statsTeam1Goals += 1;
                _team1TotalGoals += 1;
            }
            {
                int16_t goalDiff = (int16_t)(_team1TotalGoals - d0_cmp);
                AssignFakeGoalsToScorers(1, goalDiff);
            }
        }

    esc_finalize:
        _statsTeam1GoalsCopy = _statsTeam1Goals;
        _statsTeam2GoalsCopy = _statsTeam2Goals;
        _extraTimeState = 0;
        _penaltiesState = 0;
        return;

    esc_cancel_game_clear_extras:
        _extraTimeState = 0;
        _penaltiesState = 0;
        _gameCanceled = 1;
        return;
    }

    /* SPACE — capture highlight scene */
    if (key == 0x20) {
        if (_playHighlightFlag != 0)
            goto key_p_toggle_pause;
        if (_normalReplayRunning != 0)
            goto key_p_toggle_pause;
        if (_spaceReplayTimer != 0)
            return;
        _fadeAndSaveHighlightScene = 1;
        _spaceReplayTimer = 0x64;
        return;
    }

key_p_toggle_pause:
    if (key != 0x50)
        return;
    if (_inSubstitutesMenu != 0)
        return;
    _paused ^= 1;
    if (_paused != 0) {
        _overlayFlagBackup = _overlayActiveFlag;
        _overlayActiveFlag = 1;
    } else {
        _overlayActiveFlag = _overlayFlagBackup;
    }
    return;

key_s_close_statistics:
    if (key != 0x53)
        return;
    StatisticsOff();
    return;

stop_highlight_playback:
    if (_playHighlightFlag == 0)
        return;
    _playHighlightFlag = 0;
    return;
}

/* ====================================================================
 * AssignFakeGoalsToScorers — assigns fake goals when ESC-aborting
 * teamId: 1 = top team, 2 = bottom team
 * numGoals: number of goals to assign
 * ==================================================================== */
void __attribute__((used, externally_visible))
AssignFakeGoalsToScorers(uint16_t teamId, int16_t numGoals)
{
    TeamGame *teamInGame;
    uint16_t tactics;
    uint8_t *posTable;
    int16_t remaining = numGoals - 1;

    if (remaining < 0)
        return;

    if (teamId == 1) {
        teamInGame = &_topTeamInGame;
        tactics = _pl1Tactics;
    } else {
        teamInGame = &_bottomTeamInGame;
        tactics = _pl2Tactics;
    }

    posTable = (uint8_t *)_playersPositionsByTactics[tactics];

    while (remaining >= 0) {
        uint8_t rval;
        uint16_t playerSlot;

        rval = (uint8_t)Rand2();
        if (rval >= 248) {
            /* Own goal */
            teamInGame->numOwnGoals += 1;
            remaining--;
            continue;
        }

        rval &= 0x7F;
        playerSlot = 10;

        /* Walk through weight table: 11 entries for outfield positions (10..0) */
        {
            int i;
            for (i = 0; i < 11; i++) {
                uint8_t weight = (uint8_t)_kAbortLossScorerWeightTable[i];
                if (rval < weight)
                    goto found_scorer;
                rval -= weight;
                playerSlot--;
            }
        }

        /* Fell through all 11 weights — second random for goalkeeper chances */
        rval = (uint8_t)Rand2();
        rval &= 0x7F;
        playerSlot = 1;
        {
            uint8_t weight = (uint8_t)_kAbortLossScorerWeightTable[10];
            if (rval < weight)
                goto found_scorer;
            rval -= weight;
            playerSlot = 0;
        }

    found_scorer:
        {
            uint8_t posIdx = posTable[playerSlot];
            teamInGame->players[posIdx].goalsScored += 1;
        }
        remaining--;
    }
}

int32_t _gFrameStepInput = 0;

/* ====================================================================
 * GameLoop_Frame — one frame of the match
 *
 * The body of GameLoop's loop, from the timer read at its top to the
 * highlight bookkeeping at its end; the vblank wait that ends a pass is
 * GameLoop_EndFrame.
 *
 * All of it runs on every frame, drawing included — the render calls write
 * match state too (DrawSprites sets `onScreen`, DrawAnimatedPatterns calls
 * Rand) — so a frame netplay re-simulates is this whole function, and only
 * showing it is left out (src/netplay_match.c).
 * ==================================================================== */
GameFrameResult GameLoop_Frame(void)
{
#ifdef SWOS_SDL_BUILD
    {   /* the match waits, its picture goes on (src/picture_hold.c): before the clock is
         * read, whose tick is the next frame's */
        extern int32_t PictureHold_Frame(void);
        extern int32_t g_frameHeld;
        g_frameHeld = 0;
        if (PictureHold_Frame()) {
            GetKey();
            MainKeysCheck(_currentKey);
            return _quitToDos != 0 ? GAME_FRAME_QUIT : GAME_FRAME_HELD;
        }
    }
#endif
    ReadTimerDelta();
#ifdef SWOS_SDL_BUILD
    { extern void MenuMouse_InMatch(void); MenuMouse_InMatch(); }   /* no cursor over the pitch (UI only) */
#endif

    /* Pause spin loop */
    while (_paused != 0
#ifdef SWOS_SDL_BUILD
           && _quitToDos == 0   /* (the window's X while paused: the hidden game ran on for ever) */
#endif
          ) {
        pauseSpinWaitOneTick();
        GetKey();
        MainKeysCheck(_currentKey);
        /* nullsub_10, nullsub_5, nullsub_4 — no-ops */
        PlayEnqueuedSamples();
    }

    /* Handle user stats overlay */
    if (_showingUserStats != 0) {
        KeepStatisticsOnScreen();
#ifdef SWOS_SDL_BUILD
        /* The window was closed while the overlay was up: out of the match, as at the
         * frame's end -- HELD would only bring the next frame back here. */
        if (_quitToDos != 0
#ifdef SWOS_NETPLAY
            && !(NetplayMatch_IsLive() && NetplayMatch_IsP2P())
#endif
            )
            return GAME_FRAME_QUIT;
#endif
        /* Input a frame at a time: the overlay stays up into the next frame. */
        if (_showingUserStats != 0)
            return GAME_FRAME_HELD;
    }

    /* Frame counters */
    _frameCount += 1;
    if (_spaceReplayTimer != 0)
        _spaceReplayTimer -= 1;

    /* Panel update block */
    RASTER(RASTER_UNDRAW);
    if (SIM_ONLY())
        ;                       /* (the buffers stay as the last shown frames left them) */
    else
#if MATCH_BACKGROUND_UNDRAW
    /* The bobs of two frames ago are wiped by the blitter on its own (display.c) while
     * the CPU reads the keys, moves the camera and runs the frame's logic. Anything that
     * may draw or swap first waits for it: the panel copy (its blitter waits do), a key
     * (pause, the crowd-chant fade, ESC), a frame that leaves the loop. */
    ProcessSpriteBlitQueueAsync();
#else
    ProcessSpriteBlitQueue();
#endif
    if (_subsWriteOnly != 0) {
        if (SIM_ONLY())
            ;
        else
#if defined(AGA) && !defined(SWOS_SDL_BUILD)
        { extern void RestoreWindowFromTwins(void); RestoreWindowFromTwins(); }
#else
        BlitterCopyPanelToScreen();
#endif
        _subsWriteOnly -= 1;
    }

    /* Read inputs and dispatch */
    GetKey();
#if MATCH_BACKGROUND_UNDRAW
    if (_currentKey != 0)
        BlitQueueDrain();
#endif
    MainKeysCheck(_currentKey);
    /* nullsub_10, nullsub_9 — no-ops */

#if MATCH_BACKGROUND_UNDRAW
    if (_playGame == 0 || _goIntoHighlightsLoop != 0 || _replayState != 0)
        BlitQueueDrain();
#endif
    /* Check end of match */
    if (_playGame == 0)
        return GAME_FRAME_MATCH_OVER;

    /* Fade state management */
    if (_fadeState == 0 && _fadeInitFlag == 0x3E7)
        _fadeInitFlag = 0xFFFF;

    /* Handle active highlights loop */
    if (_goIntoHighlightsLoop != 0) {
        FadeOutToBlack();
        PlayHighlightsLoop();
        return GAME_FRAME_DETOUR;
    }

    /* Handle replay state change */
    if (_replayState != 0) {
        FadeOutToBlack();
        PlayInstantReplayLoop();
        return GAME_FRAME_DETOUR;
    }

    /* Run gameplay update */
    RASTER(RASTER_SCROLL);
    MoveCamera();
#if CAMERA_VALID_BY_RULE
    /* The original Amiga game's scroll marks the camera as moving on every frame that has to shift
     * the picture, and a break (game_timers.c) and the bench (bench_subs.c) wait until it rests. It
     * draws into two buffers in turn and keeps the camera's place for each (SWOS2 0x1021cc), so the
     * place it asks about is the one of TWO frames ago. The PC game does not wait, nor do the
     * styles that are not the Amiga's own pace. */
    const uint16_t cameraRests = _gGameplayStyle != GAMEPLAY_AMIGA
                              || (_cameraX.s.i == _cameraDrawn[2] && _cameraY.s.i == _cameraDrawn[3]);
    _cameraDrawn[2] = _cameraDrawn[0];
    _cameraDrawn[3] = _cameraDrawn[1];
    _cameraDrawn[0] = _cameraX.s.i;
    _cameraDrawn[1] = _cameraY.s.i;
#endif
#if MATCH_BACKGROUND_UNDRAW
    /* The scroll draws into the frame being undrawn, so it waits for the undraw, after
     * the logic below. The logic reads one thing the scroll writes: whether the camera
     * stood still (the break timers wait for it). The scroll leaves it 1 exactly when
     * neither axis moved since this buffer was last scrolled (scroll_blit.c), and the
     * logic does not move the camera, so it is set here to the value the scroll will
     * write -- the logic reads what it always read. */
    _cameraCoordinatesValid = (uint16_t)(_cameraX.s.i == _oldCameraX && _cameraY.s.i == _oldCameraY);
#else
    ScrollToCurrent();
    { extern void ModHooks_PitchDrawn(void); ModHooks_PitchDrawn(); }  /* (under the sprites: the mud) */
#endif
#if CAMERA_VALID_BY_RULE
    _cameraCoordinatesValid = cameraRests;
#endif
    /* Record the camera in the SAME space the per-sprite coordinates are written
     * in. Those come off the draw path (sprites.c), which measures from
     * Render_CameraX() -- the RENDER camera. `_cameraX` is the SIMULATION one,
     * and since 2b67c6f the two are not a shift apart but a SCALE, so storing
     * `_cameraX` here made `sprite_x + cam_x` mean nothing: it was a world
     * position plus cam * (1 - max/pan), drifting further the more the camera had
     * moved. Every stationary object -- the goal overlay most visibly -- slid
     * against the pitch as the camera panned.
     *
     * Measured in a tester's own .HIL (ReportBot 0006, recorded at ~485 wide):
     * the bottom goal is pinned at world x = 300 (sprite_data.c) yet
     * `sprite_x + cam_x` walked 415 -> 379 across one scene, fitting
     * 300 + cam * 0.443 on every frame -- exactly 1 - max/pan at that width.
     *
     * With both in render space, `sprite_x + cam_x` IS the world position, which
     * is what DrawReplayFrame now reconstructs and re-projects through the
     * playback camera. Identity at 336 and on the Amiga, where max == pan. */
    SaveCoordinatesForHighlights((int16_t)0xFFFF,
#ifdef SWOS_SDL_BUILD
                                 (uint16_t)(Render_GameCameraX16() >> 16),     /* (never a mod's way: Render_LookAt) */
#else
                                 _cameraX.s.i,
#endif
#ifdef SWOS_SDL_BUILD
                                 (uint16_t)(Render_GameCameraY16() >> 16));
#else
                                 _cameraY.s.i);
#endif
#ifdef SWOS_SDL_BUILD
    { extern void ReplayRec_FrameBegin(void); ReplayRec_FrameBegin(); }
#endif
    PlayEnqueuedSamples();
    UpdateTime();
#ifdef SWOS_SDL_BUILD
    /* The arcade cabinet's in-match key (F10, a debug win). No-op unless _gArcadeMode. */
    { extern void Arcade_CabinetTick(void); Arcade_CabinetTick(); }
#endif
    /* A gameplay mod's rules, every frame simulated (the arcade mod's golden goal, time limit,
     * penalties: docs/MODS.md §36). No mod with them on: nothing. */
    { extern void ModHooks_MatchStep(void); ModHooks_MatchStep(); }
    { extern void ModMatch_Frame(void); ModMatch_Frame(); }   /* (the mods: include/mod_api.h) */
    /* nullsub_8 — no-op */
    RASTER(RASTER_SIM);
    UpdateAndApplyTeamControls();
    UpdateBall();
    MovePlayers();
    UpdateReferee();
    InjuryUpdateTickGuard();
    UpdateCornerFlagSprite();
    SpinBig_S_Sprite();
    /* Widescreen: the in-match world (ads, animated patterns, players/ball) draws at
     * offset 0 — the pitch fills the whole frame. Menu/HUD centering is re-established
     * by DrawMenu when the frontend draws again. */
    _menu_draw_x_offset = 0;
    ManageAdvertisements();
    DoGoalkeeperSprites();
    UpdateControlledPlayerNumbers();
    MarkPlayer();
    SetCurrentPlayerName();
    UpdateBookedPlayerNumberSprite();
    ShowResult();
#if MATCH_BACKGROUND_UNDRAW
    RASTER(RASTER_SCROLL);
    BlitQueueDrain();
    {
        /* a crossing's twin rows go to the head of this buffer's undraw queue
         * (scroll_blit.c), which the next frame of this buffer runs first */
        extern uint16_t g_scrollTwinQueue;
        g_scrollTwinQueue = 1;
        ScrollToCurrent();
        g_scrollTwinQueue = 0;
#if CAMERA_VALID_BY_RULE
        _cameraCoordinatesValid = cameraRests;      /* (the bench below reads it) */
#endif
    }
#endif
    RASTER(RASTER_CROWD);
    DrawAnimatedPatterns();   /* also ticks _showFansCounter / goal-celebration state */
    RASTER(RASTER_SPRITES);
    DrawSprites();
#ifdef SWOS_SDL_BUILD
    { extern void ReplayRec_CaptureSprites(void); ReplayRec_CaptureSprites(); }
#endif
    RASTER(RASTER_HUD);
    DrawBenchAndSubsMenu();
#ifndef SWOS_SDL_BUILD
    {   /* the Amiga's second fire buttons (CALL BENCH; SDL's come from input_sdl.c) */
        extern uint16_t Input_SecondButtons(void);
        extern void Bench_SecondButton(int32_t player, int32_t pressed);
#ifdef SWOS_OS_ALIVE
        extern int32_t g_stepInput;     /* (a stepped match's come in its input: MATCH_BENCH) */
        const uint16_t b = g_stepInput ? 0 : Input_SecondButtons();
#else
        const uint16_t b = Input_SecondButtons();
#endif
        Bench_SecondButton(1, b & 1);
        Bench_SecondButton(2, (b >> 1) & 1);
    }
#endif
    BenchCheckControls();
    UpdateAndDrawStatistics();
#ifdef SWOS_SDL_BUILD
    { extern void ModHooks_MatchDrawn(void); ModHooks_MatchDrawn(); }  /* (a mod's drawing over the match) */
    { extern void Platform_DrawVolumes(void); Platform_DrawVolumes(); } /* (the volume keys' readout) */
    { extern void Platform_DrawHighlightNote(void); Platform_DrawHighlightNote(); }
#endif

    /* The window was closed. Not out of a LIVE match from here: this frame may be one
     * GGPO is re-simulating, and "a re-simulated frame left the match loop" was an
     * exit(2) -- the game gone with nothing saved and nothing sent, which is what closing
     * the window at the final whistle did (2026-10-12: a 7-1 neither player's game ended).
     * A live match is left through liveEnd, at the top of its next frame
     * (netplay_match.c), which saves it and tells the recorder and the other player. */
    if (_quitToDos != 0
#ifdef SWOS_NETPLAY
        && !(NetplayMatch_IsLive() && NetplayMatch_IsP2P())   /* two players, not a resim */
#endif
        )
        return GAME_FRAME_QUIT;

    /* Post-frame: save coordinates end marker */
    SaveCoordinatesForHighlights((int16_t)0xFFFE, 0, 0);
#ifdef SWOS_SDL_BUILD
    { extern void ReplayRec_FrameEnd(void); ReplayRec_FrameEnd(); }
#endif

    if (_saveHighlightScene != 0) {
        SaveHighlightScene();
        _saveHighlightScene = 0;
    }
    if (_fadeAndSaveHighlightScene != 0) {
        FadeAndSaveHighlightScene();
        _fadeAndSaveHighlightScene = 0;
    }
    if (_instantReplayFlag != 0) {
        HandleInstantReplayStateSwitch();
        _instantReplayFlag = 0;
        _goalCameraMode = 0;
    }

    return GAME_FRAME_DONE;
}

/* The vblank wait that ends a pass of the match loop. On SDL: swap the
 * buffers, set the camera and show the frame — or, with `present` 0, all of
 * it but the showing. The Amiga always waits for its VBlank. */
void GameLoop_EndFrame(int32_t present)
{
    waitVBlankSyncPresent(0xCFD1F9BDu, 0x165Au, present);
#ifdef DETERMINISTIC_DUMP_FRAME
    RngDumpCheck();
#endif
}

/* One pass of GameLoop's loop, ended by its vblank wait unless the match is
 * leaving the loop. */
static GameFrameResult runFrame(void)
{
    GameFrameResult r;

#ifdef SWOS_SDL_BUILD
#endif
#if defined(SWOS_SDL_BUILD) || defined(SWOS_AMIGA_NETPLAY)
    /* A netplay match runs its frames as steps GGPO can repeat, and ends
     * them itself (docs/NETPLAY.md). */
    {
        extern int32_t NetplayMatch_Enabled(void);
        extern int32_t NetplayMatch_Frame(void);
        if (NetplayMatch_Enabled())
            return (GameFrameResult)NetplayMatch_Frame();
    }
#endif
#ifdef SWOS_SDL_BUILD
    /* Recorded-game replay: take this frame's record and inject its stick
     * state before anything reads input (docs/TESTS.md 5b). No-op unless the
     * rig is running. */
    { extern void ReplayTest_FrameStart(void); ReplayTest_FrameStart(); }
#endif
#ifdef SWOS_DET_PROBE
    { extern void DetProbe_FrameStart(void); DetProbe_FrameStart(); }
#if defined(PROBE_PEER) || defined(PROBE_BENCH)
    { extern GameFrameResult DetProbe_PeerFrame(void); return DetProbe_PeerFrame(); }
#endif
#endif
    r = GameLoop_Frame();
    if (r == GAME_FRAME_MATCH_OVER || r == GAME_FRAME_QUIT)
        return r;
#ifdef SWOS_DET_PROBE
    if (r == GAME_FRAME_DONE || r == GAME_FRAME_HELD) {
        extern void DetProbe_FrameEnd(void);
        DetProbe_FrameEnd();            /* (its checksum, then the clock: src/det_probe.c) */
    }
#endif
#ifdef SWOS_SDL_BUILD
    /* ... and compare the state this frame produced against the record. A
     * detour into the highlights or an instant replay deliberately skips
     * this — the rig reports such a frame rather than silently reusing its
     * record. */
    if (r == GAME_FRAME_DONE || r == GAME_FRAME_HELD) {
        extern void ReplayTest_FrameEnd(void);
        ReplayTest_FrameEnd();
    }
#endif
    GameLoop_EndFrame(1);
#ifdef SWOS_DET_PROBE
    { extern void DetProbe_AfterFrame(void); DetProbe_AfterFrame(); }
#endif
    return r;
}

/* ====================================================================
 * GameLoop — main per-frame game loop
 * ==================================================================== */
static void game_loop_body(void);
static int32_t s_gameLoopDepth;

/* A match (or a replay) is on screen: the menus it shows keep the view it has
 * (Video_ApplyDisplayChange waits for the menus after it). */
int32_t GameLoop_Active(void) { return s_gameLoopDepth > 0; }

/* ...and its frames are still running: not once it is over, when the same loop shows the
 * REPLAY / EXIT screen and the mods' AFTER THE MATCH entries (ModApi_InMatch: a mod drawing
 * over the match -- the weather's rain -- stops there). A REPLAY's own GameLoop runs again. */
static int32_t s_matchOver;
int32_t GameLoop_MatchRunning(void) { return s_gameLoopDepth > 0 && !s_matchOver; }
/* The match's last frame is on the screen and nothing draws another: `_playGame` is 0 and the
 * match loop has not been left (online, while the session closes), or the frame is fading out.
 * What was drawn over that frame is still part of the picture (platform_sdl.c, the HUD layer). */
static int32_t s_lastFrameFading;
int32_t GameLoop_LastFrameHeld(void)
{
    return s_lastFrameFading || (_playGame == 0 && GameLoop_MatchRunning());
}

void __attribute__((used, externally_visible))
GameLoop(void)
{
    const int32_t wasOver = s_matchOver;
    s_matchOver = 0;
    s_gameLoopDepth++;
    game_loop_body();
    s_gameLoopDepth--;
    s_matchOver = wasOver;
}

static void game_loop_body(void)
{
    int16_t d1, d2;

    _gameCanceled = 0;
    _instantReplayFlag = 0;
    _saveHighlightScene = 0;
    _fadeAndSaveHighlightScene = 0;
    _spaceReplayTimer = 0;
#ifdef SWOS_SDL_BUILD
    /* Record the whole match (src/replay_v2.c): written to LATEST.SRP when it ends. */
    { extern void ReplayRec_MatchStart(void); ReplayRec_MatchStart(); }
    { extern void FpsOverlay_MatchStart(void); FpsOverlay_MatchStart(); }   /* ([match] frames shown) */
#endif
    /* The PC game's LoadSoundEffects, LoadIntroChant and PlayCrowdNoiseSample, here in its
     * GameLoop too -- and after the recorder is on, so that a recording has it. */
    DOS_SOUND(DOS_EV_MATCH_START, (_topTeamInGame.prShirtCol & 0x0F) | (_trainingGame ? 0x100 : 0));

    /* Training starts at a fixed (168, 313) in both releases. A match starts
     * centred horizontally on one of the two goal ends, and both of those are
     * functions of the SIMULATION view (display.h): 168/592 at the port's own
     * 336x272, and 176/664 — swos-port's kCenterX / kBottomStartLocationY — at
     * the DOS release's 320x200. */
    d1 = 168;
    d2 = 313;
    if (_trainingGame == 0) {
        uint16_t r = Rand();
        if (r & 1)
            d2 = SIM_CAMERA_MAX_Y;   /* bottom end: 592 at 272 lines */
        else
            d2 = 16;                 /* top end: the same in both */
        {   /* a mod's match that starts at the top goal (SWOS 2020's shoot-out: its GameLoop_130
             * sets D0 = 0 after the Rand, which is still drawn) */
            extern int32_t ModMatch_CameraTop(void);
            if (ModMatch_CameraTop())
                d2 = 16;
        }
        d1 = SIM_CAMERA_CENTRE_X;    /* 168 at 336 wide */
    }

    ReplayUpdateCameraAndSwapBuffers(d1, d2);
    UpdatePlanePtrsAndBlitParams();
    /* nullsub_2 — no-op */
    ReadTimerDelta();

    /* Poll keys until clear */
    do {
        GetKey();
    } while (_currentKey != 0);

    /* The first pass starts at the vblank wait, as the original's does. */
    GameLoop_EndFrame(1);
    for (;;) {
        GameFrameResult r = runFrame();
        if (r == GAME_FRAME_MATCH_OVER)
            goto end_of_match_flow;
        if (r == GAME_FRAME_QUIT)
            goto cleanup_and_return;
    }

end_of_match_flow:
#ifdef SWOS_SDL_BUILD
    { extern void ReplayRec_MatchEnd(void); ReplayRec_MatchEnd(); }
    { extern void FpsOverlay_MatchEnd(void); FpsOverlay_MatchEnd(); }
#endif
    { extern void ModMatch_Ended(void); ModMatch_Ended(); }   /* the mods are told, before any menu */
    s_matchOver = 1;                                           /* (ModApi_InMatch: its frames are over) */
    s_lastFrameFading = 1;
    FadeOutToBlack();
    s_lastFrameFading = 0;
    /* nullsub_3 — no-op */
    SetHilFileHeader();
    AudioFadeCrowdDownThenPulseMusic();
    ClearAudioActiveFlag();

    int arcadeNoReplayMenu = 0;
#ifdef SWOS_SDL_BUILD
    /* Arcade returns straight to attract after the match — skip the friendly
     * "watch replay / exit" menu (it would block on cabinet input). */
    { extern int _gArcadeMode; arcadeNoReplayMenu = _gArcadeMode; }
#endif
#if defined(SWOS_SDL_BUILD) || defined(SWOS_AMIGA_NETPLAY)
    /* So does an online match. Its REPLAY would kick off a second match on this
     * machine alone, with no session and nobody at the other end; playing again is
     * the lobby's START, where both players agree to it (docs/NETPLAY.md). */
    {
        extern int32_t NetplayMatch_LiveOutcome(const char **why);
        if (NetplayMatch_LiveOutcome(NULL) != 0)
            arcadeNoReplayMenu = 1;
    }
#endif
    /* A mod's match that asked for none (include/mod_api.h ModMatchSetup.replayMenu). */
    { extern int32_t ModMatch_SkipReplayMenu(void); if (ModMatch_SkipReplayMenu()) arcadeNoReplayMenu = 1; }
    if (_isGameFriendly != 0 && _trainingGame == 0 && !arcadeNoReplayMenu) {
        ReplayExitMenuAfterFriendly();
        if (_replaySelected != 0) {
            _team1NumAllowedInjuries = 4;
            _team2NumAllowedInjuries = 4;
            _playGame = 1;
            EnsureSfxLoadedAndStart();
            SetPitchTypeAndNumber();
            InitGameRestoreTeams();
            {   /* The same match again on a new pitch: the keepers and the referee dressed for it
                 * (a keepers' colour too near the new grass, clash_kits.c). */
                extern void ClashKits_Apply(const TeamGame *t1, const TeamGame *t2);
                ClashKits_Apply(&_topTeamInGame, &_bottomTeamInGame);
            }
            GameLoop();
            return;
        }
    }
    /* A friendly the player played (not a mod's, the cabinet's or an online one): the mods'
     * AFTER THE MATCH entries, when one has any (include/mod_api.h, src/mod_entries.c). */
    {
        extern void ModEntries_AfterMatch(void);
        extern int32_t ModMatch_Active(void);
        if (_isGameFriendly != 0 && _trainingGame == 0 && !arcadeNoReplayMenu && !ModMatch_Active()) {
#ifdef SWOS_SDL_BUILD
            extern void QuickAccess_AfterMatch(void);
            QuickAccess_AfterMatch();       /* SWOS 2020's QUICK ACCESS ([general] quick_access) */
#endif
            ModEntries_AfterMatch();
        }
    }

cleanup_and_return:
#ifdef SWOS_SDL_BUILD
    { extern void ReplayRec_MatchEnd(void); ReplayRec_MatchEnd(); }   /* quit mid-match: keep it */
    { extern void FpsOverlay_MatchEnd(void); FpsOverlay_MatchEnd(); }
#endif
    { extern void ModMatch_Ended(void); ModMatch_Ended(); }           /* (a quit: told here, once) */
#ifdef SWOS_SDL_BUILD
    /* (purple's maroon art put back, team_colors.c: here, the match left -- a REPLAY plays it
     *  again with the art as it was coloured, and ends through here itself) */
    { extern void TeamColors_MatchArtEnd(void); TeamColors_MatchArtEnd(); }
#endif
    StopAudioAndClearFlags();
    return;
}

/* ====================================================================
 * MatchViewEnter / MatchViewLeave — the DOS view is per scene
 *
 * The DOS release draws 320x200 and so must a DOS-accurate match. The menus
 * cannot: they are Amiga artwork, 272 lines tall, and a 200-line view cuts
 * their bottom rows off (which is what it did when the view was set once at
 * startup). So the view changes at kick-off and changes back after.
 *
 * The SIMULATION view moves with it, because it must: the onScreen cull reads
 * the view size and decides which players auto-selection may pick, so drawing
 * 200 lines while the simulation believed 272 would be a third thing that
 * matches neither original (GAMEPLAY.md §25.4, docs/PALETTE_V2.md's sibling
 * argument). Every camera constant is f(view) and lands on the DOS numbers at
 * 200: SIM_CAMERA_MAX_Y = 664, which is swos.asm:7539.
 * ==================================================================== */
#ifdef SWOS_SDL_BUILD
extern void Platform_ViewChanged(void);

static int s_viewSavedW, s_viewSavedH;

void MatchViewEnter(void)
{
    extern int _gDosView;
    if (!_gDosView) return;
    s_viewSavedW = _screen_width;      /* whatever the menus are using, including
                                        * an adaptive widescreen width */
    s_viewSavedH = _screen_height;
    { extern int _dos_view_width; _screen_width = _dos_view_width; }
    { extern int _dos_view_height; _screen_height = _dos_view_height; }
    _sim_view_width  = DOS_VIEW_WIDTH;   /* pinned: the game is DOS at any width */
    _sim_view_height = DOS_VIEW_HEIGHT;
    Platform_ViewChanged();
}

void MatchViewLeave(void)
{
    extern int _gDosView;
    if (!_gDosView) return;
    if (!s_viewSavedW) return;         /* never entered */
    _screen_width    = s_viewSavedW;
    _screen_height   = s_viewSavedH;
    _sim_view_width  = SCREEN_WIDTH;
    _sim_view_height = SCREEN_HEIGHT;
    Platform_ViewChanged();
}
#else
#define MatchViewEnter()  ((void)0)
#define MatchViewLeave()  ((void)0)
#endif

/* ====================================================================
 * StartMatchSequence — sets up and starts a match
 * ==================================================================== */
void __attribute__((used, externally_visible))
StartMatchSequence(TeamGame *topTeam, TeamGame *bottomTeam)
{
    LoadSfxResources();
    _playGame = 1;
    EnsureSfxLoadedAndStart();
    SetPitchTypeAndNumber();
    InitGameSaveTeams(topTeam, bottomTeam);
    /* AFTER the fade, not before: InitGameSaveTeams fades the pre-match team
     * line-up out, and that line-up is menu-sized. Switching the view while it is
     * still on screen resizes the window and re-letterboxes it mid-fade. The
     * screen is black here, so the change is invisible -- the same rule the
     * palette learned on this exact transition. */
    MatchViewEnter();
#ifdef SWOS_SDL_BUILD
    { extern void TacticsExpert_MatchBegin(void); TacticsExpert_MatchBegin(); }  /* (online: the game's own) */
#endif
    /* NO palette push here.
     *
     * InitGameSaveTeams has just faded the screen to black, and nothing has
     * drawn the pitch yet — the frontbuffer still holds the pre-match team
     * line-up screen. A WriteCopperPitchPalette() here (added with AGA mode,
     * 1c48b69) wrote the full-brightness gamePalette straight into the copper,
     * which un-blacks the display and shows that stale menu image in the
     * PITCH palette for the few frames until GameLoop draws and fades in:
     * colour 0 goes dark-blue -> green and the whole upper 240 entries change,
     * so the menu backdrop comes back as concentric rings of green/red/blue.
     * Reported as "right before the match engine starts, the colours get
     * distorted for a split second".
     *
     * Nothing is lost by dropping it. The 9 AGA pitch-condition entries are
     * applied to gamePalette by InitGameRestoreTeams below (match_setup.c,
     * apply_palette_and_pitch), and the copper gets the palette from the fade
     * itself: paletteIndex is already 2 and SetFadeLevel writes
     * paletteTable[2] (= gamePalette) scaled by the fade level, including the
     * AGA colour 0-15 -> 16-31 sprite mirror. GameLoop kicks that fade off on
     * the first frame after the pitch is drawn (fadeState == 0 &&
     * fadeInitFlag == FADE_SENTINEL). This is also exactly what the friendly
     * "watch the replay" re-entry above already does, and what the asm does
     * (SWOS2.s:20591 StartMatchSequence pushes no palette). */
    InitGameRestoreTeams();
    /* Wipe the bitplane frontbuffers before the first pitch draw so leftover
     * menu/intro high-plane (4-7) data can't bleed onto the white pitch lines.
     * No-op on SDL / OCS (see ClearFrontbuffers). */
    ClearFrontbuffers();
    GameLoop();
    MatchViewLeave();
#ifdef SWOS_SDL_BUILD
    { extern void TacticsExpert_MatchEnd(void); TacticsExpert_MatchEnd(); }
#endif
}

/* ====================================================================
 * ViewMatchSequence — entry point from menu system
 * ==================================================================== */
void __attribute__((used, externally_visible))
ViewMatchSequence(void)
{
    StartMatchSequence(&_topTeamInGame, &_bottomTeamInGame);
}

/* ====================================================================
 * ViewHighlights — entry point for highlight viewing
 * ==================================================================== */
void __attribute__((used, externally_visible))
ViewHighlights(void)
{
    ViewHighLightsMain(&_topTeamInGame, &_bottomTeamInGame);
}

/* ====================================================================
 * KeepStatisticsOnScreen — spin-loop while stats overlay is showing
 * ==================================================================== */
void __attribute__((used, externally_visible))
KeepStatisticsOnScreen(void)
{
    do {
        pauseSpinWaitOneTick();
        GetKey();
        MainKeysCheck(_currentKey);
        /* nullsub_10 — no-op */
        PlayEnqueuedSamples();
        /* nullsub_5, nullsub_4 — no-ops */
        UpdateAndDrawStatistics();
        /* With input a frame at a time (_gFrameStepInput) nothing can close the overlay
         * before the next frame: one pass, and GameLoop_Frame ends the frame. Every
         * recording that opens it closes it on the first pass or before the loop (zkz-12065730
         * frame 1240, zkz-12080203 frame 3040), so for them this is the loop exactly; a netplay peer holding only a prediction
         * of the input that closes it would otherwise spin here for ever. */
    } while (_showingUserStats != 0 && !_gFrameStepInput
#ifdef SWOS_SDL_BUILD
             && _quitToDos == 0     /* (the window's X: GameLoop_Frame leaves the match) */
#endif
            );
}

/* ====================================================================
 * ViewHighLightsMain — highlights viewer
 * ==================================================================== */
void __attribute__((used, externally_visible))
ViewHighLightsMain(TeamGame *leftTeam, TeamGame *rightTeam)
{
    CopyTeamsAndHeader();
    InitGameSaveTeams(leftTeam, rightTeam);
    /* The recorded pitch's colours. In SWOS2.s InitGameSaveTeams ends in `bra.w *+4`
     * and FALLS THROUGH into InitGameRestoreTeams, whose highlight test skips nothing,
     * so the original viewer ran all of it -- apply_palette_and_pitch_tables included.
     * The C InitGameSaveTeams returns, and the viewer never called the rest: every
     * replay drew its grass in whatever pitch colours were left over (the recordings
     * player, which skips the front end: a dry-pitch match in muddy brown, and its
     * shadows looking wrong on it). Not the whole of InitGameRestoreTeams: the rest
     * works on the MATCH's team files (_gameTeam1/2, ApplyTeamTactics), which a viewer
     * has none of -- the original ran it on whatever the last match left there, and
     * here that is NULL. */
    ApplyPitchPaletteAndFactors();
    /* The DOS view, on the same seam StartMatchSequence uses: AFTER
     * InitGameSaveTeams has faded out, because the stadium "VS" line-up above is
     * menu-sized and resizing while it is on screen re-letterboxes it mid-fade.
     * Without this the viewer played a DOS recording in the Amiga's 336x272 --
     * reported as "the pitch view is not in DOS mode anymore, and the score is
     * centered at the top" (ReportBot 0008), the score being the HUD at its
     * Amiga coordinates. The camera constants just below are already f(view)
     * and only land on the DOS numbers once the view is set.
     * MatchViewLeave is in viewAndRestoreMenu, so every exit path is covered.
     * A .SRP is shown in the view ITS match was played in, whatever this player's is. */
#ifdef SWOS_SDL_BUILD
    { extern void ReplayV2_UseRecordedView(void); ReplayV2_UseRecordedView(); }
#endif
    MatchViewEnter();
#ifdef SWOS_SDL_BUILD
    { extern void ReplayV2_ApplyRecordedSimView(void); ReplayV2_ApplyRecordedSimView(); }
#endif
    /* Set the highlight flag AFTER InitGameSaveTeams' fade-out. The flag is what
     * flips refresh_palette_from_copper to the DOS pitch palette; setting it
     * earlier made the (Amiga-graphics) stadium "VS" line-up fade out through DOS
     * colours. The DOS palette is only correct once the pitch is on screen, which
     * begins with the swap below. */
    _playHighlightFlag = 1;
#ifdef SWOS_SDL_BUILD
    { extern void Replay_ResetBallCamera(void); Replay_ResetBallCamera(); }
#endif
    /* Both are f(view), not literals — see display.h. 168/313 at the port's
     * own 336x272, 176/349 at the DOS release's 320x200. */
    ReplayUpdateCameraAndSwapBuffers(SIM_CAMERA_CENTRE_X, SIM_CAMERA_BENCH_Y);
    UpdatePlanePtrsAndBlitParams();
    ReadTimerDelta();
#ifdef SWOS_SDL_BUILD
    /* Load + start the SFX bank so the replay isn't silent. Unlike the live-match
     * path (StartMatchSequence), the non-arcade highlights/replay viewer never
     * loaded it, so RPL/HIL playback had no crowd ambience or recorded SFX. The
     * arcade reels manage their own audio (HERO music vs crowd-SFX) in
     * arc_music_attract, so leave _gArcadeMode alone. */
    { extern int _gArcadeMode;
      extern void LoadSfxResources(void);
      extern void EnsureSfxLoadedAndStart(void);
      extern void TurnCrowdChantsOn(void);
      extern int32_t ReplayV2_HasAudio(void);
      extern void CrowdResetMatchState(void);
      if (!_gArcadeMode) { LoadSfxResources(); EnsureSfxLoadedAndStart(); }
      /* A .SRP brings the match's own sounds, crowd chants included (src/replay_v2.c):
       * the random chants would play over them. Leftover sample countdowns from the last
       * match (a goal cheer, a whistle) would too, so reset those as a match does. */
      if (ReplayV2_HasAudio()) {
          extern uint16_t _crowdChantsOn;
          CrowdResetMatchState();
          _crowdChantsOn = 0;
      } else {
          /* The RPL/HIL stream carries no 0x89 crowd-chant marker, so PlayCrowdChants
           * (ticked every frame by PlayEnqueuedSamples) stays disabled and the replay
           * is silent. A live match also resets the crowd state via CrowdResetMatchState
           * (match setup), which a fresh-loaded replay never runs — leaving
           * _currentCrowdSample at the BSS default 0, so PlayCrowdChants' "keep current
           * sample" path fires wave 0 (= channel-off) and the chant is silent until it
           * randomly re-picks. Reset it to 0xFFFF so the first chant picks a real sample,
           * then enable. Gated downstream by _gArcadeSfxSuppressed. */
          extern uint16_t _currentCrowdSample;
          _currentCrowdSample = 0xFFFF;
          TurnCrowdChantsOn();
      } }
#endif

    /* Drain the keyBuffer — original Amiga waits here while the user
     * holds the fire button they just pressed (keyboard ISR pushes
     * auto-repeats so currentKey stays non-zero). On Amiga this also
     * gave the stadium "VS" screen its visible duration. On SDL the
     * actual VS-duration wait happens just upstream in
     * InitGameSaveTeams' "wait for fire release" loop (which is
     * properly pumped via WaitForVSync there), so by the time we
     * reach this drain the user has already released and the buffer
     * is empty. Drain anyway to match Amiga semantics. */
    do {
        GetKey();
    } while (_currentKey != 0);

    SaveHighlightsPointers();
    goto sync_to_vblank;

frame_loop:
    ReadTimerDelta();
    _frameCount += 1;
    ProcessSpriteBlitQueue();
    GetKey();
    MainKeysCheck(_currentKey);
    /* nullsub_10, nullsub_9 — no-ops */

    if (_playHighlightFlag == 0) {
        FadeOutToBlack();
        return;
    }

    if (_goIntoHighlightsLoop != 0) {
        PlayHighlightsLoop();
        _playHighlightFlag = 0;
        /* bra.w *+4 → falls through to sync */
    }

sync_to_vblank:
    waitVBlankSync(0xCFD1F96Bu, 0x168Cu);
    goto frame_loop;
}

/* ====================================================================
 * PlayInstantReplayLoop — instant replay playback
 * ==================================================================== */
void __attribute__((used, externally_visible))
PlayInstantReplayLoop(void)
{
    ReadTimerDelta();

    for (;;) {
#ifdef SWOS_SDL_BUILD
        /* Window-close (X) during the replay: out through the abort, as fire does
         * (paused, the loop below never ended and the hidden game ran on). */
        if (_quitToDos != 0)
            goto abort_replay;
#endif
        /* Paused poll loop */
        while (_paused != 0
#ifdef SWOS_SDL_BUILD
               && _quitToDos == 0
#endif
              ) {
            pauseSpinWaitOneTick();
            GetKey();
            if (_fadeState == 0)
                break;
            MainKeysCheck(_currentKey);
            PlayEnqueuedSamples();
            /* nullsub_5, nullsub_4 — no-ops */
        }

        /* Input and update block */
        ProcessSpriteBlitQueue();
        GetKey();

        if (_fadeState != 0) {
            MainKeysCheck(_currentKey);
            /* nullsub_10, nullsub_9 — no-ops */
        }

        /* Check replay continue */
        if (_replayState == 0)
            return;

        PlayEnqueuedSamples();

        /* Fire-to-abort check */
        if (_fadeState != 0) {
            if (_userRequestedReplay != 0) {
                /* Multiplayer: check both joysticks */
                Player1StatusProc();
                if (_pl1Fire != 0)
                    goto abort_replay;
                Player2StatusProc();
                if (_pl2Fire != 0)
                    goto abort_replay;
            } else {
                if (_teamScoredDataPtr != 0) {
                    uint16_t playerNum = (uint16_t)_teamScoredDataPtr->playerNumber;
                    uint16_t coachNum  = (uint16_t)_teamScoredDataPtr->playerCoachNumber;
                    if (playerNum == 1) {
                        Player1StatusProc();
                        if (_pl1Fire != 0) goto abort_replay;
                    } else if (playerNum == 2) {
                        Player2StatusProc();
                        if (_pl2Fire != 0) goto abort_replay;
                    } else if (coachNum == 1) {
                        Player1StatusProc();
                        if (_pl1Fire != 0) goto abort_replay;
                    } else if (coachNum == 2) {
                        Player2StatusProc();
                        if (_pl2Fire != 0) goto abort_replay;
                    } else {
                        /* Fall through to multiplayer check */
                        Player1StatusProc();
                        if (_pl1Fire != 0) goto abort_replay;
                        Player2StatusProc();
                        if (_pl2Fire != 0) goto abort_replay;
                    }
                }
            }
        }

        /* Draw replay frame and handle fade */
        DrawReplayFrame();
#ifdef SWOS_SDL_BUILD
        { extern int _gArcadeMode; extern int Arcade_DrawAttractOverlay(void);
          if (_gArcadeMode && Arcade_DrawAttractOverlay()) goto abort_replay; }
#endif
        if (_fadeState == 0 && _fadeInitFlag == 0x3E7)
            _fadeInitFlag = 0xFFFF;

        if (_replayState == 0) {
            /* Fade out and cleanup */
            FadeOutToBlack();
            RestoreCameraPosition();
            return;
        }

        /* Handle post-frame flags */
        if (_fadeAndSaveHighlightScene != 0) {
            FadeAndSaveHighlightScene();
            _fadeAndSaveHighlightScene = 0;
        }
        if (_instantReplayFlag != 0) {
            HandleInstantReplayStateSwitch();
            _instantReplayFlag = 0;
        }

        /* VBlank sync and loop back */
        waitVBlankSync(0xCFD1F959u, 0x16BEu);
        ReadTimerDelta();
        continue;

    abort_replay:
        _fireBlocked = 1;
        _replayState = 0;
        FadeOutToBlack();
        RestoreCameraPosition();
        return;
    }
}

/* ====================================================================
 * PlayHighlightsLoop — multi-scene highlight playback
 * ==================================================================== */
void __attribute__((used, externally_visible))
PlayHighlightsLoop(void)
{
    ReadTimerDelta();

    for (;;) {
#ifdef SWOS_SDL_BUILD
        /* Window-close (X) during replay: the SDL event pump (DrawReplayFrame's
         * vblank) sets _quitToDos, but this loop never polled it, so the process
         * kept running after the window closed. Exit cleanly via the normal stop
         * path — the recursion unwinds and the caller propagates the quit. */
        if (_quitToDos != 0)
            goto stop_replay_and_return;
#endif
        /* Paused poll loop */
        while (_paused != 0
#ifdef SWOS_SDL_BUILD
               && _quitToDos == 0
#endif
              ) {
            pauseSpinWaitOneTick();
            GetKey();
            MainKeysCheck(_currentKey);
            PlayEnqueuedSamples();
        }

        /* Input and update block */
        ProcessSpriteBlitQueue();
        GetKey();
        MainKeysCheck(_currentKey);
        /* nullsub_10, nullsub_9 — no-ops */

        if (_replayState == 0)
            goto advance_to_next_highlight;

        PlayEnqueuedSamples();

        /* Fire-to-abort check */
        if (_fadeState != 0) {
            Player1StatusProc();
            if (_pl1Fire != 0)
                goto abort_replay_on_fire;
            Player2StatusProc();
            if (_pl2Fire != 0)
                goto abort_replay_on_fire;
        }

        /* Draw replay and handle fade */
        DrawReplayFrame();
#ifdef SWOS_SDL_BUILD
        { extern int _gArcadeMode; extern int Arcade_DrawAttractOverlay(void);
          if (_gArcadeMode && Arcade_DrawAttractOverlay()) goto abort_replay_on_fire; }
#endif
        if (_fadeState == 0 && _fadeInitFlag == 0x3E7)
            _fadeInitFlag = 0xFFFF;

        if (_replayState == 0) {
            FadeOutToBlack();
            /* Restore the pre-replay camera only once the whole reel is done.
             * Between scenes, RestoreCameraPosition snaps the camera to the
             * pre-replay default (≈ pitch centre) and swaps it onscreen for a
             * frame before the next scene's first marker re-aims it — that's
             * the "jump to centre" glitch. The next scene's DrawReplayFrame
             * re-inits the camera + patterns, so skipping it between scenes is
             * safe; only the final scene needs the real restore. */
            if ((uint16_t)(_hilSceneNumber + 1) >= _numScenesInHilFile)
                RestoreCameraPosition();
            goto advance_to_next_highlight;
        }

        /* VBlank sync */
        waitVBlankSync(0xCFD1F917u, 0x16F0u);
        ReadTimerDelta();
        continue;

    abort_replay_on_fire:
        _fireBlocked = 1;
        _replayState = 0;
        FadeOutToBlack();
        RestoreCameraPosition();
        goto stop_replay_and_return;
    }

advance_to_next_highlight:
    _hilSceneNumber += 1;
    if (_numScenesInHilFile == _hilSceneNumber)
        goto stop_replay_and_return;
#ifdef SWOS_SDL_BUILD
    /* A .SRP is one scene with its own frame stream (src/replay_v2.c). */
    {
        extern int32_t ReplayV2_Loaded(void);
        extern void    ReplayV2_StartScene(void);
        if (ReplayV2_Loaded()) {
            ReplayV2_StartScene();
            waitVBlankSync(0xCFD1F917u, 0x16F0u);
            ReadTimerDelta();
            PlayHighlightsLoop();
            return;
        }
    }
#endif

    {
        uint32_t offset = (uint32_t)_hilSceneNumber * 19000u;
        /* `hilStartOfGoalsBuffer + offset` is a pointer (8 bytes on 64-bit).
         * Storing into uint32_t truncated the upper 32 bits, then the
         * `(uint8_t *)baseAddr` re-cast produced a half-pointer that
         * SIGSEGVed in HandleInstantReplayStateSwitch's `*p & 0x80`.
         * Carry the value as a real pointer instead. */
        uint8_t *baseAddr = _hilStartOfGoalsBuffer + offset;
        uint8_t *endAddr  = baseAddr + 19000u;
#ifdef SWOS_SDL_BUILD
        /* An RPL is a whole match in one ~1 MB scene that can't be addressed by
         * the 19000-B scene math — dos_replay_load.c loaded it into a dedicated
         * buffer; stream that as the single scene. */
        extern uint8_t *_rplBufferPtr;
        extern uint32_t _rplStreamBytes;
        if (_rplBufferPtr) {
            baseAddr = _rplBufferPtr;
            endAddr  = _rplBufferPtr + _rplStreamBytes;
        }
        /* A SWOS 2020 .HIL's scenes are 61000 bytes, not 19000: dos_replay_load.c
         * keeps them in its own buffer at the file's stride. */
        extern uint8_t *_dosHilScenesPtr;
        extern uint32_t _dosHilSceneBytes;
        if (_dosHilScenesPtr) {
            baseAddr = _dosHilScenesPtr + (uint32_t)_hilSceneNumber * _dosHilSceneBytes;
            endAddr  = baseAddr + _dosHilSceneBytes;
        }
#endif
        _goalBasePtr = baseAddr;
        _currentHilPtr = baseAddr - 4;
        _nextGoalPtr = endAddr;
    }
    HandleInstantReplayStateSwitch();

    /* VBlank sync and restart loop */
    waitVBlankSync(0xCFD1F917u, 0x16F0u);
    ReadTimerDelta();
    PlayHighlightsLoop();
    return;

stop_replay_and_return:
    RestoreHighlightPointers();
    return;
}
