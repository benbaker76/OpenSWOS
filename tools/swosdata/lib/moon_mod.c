/*
 * moon_mod.c -- the moon mod from the Moon demo's disk and the player's 96/97 data (SD_STEP_MOON).
 *
 * Sensible World of Moon Soccer was a demo of SWOS on Amiga Action's cover disk, issue 65
 * (Christmas 1994): England, Italy and Scotland made planets -- MOON, MERCURY, VENUS -- their clubs'
 * names scrambled, Europe the MILKY WAY, the world the UNIVERSE. Its disk (volume SWOS1, Amiga OFS)
 * has the planets' three team files, its crater pitch and its menu music. This makes the game's
 * `moon` mod from it (docs/MOON.md; the game's side is src/mod_moon.c), a team database mod
 * (docs/MODS.md 10.4) with the demo's own files beside it:
 *
 *   mod.json                              the manifest
 *   data_json/teams/ENGLAND.json ...      the demo's three files, its nationality numbers as 96/97's
 *                                         (the demo's list read from its program), its own club
 *                                         named MOON UNITED as the demo names it
 *   data_json/teams/<every other>.json    the player's 96/97 files (the assets folder's data/), every
 *                                         name scrambled as the demo scrambled them; a planet's
 *                                         club in a cup list the demo's of its place
 *   data_json/translations/<lang>.json    the planets', leagues' and cups' names, the rest scrambled
 *   data_json/teamdb.json                 the season, the nationality codes (scrambled)
 *   moon/SWCPITCH.MAP, moon/MENMUSIC.MOD  the crater pitch and the menu music, as on the disk
 *
 * scripts/make_moon_mod.py is the reference: the same input makes the same data (its JSON laid
 * out as Python's, so compared by value -- scripts/check_moon_mod.py).
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adf.h"
#include "sg_dir.h"
#include "sg_json.h"
#include "sg_util.h"
#include "team_json.h"
#include "swosdata.h"

#define TEAM_REC   684      /* a team: 76 bytes, then 16 players of 38 */
#define PLAYER_REC 38
#define POOL_REC   58       /* a pool player: his team's 20 bytes, then his own 38 */

/* The moon mod's uuid, for ever: its teams' ids are derived from it. d1c05e93-b99a-4750-b95a-266b0920103a */
static const uint8_t kModNs[16] = {
    0xd1, 0xc0, 0x5e, 0x93, 0xb9, 0x9a, 0x47, 0x50, 0xb9, 0x5a, 0x26, 0x6b, 0x09, 0x20, 0x10, 0x3a
};
static const char kModUuid[] = "d1c05e93-b99a-4750-b95a-266b0920103a";

/* 96/97's nationality codes, as the game lists them (src/swos_data_bulk_imports.c
 * _shortCountryNames: keep in step). */
static const char kGameCodes[] =
    "ALBAUTBELBULCROCYPTCHDENENGESTFARFINFRAGERGREHUNISLISRITALATLITLUXMLTHOLNIRNORPOLPORROMRUSSMR"
    "SCOSLOSWETURUKRWALYUGBLSSVKESPARMBOSAZBGEOSUIIRLMACTRKLIEMOLCRCSALGUAHONBHMMEXPANUSABAHNICBER"
    "JAMTRICANBARELSSVCARGBOLBRACHLCOLECUPARSURURUVNZGUYPERALGSAFBOTBFSBURLESZAIZAMGHASENCIVTUNMLI"
    "MDGCMRCHDUGALIBMOZKENSUDSWAANGTOGZIMEGYTANNIGETHGABSIEBENCONGUISRLMARGAMMLWJAPTAIINDBANBRUIRA"
    "JORSRISYRKORIRNVIEMLYSAUYEMKUWLAONKROMAPAKPHICHISGPMAUMYAPAPTADUZBQATUAEAUSNZLFIJSOLCUSGDRURS"
    "FRGMNEKOSANDGIBKAZKGZBLZHAICUWARUDOMCUBPURGRNGLPMTQGUFATGSKNLCAMSRCAYCPVGNBEQGMTNNERRWACOMCTA"
    "SSDERISOMNAMLBYDJISTPREUMYTLBNPLEBHRHKGTHAIDNCAMAFGNEPMAOMGLMDVTLSGUMNCLTAHVANSAMTGABHUSEYAIA"
    "VGBDMATCAVIRASACOK";

