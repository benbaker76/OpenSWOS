/*
 * mod_hooks.c -- the engine's side of the built-in mods' hooks (include/mod_hooks.h): each hook
 * point calls every mod that is on and has that hook (include/mod_api.h ModDef, the list in
 * src/mods_builtin.c). docs/MODS.md §16.
 */
#include "mod_hooks.h"


#include "game_types.h"
#include "mod_api.h"
#include "mods.h"
#include "light_layer.h"

#include "mjson.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const ModDef *const g_builtinMods[];
extern void ModApi_NotePresent(void);       /* src/mod_api.c: what ModApi_InReplay counts by */
extern void ModApi_NoteReplayFrame(void);
extern int32_t ModMatch_Quiet(void);        /* src/mod_match.c: a re-simulated frame */

/* ---- SWOS_MOD_PROFILE=1 (SDL): what each mod's hooks cost a frame in CPU time -- frameDrawn, spritesBegin,
 * spriteDraw, spritesEnd, matchFrame, and the light layer's own work; at exit, per mod its average
 * and worst frame in ms and the frame (ModApi_MatchFrames) of the worst, the worst whole frame. ---- */
#ifdef SWOS_SDL_BUILD
#include <SDL.h>
#include <time.h>
#define PROF_SLOTS 80                   /* (the mods, and the last: the light layer) */
static uint64_t prof_now(void)       /* (the thread's CPU time, ns: what other load does not inflate) */
{
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}
static int32_t s_prof = -1;
static uint64_t s_profNow[PROF_SLOTS], s_profSum[PROF_SLOTS], s_profMax[PROF_SLOTS], s_profAll, s_profAllMax;
static uint32_t s_profAt[PROF_SLOTS], s_profAllAt, s_profFrames;
static int32_t prof_on(void);
static void prof_report(void)
{
    const double f = 1e-6;              /* (ns to ms) */
    fprintf(stdout, "MOD PROFILE: %u frames; the worst frame %.2f ms (match frame %u), average %.2f ms\n",
            (unsigned)s_profFrames, (double)s_profAllMax * f, (unsigned)s_profAllAt,
            s_profFrames ? (double)s_profAll * f / s_profFrames : 0.0);
    for (int32_t i = 0; i < PROF_SLOTS; i++) {
        if (!s_profSum[i])
            continue;
        const char *name = i == PROF_SLOTS - 1 ? "(light layer)" : g_builtinMods[i]->slug;
        fprintf(stdout, "  %-14s avg %6.3f ms  worst %6.2f ms (frame %u)\n", name,
                (double)s_profSum[i] * f / (s_profFrames ? s_profFrames : 1), (double)s_profMax[i] * f, (unsigned)s_profAt[i]);
    }
}
static int32_t prof_on(void)
{
    if (s_prof < 0) {
        s_prof = getenv("SWOS_MOD_PROFILE") != NULL;
        if (s_prof)
            atexit(prof_report);
    }
    return s_prof;
}
static void prof_frame_end(void)        /* (at frameDrawn's end: this frame's costs into the sums) */
{
    uint64_t all = 0;
    const uint32_t at = ModApi_MatchFrames();
    for (int32_t i = 0; i < PROF_SLOTS; i++) {
        s_profSum[i] += s_profNow[i];
        all += s_profNow[i];
        if (s_profNow[i] > s_profMax[i]) {
            s_profMax[i] = s_profNow[i];
            s_profAt[i] = at;
        }
        s_profNow[i] = 0;
    }
    s_profAll += all;
    if (all > s_profAllMax) {
        s_profAllMax = all;
        s_profAllAt = at;
    }
    s_profFrames++;
}
#define TIMED(slot, call) do {                                                             \
        if (prof_on()) {                                                                    \
            const uint64_t t0_ = prof_now();                               \
            call;                                                                           \
            s_profNow[(slot)] += prof_now() - t0_;                         \
        } else {                                                                            \
            call;                                                                           \
        }                                                                                   \
    } while (0)
#define MOD_SLOT() ((int32_t)(m_ - g_builtinMods) < PROF_SLOTS - 1 ? (int32_t)(m_ - g_builtinMods) : PROF_SLOTS - 2)
#else
#define TIMED(slot, call) call
#endif

