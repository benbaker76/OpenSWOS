/*
 * replay_files.c -- the whole-match replays' folders and their index (include/replay_files.h).
 *
 * A dated replay a match soon makes thousands of files, and the save folder holds the careers and
 * tactics too. So each goes to the folder of its month, and what the MATCH REPLAYS screen shows of
 * them is read once and kept in replays.idx: a line a file, its fields parted by tabs.
 */
#include "replay_files.h"
#include "mjson.h"
#include "dos_mode.h"

#include "swos_io.h"

#include <SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#else
#define make_dir(p) mkdir((p), 0755)
#endif

#define FOLDER      "replays"
#define INDEX_FILE  FOLDER "/replays.idx"
#define INDEX_HEAD  "SWOS REPLAYS 2"
enum { kPath = 1024, kFields = 16 };

extern void Resload_SavesChanged(void);     /* resload.c: made durable (the web, the Switch) */
/* replay_dir.c: a folder's files with size and time at once; 0 where the system has no such list */
extern int32_t ReplayDir_Each(const char *dir, void (*each)(const char *name, int64_t size, int64_t mtime, void *ctx),
                              void *ctx);

/* ---- names ---- */

int32_t ReplayFiles_IsKept(const char *name)
{
    static const char *const kOwn[] = { "LATEST.SRP", "LIVE.SRP", "SPEEDRUN.SRP", "SPEEDRUN.RPL" };
    const char *dot = strrchr(name, '.');
    if (!dot || (strcasecmp(dot, ".SRP") && strcasecmp(dot, ".RPL")))
        return 0;
    for (size_t i = 0; i < sizeof kOwn / sizeof kOwn[0]; i++)
        if (!strcasecmp(name, kOwn[i]))
            return 0;
    return 1;
}