static const struct { const char *team, *json; uint8_t country; } kPlanets[] = {
    { "data/TEAM.008", "ENGLAND.json", 8 },     /* MOON */
    { "data/TEAM.020", "ITALY.json", 20 },      /* MERCURY */
    { "data/TEAM.033", "SCOTLAND.json", 33 },   /* VENUS */
};
#define PLANETS 3

/* The demo's names (its program's strings), by the game's string symbols (translations). */
/* (The demo's planets have no adjective -- " MOON\0\0" in its program -- so a club competition's
 * title reads MOON PREMIER, not MOON MOON PREMIER: prependCountryNameIfClub, diy_competition.c.) */
static const char *const kCountries[][3] = {    /* symbol, name, adjective */
    { "_aEngland", "MOON", "" }, { "_aEngland_0", "MOON", "" },
    { "_aItaly", "MERCURY", "" }, { "_aScotland", "VENUS", "" },
    { "_aEurope", "MILKY WAY", "EUROPEAN" },
};
static const char *const kStrings[][2] = {
    { "_aPremierLeague", "MOON PREMIER" }, { "_aPremier", "MOON PREMIER" },
    { "_aDivisionOne", "MOON LEAGUE" }, { "_aDivisionTwo", "PLUTO LEAGUE" },
    { "_aDivisionThree", "SATURN LEAGUE" },
    { "_aCup_4", "SUN CUP" }, { "_aCup_5", "SUN CUP" }, { "_aLeagueCup", "JUPITER CUP" },
    { "_aLeagueCup_0", "JUPITER CUP" },
    { "_aSerieA", "MERCURY A" }, { "_aSerieB", "MERCURY B" }, { "_aCoppaItalia", "MERCURY CUP" },
    { "_aCoppa", "MERCURY CUP" },
    { "_aCup_6", "VENUS CUP" }, { "_aCup_7", "VENUS CUP" },
    { "_aEuropeanChampi_1", "MILKY WAY CUP" }, { "_aEuropeanCup", "GALAXY CUP" },
    { "_aLeagueCup_1", "NEPTUNE CUP" }, { "_aLeagueCup_2", "NEPTUNE CUP" },
    { "_aEuropeanCupWin", "SATURN CUP" }, { "_aEuroCwCup", "SATURN CUP" },
    { "_aEufaCup", "MARS CUP" }, { "_aEufaCup_0", "MARS CUP" },
    { "_aDiv1Playoffs", "MOON PLAYOFFS" },
    { "_aWorldCup", "UNIVERSE CHAMPIONSHIP" },
    { "_aWorld", "UNIVERSE" }, { "_aWorld_0", "UNIVERSE" }, { "_aWorld_1", "\xc3\xbfUNIVERSE" },
};
static const char *const kMarket[][2] = {      /* (English only: the other languages keep theirs) */
    { "_aPlayersOnDomes", "PLAYERS ON MOON MARKET" }, { "_aPlayersOnForei", "PLAYERS ON UNIVERSE MARKET" },
    { "_aViewDomesticPl", "VIEW MOON TRANSFER MARKET" }, { "_aViewForeignPla", "VIEW UNIVERSE PLAYER MARKET" },
    { "_aBuyOtherDomest", "BUY MOON PLAYER" }, { "_aBuyOtherForeig", "BUY ALIEN PLAYER" },
};
static const char *const kLanguages[] = { "en", "de", "es", "fr", "it", "nl" };

/* ---- small things ---- */

/* The demo's cipher: each letter seven on, past Z from B (A is never shown). */
static char scramble_ch(char c)
{
    if (c < 'A' || c > 'Z')
        return c;
    int n = c - 'A' + 7;
    return (char)('A' + (n < 26 ? n : n - 25));
}

