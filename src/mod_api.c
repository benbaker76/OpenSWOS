/*
 * mod_api.c -- what a built-in mod may ask the game (include/mod_api.h; docs/MODS.md §16). The one
 * place a mod's questions meet the game's globals.
 */
#include "mod_api.h"
#include "endian_helpers.h"
#include "tweaks.h"      /* ModApi_SetTweak */


#include "display.h"
#include "game_types.h"
#include "mods.h"
#include "player_face3.h"

#include "swos_io.h"
#include "world.h"
#ifdef SWOS_SDL_BUILD
#include "team_db.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef SWOS_SDL_BUILD
#include "platform_sdl.h"
#include <SDL.h>
#include <sys/stat.h>
#define mod_strcasecmp SDL_strcasecmp
#else
/* (the Amiga: no SDL; these are what the SDL calls below were) */
static int mod_strcasecmp(const char *a, const char *b)
{
    for (;; a++, b++) {
        int ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'a' && ca <= 'z') ca -= 32;
        if (cb >= 'a' && cb <= 'z') cb -= 32;
        if (ca != cb || !ca) return ca - cb;
    }
}
#endif

extern uint16_t  _pitchNumberAndType;
extern uint32_t  _gameTime;
extern int32_t   GameLoop_Active(void);
extern int32_t   GameLoop_MatchRunning(void);  /* (its frames, not the screens after it) */
extern Sprite  **_team1SpritesTable;
extern Sprite  **_team2SpritesTable;
extern TeamGame *_topTeamPtr;
extern TeamGame *_bottomTeamPtr;
extern uint8_t  *_spriteGraphicsPtr;
extern volatile uintptr_t _frontbufferBasePtr;
extern FixedPoint _cameraX, _cameraY;      /* (Render_CameraX/Y on the Amiga: game_types.h) */

/* ---- when (mod_hooks.c tells these) ---- */

static uint32_t s_presents, s_replayPresent = 0xFFFFFF00u;

void ModApi_NotePresent(void) { s_presents++; }
void ModApi_NoteReplayFrame(void) { s_replayPresent = s_presents; }

int32_t ModApi_InMatch(void) { return GameLoop_MatchRunning() != 0; }
int32_t ModApi_InReplay(void) { return s_presents - s_replayPresent <= 2; }
#ifdef SWOS_SDL_BUILD
uint32_t ModApi_Ticks(void) { return SDL_GetTicks(); }
#else
/* (the VBlank's count, 50 a second on a PAL Amiga: 20 ms each) */
uint32_t ModApi_Ticks(void) { extern volatile uint16_t _currentTick; return (uint32_t)_currentTick * 20u; }
#endif

/* ---- the match ---- */

int32_t ModApi_PitchType(void)
{
    /* (SWOS_WEATHER_PITCH=<0..6>: that pitch type whatever the match's -- a test's) */
    const char *force = getenv("SWOS_WEATHER_PITCH");
    return force && *force ? atoi(force) : (_pitchNumberAndType & 0xFF);
}

int32_t ModApi_MatchMinute(void)
{
    const uint8_t *t = (const uint8_t *)&_gameTime;     /* its digits: [1] hundreds, [2] tens, [3] ones */
    return t[1] * 100 + t[2] * 10 + t[3];
}

int32_t ModApi_MatchPlayerName(int32_t side, int32_t slot, char *out, int32_t cap)
{
    /* (by the team's number, as the match numbers them: the two swap ends at half time) */
    extern TeamGeneralInfo _topTeamData, _bottomTeamData;
    const TeamGeneralInfo *g = _topTeamData.teamNumber == side + 1 ? &_topTeamData :
                               _bottomTeamData.teamNumber == side + 1 ? &_bottomTeamData : NULL;
    const TeamGame *t = g ? (const TeamGame *)g->inGameTeamPtr : NULL;
    int32_t n = 0;
    if (!out || cap < 1)
        return 0;
    out[0] = '\0';
    if (!t || slot < 0 || slot >= 16 || !GameLoop_Active())  /* (after its frames too: its end, AFTER THE MATCH) */
        return 0;
    for (const int8_t *s = t->players[slot].shortName;
         n < (int32_t)sizeof t->players[slot].shortName && n + 1 < cap && s[n]; n++)
        out[n] = (char)s[n];
    out[n] = '\0';
    return n > 0;
}