/* every mod that is on, with that hook */
#define EACH(hook)                                                                        \
    for (const ModDef *const *m_ = g_builtinMods; *m_; m_++)                             \
        if ((*m_)->hook && Mods_IsOn((*m_)->slug))

/* ---- a gameplay mod's words of the match state (docs/MODS.md §36) ----
 * Handed out once, at Init, to the mods that are on and change the match, in the built-in list's
 * order: both players of an online match have the same such mods (Mods_OnlineSignature), so the
 * same words are the same mod's on both. */
uint32_t g_modMatchWords[MOD_MATCH_WORDS];
static struct { const ModDef *def; uint8_t at, count; } s_words[8];
static int32_t s_wordMods, s_wordsUsed;

int32_t ModHooks_MatchWordsUsed(void) { return s_wordsUsed != 0; }

static void hand_out_words(void)
{
    s_wordMods = s_wordsUsed = 0;
    for (const ModDef *const *m = g_builtinMods; *m; m++) {
        const uint8_t n = (*m)->matchWords;
        if (!n || !Mods_IsOn((*m)->slug))
            continue;
        if (!Mods_ChangesMatch((*m)->slug)) {
            fprintf(stderr, "[mods] %s: words of the match state are a gameplay mod's (its \"changes\")\n",
                    (*m)->slug);
            continue;
        }
        if (s_wordMods == (int32_t)(sizeof s_words / sizeof s_words[0]) || s_wordsUsed + n > MOD_MATCH_WORDS) {
            fprintf(stderr, "[mods] %s: no room for its %u words of the match state (MOD_MATCH_WORDS)\n",
                    (*m)->slug, (unsigned)n);
            continue;
        }
        s_words[s_wordMods].def = *m;
        s_words[s_wordMods].at = (uint8_t)s_wordsUsed;
        s_words[s_wordMods].count = n;
        s_wordMods++;
        s_wordsUsed += n;
        fprintf(stderr, "[mods] %s keeps %u words in the match state\n", (*m)->slug, (unsigned)n);
    }
    ModHooks_ClearMatchState();
}

uint32_t *ModApi_MatchState(const char *slug, int32_t *count)
{
    for (int32_t i = 0; slug && i < s_wordMods; i++)
        if (strcmp(s_words[i].def->slug, slug) == 0) {
            if (count)
                *count = s_words[i].count;
            return &g_modMatchWords[s_words[i].at];
        }
    if (count)
        *count = 0;
    return NULL;
}

void ModHooks_ClearMatchState(void)
{
    memset(g_modMatchWords, 0, sizeof g_modMatchWords);
}

int32_t ModHooks_FriendlyRules(ModFriendlyRules *out)
{
    int32_t armed = 0;
    out->slowClock = 0;
    out->autoReplays = -1;
    EACH(friendlyRules) {
        ModFriendlyRules one = { 0, -1 };
        if ((*m_)->friendlyRules(&one)) {
            armed = 1;
            out->slowClock |= one.slowClock;
            if (one.autoReplays >= 0)
                out->autoReplays = one.autoReplays;
        }
    }
    return armed;
}

const char *ModHooks_MatchName(void)
{
    EACH(matchName) {
        const char *name = (*m_)->matchName();
        if (name && name[0])
            return name;
    }
    return NULL;
}

void ModHooks_MatchStep(void)
{
    EACH(matchStep) (*m_)->matchStep();
}

void ModHooks_Init(void)
{
#ifndef SWOS_SDL_BUILD
    { extern void ModApi_ReadSettings(void); ModApi_ReadSettings(); }   /* (save/MODS.INI, now: mod_api.c) */
#endif
    hand_out_words();
    EACH(init) (*m_)->init();
}

/* Mods_Reload (2026-11-17, mods without a restart): the mods on now set up afresh -- what their
 * inits registered cleared first (rows, services, hotkeys, PLAY MATCH's, a shader), then every
 * one's init again, so a mod turned off leaves nothing behind and one turned on is as at start.
 * The match words handed out again: only in the menus, never in a match or online. */
void ModHooks_Reload(void)
{
    extern void ModEntries_ResetForReload(void);
    extern void ModApi_ResetForReload(void);
    extern void ModExtras_ResetForReload(void);
    ModEntries_ResetForReload();
    ModApi_ResetForReload();
    ModExtras_ResetForReload();
    hand_out_words();
    EACH(init) (*m_)->init();
}