/* A name field of a record (NUL-terminated within `len`): scrambled in place. */
static void scramble_field(uint8_t *p, uint32_t len)
{
    for (uint32_t i = 0; i < len && p[i]; i++)
        p[i] = (uint8_t)scramble_ch((char)p[i]);
}

static int field_is(const uint8_t *p, uint32_t len, const char *s)
{
    uint32_t n = (uint32_t)strlen(s);
    return n < len && memcmp(p, s, n) == 0 && p[n] == 0;
}

static void field_set(uint8_t *p, uint32_t len, const char *s)
{
    memset(p, 0, len);
    memcpy(p, s, strlen(s) < len ? strlen(s) : len - 1);
}

typedef struct {
    char   *data;
    size_t  size, cap;
    int     oom;
} Text;

static void put(Text *t, const char *s, size_t n)
{
    if (t->oom)
        return;
    if (t->size + n + 1 > t->cap) {
        size_t cap = t->cap ? t->cap * 2 : 4096;
        while (cap < t->size + n + 1)
            cap *= 2;
        char *d = (char *)realloc(t->data, cap);
        if (!d) { t->oom = 1; return; }
        t->data = d;
        t->cap = cap;
    }
    memcpy(t->data + t->size, s, n);
    t->size += n;
    t->data[t->size] = 0;
}
static void puts_(Text *t, const char *s) { put(t, s, strlen(s)); }
static void put_str(Text *t, const char *s, size_t n)    /* a JSON string */
{
    puts_(t, "\"");
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i];
        char e[8];
        if (c == '"' || c == '\\') { e[0] = '\\'; e[1] = (char)c; put(t, e, 2); }
        else if (c < 0x20) { snprintf(e, sizeof e, "\\u%04x", c); puts_(t, e); }
        else put(t, (const char *)&s[i], 1);
    }
    puts_(t, "\"");
}

static int32_t write_rel(const char *modDir, const char *rel, const void *data, uint32_t size, char *err)
{
    char path[1400], dir[1400];
    Sg_PathJoin(path, sizeof path, modDir, rel);
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    char *back = strrchr(dir, '\\');
    if (back && (!slash || back > slash))
        slash = back;
    if (slash) {
        *slash = 0;
        Sg_MakeDirs(dir);
    }
    return Sg_WriteFile(path, data, size, err);
}

/* ---- the disk ---- */

int32_t SwosData_IsMoonDemo(const char *adfPath)
{
    char err[256];
    Adf *a = Adf_Open(adfPath, err);
    if (!a)
        return 0;
    const int32_t yes = strcmp(Adf_VolumeName(a), "SWOS1") == 0 &&
                        Adf_FileSize(a, "grafs/SWCPITCH.MAP") > 0 && Adf_FileSize(a, "sound/MENMUSIC.MOD") > 0 &&
                        Adf_FileSize(a, "data/TEAM.008") > 0;
    Adf_Close(a);
    return yes;
}

static int32_t read_disk(Adf *a, const char *rel, SgBuf *out, char *err)
{
    uint32_t n = 0;
    out->data = Adf_ReadFile(a, rel, &n, err);
    out->size = n;
    if (!out->data) {
        snprintf(err, 256, "the Moon demo's disk has no %s", rel);
        return -1;
    }
    return 0;
}

/* The demo's nationality codes, as its program lists them (its own order): `out` its codes. */
static int32_t demo_codes(const SgBuf *program, char *out, uint32_t cap, char *err)
{
    SgBuf prog;
    if (Sg_RncUnpack(program, &prog, err))
        return -1;
    const char *needle = "ALBAUTBEL";
    uint32_t at = 0, found = 0;
    for (; prog.size >= 9 && at + 9 <= prog.size; at++)
        if (memcmp(prog.data + at, needle, 9) == 0) { found = 1; break; }
    uint32_t n = 0;
    if (found)
        for (uint32_t p = at; p + 3 <= prog.size && n + 3 < cap; p += 3) {
            if (!isupper(prog.data[p]) || !isupper(prog.data[p + 1]) || !isupper(prog.data[p + 2]))
                break;
            memcpy(out + n, prog.data + p, 3);
            n += 3;
        }
    out[n] = 0;
    Sg_BufFree(&prog);
    if (!n) {
        snprintf(err, 256, "the Moon demo's program has no nationality codes");
        return -1;
    }
    return 0;
}