static int32_t digits(const char *s, int32_t n)
{
    int32_t v = 0;
    for (int32_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

/* "26-1216-1432-...": the date a replay's name starts with, SWOS 2020's names' too. 1 when it does. */
static int32_t name_date(const char *name, int32_t d[5])
{
    if (strlen(name) < 12 || name[2] != '-' || name[7] != '-')
        return 0;
    d[0] = digits(name, 2);
    d[1] = digits(name + 3, 2);
    d[2] = digits(name + 5, 2);
    d[3] = digits(name + 8, 2);
    d[4] = digits(name + 10, 2);
    return d[0] >= 0 && d[1] >= 1 && d[1] <= 12 && d[2] >= 1 && d[2] <= 31 && d[3] >= 0 && d[3] <= 23 &&
           d[4] >= 0 && d[4] <= 59;
}

/* the folder of a replay's month: its name's, else that of `when` */
static void month_folder(const char *name, time_t when, char *out, size_t cap)
{
    int32_t d[5];
    if (name_date(name, d)) {
        snprintf(out, cap, "%s/%s/20%02d-%02d", swos_save_dir(), FOLDER, (int)d[0], (int)d[1]);
        return;
    }
    const struct tm *t = gmtime(&when);
    snprintf(out, cap, "%s/%s/%04d-%02d", swos_save_dir(), FOLDER, t ? t->tm_year + 1900 : 2026, t ? t->tm_mon + 1 : 1);
}

static int32_t is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static int32_t is_file(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static int32_t make_folder(const char *dir)
{
    char top[kPath];
    if (is_dir(dir))
        return 1;
    snprintf(top, sizeof top, "%s/%s", swos_save_dir(), FOLDER);
    make_dir(top);
    make_dir(dir);
    return is_dir(dir);
}

void ReplayFiles_EachFolder(void (*each)(const char *dir, void *ctx), void *ctx)
{
    char top[kPath], sub[kPath + 260];
    struct dirent *e;
    DIR *d;
    snprintf(top, sizeof top, "%s/%s", swos_save_dir(), FOLDER);
    d = opendir(top);
    if (!d)
        return;
    each(top, ctx);
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.' || ReplayFiles_IsKept(e->d_name))
            continue;
        snprintf(sub, sizeof sub, "%s/%s", top, e->d_name);
        if (is_dir(sub))
            each(sub, ctx);
    }
    closedir(d);
}

typedef struct { const char *name; char *out; size_t cap; int32_t found; } Find;

static void find_in(const char *dir, void *ctx)
{
    Find *f = (Find *)ctx;
    char path[kPath + 520];
    if (f->found)
        return;
    snprintf(path, sizeof path, "%s/%s", dir, f->name);
    if (is_file(path)) {
        snprintf(f->out, f->cap, "%s", path);
        f->found = 1;
    }
}

int32_t ReplayFiles_Path(const char *name, char *out, size_t cap, int32_t write)
{
    char dir[kPath], path[kPath + 520];
    Find f = { name, out, cap, 0 };
    if (!strncmp(name, FOLDER "/", sizeof FOLDER) && !strstr(name, "..")) {
        snprintf(out, cap, "%s/%s", swos_save_dir(), name);
        return 1;
    }
    if (strchr(name, '/') || strchr(name, '\\') || !ReplayFiles_IsKept(name))
        return 0;
    snprintf(out, cap, "%s/%s", swos_save_dir(), name);
    if (is_file(out))
        return 1;
    month_folder(name, time(NULL), dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    if (!is_file(path)) {
        ReplayFiles_EachFolder(find_in, &f);
        if (f.found || !write || !make_folder(dir))     /* (no folder to be had: the save folder) */
            return 1;
    }
    snprintf(out, cap, "%s", path);
    return 1;
}

/* the save folder's replays, to be moved to their months' */
static char  (*s_old)[256];
static int32_t s_numOld, s_oldAt, s_moved;

static void old_find(void)              /* (all the names first: the folder changes as they move) */
{
    int32_t room = 0;
    struct dirent *e;
    DIR *d = opendir(swos_save_dir());
    free(s_old);
    s_old = NULL;
    s_numOld = s_oldAt = s_moved = 0;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        if (!ReplayFiles_IsKept(e->d_name) || strlen(e->d_name) >= sizeof s_old[0])
            continue;
        if (s_numOld == room) {
            void *more = realloc(s_old, (size_t)(room = room ? room * 2 : 256) * sizeof s_old[0]);
            if (!more)
                break;
            s_old = more;
        }
        snprintf(s_old[s_numOld++], sizeof s_old[0], "%s", e->d_name);
    }
    closedir(d);
}

static void old_move(const char *name)
{
    char from[kPath + 260], dir[kPath], to[kPath + 520];
    struct stat st;
    snprintf(from, sizeof from, "%s/%s", swos_save_dir(), name);
    if (stat(from, &st) != 0 || !S_ISREG(st.st_mode))
        return;
    month_folder(name, st.st_mtime, dir, sizeof dir);
    snprintf(to, sizeof to, "%s/%s", dir, name);
    if (!make_folder(dir) || is_file(to))               /* (never over another: it stays, and is listed) */
        return;
    if (rename(from, to) == 0)
        s_moved++;
    else
        fprintf(stderr, "[replays] %s stays where it is (%s)\n", name, strerror(errno));
}

/* ---- what is in one ---- */

static int64_t utc_seconds(int32_t y, int32_t m, int32_t d, int32_t hh, int32_t mm)   /* (no timegm on Windows) */
{
    y -= m <= 2;
    const int32_t era = y / 400, yoe = y - era * 400;
    const int32_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const int64_t days = (int64_t)era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return days * 86400 + hh * 3600 + mm * 60;
}

static void clean(char *s, int32_t upper)       /* (a tab or a line's end would break the index) */
{
    size_t n = strlen(s);
    for (size_t i = 0; i < n; i++)
        s[i] = (unsigned char)s[i] < 32 ? ' ' : upper ? (char)toupper((unsigned char)s[i]) : s[i];
    while (n && s[n - 1] == ' ')
        s[--n] = 0;
}

/* What the name says, "26-1216-1432-SEMPERFI-MECANIQ-2-4": the date, the players (a hyphen in the
 * first one's name cannot be told from the one between them) and the score. */
static void facts_from_name(const char *name, ReplayFacts *f)
{
    int32_t d[5], g[2];
    char s[256], *mid, *a, *b;
    if (!name_date(name, d))
        return;
    f->when = utc_seconds(2000 + d[0], d[1], d[2], d[3], d[4]);
    snprintf(s, sizeof s, "%s", name + 12);
    if ((a = strrchr(s, '.')) != NULL)
        *a = 0;
    b = strrchr(s, '-');
    if (!b)
        return;
    *b = 0;
    a = strrchr(s, '-');
    if (!a || !isdigit((unsigned char)a[1]) || !isdigit((unsigned char)b[1]))
        return;
    *a = 0;
    g[0] = atoi(a + 1);
    g[1] = atoi(b + 1);
    f->goals[0] = g[0];
    f->goals[1] = g[1];
    if (s[0] == '-' && (mid = strchr(s + 1, '-')) != NULL && !f->player[0][0]) {
        *mid = 0;
        snprintf(f->player[0], sizeof f->player[0], "%.39s", s + 1);
        snprintf(f->player[1], sizeof f->player[1], "%.39s", mid + 1);
    }
}

/* SWOS 2020's, its byte 5 (dos_replay_load.c replay_fps_from_gamestyle): its styles, or 30 and 31. */
static void swos2020_style(uint8_t s, ReplayFacts *f)
{
    static const char *const shown[] = { "PC DOS", "AMIGA", "MOON", "AMIGA 60", "XBOX" };
    snprintf(f->style, sizeof f->style, "%s", s < 5 ? shown[s] : s == 30 || s == 31 ? shown[s & 1] : "");
}

/* SWOS 2020's .RPL, the PC game's highlights' head: the teams, the competition, the score */
static int32_t rpl_facts(const char *path, ReplayFacts *f)
{
    enum { kHead = 0x0E2A, kTeam1 = 8, kTeam2 = 1712, kName = 22, kComp = 0x0D58, kGoals = 0x0E22 };
    uint8_t b[kHead];
    FILE *in = fopen(path, "rb");
    const size_t got = in ? fread(b, 1, sizeof b, in) : 0;
    if (in)
        fclose(in);
    if (got != sizeof b || b[0] != 8 || b[1] || b[2] || b[3])
        return 1;
    snprintf(f->team[0], sizeof f->team[0], "%.17s", (const char *)b + kTeam1 + kName);
    snprintf(f->team[1], sizeof f->team[1], "%.17s", (const char *)b + kTeam2 + kName);
    snprintf(f->comp, sizeof f->comp, "%.40s", (const char *)b + kComp);
    swos2020_style(b[5], f);
    f->scenes = b[kGoals - 2] | b[kGoals - 1] << 8;
    f->goals[0] = b[kGoals] | b[kGoals + 1] << 8;
    f->goals[1] = b[kGoals + 2] | b[kGoals + 3] << 8;
    return 0;
}

/* A .HIL's gameplay style: the PC's by its rate, 70 (docs/SAVE_DATA.md); 50 and 60 are more than one's. */
static void json_style(const char *b, int n, ReplayFacts *f)
{
    double fps = 0;
    if (mjson_get_number(b, n, "$.replay_fps", &fps) && fps == 70)
        snprintf(f->style, sizeof f->style, "PC DOS");
}

/* A .HIL's head: ours is JSON, its scenes (megabytes) after what is wanted; SWOS 2020's and the PC's
 * as a .RPL's; the Amiga's binary, the header _hilFileBuffer has (swos_globals.c). */
int32_t HilFile_ReadFacts(const char *path, ReplayFacts *f)
{
    enum { kMost = 65536, kTeam1 = 8, kTeam2 = 1026, kName = 22, kComp = 2044, kRound = 2144, kGoals = 2246, kHead = 2254 };
    struct stat st;
    int32_t bad = 1;
    memset(f, 0, sizeof *f);
    f->when = stat(path, &st) == 0 ? (int64_t)st.st_mtime : 0;
    char *b = (char *)malloc(kMost + 1);
    FILE *in = b ? fopen(path, "rb") : NULL;
    const size_t got = in ? fread(b, 1, kMost, in) : 0;
    if (in)
        fclose(in);
    if (got) {
        const uint8_t *u = (const uint8_t *)b;
        b[got] = 0;
        if (b[0] == '{') {
            char *scenes = strstr(b, "\"scenes\"");
            char *end = scenes ? strrchr((*scenes = 0, b), ',') : NULL;
            double goals[2], num;
            if (end) {                          /* (the object closed before its scenes) */
                strcpy(end, "}");
                const int n = (int)strlen(b);
                if (mjson_get_string(b, n, "$.top_team.team_name", f->team[0], sizeof f->team[0]) > 0 &&
                    mjson_get_string(b, n, "$.bottom_team.team_name", f->team[1], sizeof f->team[1]) > 0 &&
                    mjson_get_number(b, n, "$.team_1_goals", &goals[0]) &&
                    mjson_get_number(b, n, "$.team_2_goals", &goals[1])) {
                    mjson_get_string(b, n, "$.game_name", f->comp, sizeof f->comp);
                    mjson_get_string(b, n, "$.game_round", f->round, sizeof f->round);
                    f->scenes = mjson_get_number(b, n, "$.num_goals", &num) ? (int32_t)num : 0;
                    json_style(b, n, f);
                    f->goals[0] = (int32_t)goals[0];
                    f->goals[1] = (int32_t)goals[1];
                    bad = 0;
                }
            }
        } else if (u[0] == 8)
            bad = rpl_facts(path, f);
        else if (got >= kHead && !u[0] && !u[1] && !u[2] && u[3] == 0x0C) {
            snprintf(f->team[0], sizeof f->team[0], "%.17s", b + kTeam1 + kName);
            snprintf(f->team[1], sizeof f->team[1], "%.17s", b + kTeam2 + kName);
            snprintf(f->comp, sizeof f->comp, "%.40s", b + kComp);
            snprintf(f->round, sizeof f->round, "%.40s", b + kRound);
            f->scenes = u[kGoals - 2] << 8 | u[kGoals - 1];
            f->goals[0] = u[kGoals] << 8 | u[kGoals + 1];
            f->goals[1] = u[kGoals + 2] << 8 | u[kGoals + 3];
            bad = 0;
        }
    }
    free(b);
    for (int32_t i = 0; i < 2; i++)
        clean(f->team[i], 1);
    clean(f->comp, 1);
    clean(f->round, 1);
    return bad;
}

static void read_facts(ReplayFile *r)
{
    char full[kPath + 520];
    const char *name = strrchr(r->path, '/'), *dot = strrchr(r->path, '.');
    const int32_t rpl = dot && !strcasecmp(dot, ".RPL");
    name = name ? name + 1 : r->path;
    memset(&r->f, 0, sizeof r->f);
    snprintf(full, sizeof full, "%s/%s", swos_save_dir(), r->path);
    if (rpl) {
        const int32_t bad = rpl_facts(full, &r->f);
        facts_from_name(name, &r->f);
        r->f.kind = bad ? REPLAY_DAMAGED : REPLAY_SWOS2020;
    } else if (ReplayV2_ReadFacts(full, &r->f) != 0) {
        memset(&r->f, 0, sizeof r->f);
        facts_from_name(name, &r->f);
        r->f.kind = REPLAY_DAMAGED;
    } else if (!r->f.player[0][0] && !r->f.player[1][0]) {
        ReplayFacts n = r->f;               /* (players in the name alone) */
        facts_from_name(name, &n);
        memcpy(r->f.player, n.player, sizeof r->f.player);
        if (r->f.player[0][0] && r->f.kind == REPLAY_OFFLINE)
            r->f.kind = REPLAY_ONLINE;
    }
    if (r->f.when <= 0)
        r->f.when = r->mtime;
    for (int32_t i = 0; i < 2; i++) {
        clean(r->f.player[i], 1);
        clean(r->f.team[i], 1);
    }
    clean(r->f.comp, 1);
    clean(r->f.round, 1);
}

/* ---- the index ---- */

static ReplayFile *s_files;
static int32_t     s_count, s_room;

static void forget(ReplayFile *f, int32_t n)
{
    for (int32_t i = 0; i < n; i++)
        free(f[i].path);
    free(f);
}

static ReplayFile *add(const char *path)
{
    if (s_count == s_room) {
        const int32_t more = s_room ? s_room * 2 : 256;
        ReplayFile *g = (ReplayFile *)realloc(s_files, (size_t)more * sizeof *g);
        if (!g)
            return NULL;
        s_files = g;
        s_room = more;
    }
    ReplayFile *r = &s_files[s_count];
    memset(r, 0, sizeof *r);
    r->path = (char *)malloc(strlen(path) + 1);
    if (!r->path)
        return NULL;
    strcpy(r->path, path);
    s_count++;
    return r;
}

static int by_path(const void *a, const void *b)
{
    return strcmp(((const ReplayFile *)a)->path, ((const ReplayFile *)b)->path);
}

static void take(char *to, size_t cap, const char *from) { snprintf(to, cap, "%s", from); }

/* replays.idx into s_files, sorted by path; nothing when it is missing, broken or another version's */
static void index_load(void)
{
    char path[kPath], *text = NULL;
    long size = 0;
    int32_t want = -1, ok = 1;
    FILE *in;
    snprintf(path, sizeof path, "%s/%s", swos_save_dir(), INDEX_FILE);
    in = fopen(path, "rb");
    if (!in)
        return;
    fseek(in, 0, SEEK_END);
    size = ftell(in);
    fseek(in, 0, SEEK_SET);
    if (size > 0 && size < 256L * 1024 * 1024 && (text = (char *)malloc((size_t)size + 1)) != NULL)
        text[fread(text, 1, (size_t)size, in)] = 0;
    fclose(in);
    for (char *line = text; line && *line && ok;) {
        char *next = strchr(line, '\n'), *f[kFields];
        int32_t n = 0;
        if (!next)
            ok = 0;                         /* (cut short) */
        else
            *next = 0;
        for (char *p = line; p && n < kFields;) {
            f[n++] = p;
            if ((p = strchr(p, '\t')) != NULL)
                *p++ = 0;
        }
        if (want < 0) {
            if (n != 2 || strcmp(f[0], INDEX_HEAD) || (want = atoi(f[1])) < 0)
                break;
        } else {
            ReplayFile *r = n == kFields && !strncmp(f[0], FOLDER "/", sizeof FOLDER) ? add(f[0])
                          : n == kFields && !strchr(f[0], '/') ? add(f[0]) : NULL;
            if (!r) {
                ok = 0;
                break;
            }
            r->known = 1;
            r->size = strtoll(f[1], NULL, 10);
            r->mtime = strtoll(f[2], NULL, 10);
            r->f.when = strtoll(f[3], NULL, 10);
            r->f.kind = atoi(f[4]);
            r->f.goals[0] = atoi(f[5]);
            r->f.goals[1] = atoi(f[6]);
            take(r->f.player[0], sizeof r->f.player[0], f[7]);
            take(r->f.player[1], sizeof r->f.player[1], f[8]);
            take(r->f.team[0], sizeof r->f.team[0], f[9]);
            take(r->f.team[1], sizeof r->f.team[1], f[10]);
            take(r->f.comp, sizeof r->f.comp, f[11]);
            take(r->f.round, sizeof r->f.round, f[12]);
            take(r->f.style, sizeof r->f.style, f[13]);
            if (f[14][0] != '.' || r->f.kind < 0 || r->f.kind > REPLAY_DAMAGED)
                ok = 0;
        }
        line = next ? next + 1 : NULL;
    }
    free(text);
    if (!ok || want != s_count) {
        fprintf(stderr, "[replays] the index is not whole: made anew\n");
        forget(s_files, s_count);
        s_files = NULL;
        s_count = s_room = 0;
    }
    if (s_count)
        qsort(s_files, (size_t)s_count, sizeof *s_files, by_path);
}

static void index_save(void)
{
    char path[kPath];
    FILE *out;
    int32_t n = 0;
    for (int32_t i = 0; i < s_count; i++)
        n += s_files[i].known;
    snprintf(path, sizeof path, "%s/%s", swos_save_dir(), FOLDER);
    if (!make_folder(path))
        return;
    snprintf(path, sizeof path, "%s/%s", swos_save_dir(), INDEX_FILE);
    out = fopen(path, "wb");
    if (!out) {
        fprintf(stderr, "[replays] cannot write %s (%s)\n", path, strerror(errno));
        return;
    }
    fprintf(out, "%s\t%d\n", INDEX_HEAD, (int)n);
    for (int32_t i = 0; i < s_count; i++) {
        const ReplayFile *r = &s_files[i];
        if (!r->known)
            continue;
        fprintf(out, "%s\t%lld\t%lld\t%lld\t%d\t%d\t%d\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t.\t\n", r->path, (long long)r->size,
                (long long)r->mtime, (long long)r->f.when, (int)r->f.kind, (int)r->f.goals[0], (int)r->f.goals[1],
                r->f.player[0], r->f.player[1], r->f.team[0], r->f.team[1], r->f.comp, r->f.round,
                r->f.style);
    }
    fclose(out);
    Resload_SavesChanged();
}

/* The folder's replays, listed; size -1: to be asked for (look_at) */
static void collect_one(const char *name, int64_t size, int64_t mtime, void *ctx)
{
    const char *dir = (const char *)ctx;
    const size_t base = strlen(swos_save_dir()) + 1;
    char full[kPath + 1100];
    if (name[0] == '.' || strchr(name, '\t') || strchr(name, '\n') ||
        !(ReplayFiles_IsKept(name) || (strlen(dir) + 1 == base && !strcasecmp(name, "LATEST.SRP"))))
        return;
    snprintf(full, sizeof full, "%s/%s", dir, name);
    ReplayFile *r = add(full + base);
    if (r) {
        r->size = size;
        r->mtime = mtime;
    }
}

static void collect(const char *dir, void *ctx)
{
    struct dirent *e;
    DIR *d;
    (void)ctx;
    if (ReplayDir_Each(dir, collect_one, (void *)(uintptr_t)dir) || (d = opendir(dir)) == NULL)
        return;
    while ((e = readdir(d)) != NULL)
        collect_one(e->d_name, -1, 0, (void *)(uintptr_t)dir);
    closedir(d);
}

/* a file's size and time, when its folder's list did not have them (size -1 still: it is none) */
static void look_at(ReplayFile *r)
{
    char full[kPath + 1100];
    struct stat st;
    snprintf(full, sizeof full, "%s/%s", swos_save_dir(), r->path);
    if (stat(full, &st) == 0 && S_ISREG(st.st_mode)) {
        r->size = (int64_t)st.st_size;
        r->mtime = (int64_t)st.st_mtime;
    }
}

/* ---- brought up to date ---- */

static enum { UP_NONE, UP_MOVE, UP_LIST, UP_LOOK, UP_READ } s_phase;
static int32_t  s_at, s_fresh, s_read, s_gone;      /* the next file, those to read, read, gone */
static uint32_t s_took;

/* the folders' files */
static void list_all(void)
{
    forget(s_files, s_count);
    s_files = NULL;
    s_count = s_room = s_at = 0;
    collect(swos_save_dir(), NULL);
    ReplayFiles_EachFolder(collect, NULL);
}

/* ...and what the index knows of those that have not changed */
static void match_index(void)
{
    ReplayFile *now = s_files, *old;
    int32_t numNow = 0, roomNow = s_room, numOld, kept = 0;
    for (int32_t i = 0; i < s_count; i++)
        if (now[i].size >= 0)
            now[numNow++] = now[i];
        else
            free(now[i].path);
    s_files = NULL;
    s_count = s_room = 0;
    index_load();
    old = s_files;
    numOld = s_count;
    s_files = now;
    s_count = numNow;
    s_room = roomNow;
    if (s_count)
        qsort(s_files, (size_t)s_count, sizeof *s_files, by_path);
    for (int32_t i = 0; i < s_count && numOld; i++) {
        ReplayFile *r = &s_files[i];
        const ReplayFile *o = (const ReplayFile *)bsearch(r, old, (size_t)numOld, sizeof *old, by_path);
        if (o && o->size == r->size && o->mtime == r->mtime) {
            r->f = o->f;
            r->known = 1;
            kept++;
        }
    }
    forget(old, numOld);
    s_fresh = s_count - kept;
    s_gone = numOld - kept;
    s_at = s_read = 0;
}

void ReplayFiles_Begin(void)
{
    const uint32_t start = SDL_GetTicks();
    ReplayFiles_End();
    old_find();
    s_phase = UP_MOVE;
    s_took = SDL_GetTicks() - start;
}

int32_t ReplayFiles_Step(uint32_t ms, char *text, size_t cap)
{
    const uint32_t start = SDL_GetTicks();
    int32_t did = 0;                    /* (one at least each time) */
    if (s_phase == UP_MOVE) {
        while (s_oldAt < s_numOld && (!did++ || SDL_GetTicks() - start < ms))
            old_move(s_old[s_oldAt++]);
        if (s_oldAt >= s_numOld) {
            if (s_moved) {
                fprintf(stderr, "[replays] %d moved from the save folder to their months'\n", (int)s_moved);
                Resload_SavesChanged();
            }
            free(s_old);
            s_old = NULL;
            s_phase = UP_LIST;
        }
    }
    if (s_phase == UP_LIST && (!did || SDL_GetTicks() - start < ms)) {
        list_all();
        s_phase = UP_LOOK;
        did = 0;
    }
    if (s_phase == UP_LOOK) {
        for (; s_at < s_count && (!did || SDL_GetTicks() - start < ms); s_at++)
            if (s_files[s_at].size < 0) {
                look_at(&s_files[s_at]);
                did = 1;
            }
        if (s_at >= s_count) {
            match_index();
            s_phase = UP_READ;
        }
    }
    if (s_phase == UP_READ) {
        for (; s_at < s_count && (!did || SDL_GetTicks() - start < ms); s_at++)
            if (!s_files[s_at].known) {
                read_facts(&s_files[s_at]);
                s_files[s_at].known = 1;
                s_read++;
                did = 1;
            }
        if (s_at >= s_count) {
            if (s_fresh || s_gone)
                index_save();
            s_phase = UP_NONE;
        }
    }
    s_took += SDL_GetTicks() - start;
    if (s_phase == UP_NONE) {
        fprintf(stderr, "[replays] %d replays: %d read, %d no longer there, %u ms\n", (int)s_count, (int)s_read,
                (int)s_gone, (unsigned)s_took);
        return 1;
    }
    if (s_phase == UP_READ)
        snprintf(text, cap, "READING REPLAYS  %d / %d", (int)s_read, (int)s_fresh);
    else if (s_phase == UP_LOOK)
        snprintf(text, cap, "LOOKING FOR REPLAYS  %d / %d", (int)s_at, (int)s_count);
    else
        snprintf(text, cap, "SORTING REPLAYS INTO FOLDERS  %d / %d", (int)s_oldAt, (int)s_numOld);
    return 0;
}

void ReplayFiles_End(void)
{
    if (s_phase == UP_READ && s_read)
        index_save();
    s_phase = UP_NONE;
    free(s_old);
    s_old = NULL;
}

int32_t ReplayFiles_List(const ReplayFile **out)
{
    *out = s_files;
    return s_count;
}

int32_t ReplayFiles_Delete(const char *path)
{
    char full[kPath + 520];
    snprintf(full, sizeof full, "%s/%s", swos_save_dir(), path);
    if (remove(full) != 0 && errno != ENOENT) {
        fprintf(stderr, "[replays] %s cannot be deleted (%s)\n", path, strerror(errno));
        return 1;
    }
    fprintf(stderr, "[replays] %s deleted\n", path);
    for (int32_t i = 0; i < s_count; i++)
        if (!strcmp(s_files[i].path, path)) {
            free(s_files[i].path);
            memmove(&s_files[i], &s_files[i + 1], (size_t)(--s_count - i) * sizeof *s_files);
            break;
        }
    index_save();
    return 0;
}