void ModHooks_FrameDrawn(void)
{
    ModApi_NotePresent();
    EACH(frameUnder) (*m_)->frameUnder();
    EACH(frameDrawn) TIMED(MOD_SLOT(), (*m_)->frameDrawn());
#ifdef SWOS_SDL_BUILD
    if (prof_on())
        prof_frame_end();
#endif
}

void ModHooks_PitchDrawn(void)
{
    EACH(pitchDrawn) (*m_)->pitchDrawn();
}

void ModHooks_PitchPaint(uint8_t *pixels, int32_t stride, int32_t w, int32_t h)
{
    EACH(pitchPaint) (*m_)->pitchPaint(pixels, stride, w, h);
}

void ModHooks_PitchTint(uint8_t *rgba, int32_t w, int32_t h)
{
    EACH(pitchTint) (*m_)->pitchTint(rgba, w, h);
}

void ModHooks_PlayerSetsRaw(void)
{
    EACH(playerSetsRaw) (*m_)->playerSetsRaw();
}

void ModHooks_PlayerDrawn(const Sprite *sprite, const SpriteGraphics *gfx, int16_t x, int16_t y)
{
    EACH(playerDrawn) (*m_)->playerDrawn(sprite, gfx, x, y);
}

void ModHooks_SpritesBegin(void)
{
#ifdef SWOS_SDL_BUILD
    Light_FrameBegin();         /* (the light layer: blank, for the mods to light) */
#endif
    EACH(spritesBegin) TIMED(MOD_SLOT(), (*m_)->spritesBegin());
#ifdef SWOS_SDL_BUILD
    Light_GroundKeep();         /* (the pitch alone, for ModApi_LightGroundOnly) */
#endif
}

void ModHooks_SpritesEnd(void)
{
#ifdef SWOS_SDL_BUILD
    Light_FrameOpen();          /* (a replay's frame has no spritesBegin: its layer opens here) */
#endif
    EACH(spritesEnd) TIMED(MOD_SLOT(), (*m_)->spritesEnd());
#ifdef SWOS_SDL_BUILD
    TIMED(PROF_SLOTS - 1, Light_FrameEnd());           /* (to the presenters) */
#endif
}

/* The pitch-side adverts' strips (adverts.c: 113..136) on the training ground, which has no
 * hoardings: left out of the picture. The game itself plays them only where a training game
 * cannot see them (ManageAdvertisements returns in one), but a match or Practice's training on
 * pitch 6 ran them over the grass (Redhair, 2026-11-26). Drawing only: the adverts' dice, their
 * sprites and timers -- match state -- go on as ever, so a match is the same frame for frame. A
 * mod that draws the adverts itself (the pitchmaps mod's map) still does. */
static int32_t advert_on_training_ground(uint16_t image)
{
    extern uint16_t _pitchNumberAndType;
    return image >= 113 && image <= 136 && (_pitchNumberAndType >> 8) == 5;
}

int32_t ModHooks_SpriteDraw(const Sprite *sprite, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    int32_t out = 0;
    EACH(spriteDraw) TIMED(MOD_SLOT(), out |= (*m_)->spriteDraw(sprite, gfx, x, y));
    if (!out && sprite && advert_on_training_ground((uint16_t)sprite->imageIndex))
        out = 1;
#ifdef SWOS_SDL_BUILD
    if (!out && sprite)
        Light_SpriteOver(sprite, gfx, *x, *y);
#endif
    return out;
}

void ModHooks_SpriteOutside(const Sprite *sprite, const SpriteGraphics *gfx, int16_t x, int16_t y)
{
    EACH(spriteOutside) (*m_)->spriteOutside(sprite, gfx, x, y);
}

int32_t ModHooks_CameraSprite(const SpriteGraphics *gfx, int16_t x, int16_t y)
{
    int32_t out = 0;
    EACH(cameraSprite) out |= (*m_)->cameraSprite(gfx, x, y);
    return out;
}

void ModHooks_FrameKept(void)
{
    EACH(frameKept) (*m_)->frameKept();
}

void ModHooks_ReplayFrameBegin(int32_t first, int32_t fresh)
{
    ModApi_NoteReplayFrame();
    EACH(replayFrameBegin) (*m_)->replayFrameBegin(first, fresh);
#ifdef SWOS_SDL_BUILD
    Light_GroundKeep();
#endif
}