static int32_t code_index(const char *codes, const char *code)
{
    for (int32_t i = 0; codes[i * 3]; i++)
        if (memcmp(codes + i * 3, code, 3) == 0)
            return i;
    return -1;
}

/* ---- the files ---- */

typedef struct {
    uint8_t *recs[PLANETS];             /* each planet file's records (unpacked, its count first) */
    uint32_t count[PLANETS];
} Planets;

/* A planet's club at (country, ordinal), or NULL. */
static const uint8_t *planet_club(const Planets *pl, uint8_t country, uint8_t ordinal)
{
    for (int32_t f = 0; f < PLANETS; f++)
        for (uint32_t i = 0; i < pl->count[f]; i++) {
            const uint8_t *r = pl->recs[f] + 2 + i * TEAM_REC;
            if (r[0] == country && r[1] == ordinal)
                return r;
        }
    return NULL;
}

static void scramble_team(uint8_t *r, int32_t national)
{
    if (national && field_is(r + 5, 17, "ENGLAND"))
        field_set(r + 5, 17, "MOON");
    else if (national && field_is(r + 5, 17, "ITALY"))
        field_set(r + 5, 17, "MERCURY");
    else if (national && field_is(r + 5, 17, "SCOTLAND"))
        field_set(r + 5, 17, "VENUS");
    else
        scramble_field(r + 5, 17);
    scramble_field(r + 36, 23);
    for (int32_t p = 0; p < 16; p++)
        scramble_field(r + 76 + p * PLAYER_REC + 3, 23);
}

/* One of the player's 96/97 files, scrambled, as the mod's JSON. */
static int32_t universe_file(const char *assetsDir, const char *name, const Planets *pl,
                             const char *modDir, char *err)
{
    char path[1400], json[80], rel[160];
    SgBuf raw, blob, out;
    const SdTeamFileType type = Sd_TeamFileType(name);
    if (Sd_TeamJsonName(name, json, sizeof json) != 0 || strcmp(json, "CUSTOM.json") == 0)
        return 0;
    for (int32_t f = 0; f < PLANETS; f++)
        if (strcmp(json, kPlanets[f].json) == 0)
            return 0;                   /* (the planets: the demo's) */
    snprintf(rel, sizeof rel, "data/%s", name);
    Sg_PathJoin(path, sizeof path, assetsDir, rel);
    if (Sg_ReadFile(path, &raw, err))
        return -1;
    const int32_t rc0 = Sg_RncUnpack(&raw, &blob, err);
    Sg_BufFree(&raw);
    if (rc0)
        return -1;
    if (type == SD_TEAMFILE_TEAM && blob.size >= 2) {
        const uint32_t n = (blob.size - 2) / TEAM_REC;
        const int32_t national = n && blob.data[2] >= 80;
        for (uint32_t i = 0; i < n; i++)
            scramble_team(blob.data + 2 + i * TEAM_REC, national);
    } else if (type == SD_TEAMFILE_TMD) {
        for (uint32_t i = 0; i < blob.size / TEAM_REC; i++) {
            uint8_t *r = blob.data + i * TEAM_REC;
            const uint8_t *club = planet_club(pl, r[0], r[1]);
            if (club)
                memcpy(r, club, TEAM_REC);      /* (a planet's club in a cup list: the demo's) */
            else
                scramble_team(r, 0);
        }
    } else if (type == SD_TEAMFILE_POOL) {
        for (uint32_t i = 0; i < blob.size / POOL_REC; i++) {
            uint8_t *r = blob.data + i * POOL_REC;
            scramble_field(r + 3, 17);
            scramble_field(r + 20 + 3, 23);
        }
    }
    int32_t rc = Sd_TeamFileToJson(name, &blob, &out, err);
    Sg_BufFree(&blob);
    if (rc)
        return -1;
    snprintf(rel, sizeof rel, "data_json/teams/%s", json);
    rc = write_rel(modDir, rel, out.data, out.size, err);
    Sg_BufFree(&out);
    return rc;
}