int32_t ModApi_MatchTeam(int32_t side, ModMatchTeam *out)
{
    extern TeamFile *_gameTeam1, *_gameTeam2;
    const TeamFile *t = side == 0 ? _gameTeam1 : side == 1 ? _gameTeam2 : NULL;
    if (!out || !t || !GameLoop_Active())  /* (after its frames too: its end, AFTER THE MATCH) */
        return 0;
    memset(out, 0, sizeof *out);
    for (uint32_t i = 0; i < sizeof t->teamName && i + 1 < sizeof out->name && t->teamName[i]; i++)
        out->name[i] = (char)t->teamName[i];
    out->team = (uint16_t)(t->countryNumber << 8 | t->teamOrdinal);
    out->country = World_FileCountry(t->countryNumber);
#ifdef SWOS_SDL_BUILD
    {   /* (the database's entry for its number: a renamed or custom copy keeps its id) */
        const TeamDbEntry *e = TeamDb_Team(t->countryNumber, t->teamOrdinal);
        if (e && e->ids.uuid[0])
            snprintf(out->uuid, sizeof out->uuid, "%s", e->ids.uuid);
    }
#endif
    return 1;
}

int32_t ModApi_ResultBanner(ModResultBanner *out)
{
    extern Sprite _team1NameSprite;
    extern int32_t ModMatch_SpriteHidden(const Sprite *spr);
    if (!out || !ModApi_InMatch() || !_team1NameSprite.visible || ModMatch_SpriteHidden(&_team1NameSprite))
        return 0;                       /* (hidden by a mod's match, hideHud RESULT: not up -- Playaveli) */
    /* (the names' sprites are HUD: placed at camera + screen position, their z the HUD's layer --
     *  game_state.c, the result panel) */
    const SpriteGraphics *g = _spriteGraphicsPtr ? ((SpriteGraphics **)_spriteGraphicsPtr)[193 /* SPR_TEAM1_NAME */] : NULL;
    out->left = (int16_t)HUD_MARGIN;
    out->right = (int16_t)(HUD_MARGIN + HUD_WIDTH);
    out->nameTop = (int16_t)(_team1NameSprite.y.s.i - _cameraY.s.i - _team1NameSprite.z.s.i +
                            Hud_PictureShiftY(&_team1NameSprite));
    out->nameHeight = g ? (int16_t)g->nlines : 8;
    return 1;
}

void ModApi_HudBox(int32_t *left, int32_t *right)
{
    if (left)
        *left = (int32_t)HUD_MARGIN;
    if (right)
        *right = (int32_t)(HUD_MARGIN + HUD_WIDTH);
}

int32_t ModApi_Players(ModPlayer *out, int32_t max)
{
    int32_t n = 0;
    if (!_team1SpritesTable || !_team2SpritesTable)
        return 0;
    for (int t = 0; t < 2; t++) {
        Sprite **tab = t == 0 ? _team1SpritesTable : _team2SpritesTable;
        const TeamGame *team = t == 0 ? _topTeamPtr : _bottomTeamPtr;
        for (int i = 0; i < 11 && n < max; i++) {
            const Sprite *s = tab[i];
            if (!s)
                continue;
            ModPlayer *p = &out[n++];
            p->x = s->x.s.i;
            p->y = s->y.s.i;
            p->z = s->z.s.i;
            p->direction = (int16_t)(s->direction & 7);
            p->team = (uint8_t)t;
            p->index = (uint8_t)i;
            p->onPitch = s->visible && !s->sentAway;
            p->face = team ? (uint8_t)(team->players[i].blond ? 3 : team->players[i].face & 3) : 0;
            p->name = team ? (const char *)team->players[i].fullName : "";
            p->club = team ? (const char *)team->teamName : "";
        }
    }
    return n;
}

int32_t ModApi_ReplayPlayerFeet(uint16_t image, int16_t left, int16_t top, int16_t *x, int16_t *y)
{
    /* the outfield sets: each team's three faces of 101 frames (227..832), and face 3's */
    const int face3 = image >= FACE3_SPRITE_FIRST && image < FACE3_SPRITE_FIRST + 2 * 101;
    if (!(image >= 227 && image < 227 + 6 * 101) && !face3)
        return 0;
    const SpriteGraphics *g = _spriteGraphicsPtr ? ((SpriteGraphics **)_spriteGraphicsPtr)[image] : NULL;
    if (!g)
        return 0;
    *x = (int16_t)(left + g->centerX);
    *y = (int16_t)(top + g->centerY);
    return 1;
}

/* ---- the screen ---- */

void ModApi_RedrawPitchCell(int32_t cell)
{
#ifdef SWOS_SDL_BUILD
    extern void AnimatedPatterns_RedrawCell(int32_t cell);
    AnimatedPatterns_RedrawCell(cell);
#else
    (void)cell;                         /* (the Amiga: no pitch-map mods) */
#endif
}