void ModHooks_ReplaySprite(uint16_t image, int16_t left, int16_t top)
{
    EACH(replaySprite) (*m_)->replaySprite(image, left, top);
}

int32_t ModHooks_BenchPoint(int32_t top, int16_t *x, int16_t *y, ModBenchSteps *steps)
{
    int32_t out = 0;
    EACH(benchPoint) out |= (*m_)->benchPoint(top, x, y, steps);
    return out;
}

int32_t ModHooks_ReplaySpriteDraw(uint16_t image, int16_t left, int16_t top, int16_t screenX, int16_t screenY)
{
    int32_t out = 0;
    EACH(replaySpriteDraw) out |= (*m_)->replaySpriteDraw(image, left, top, screenX, screenY);
    if (!out && advert_on_training_ground(image))
        out = 1;
    return out;
}

void ModHooks_MenuDrawn(void)
{
#ifdef SWOS_SDL_BUILD
    { extern void SelectFiles_Frame(void); SelectFiles_Frame(); }            /* (the chosen file's name) */
    { extern void SelectFiles_TestFrame(void); SelectFiles_TestFrame(); }   /* (SWOS_FILES_TEST: file_io.c) */
    { extern void SettingsMenus_VideoTestFrame(void); SettingsMenus_VideoTestFrame(); }   /* (SWOS_VIDEO_TEST) */
#endif
    EACH(menuDrawn) (*m_)->menuDrawn();
}

void ModHooks_MatchStart(void)
{
    EACH(matchStart) (*m_)->matchStart();
}

int32_t ModHooks_MatchKey(const char *key)
{
    EACH(matchKey)
        if ((*m_)->matchKey(key))
            return 1;
    return 0;
}

void ModHooks_MatchDrawn(void)
{
    EACH(matchDrawn) (*m_)->matchDrawn();
}

void ModHooks_MatchFrame(void)
{
    if (ModMatch_Quiet())
        return;
    EACH(matchFrame) TIMED(MOD_SLOT(), (*m_)->matchFrame());
}

void ModHooks_MatchEvent(const ModMatchEvent *event)
{
    if (ModMatch_Quiet())
        return;
    EACH(matchEvent) (*m_)->matchEvent(event);
}

void ModHooks_MatchMoment(const ModMatchEvent *event)
{
    EACH(matchMoment) (*m_)->matchMoment(event);
}

void ModHooks_SoundEvent(uint8_t event, uint16_t arg)
{
    EACH(soundEvent) (*m_)->soundEvent(event, arg);
}

void ModHooks_NetFrame(int32_t frame)
{
    EACH(netFrame) (*m_)->netFrame(frame);
}

void ModHooks_NetConfirmed(int32_t frame)
{
    EACH(netConfirmed) (*m_)->netConfirmed(frame);
}

void ModHooks_PitchLoaded(const char *dir, int32_t pitchNumber)
{
    EACH(pitchLoaded) (*m_)->pitchLoaded(dir, pitchNumber);
}

void ModHooks_PitchColoured(void)
{
    EACH(pitchColoured) (*m_)->pitchColoured();
}

void ModHooks_PitchDropped(void)
{
    EACH(pitchDropped) (*m_)->pitchDropped();
}

ModPitchTileFn ModHooks_PitchTiles(void)
{
    EACH(pitchTiles) {
        const ModPitchTileFn fn = (*m_)->pitchTiles();
        if (fn)
            return fn;
    }
    return NULL;
}

int32_t ModHooks_PitchCondition(int32_t pitchType, uint8_t *entry, uint8_t (*rgb)[3], int32_t max)
{
    EACH(pitchCondition) {
        const int32_t n = (*m_)->pitchCondition(pitchType, entry, rgb, max);
        if (n > 0)
            return n;
    }
    return 0;
}

const char *ModHooks_PitchMapFile(void)
{
    EACH(pitchMapFile) {
        const char *f = (*m_)->pitchMapFile();
        if (f)
            return f;
    }
    return NULL;
}

const char *ModHooks_MenuMusic(void)
{
    EACH(menuMusic) {
        const char *f = (*m_)->menuMusic();
        if (f)
            return f;
    }
    return NULL;
}