typedef struct { const char *assetsDir, *modDir; const Planets *pl; char *err; int32_t rc, files; } UniCtx;

static int32_t each_data_file(const char *name, void *user)
{
    UniCtx *c = (UniCtx *)user;
    if (c->rc || Sd_TeamFileType(name) == SD_TEAMFILE_NONE)
        return 0;
    c->rc = universe_file(c->assetsDir, name, c->pl, c->modDir, c->err);
    c->files++;
    return 0;
}

/* The translations: the game's countries scrambled but the planets', the demo's names. */
static int32_t translation(const char *resDir, const char *lang, const char *modDir, char *err)
{
    char path[1400], rel[128];
    SgBuf src;
    SgJsonDoc doc;
    Text t = { 0 };
    snprintf(rel, sizeof rel, "data_json/translations/%s.json", lang);
    Sg_PathJoin(path, sizeof path, resDir, rel);
    if (Sg_ReadFile(path, &src, err))
        return -1;
    memset(&doc, 0, sizeof doc);
    if (Sg_JsonParse(&doc, (const char *)src.data, src.size, NULL, err) != 0) {
        Sg_BufFree(&src);
        return -1;
    }
    puts_(&t, "{\n \"strings\": {");
    int first = 1;
    for (uint32_t i = 0; i < sizeof kStrings / sizeof kStrings[0]; i++) {
        puts_(&t, first ? "\n  " : ",\n  "); first = 0;
        put_str(&t, kStrings[i][0], strlen(kStrings[i][0])); puts_(&t, ": ");
        put_str(&t, kStrings[i][1], strlen(kStrings[i][1]));
    }
    if (strcmp(lang, "en") == 0)
        for (uint32_t i = 0; i < sizeof kMarket / sizeof kMarket[0]; i++) {
            puts_(&t, ",\n  ");
            put_str(&t, kMarket[i][0], strlen(kMarket[i][0])); puts_(&t, ": ");
            put_str(&t, kMarket[i][1], strlen(kMarket[i][1]));
        }
    puts_(&t, "\n },\n \"countries\": {");
    first = 1;
    const SgJsonNode *countries = Sg_JsonGet(&doc, Sg_JsonRoot(&doc), "countries");
    for (const SgJsonNode *m = countries ? Sg_JsonFirst(&doc, countries) : NULL; m; m = Sg_JsonNext(&doc, m)) {
        uint32_t kl, nl, al;
        const char *key = Sg_JsonKey(&doc, m, &kl);
        const char *name = NULL, *adj = NULL;
        char nb[128], ab[128];
        int32_t own = -1;
        for (uint32_t i = 0; i < sizeof kCountries / sizeof kCountries[0]; i++)
            if (strlen(kCountries[i][0]) == kl && memcmp(kCountries[i][0], key, kl) == 0)
                own = (int32_t)i;
        if (own >= 0) {
            name = kCountries[own][1]; nl = (uint32_t)strlen(name);
            adj = kCountries[own][2]; al = (uint32_t)strlen(adj);
        } else {
            if (m->kind != SG_JSON_ARRAY || m->count != 2)
                continue;
            const SgJsonNode *a = Sg_JsonFirst(&doc, m), *b = a ? Sg_JsonNext(&doc, a) : NULL;
            if (!a || !b || a->kind != SG_JSON_STRING || b->kind != SG_JSON_STRING)
                continue;
            const char *s0 = Sg_JsonStr(&doc, a, &nl), *s1 = Sg_JsonStr(&doc, b, &al);
            if (nl <= 1 || nl >= sizeof nb || al >= sizeof ab || strstr(s0, "LOSE") ||
                (kl == 8 && memcmp(key, "_aCustom", 8) == 0) ||
                (kl == 15 && memcmp(key, "_aEditedCustoms", 15) == 0))
                continue;
            for (uint32_t i = 0; i < nl; i++) nb[i] = scramble_ch(s0[i]);
            for (uint32_t i = 0; i < al; i++) ab[i] = scramble_ch(s1[i]);
            name = nb; adj = ab;
        }
        puts_(&t, first ? "\n  " : ",\n  "); first = 0;
        put_str(&t, key, kl); puts_(&t, ": [");
        put_str(&t, name, nl); puts_(&t, ", ");
        put_str(&t, adj, al); puts_(&t, "]");
    }
    puts_(&t, "\n }\n}\n");
    Sg_JsonFree(&doc);
    Sg_BufFree(&src);
    if (t.oom) {
        free(t.data);
        snprintf(err, 256, "out of memory");
        return -1;
    }
    const int32_t rc = write_rel(modDir, rel, t.data, (uint32_t)t.size, err);
    free(t.data);
    return rc;
}