void ModApi_Camera(int16_t *x, int16_t *y)
{
    *x = (int16_t)Render_CameraX();
    *y = (int16_t)Render_CameraY();
}

#ifdef SWOS_SDL_BUILD
static struct { uint8_t *pixels; int32_t stride, w, h; } s_lent;
void ModApi_LendFrame(uint8_t *pixels, int32_t stride, int32_t w, int32_t h)
{
    s_lent.pixels = pixels;
    s_lent.stride = stride;
    s_lent.w = w;
    s_lent.h = h;
}
int32_t ModApi_PitchTilted(void)
{
    extern int32_t View3D_Active(void);
    return View3D_Active();
}
#endif

void ModApi_ScreenSize(int32_t *w, int32_t *h)
{
#ifdef SWOS_SDL_BUILD
    if (s_lent.pixels) {
        *w = s_lent.w;
        *h = s_lent.h;
        return;
    }
#endif
    *w = _screen_width;
    *h = _screen_height;
}

uint8_t *ModApi_Frame(int32_t *stride)
{
#ifdef SWOS_SDL_BUILD
    if (s_lent.pixels) {
        *stride = s_lent.stride;
        return s_lent.pixels;
    }
#endif
    *stride = FRONTBUFFER_ROW_STRIDE_BYTES;
    return (uint8_t *)(uintptr_t)_frontbufferBasePtr;
}

int32_t ModApi_SquadGoalsView(void)
{
    extern uint16_t _isSquadViewMode;
    return _isSquadViewMode != 0;
}

int32_t ModApi_NationalityCode(uint8_t nationality, char *out)
{
    extern uint8_t _shortCountryNames[];
    enum { kCodes = NATIONALITY_CODES };   /* (swos_data_bulk_imports.c: _shortCountryNames) */
    if (!out || nationality >= kCodes)
        return -1;
    for (int32_t i = 0; i < 3; i++)
        out[i] = (char)_shortCountryNames[nationality * 3 + i];
    out[3] = 0;
    return 0;
}

/* ---- colours ---- */

#ifdef SWOS_SDL_BUILD
void ModApi_PaletteColour(uint8_t index, uint8_t *r, uint8_t *g, uint8_t *b)
{
    Platform_PaletteColour(index, r, g, b);
}

uint8_t ModApi_NearestColour(uint8_t r, uint8_t g, uint8_t b) { return Platform_NearestColour(r, g, b); }
#endif  /* (the Amiga's: with the first mod that draws there, from its copper list) */

/* ---- the mod's own files ---- */

const char *ModApi_ModDir(const char *slug)
{
    for (int32_t i = 0; i < Mods_Count(); i++)
        if (strcmp(Mods_Id(i), slug) == 0)
            return Mods_Dir(i);
    return NULL;
}

/* A mod's downloaded data, built-in mods' too: <player folder>/moddata/<slug> (the owner,
 * 2026-11-16: "Any data downloaded from DLC should go into the user's SWOS data folder"). Not
 * mods/<slug>: a folder there IS a downloaded mod of that name, and would hide a canonical one. */
const char *ModApi_DataDir(const char *slug)
{
    static char path[1100];
#ifdef SWOS_SDL_BUILD
    const char *user = swos_user_dir();
#else
    const char *user = "";              /* (the Amiga: the drawer -- PROGDIR:'s moddata/) */
#endif
    if (!slug || !slug[0])
        return NULL;
    if (user && user[0])
        snprintf(path, sizeof path, "%s/moddata/%s", user, slug);
    else
        snprintf(path, sizeof path, "moddata/%s", slug);
    return path;
}

/* ---- settings: SWOS.ini [mod.<slug>] (Settings_Save keeps sections it does not know) ---- */

#ifdef SWOS_SDL_BUILD
enum { kMaxSettings = 128 };
#else
enum { kMaxSettings = 32 };     /* (the Amiga: save/MODS.INI's) */
#endif
typedef struct {
    char slug[MODS_ID_MAX], key[32], value[96];
} Setting;
static Setting s_settings[kMaxSettings];
static int32_t s_settingCount, s_settingsRead;

static void trim(char *t)
{
    size_t n = strlen(t);
    while (n && (t[n - 1] == ' ' || t[n - 1] == '\t' || t[n - 1] == '\r' || t[n - 1] == '\n'))
        t[--n] = '\0';
    size_t i = 0;
    while (t[i] == ' ' || t[i] == '\t')
        i++;
    if (i)
        memmove(t, t + i, n - i + 1);
}