int32_t ModHooks_TeamListOpens(int32_t entry)
{
    EACH(teamListOpens) {
        if (!(*m_)->teamListOpens(entry))
            return 0;
    }
    return 1;
}

int32_t ModHooks_PitchBare(void)
{
    EACH(pitchBare) {
        if ((*m_)->pitchBare())
            return 1;
    }
    return 0;
}

void ModHooks_PitchPalette(uint16_t *palette)
{
    EACH(pitchPalette)
        (*m_)->pitchPalette(palette);
}

int32_t ModHooks_MenuBackdrop(const uint8_t **rgba, int32_t *w, int32_t *h)
{
    EACH(menuBackdrop) {
        if ((*m_)->menuBackdrop(rgba, w, h))
            return 1;
    }
    return 0;
}

void ModHooks_MenuDrawBegin(void)
{
    EACH(menuDrawBegin) (*m_)->menuDrawBegin();
}

void ModHooks_MenuFill(int32_t colour, int32_t x, int32_t y, int32_t w, int32_t h)
{
    EACH(menuFill) (*m_)->menuFill(colour, x, y, w, h);
}

int32_t ModHooks_LobbyKeepsReady(void)
{
    int32_t keep = 0;
    EACH(lobbyKeepsReady) keep |= (*m_)->lobbyKeepsReady();
    return keep;
}

void ModHooks_MatchEnded(const ModMatchResult *result)
{
    EACH(matchEnded) (*m_)->matchEnded(result);
}

/* ---- the career (docs/MODS.md §27) ---- */

/* The loaded career's "mods" members, kept as their JSON text: a mod that is off this session
 * gets its section written back unchanged, so turning it off for a while loses nothing. A mod
 * that is on and has careerSave writes its own instead. A new career has none. */
#define CAREER_KEPT_MAX 32
static struct { char slug[48]; char *json; } s_kept[CAREER_KEPT_MAX];
static int32_t s_keptCount;

static void kept_clear(void)
{
    for (int32_t i = 0; i < s_keptCount; i++)
        free(s_kept[i].json);
    s_keptCount = 0;
}

/* the mod that writes this slug's section itself: on, with careerSave */
static int32_t slug_writes_own(const char *slug)
{
    EACH(careerSave)
        if (strcmp((*m_)->slug, slug) == 0)
            return 1;
    return 0;
}

void ModHooks_CareerNew(void)
{
    kept_clear();
    EACH(careerNew) (*m_)->careerNew();
}

void ModHooks_CareerSeasonEnd(uint16_t season)
{
    EACH(careerSeasonEnd) (*m_)->careerSeasonEnd(season);
}

void ModHooks_CareerBeforeContinue(void)
{
    EACH(careerBeforeContinue) (*m_)->careerBeforeContinue();
}

void ModHooks_CompetitionFinished(uint16_t season, uint8_t competitionId, uint8_t kind, uint8_t division,
                                  uint16_t winner)
{
    const ModCompetitionResult r = { season, competitionId, kind, division, winner };
    EACH(competitionFinished) (*m_)->competitionFinished(&r);
}

void ModHooks_PlayerMoved(uint16_t fromTeam, uint8_t fromSlot, uint16_t toTeam, uint8_t toSlot)
{
    const ModPlayerMove m = { fromTeam, toTeam, fromSlot, toSlot };
    EACH(playerMoved) (*m_)->playerMoved(&m);
}

void ModHooks_PlayerCreated(uint16_t team, uint8_t slot, uint8_t kind, PlayerFile *player)
{
    const ModPlayerCreated c = { team, slot, kind, player };
    EACH(playerCreated) (*m_)->playerCreated(&c);
}

void ModHooks_CareerEvent(uint8_t kind, int16_t goalDiff, uint16_t message, uint8_t flags)
{
    extern uint16_t _isNationalSelector;
    const ModCareerEvent e = { kind, (uint8_t)(_isNationalSelector != 0), goalDiff, message, flags };
    EACH(careerEvent) (*m_)->careerEvent(&e);
}

void ModHooks_PlayerRowDrawn(uint8_t screen, uint16_t team, uint8_t slot, int16_t row, int16_t firstCell,
                             int16_t cells, const PlayerFile *player)
{
    const ModPlayerRow r = { screen, slot, team, row, firstCell, cells, player };
    EACH(playerRowDrawn) (*m_)->playerRowDrawn(&r);
}