static int32_t teamdb_json(const char *modDir, char *err)
{
    Text t = { 0 };
    char e[64];
    puts_(&t, "{\n \"format\": \"openswos-teamdb\",\n \"version\": 1,\n \"name\": \"MOON\",\n"
              " \"season_year\": 1994,\n \"fixes\": \"1111100\",\n \"nationality_codes\": {");
    for (int32_t i = 0; kGameCodes[i * 3]; i++) {
        char code[4] = { scramble_ch(kGameCodes[i * 3]), scramble_ch(kGameCodes[i * 3 + 1]),
                         scramble_ch(kGameCodes[i * 3 + 2]), 0 };
        snprintf(e, sizeof e, "%s\n  \"%d\": \"%s\"", i ? "," : "", (int)i, code);
        puts_(&t, e);
    }
    puts_(&t, "\n }\n}\n");
    if (t.oom) { free(t.data); snprintf(err, 256, "out of memory"); return -1; }
    const int32_t rc = write_rel(modDir, "data_json/teamdb.json", t.data, (uint32_t)t.size, err);
    free(t.data);
    return rc;
}

static int32_t manifest(const char *modDir, char *err)
{
    Text t = { 0 };
    puts_(&t, "{\n \"uuid\": \""); puts_(&t, kModUuid); puts_(&t,
        "\",\n \"id\": \"moon\",\n \"name\": \"Moon Soccer\",\n \"version\": \"1\",\n"
        " \"author\": \"Sensible Software (the 1994 demo, Amiga Action 65's cover disk); OpenSWOS\",\n"
        " \"about\": \"Sensible World of Moon Soccer: England, Italy and Scotland as the planets MOON, "
        "MERCURY and VENUS, the moon's physics, its crater pitch and its music.\",\n"
        " \"targets\": [\n  \"sdl\"\n ],\n \"changes\": \"data\",\n \"slot\": \"teamdb\",\n"
        " \"online\": false,\n \"default\": false\n}\n");
    if (t.oom) { free(t.data); snprintf(err, 256, "out of memory"); return -1; }
    const int32_t rc = write_rel(modDir, "mod.json", t.data, (uint32_t)t.size, err);
    free(t.data);
    return rc;
}