/* One line of an INI ([mod.<slug>] sections, key = value), into s_settings. */
static void settings_line(char *line, char *section, uint32_t sectionCap)
{
    trim(line);
    if (line[0] == '[') {
        char *e = strchr(line, ']');
        if (e) {
            *e = '\0';
            snprintf(section, sectionCap, "%s", line + 1);
        }
        return;
    }
    char *eq = strchr(line, '=');
    if (!eq || line[0] == ';' || line[0] == '#' || strncmp(section, "mod.", 4) != 0 ||
        s_settingCount >= kMaxSettings)
        return;
    *eq = '\0';
    Setting *st = &s_settings[s_settingCount++];
    snprintf(st->slug, sizeof st->slug, "%s", section + 4);
    snprintf(st->key, sizeof st->key, "%s", line);
    snprintf(st->value, sizeof st->value, "%s", eq + 1);
    trim(st->key);
    trim(st->value);
}

#ifndef SWOS_SDL_BUILD
/* The Amiga has no SWOS.ini: the mods' settings are a file of their own in the save folder, the
 * same [mod.<slug>] sections (OpenSWOS Setup may write it into a drawer). */
#define AMIGA_MOD_SETTINGS "save/MODS.INI"
#endif

static void read_settings(void)
{
    char line[256], section[64] = "";
    s_settingsRead = 1;
#ifdef SWOS_SDL_BUILD
    FILE *f = fopen(swos_ini_path(), "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f) && s_settingCount < kMaxSettings)
        settings_line(line, section, sizeof section);
    fclose(f);
#else
    uint8_t *buf = NULL;
    uint32_t size = 0;
    if (swos_io_load_alloc((const uint8_t *)AMIGA_MOD_SETTINGS, &buf, &size) != 0 || !buf)
        return;
    for (uint32_t i = 0; i < size;) {
        uint32_t n = 0;
        while (i < size && buf[i] != '\n' && n < sizeof line - 1)
            line[n++] = (char)buf[i++];
        while (i < size && buf[i] != '\n')     /* (a line past 255: the rest of it dropped) */
            i++;
        i++;
        line[n] = '\0';
        settings_line(line, section, sizeof section);
    }
    free(buf);
#endif
}

#ifndef SWOS_SDL_BUILD
/* At the mods' start (ModHooks_Init), not at a mod's first question: a file read from inside a
 * match frame would turn the OS back on in the middle of it. */
void ModApi_ReadSettings(void)
{
    if (!s_settingsRead)
        read_settings();
}

/* save/MODS.INI written again from what is known, one section a mod. */
static int32_t write_settings(void)
{
    static char text[kMaxSettings * 140 + 64];
    uint32_t n = 0;
    for (int32_t i = 0; i < s_settingCount; i++) {
        int32_t first = 1;
        for (int32_t k = 0; k < i; k++)
            if (mod_strcasecmp(s_settings[k].slug, s_settings[i].slug) == 0)
                first = 0;
        if (!first)
            continue;
        n += (uint32_t)snprintf(text + n, sizeof text - n, "%s[mod.%s]\n", n ? "\n" : "", s_settings[i].slug);
        for (int32_t k = i; k < s_settingCount && n < sizeof text; k++)
            if (mod_strcasecmp(s_settings[k].slug, s_settings[i].slug) == 0)
                n += (uint32_t)snprintf(text + n, sizeof text - n, "%s = %s\n", s_settings[k].key, s_settings[k].value);
    }
    if (n >= sizeof text)
        return -1;
    return swos_io_save((const uint8_t *)AMIGA_MOD_SETTINGS, (const uint8_t *)text, n) == 0 ? 0 : -1;
}
#endif

static Setting *find_setting(const char *slug, const char *key)
{
    if (!s_settingsRead)
        read_settings();
    for (int32_t i = 0; i < s_settingCount; i++)
        if (mod_strcasecmp(s_settings[i].slug, slug) == 0 && mod_strcasecmp(s_settings[i].key, key) == 0)
            return &s_settings[i];
    return NULL;
}

const char *ModApi_Setting(const char *slug, const char *key, const char *fallback)
{
    const Setting *st = find_setting(slug, key);
    return st ? st->value : fallback;
}

int32_t ModApi_SettingInt(const char *slug, const char *key, int32_t fallback)
{
    const Setting *st = find_setting(slug, key);
    if (!st || !st->value[0])
        return fallback;
    if (mod_strcasecmp(st->value, "true") == 0 || mod_strcasecmp(st->value, "on") == 0)
        return 1;
    if (mod_strcasecmp(st->value, "false") == 0 || mod_strcasecmp(st->value, "off") == 0)
        return 0;
    return (int32_t)strtol(st->value, NULL, 10);
}

int32_t ModApi_SetTweak(const char *slug, const char *key, int32_t on)
{
    const uint32_t bit = Tweaks_Bit(key);
    return bit ? Tweaks_SetByMod(bit, on, slug) : 1;
}

/* SWOS.ini rewritten with the key's line in the mod's section (added when it has none). */
int32_t ModApi_SetSetting(const char *slug, const char *key, const char *value)
{
    Setting *st = find_setting(slug, key);
    if (!st) {
        if (s_settingCount == kMaxSettings)
            return -1;
        st = &s_settings[s_settingCount++];
        snprintf(st->slug, sizeof st->slug, "%s", slug);
        snprintf(st->key, sizeof st->key, "%s", key);
    }
    snprintf(st->value, sizeof st->value, "%s", value);
#ifndef SWOS_SDL_BUILD
    return write_settings();    /* (save/MODS.INI: the Amiga has no SWOS.ini) */
#else
    extern char **Settings_ReadLines(const char *path, int *count);
    extern void   Settings_FreeLines(char **lines, int count);
    const char *path = swos_ini_path();
    int n = 0;
    char **lines = Settings_ReadLines(path, &n);   /* (the whole file: swos_settings.c says why) */
    int32_t sectionAt = -1, keyAt = -1, sectionEnd = -1;
    char section[64] = "", want[80];
    snprintf(want, sizeof want, "mod.%s", slug);
    for (int32_t i = 0; i < n; i++) {
        char t[256];
        snprintf(t, sizeof t, "%s", lines[i]);
        trim(t);
        if (t[0] == '[') {
            char *e = strchr(t, ']');
            if (e) *e = '\0';
            if (sectionAt >= 0 && sectionEnd < 0)
                sectionEnd = i;
            snprintf(section, sizeof section, "%s", t + 1);
            if (mod_strcasecmp(section, want) == 0)
                sectionAt = i;
            continue;
        }
        char *eq = strchr(t, '=');
        if (eq && sectionAt >= 0 && sectionEnd < 0) {
            *eq = '\0';
            trim(t);
            if (mod_strcasecmp(t, key) == 0)
                keyAt = i;
        }
    }
    FILE *out = fopen(path, "w");
    if (!out) {
        if (lines)
            Settings_FreeLines(lines, n);
        return -1;
    }
    for (int32_t i = 0; i < n; i++) {
        if (i == keyAt) {
            fprintf(out, "%s = %s\n", key, value);
            continue;
        }
        if (keyAt < 0 && sectionAt >= 0 && i == (sectionEnd >= 0 ? sectionEnd : n))
            fprintf(out, "%s = %s\n", key, value);
        fputs(lines[i], out);
        if (lines[i][0] && lines[i][strlen(lines[i]) - 1] != '\n')
            fputc('\n', out);
    }
    if (keyAt < 0 && sectionAt >= 0 && sectionEnd < 0)
        fprintf(out, "%s = %s\n", key, value);
    if (sectionAt < 0)
        fprintf(out, "\n[%s]\n%s = %s\n", want, key, value);
    fclose(out);
    if (lines)
        Settings_FreeLines(lines, n);
    swos_save_commit();
    return 0;
#endif
}

/* ---- the mod's save data: <save folder>/mods/<slug>/<name>; on the Amiga save/<slug>_<name>
 *      (resload makes no folders, and FFS names are 30 characters: keep a mod's names short) ---- */

#ifndef SWOS_SDL_BUILD
static int32_t amiga_save_name(const char *slug, const char *name, char *out, uint32_t cap)
{
    if (!slug || !name || !name[0] || strchr(name, '/') || strchr(name, ':') || strstr(name, ".."))
        return -1;
    const int n = snprintf(out, cap, "save/%s_%s", slug, name);     /* (a bare name is the drawer's) */
    return n > 0 && (uint32_t)n < cap && n - 5 <= 30 ? 0 : -1;
}

int32_t ModApi_SaveFile(const char *slug, const char *name, const void *data, uint32_t size)
{
    char path[64];
    if (amiga_save_name(slug, name, path, sizeof path) != 0)
        return -1;
    return swos_io_save((const uint8_t *)path, (const uint8_t *)data, size) == 0 ? 0 : -1;
}

void *ModApi_LoadFile(const char *slug, const char *name, uint32_t *size)
{
    char path[64];
    uint8_t *buf = NULL;
    *size = 0;
    if (amiga_save_name(slug, name, path, sizeof path) != 0 || swos_io_load_alloc((const uint8_t *)path, &buf, size) != 0)
        return NULL;
    return buf;         /* (NUL-terminated, as on SDL; free() it) */
}
#else
extern int32_t Resload_SaveFileAt(const char *path, const uint8_t *src, uint32_t n);

static void make_dir(const char *path)
{
#if defined(_WIN32) && !defined(__CYGWIN__)
    _mkdir(path);
#else
    mkdir(path, 0755);
#endif
}

static int32_t save_path(const char *slug, const char *name, char *out, size_t cap)
{
    if (!slug || !name || !name[0] || strchr(name, '/') || strchr(name, '\\') || strstr(name, ".."))
        return -1;
    snprintf(out, cap, "%s/mods", swos_save_dir());
    make_dir(out);
    snprintf(out, cap, "%s/mods/%s", swos_save_dir(), slug);
    make_dir(out);
    snprintf(out, cap, "%s/mods/%s/%s", swos_save_dir(), slug, name);
    return 0;
}

int32_t ModApi_SaveFile(const char *slug, const char *name, const void *data, uint32_t size)
{
    char path[1024];
    if (save_path(slug, name, path, sizeof path) != 0)
        return -1;
    return Resload_SaveFileAt(path, (const uint8_t *)data, size);
}

int32_t ModApi_ViewHighlights(const char *slug, const char *name, int32_t scene)
{
    extern int16_t LoadHilFile(uint8_t *filename);
    extern void    ShowHighlights(void);
    extern int32_t _gHilOnlyScene;
    extern int swos_io_save(const uint8_t *name, const uint8_t *buf, uint32_t size);
    char bare[16];
    uint32_t size = 0;
    /* the highlights loaders take a bare name in the save folder (a .HIL with a folder in its
     * name is looked for beside the game): the file copied there as <SLUG>.HIL */
    uint8_t *data = (uint8_t *)ModApi_LoadFile(slug, name, &size);
    if (!data)
        return -1;
    {   /* a highlights file, or nothing: the PC's / SWOS 2020's (8, 0, 0, 0), SWOS's own (its
         * signature) or ours (JSON) -- anything else would be read as SWOS's own, and one bigger
         * than the screen stops the game (LoadFileEx's 0xE000) */
        extern int DosReplay_IsDosHil(const uint8_t *buf, uint32_t size);
        extern uint32_t _kHilFileSig;
        const int isHil = DosReplay_IsDosHil(data, size) || (size >= 4 && BE_READ_U32(data) == _kHilFileSig) ||
                          (size && data[0] == '{');
        if (!isHil) {
            free(data);
            fprintf(stderr, "[mods] %s/%s: not a highlights file\n", slug, name);
            return -1;
        }
    }
    snprintf(bare, sizeof bare, "%.8s.HIL", slug);
    for (char *c = bare; *c; c++)
        if (*c >= 'a' && *c <= 'z')
            *c = (char)(*c - 32);
    const int ok = swos_io_save((const uint8_t *)bare, data, size) == 0;
    free(data);
    if (!ok || LoadHilFile((uint8_t *)bare) != 0)
        return -1;
    _gHilOnlyScene = scene > 0 ? scene - 1 : -1;
    ShowHighlights();
    _gHilOnlyScene = -1;
    return 0;
}

void *ModApi_LoadFile(const char *slug, const char *name, uint32_t *size)
{
    char path[1024];
    *size = 0;
    if (save_path(slug, name, path, sizeof path) != 0)
        return NULL;
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    const long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = n >= 0 ? (uint8_t *)malloc((size_t)n + 1) : NULL;
    if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[n] = 0;                             /* (a text file reads as a string) */
    *size = (uint32_t)n;
    return buf;
}
#endif

/* ---- services (include/mod_api.h; docs/MODS.md §33) ---- */

enum { kServices = 16 };
static struct { char name[32], slug[24]; ModServiceFn fn; } s_services[kServices];
static int32_t s_numServices;

int32_t ModApi_RegisterService(const char *slug, const char *name, ModServiceFn fn)
{
    if (!name || !fn)
        return -1;
    for (int32_t i = 0; i < s_numServices; i++)
        if (strcmp(s_services[i].name, name) == 0) {
            fprintf(stderr, "[mods] %s: the service %s is %s's already\n", slug ? slug : "?", name,
                    s_services[i].slug);
            return 1;
        }
    if (s_numServices == kServices)
        return -1;
    snprintf(s_services[s_numServices].name, sizeof s_services[0].name, "%s", name);
    snprintf(s_services[s_numServices].slug, sizeof s_services[0].slug, "%s", slug ? slug : "");
    s_services[s_numServices].fn = fn;
    s_numServices++;
    fprintf(stderr, "[mods] %s offers the service %s\n", slug ? slug : "?", name);
    return 0;
}

int32_t ModApi_CallService(const char *name, const char *method, const char *args, char *out, uint32_t cap)
{
    if (out && cap)
        out[0] = 0;
    for (int32_t i = 0; i < s_numServices; i++)
        if (strcmp(s_services[i].name, name) == 0)
            return s_services[i].fn(method, args ? args : "{}", out, cap);
    return -1;
}

char *ModApi_JsonEscape(const char *in, char *out, uint32_t cap)
{
    uint32_t n = 0;
    if (!cap)
        return out;
    for (; in && *in && n + 2 < cap; in++) {
        const unsigned char c = (unsigned char)*in;
        if (c < 32)
            continue;
        if (c == '"' || c == '\\')
            out[n++] = '\\';
        out[n++] = (char)c;
    }
    out[n] = 0;
    return out;
}

#ifdef SWOS_SDL_BUILD
#include "gpu_present.h"
#include "gpu_slang.h"
static int32_t s_modShader;             /* a mod chose the preset (Mods_Reload puts the run's back) */
int32_t ModApi_SetShaderPreset(const char *path)
{
#ifdef SWOS_SHADERCC
    s_modShader = 1;
    GpuPresent_SetShaderPreset(path);
    return 1;
#else
    (void)path;
    return 0;
#endif
}

void ModApi_SetShaderParameter(const char *name, float value)
{
    if (name)
        GpuSlang_SetParameter(name, value);
}
#endif

/* ---- hotkeys (ModApi_AddHotkey; platform_sdl.c asks ModApi_Hotkey on every key pressed) ---- */
#ifdef SWOS_SDL_BUILD
#include <SDL.h>

enum { kMaxHotkeys = 16 };
static struct { SDL_Keycode key; char slug[32], what[48]; void (*fn)(void); } s_hotkeys[kMaxHotkeys];
static int32_t s_hotkeyCount;

/* The keys the game (or OpenSWOS) uses itself: only the function keys it leaves free, and the
 * few others nothing plays with, can be a mod's. */
static int hotkey_allowed(SDL_Keycode k)
{
    switch (k) {
    case SDLK_F1: case SDLK_F4: case SDLK_F5: case SDLK_F6: case SDLK_F7: case SDLK_F8: case SDLK_F10:
    case SDLK_INSERT: case SDLK_HOME: case SDLK_END: case SDLK_PAGEUP: case SDLK_PAGEDOWN:
    case SDLK_SCROLLLOCK: case SDLK_PAUSE:
        return 1;
    default:
        return 0;
    }
}

int32_t ModApi_AddHotkey(const char *slug, const char *key, const char *what, void (*fn)(void))
{
    const char *name = ModApi_Setting(slug, "hotkey", key);   /* (the player's choice first) */
    if (!slug || !fn || !name || !name[0] || mod_strcasecmp(name, "off") == 0)
        return 0;
    const SDL_Keycode k = SDL_GetKeyFromName(name);
    if (k == SDLK_UNKNOWN || !hotkey_allowed(k)) {
        fprintf(stderr, "[mods] %s: hotkey %s refused (not a key a mod can have)\n", slug, name);
        return 0;
    }
    for (int32_t i = 0; i < s_hotkeyCount; i++)
        if (s_hotkeys[i].key == k) {
            fprintf(stderr, "[mods] %s: hotkey %s refused (it is %s's)\n", slug, name, s_hotkeys[i].slug);
            return 0;
        }
    if (s_hotkeyCount == kMaxHotkeys)
        return 0;
    s_hotkeys[s_hotkeyCount].key = k;
    snprintf(s_hotkeys[s_hotkeyCount].slug, sizeof s_hotkeys[0].slug, "%s", slug);
    snprintf(s_hotkeys[s_hotkeyCount].what, sizeof s_hotkeys[0].what, "%s", what ? what : "");
    s_hotkeys[s_hotkeyCount].fn = fn;
    s_hotkeyCount++;
    fprintf(stderr, "[mods] %s: %s %s\n", slug, SDL_GetKeyName(k), what ? what : "");
    return 1;
}

/* A key pressed (not a repeat): 1 when it was a mod's, and its handler has run. */
int32_t ModApi_Hotkey(int32_t key, int32_t mods)
{
    if (mods & (KMOD_CTRL | KMOD_ALT | KMOD_SHIFT | KMOD_GUI))
        return 0;
    for (int32_t i = 0; i < s_hotkeyCount; i++)
        if (s_hotkeys[i].key == (SDL_Keycode)key) {
            s_hotkeys[i].fn();
            return 1;
        }
    return 0;
}
#endif

#ifdef SWOS_SDL_BUILD
#include "menu_dialog.h"
int32_t ModApi_ShowDialog(const char *title, const char *text, const char *const *buttons, int32_t count,
                          int32_t defaultButton)
{
    return MenuDialog_Show(title, text, buttons, count, defaultButton);
}
#endif

/* ---- a cutscene over the whole screen (the PC cutscenes mod; include/mod_api.h) ---- */
#ifdef SWOS_SDL_BUILD
#include "career_autopilot.h"
#include "fade.h"
extern void AudioSDL_CutsceneSolo(int on);
extern void AudioSDL_CutscenePlay(const uint8_t *data, uint32_t len, int rate);
extern int  AudioSDL_CutscenePlaying(void);
extern int  AudioSDL_Available(void);

static uint32_t s_cutPresses;

const char *ModApi_CutsceneBlocked(int32_t test)
{
    extern int32_t NetplayMatch_IsLive(void);
#ifdef SWOS_NETPLAY
    extern int32_t NetplayLobby_IsOpen(void);   /* (netplay_lobby.c: only in a netplay build) */
#endif
    extern volatile uint8_t _skipLoaderIntro;
    extern uint16_t _quitToDos;
    const char *video = SDL_GetCurrentVideoDriver();
    if (test < 2 && CareerAutopilot_Active())
        return "the career autopilot";
    if (test < 2 && Mods_IsRig())
        return "a rig runs";
    if (NetplayMatch_IsLive())
        return "online";
#ifdef SWOS_NETPLAY
    if (NetplayLobby_IsOpen())
        return "online";
#endif
    if (ModApi_InMatch())
        return "a match";
    if (_quitToDos)
        return "quitting";
    if (!AudioSDL_Available())
        return "no sound";                  /* (the PC game's: not with g_soundOff) */
    if (!test && _skipLoaderIntro)
        return "the intro is skipped";      /* (the PC game's: not with skipIntro) */
    if (!test && (!video || !strcmp(video, "dummy") || !strcmp(video, "offscreen")))
        return "no window";
    return NULL;
}

void ModApi_CutsceneBegin(void)
{
    FadeOutToBlack();
    AudioSDL_CutsceneSolo(1);
    s_cutPresses = Platform_PressCount();
}

int32_t ModApi_CutsceneFrame(const uint8_t *pixels, int32_t w, int32_t h, const uint8_t *rgb, int32_t level)
{
    extern uint16_t _quitToDos;
    Platform_CutsceneShow(pixels, w, h, rgb, level);
    if (Platform_VBlank() || _quitToDos)
        return 1;
    return Platform_PressCount() != s_cutPresses;
}

int32_t ModApi_CutsceneFrameHD(const uint8_t *rgba, int32_t w, int32_t h, int32_t origW, int32_t origH,
                               int32_t level, int32_t changed)
{
    extern uint16_t _quitToDos;
    Platform_CutsceneShowHD(rgba, w, h, origW, origH, level, changed);
    if (Platform_VBlank() || _quitToDos)
        return 1;
    return Platform_PressCount() != s_cutPresses;
}

void ModApi_CutsceneSound(const uint8_t *pcm, uint32_t len, int32_t rate)
{
    AudioSDL_CutscenePlay(pcm, len, rate);
}

int32_t ModApi_CutsceneSoundPlaying(void) { return AudioSDL_CutscenePlaying(); }

void ModApi_CutsceneEnd(void)
{
    extern uint16_t _menuFade, _fireResetFlag;
    extern volatile uint16_t _keyCount, _currentKey;
    extern int32_t MenuMouse_TakeClick(void);
    Platform_CutsceneShow(NULL, 0, 0, NULL, 0);
    AudioSDL_CutsceneSolo(0);
    /* (the press that skipped, still down or queued, must not choose the menu's entry: as the
     * intro's skip, loader_intro.c) */
    _fireResetFlag = 1;
    _keyCount = 0;
    _currentKey = 0;
    (void)MenuMouse_TakeClick();
    _menuFade = 1;                          /* (the PC game's menuFade: the menu fades in) */
}

const char *ModApi_Language(void)
{
    extern PlatformInitOptions *g_arcadeOpts;
    return g_arcadeOpts && g_arcadeOpts->language[0] ? g_arcadeOpts->language : "en";
}
#endif

/* Mods_Reload: what the mods' inits registered, cleared -- each mod on registers again. */
void ModApi_ResetForReload(void)
{
    s_numServices = 0;
#ifdef SWOS_SDL_BUILD
    s_hotkeyCount = 0;
#ifdef SWOS_SHADERCC
    if (s_modShader) {                  /* (the run's own: SWOS_SHADER, else none) */
        GpuPresent_SetShaderPreset(getenv("SWOS_SHADER"));
        s_modShader = 0;
    }
#endif
#endif
}