/* careerSave's writer: a growing buffer */
struct ModJsonWriter {
    char   *buf;
    size_t  len, cap;
    int32_t oom;
};

void ModJson_Printf(ModJsonWriter *out, const char *fmt, ...)
{
    if (!out || out->oom)
        return;
    va_list ap;
    va_start(ap, fmt);
    char small[256];
    va_list ap2;
    va_copy(ap2, ap);
    const int n = vsnprintf(small, sizeof small, fmt, ap2);
    va_end(ap2);
    if (n < 0) {
        va_end(ap);
        out->oom = 1;
        return;
    }
    if (out->len + (size_t)n + 1 > out->cap) {
        size_t cap = out->cap ? out->cap : 1024;
        while (out->len + (size_t)n + 1 > cap)
            cap *= 2;
        char *nb = (char *)realloc(out->buf, cap);
        if (!nb) {
            va_end(ap);
            out->oom = 1;
            return;
        }
        out->buf = nb;
        out->cap = cap;
    }
    if ((size_t)n < sizeof small)
        memcpy(out->buf + out->len, small, (size_t)n + 1);
    else
        vsnprintf(out->buf + out->len, (size_t)n + 1, fmt, ap);
    out->len += (size_t)n;
    va_end(ap);
}

char *ModHooks_CareerSaveSection(void)
{
    ModJsonWriter all = { 0 };
    int32_t any = 0;
    EACH(careerSave) {
        ModJsonWriter one = { 0 };
        (*m_)->careerSave(&one);
        if (one.oom) {
            fprintf(stderr, "[mods] %s: its career section ran out of memory; not saved\n", (*m_)->slug);
        } else if (one.len) {
            ModJson_Printf(&all, "%s\"%s\":{%s}", any ? "," : ",\n  \"mods\":{", (*m_)->slug, one.buf);
            any = 1;
        }
        free(one.buf);
    }
    for (int32_t i = 0; i < s_keptCount; i++) {     /* (the sections of the mods that are off) */
        if (slug_writes_own(s_kept[i].slug))
            continue;
        ModJson_Printf(&all, "%s\"%s\":%s", any ? "," : ",\n  \"mods\":{", s_kept[i].slug, s_kept[i].json);
        any = 1;
    }
    if (any)
        ModJson_Printf(&all, "}");
    if (!any || all.oom) {
        free(all.buf);
        return NULL;
    }
    return all.buf;
}

void ModHooks_CareerLoadSection(const char *json, int32_t len)
{
    kept_clear();
    {   /* every member of "mods", as its text, whoever it belongs to */
        const char *mods = NULL;
        int modsLen = 0;
        if (json && mjson_find(json, (int)len, "$.mods", &mods, &modsLen) == MJSON_TOK_OBJECT) {
            int off = 0, koff, klen, voff, vlen, vt;
            while ((off = mjson_next(mods, modsLen, off, &koff, &klen, &voff, &vlen, &vt)) != 0) {
                if (vt != MJSON_TOK_OBJECT || klen < 3 || klen - 2 >= (int)sizeof s_kept[0].slug)
                    continue;
                if (s_keptCount >= CAREER_KEPT_MAX) {
                    fprintf(stderr, "[mods] the career has more than %d mods' sections: the rest not kept\n",
                            CAREER_KEPT_MAX);
                    break;
                }
                char *copy = (char *)malloc((size_t)vlen + 1);
                if (!copy)
                    break;
                memcpy(copy, mods + voff, (size_t)vlen);
                copy[vlen] = '\0';
                memcpy(s_kept[s_keptCount].slug, mods + koff + 1, (size_t)(klen - 2));   /* (without its quotes) */
                s_kept[s_keptCount].slug[klen - 2] = '\0';
                s_kept[s_keptCount].json = copy;
                s_keptCount++;
            }
        }
    }
    EACH(careerLoad) {
        char path[96];
        const char *obj = NULL;
        int objLen = 0;
        snprintf(path, sizeof path, "$.mods.%s", (*m_)->slug);
        if (json && mjson_find(json, (int)len, path, &obj, &objLen) == MJSON_TOK_OBJECT)
            (*m_)->careerLoad(obj, (int32_t)objLen);
        else
            (*m_)->careerLoad(NULL, 0);
    }
}