int32_t SwosData_MakeMoonMod(const char *adfPath, const char *assetsDir, const char *resDir,
                             const char *modDir, void (*log)(void *user, const char *line), void *user,
                             char *err)
{
    Planets pl;
    SgBuf program = { 0 }, f = { 0 };
    char dcodes[1024], line[256];
    int32_t rc = -1;
    memset(&pl, 0, sizeof pl);
    Adf *a = Adf_Open(adfPath, err);
    if (!a)
        return -1;
    if (read_disk(a, "SWOS2", &program, err) || demo_codes(&program, dcodes, sizeof dcodes, err))
        goto out;

    /* The planets: the demo's files, its nationalities as 96/97 numbers them. */
    for (int32_t p = 0; p < PLANETS; p++) {
        SgBuf blob, json;
        char rel[96];
        if (read_disk(a, kPlanets[p].team, &f, err))
            goto out;
        int32_t urc = Sg_RncUnpack(&f, &blob, err);
        Sg_BufFree(&f);
        if (urc)
            goto out;
        const uint32_t n = blob.size >= 2 ? (blob.size - 2) / TEAM_REC : 0;
        for (uint32_t i = 0; i < n; i++) {
            uint8_t *r = blob.data + 2 + i * TEAM_REC;
            for (int32_t k = 0; k < 16; k++) {
                uint8_t *pp = r + 76 + k * PLAYER_REC;
                const int32_t d = pp[0];
                int32_t g = -1;
                if ((uint32_t)d * 3 + 3 <= strlen(dcodes)) {
                    char code[4] = { dcodes[d * 3], dcodes[d * 3 + 1], dcodes[d * 3 + 2], 0 };
                    g = code_index(kGameCodes, code);
                }
                if (g < 0) {
                    snprintf(err, 256, "%s: nationality %d not in 96/97's list", kPlanets[p].json, d);
                    Sg_BufFree(&blob);
                    goto out;
                }
                pp[0] = (uint8_t)g;
            }
            /* The demo's own club: its file has it scrambled, the demo calls it MOON UNITED. */
            if (p == 0 && r[1] == 23 && field_is(r + 5, 17, "GRRH XQCNHG"))
                field_set(r + 5, 17, "MOON UNITED");
        }
        pl.recs[p] = blob.data;
        pl.count[p] = n;
        if (Sd_TeamFileToJsonNs(kPlanets[p].team, &blob, &json, err, kModNs, ""))
            goto out;
        snprintf(rel, sizeof rel, "data_json/teams/%s", kPlanets[p].json);
        urc = write_rel(modDir, rel, json.data, json.size, err);
        Sg_BufFree(&json);
        if (urc)
            goto out;
    }

    /* The rest of the universe: the player's 96/97 files, scrambled. */
    {
        char dataDir[1400];
        UniCtx c = { assetsDir, modDir, &pl, err, 0, 0 };
        char **names = NULL;
        int32_t count = 0;
        Sg_PathJoin(dataDir, sizeof dataDir, assetsDir, "data");
        if (Sg_ListDir(dataDir, &names, &count) != 0) {
            snprintf(err, 256, "no data/ in the assets folder (make the teams first)");
            goto out;
        }
        for (int32_t i = 0; i < count; i++)
            each_data_file(names[i], &c);
        Sg_ListDirFree(names, count);
        if (c.rc)
            goto out;
        if (c.files < 10) {
            snprintf(err, 256, "the assets folder's data/ has no 96/97 team files (make the teams first)");
            goto out;
        }
    }

    for (uint32_t i = 0; i < sizeof kLanguages / sizeof kLanguages[0]; i++)
        if (translation(resDir, kLanguages[i], modDir, err))
            goto out;
    if (teamdb_json(modDir, err) || manifest(modDir, err))
        goto out;

    /* The demo's pitch and music, as on its disk. */
    if (read_disk(a, "grafs/SWCPITCH.MAP", &f, err) || write_rel(modDir, "moon/SWCPITCH.MAP", f.data, f.size, err))
        goto out;
    Sg_BufFree(&f);
    if (read_disk(a, "sound/MENMUSIC.MOD", &f, err) || write_rel(modDir, "moon/MENMUSIC.MOD", f.data, f.size, err))
        goto out;
    rc = 0;
    if (log) {
        snprintf(line, sizeof line, "Moon Soccer: the moon mod in %.200s", modDir);
        log(user, line);
    }
out:
    Sg_BufFree(&f);
    Sg_BufFree(&program);
    for (int32_t p = 0; p < PLANETS; p++)
        free(pl.recs[p]);
    Adf_Close(a);
    return rc;
}
