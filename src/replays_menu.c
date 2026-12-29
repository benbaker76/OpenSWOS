/*
 * replays_menu.c -- MATCH REPLAYS (from HIGHLIGHTS): every whole-match replay by who played, not by
 * file name. From SWOS United 1.0C.
 *
 * A row a match: what it was, the players (offline: the teams) and the score, the day; the row under
 * the cursor in full in two lines below -- on no row, FILTER there, the list following as it is
 * typed. SEARCH finds them by a player, a team or a competition, and lists whom you played how
 * often. What is shown is the index's (src/replay_files.c). The menus are JSON only, and flagged
 * dos_redraw: their onDraw runs every frame.
 */
#include "replays_menu.h"

#include "input_text.h"
#include "menu_load_json.h"
#include "menu_system.h"
#include "mod_api.h"
#include "replay_files.h"
#include "text_render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { kRows = 14, kPlayers = 12, kShowKinds = 4 };
/* A row's cells, from the middle outwards: each paints its box over what the ones before it let run
 * into it, so what the match was and the date, the last, are always whole. */
enum { C_score, C_one, C_two, C_kind, C_date };

enum {                                  /* matchReplaysMenu.json */
    L_header, L_row, L_cell = L_row + kRows, L_info = L_cell + 5 * kRows, L_exit, L_sort, L_search, L_delete, L_up, L_down, L_page, L_info2,
    L_filterLabel, L_filter, L_style
};
enum {                                  /* searchReplaysMenu.json */
    S_header, S_textLabel, S_text, S_showLabel, S_kind, S_playersLabel = S_kind + kShowKinds, S_player,
    S_games = S_player + kPlayers, S_up = S_games + kPlayers, S_down, S_exit, S_all, S_search, S_page, S_style
};
enum { kGold = 6, kRed = 10, kGreen = 14 };      /* what DELETE deletes, what is chosen; the rest is the menus' JSON's */
enum { SHOW_ALL, SHOW_ONLINE, SHOW_OFFLINE, SHOW_SWOS2020 };

extern void    SetExitMenuFlag(void);
extern void    SetCurrentEntry(uint16_t ordinal);
extern void    ShowHighlights(void);
extern int32_t ReplayV2_Load(const uint8_t *name);
extern void    ReplayV2_Unload(void);
extern void    DosReplay_ClearRpl(void);
extern int     DosReplay_LoadRpl(uint8_t *filename);
extern uint16_t _fireResetFlag;

static const ReplayFile *s_all;         /* the index's, replay_files.c */
static int32_t  s_numAll;
static int32_t *s_view, s_num;          /* those shown, in order: places in s_all */
static int32_t  s_top, s_chosen;        /* the first row's, the last one under the cursor (in s_view) */
static int32_t  s_oldest;               /* OLDEST FIRST */

static int32_t  s_deleting;             /* DELETE pressed: the row chosen is deleted */
static int32_t  s_busy;                 /* the files are still being read (ReplayFiles_Step) */
static char     s_busyText[64];
static const char *s_fake;              /* SWOS_REPLAYS_FAKE's scene, below (NULL: the player's own) */

static uint16_t s_rowBox[kRows];       /* the rows' own background kind (none, a colour) */
static uint16_t s_back[L_down + 1], s_searchBack[S_search + 1];     /* the entries' own colours */

static char     s_find[40];             /* SEARCH's text, "" none */
static int32_t  s_exact;                /* ... is a player picked from the list: that one alone */
static int32_t  s_show;                 /* SHOW_* */
static int32_t  s_style;                /* ... and played in kStyles[] of it; 0 any */
static int32_t  s_typing;               /* FILTER is being typed in: its field shows that */

/* ---- drawing ---- */

static MenuEntry *at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

/* `s` cut to the entry's width, "..." at its end */
extern void *_charTables[];             /* the menu fonts: small, big */

static void ReplaysMenu_Fit(int32_t ordinal, char *s, size_t cap)
{
    uint8_t *table = (uint8_t *)_charTables[((at(ordinal)->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
    const int32_t limit = (int32_t)at(ordinal)->dwWidth - 4;
    size_t n = strlen(s);
    if (!table || GetTextWidth((uint8_t *)s, table) <= limit)
        return;
    while (n > 1) {
        n--;
        snprintf(s + n, cap - n, "...");
        if (GetTextWidth((uint8_t *)s, table) <= limit)
            return;
    }
}

static void keep_colours(uint16_t *back, int32_t n)
{
    for (int32_t i = 0; i < n; i++)
        back[i] = at(i)->bgColor;
}

/* The row DELETE is to delete, red all along it: 0, not this one (the cursor's frame alone). */
static uint16_t row_colour(int32_t i, int32_t under)
{
    extern void MenuExtras_SetFlat(int32_t ordinal, int32_t flat);
    MenuEntry *e = at(L_row + i);
    const uint16_t colour = under && s_deleting ? kRed : 0;
    e->background = colour ? ENTRY_FRAME_AND_BACK_COLOR : s_rowBox[i];
    e->bgColor = colour ? colour : s_back[L_row + i];
    MenuExtras_SetFlat(L_row + i, 1);
    return colour;
}

/* A row's text colour, all along it, by what the match was. */
static uint16_t kind_colour(int32_t kind)
{
    static const uint8_t kColour[] = { 2, 6, 13, 10 };      /* offline, online, SWOS 2020's, damaged */
    return kColour[kind];
}

static const char *kind_text(int32_t kind)
{
    static const char *const kText[] = { "OFFLINE", "ONLINE", "SWOS 2020", "DAMAGED" };
    return kText[kind];
}

/* who is in the row: the players online, the teams offline, the file's name when it cannot be read */
static const char *side(const ReplayFile *r, int32_t i)
{
    if (r->f.player[i][0])
        return r->f.player[i];
    if (r->f.team[i][0])
        return r->f.team[i];
    if (i)
        return "";
    const char *name = strrchr(r->path, '/');
    return name ? name + 1 : r->path;
}

/* (year-month-day everywhere: a day first is a month first to others) */
static void date_text(const ReplayFile *r, char *out, size_t cap, const char *format)
{
    const time_t t = (time_t)r->f.when;
    const struct tm *tm = localtime(&t);
    out[0] = 0;
    if (tm)
        strftime(out, cap, format, tm);
}

/* A list's two arrows: each there only while the list goes on its way. The cursor on one that goes is
 * on the other then. */
static void show_arrows(int32_t up, int32_t down, int32_t isUp, int32_t isDown)
{
    const int32_t cur = ModApi_MenuCurrentEntry();
    ModApi_MenuVisible(up, isUp);
    ModApi_MenuVisible(down, isDown);
    if ((cur == up && !isUp && isDown) || (cur == down && !isDown && isUp))
        SetCurrentEntry((uint16_t)(cur == up ? down : up));
}

/* the one RIGHT goes to from row `i` of `n` (-1: none) */
static int32_t arrow_beside(int32_t i, int32_t n, int32_t up, int32_t down, int32_t isUp, int32_t isDown)
{
    return isUp && (i < n / 2 || !isDown) ? up : isDown ? down : -1;
}

/* ---- what is shown ---- */

static int32_t same(const char *a, const char *b) { return strcmp(a, b) == 0; }     /* (all in capitals) */

/* The gameplay styles as ReplayFacts says them, in the order SEARCH's button goes through them */
static const char *const kStyles[] = { "ALL STYLES", "AMIGA", "PC DOS", "XBOX", "AMIGA 60", "MOON" };
enum { kNumStyles = sizeof kStyles / sizeof kStyles[0] };

static int32_t is_kind(const ReplayFile *r, int32_t show, int32_t style)
{
    const int32_t kind = r->f.kind;
    if (style && strcmp(r->f.style, kStyles[style]))
        return 0;
    return show == SHOW_ONLINE ? kind == REPLAY_ONLINE : show == SHOW_OFFLINE ? kind == REPLAY_OFFLINE
         : show == SHOW_SWOS2020 ? kind == REPLAY_SWOS2020 : 1;
}

static int32_t wanted(const ReplayFile *r)
{
    const ReplayFacts *f = &r->f;
    if (!is_kind(r, s_show, s_style))
        return 0;
    if (!s_find[0])
        return 1;
    if (s_exact)
        return same(f->player[0], s_find) || same(f->player[1], s_find);
    return strstr(f->player[0], s_find) || strstr(f->player[1], s_find) || strstr(f->team[0], s_find) ||
           strstr(f->team[1], s_find) || strstr(f->comp, s_find) || strstr(f->round, s_find) || strstr(r->path, s_find);
}

/* LATEST.SRP is the last match's; with a dated copy of it kept (AUTO SAVE REPLAYS) it is the same
 * match twice, so it is listed only without one. */
static int32_t is_copy(const ReplayFile *r)
{
    if (strcmp(r->path, "LATEST.SRP"))
        return 0;
    for (int32_t i = 0; i < s_numAll; i++)
        if (&s_all[i] != r && s_all[i].f.when == r->f.when && s_all[i].size == r->size)
            return 1;
    return 0;
}

static int in_order(const void *a, const void *b)
{
    const ReplayFile *x = &s_all[*(const int32_t *)a], *y = &s_all[*(const int32_t *)b];
    const int c = x->f.when != y->f.when ? (x->f.when < y->f.when ? 1 : -1) : strcmp(y->path, x->path);
    return s_oldest ? -c : c;
}

static void make_view(void)
{
    free(s_view);
    s_num = 0;
    s_view = (int32_t *)malloc(((size_t)s_numAll + 1) * sizeof *s_view);
    for (int32_t i = 0; s_view && i < s_numAll; i++)
        if (wanted(&s_all[i]) && !is_copy(&s_all[i]))
            s_view[s_num++] = i;
    if (s_num > 1)
        qsort(s_view, (size_t)s_num, sizeof *s_view, in_order);
}

static void to_top(void)
{
    s_top = s_chosen = 0;
    SetCurrentEntry((uint16_t)(s_num ? L_row : L_search));
}

/* ---- the list ---- */

/* SWOS_REPLAYS_FAKE=list|norow|opponent|delete|few|empty|busy|search|filter: replays made up, for a
 * picture of the menus as they look full (a test's) -- none is played or deleted. */
static void fake_replays(void)
{
    static const char *const kWho[] = { "ALEX", "BLUE", "CASEY", "DREW", "ELLIS", "FRANKIE", "GEORGE*81", "HARPER",
                                        "INDIGO", "JAMIE", "VERY-LONG-PLAYER-NAME 81", "KIT", "LOGAN", "MORGAN" };
    static const char *const kTeam[] = { "BRAZIL", "ECUADOR", "AC MILAN", "ACIREALE", "MONCHENGLADBACH", "RIVER PLATE" };
    enum { kMade = 180 };
    static ReplayFile made[kMade];
    static char paths[kMade][16];
    for (int32_t i = 0; i < kMade; i++) {
        ReplayFile *r = &made[i];
        memset(r, 0, sizeof *r);
        snprintf(paths[i], sizeof paths[i], "%d.SRP", (int)i);
        r->path = paths[i];
        r->f.when = 1797430000 - (int64_t)i * 31000;
        r->f.kind = i % 7 == 4 || i % 7 == 6 ? REPLAY_OFFLINE : i % 11 == 9 ? REPLAY_SWOS2020
                  : i % 13 == 12 ? REPLAY_DAMAGED : REPLAY_ONLINE;
        if (r->f.kind == REPLAY_DAMAGED)
            continue;
        snprintf(r->f.style, sizeof r->f.style, "%s", i % 5 == 3 ? "PC DOS" : i % 9 == 7 ? "AMIGA 60" : "AMIGA");
        r->f.goals[0] = i * 5 % 7;
        r->f.goals[1] = i % 13 == 6 ? 11 : i * 3 % 5;
        if (r->f.kind != REPLAY_OFFLINE) {
            snprintf(r->f.player[i & 1], sizeof r->f.player[0], "PLAYER ONE");
            snprintf(r->f.player[!(i & 1)], sizeof r->f.player[0], "%s", kWho[(i * i + i / 3) % (3 + i % 12)]);
        }
        snprintf(r->f.team[0], sizeof r->f.team[0], "%s", kTeam[i % 6]);
        snprintf(r->f.team[1], sizeof r->f.team[1], "%s", kTeam[(i + 1 + i % 5) % 6]);
        snprintf(r->f.comp, sizeof r->f.comp, "%s", r->f.kind == REPLAY_OFFLINE ? "PREMIER LEAGUE" : "FRIENDLY");
    }
    s_all = made;
    s_numAll = !strcmp(s_fake, "empty") ? 0 : !strcmp(s_fake, "few") ? 5 : kMade;
}

static int32_t is_fake(const char *scene) { return s_fake && !strcmp(s_fake, scene); }

static void ready(void)                 /* the files are read: the list */
{
    s_busy = 0;
    s_numAll = ReplayFiles_List(&s_all);
    make_view();
    to_top();
}

static void matchReplays_OnInit(void)
{
    keep_colours(s_back, L_down + 1);
    for (int32_t i = 0; i < kRows; i++)
        s_rowBox[i] = at(L_row + i)->background;
    s_find[0] = 0;
    s_exact = s_show = s_style = s_busy = s_deleting = s_num = 0;
    s_fake = getenv("SWOS_REPLAYS_FAKE");
    if (s_fake && s_fake[0]) {
        fake_replays();
        if (is_fake("opponent")) {
            snprintf(s_find, sizeof s_find, "ALEX");
            s_exact = 1;
        }
        make_view();
        to_top();
        if (is_fake("delete")) {
            s_deleting = 1;
            SetCurrentEntry(L_row + 2);
        }
        if (is_fake("norow"))           /* (no match chosen: FILTER) */
            SetCurrentEntry(L_search);
        if (is_fake("busy")) {
            s_busy = 1;
            s_num = 0;
            snprintf(s_busyText, sizeof s_busyText, "READING REPLAYS  1204 / 5000");
            SetCurrentEntry(L_exit);
        }
        return;
    }
    s_fake = NULL;
    ReplayFiles_Begin();
    if (ReplayFiles_Step(150, s_busyText, sizeof s_busyText))
        ready();
    else {
        s_busy = 1;
        SetCurrentEntry(L_exit);
    }
}

static char s_goals[kRows][2][8];       /* the rows' goals, drawn by draw_goals */

/* The score as a cup's matches show it (diyCupMenu: the dash, each side's goals centred 9 pixels
 * from it): the dash in the middle of its cell (its text), the goals centred beside it as there, so
 * all three stand under each other whatever the digits' widths. */
static void ReplaysMenu_DrawGoals(MenuEntry *e, const char *one, const char *two)
{
    uint8_t *font = (uint8_t *)_charTables[((e->stringFlags & STR_FLAGS_MASK) >> 2) / 4];
    uint16_t colour = e->stringFlags & STR_COLOR_MASK, y;
    const int32_t mid = e->x + (e->dwWidth >> 1), off = 9;
    int32_t over;
    if (!one[0] || !font)
        return;
    if (!colour)
        colour = 2;
    over = (int16_t)e->dwHeight - *(uint16_t *)(font + CHARTABLE_CHARHEIGHT);
    y = (uint16_t)(e->y + (over == 1 ? 1 : over == 3 ? 2 : over >> 1));     /* (as the entry's text) */
    for (int32_t c = 0; c < 2; c++) {
        uint8_t *goals = (uint8_t *)(c ? two : one);
        /* (two digits: no nearer to the dash than beside it) */
        const int32_t least = (GetTextWidth((uint8_t *)"-", font) + GetTextWidth(goals, font)) / 2 + 1;
        const int32_t away = off > least ? off : least;
        DrawMenuTextCentered((uint16_t)(c ? mid + away : mid - away), y, colour, goals, font);
    }
}

static void draw_goals(MenuEntry *e)
{
    const int32_t i = (int32_t)(e - at(L_cell)) / 5;
    if (i >= 0 && i < kRows)
        ReplaysMenu_DrawGoals(e, s_goals[i][0], s_goals[i][1]);
}

static void matchReplays_OnDraw(void)
{
    static char title[80], date[kRows][12], one[kRows][44], two[kRows][44], info[200], info2[200];
    static char page[24];
    static const char *const kShown[] = { "", "ONLINE", "OFFLINE", "SWOS 2020" };
    int32_t most, cur, rows, onRow;

    if (s_busy && !s_fake && ReplayFiles_Step(30, s_busyText, sizeof s_busyText))
        ready();
    most = s_num ? (s_num - 1) / kRows * kRows : 0;     /* (the last page's first) */
    cur = ModApi_MenuCurrentEntry();

    s_top = s_top > most ? most : s_top < 0 ? 0 : s_top;
    rows = s_num - s_top < kRows ? s_num - s_top : kRows;
    onRow = cur >= L_row && cur < L_row + kRows;
    if (onRow && cur - L_row >= rows) {                 /* (its row went: the last one, or none) */
        cur = rows ? L_row + rows - 1 : L_search;
        SetCurrentEntry((uint16_t)cur);
        onRow = rows > 0;
    }
    if (onRow)
        s_chosen = s_top + cur - L_row;
    else if (s_chosen < s_top || s_chosen >= s_top + kRows)     /* (another page: its first) */
        s_chosen = s_top;
    if (s_chosen >= s_num)
        s_chosen = s_num ? s_num - 1 : 0;
    if (!s_num)
        s_deleting = 0;

    if (s_busy)
        snprintf(title, sizeof title, "MATCH REPLAYS");
    else if (s_deleting)
        snprintf(title, sizeof title, "SELECT A REPLAY TO DELETE");
    else
        snprintf(title, sizeof title, "%s (%d)%s%s%s%s%s%s",
                 (s_num && !s_find[0] && !s_show && !s_style ? "SELECT A REPLAY TO PLAY" : "MATCH REPLAYS"), (int)s_num, s_find[0] ? " - " : "", s_find,
             s_show ? " - " : "", s_show ? (kShown[s_show]) : "",
                 s_style ? " - " : "", s_style ? (kStyles[s_style]) : "");
    ReplaysMenu_Fit(L_header, title, sizeof title);
    ModApi_MenuText(L_header, title);
    for (int32_t i = 0; i < kRows; i++) {
        const int32_t cell = L_cell + 5 * i, row = L_row + i;
        const ReplayFile *r = i < rows ? &s_all[s_view[s_top + i]] : NULL;
        const int32_t marked = r && s_deleting && cur == row;    /* what is deleted */
        ModApi_MenuVisible(row, r != NULL);
        for (int32_t c = 0; c < 5; c++)
            ModApi_MenuVisible(cell + c, r != NULL);
        if (!r)
            continue;
        const uint16_t colour = row_colour(i, cur == row);
        date_text(r, date[i], sizeof date[i], "%Y-%m-%d");
        snprintf(one[i], sizeof one[i], "%.39s", side(r, 0));
        snprintf(two[i], sizeof two[i], "%.39s", side(r, 1));
        ReplaysMenu_Fit(cell + C_one, one[i], sizeof one[i]);
        ReplaysMenu_Fit(cell + C_two, two[i], sizeof two[i]);
        for (int32_t c = 0; c < 2; c++) {
            s_goals[i][c][0] = 0;
            if (r->f.kind != REPLAY_DAMAGED)
                snprintf(s_goals[i][c], sizeof s_goals[i][c], "%u", (unsigned)(r->f.goals[c] % 1000));
        }
        at(cell + C_score)->afterDrawCb = draw_goals;
        ModApi_MenuText(cell + C_date, date[i]);
        ModApi_MenuText(cell + C_one, one[i]);
        ModApi_MenuText(cell + C_score, "-");
        ModApi_MenuText(cell + C_two, two[i]);
        ModApi_MenuText(cell + C_kind, kind_text(r->f.kind));
        for (int32_t c = 0; c < 5; c++)
            at(cell + c)->stringFlags = (uint16_t)((at(cell + c)->stringFlags & ~STR_COLOR_MASK) |
                                                   (marked ? 2 : kind_colour(r->f.kind)));
        at(cell + C_score)->stringFlags &= 0x3FFF;    /* (the dash is the middle: draw_goals) */
        for (int32_t c = 0; c < 5; c++)
            ModApi_MenuColour(cell + c, colour ? colour : s_back[cell + c]);
        ModApi_MenuNav4(row, -1, arrow_beside(i, kRows, L_up, L_down, s_top > 0, s_top < most), i ? row - 1 : -1,
                        i + 1 < rows ? row + 1 : L_exit);
    }

    const char *style = "";              /* the chosen one's gameplay style: at the top, across from the page */
    info[0] = info2[0] = 0;
    if (s_busy)
        snprintf(info, sizeof info, "%s", s_busyText);
    else if (!s_num)
        snprintf(s_numAll ? info2 : info, sizeof info, "%s", s_find[0] || s_show || s_style ? "NO REPLAY LIKE THAT" : "NO REPLAYS YET");
    else if (onRow) {
        const ReplayFile *r = &s_all[s_view[s_chosen]];
        char when[24];
        date_text(r, when, sizeof when, "%Y-%m-%d %H:%M");
        if (r->f.kind == REPLAY_DAMAGED)
            snprintf(info, sizeof info, "%s", r->path);
        else
            snprintf(info, sizeof info, "%s V %s", r->f.team[0], r->f.team[1]);
        style = r->f.style;
        snprintf(info2, sizeof info2, "%s%s%s%s%s", when, r->f.comp[0] ? " " : "", r->f.comp,
                 r->f.round[0] ? ", " : "", r->f.round);
        ReplaysMenu_Fit(L_info, info, sizeof info);
        ReplaysMenu_Fit(L_info2, info2, sizeof info2);
    }
    ModApi_MenuText(L_info, info);          /* the teams; when, and in what */
    ModApi_MenuText(L_info2, info2);
    ModApi_MenuText(L_style, style);
    const int32_t filter = !onRow && !s_busy && s_numAll > 0;       /* (in the row's upper line, on none) */
    ModApi_MenuVisible(L_filterLabel, filter);
    ModApi_MenuVisible(L_filter, filter);
    ModApi_MenuText(L_filterLabel, "FILTER:");
    if (!s_typing) {
        static char shown[sizeof s_find];
        snprintf(shown, sizeof shown, "%s", s_find);
        ReplaysMenu_Fit(L_filter, shown, sizeof shown);
        ModApi_MenuText(L_filter, shown);
    }

    ModApi_MenuText(L_sort, s_oldest ? "OLDEST FIRST" : "NEWEST FIRST");
    ModApi_MenuVisible(L_sort, !s_busy);
    ModApi_MenuVisible(L_search, !s_busy);
    snprintf(page, sizeof page, "%d / %d", (int)(s_top / kRows + 1), (int)(most / kRows + 1));
    ModApi_MenuText(L_page, page);
    ModApi_MenuVisible(L_page, most > 0);
    show_arrows(L_up, L_down, s_top > 0, s_top < most);
    ModApi_MenuVisible(L_delete, s_num > 0);
    ModApi_MenuText(L_delete, s_deleting ? "DONE" : "DELETE");
    ModApi_MenuColour(L_delete, s_deleting ? kGreen : s_back[L_delete]);
    {
        const int32_t last = rows ? L_row + rows - 1 : -1, over = filter ? L_filter : last;
        ModApi_MenuNav4(L_filter, -1, s_top < most ? L_down : -1, last, L_search);
        ModApi_MenuNav4(L_exit, -1, L_sort, over, -1);
        ModApi_MenuNav4(L_sort, L_exit, L_search, over, -1);
        ModApi_MenuNav4(L_search, L_sort, s_num ? L_delete : -1, over, -1);
        ModApi_MenuNav4(L_delete, L_search, -1, s_top < most ? L_down : over, -1);
        ModApi_MenuNav4(L_up, L_row, -1, -1, s_top < most ? L_down : L_delete);
        ModApi_MenuNav4(L_down, over, -1, s_top > 0 ? L_up : -1, L_delete);
    }
}

static void again(void)                 /* the folders have changed: read them again, the place kept */
{
    const int32_t top = s_top;
    if (!s_fake) {
        ReplayFiles_Begin();
        while (!ReplayFiles_Step(1000, s_busyText, sizeof s_busyText)) {}
        s_numAll = ReplayFiles_List(&s_all);
    }
    make_view();
    s_top = top;
}

static void delete_row(const ReplayFile *r)
{
    static const char *const kYesNo[2] = { "YES", "NO" };
    char text[400], when[24];
    const char *file = strrchr(r->path, '/');       /* (its month's folder left out) */
    file = file ? file + 1 : r->path;
    date_text(r, when, sizeof when, "%Y-%m-%d %H:%M");
    if (r->f.kind == REPLAY_DAMAGED)                /* (who played is not known) */
        snprintf(text, sizeof text, "%s|%s", when, file);
    else
        snprintf(text, sizeof text, "%s|%s %d-%d %s|%s", when, side(r, 0), (int)r->f.goals[0], (int)r->f.goals[1],
                 side(r, 1), file);
    _fireResetFlag = 1;                 /* (the fire that led here is not the answer) */
    if (ModApi_ShowDialog("DELETE THIS REPLAY?", text, kYesNo, 2, 1) != 0 || s_fake)
        return;
    if (ReplayFiles_Delete(r->path) != 0) {
        ModApi_ShowError("IT CANNOT BE DELETED");
        return;
    }
    again();
}

static void matchReplays_Row(void)
{
    const int32_t i = s_top + ModApi_MenuCurrentEntry() - L_row;
    int32_t failed;
    if (i < 0 || i >= s_num)
        return;
    const ReplayFile *r = &s_all[s_view[i]];
    if (s_deleting) {
        delete_row(r);
        return;
    }
    if (s_fake)
        return;
    char path[1024];
    snprintf(path, sizeof path, "%s", r->path);
    DosReplay_ClearRpl();
    ReplayV2_Unload();
    failed = r->f.kind == REPLAY_SWOS2020 ? DosReplay_LoadRpl((uint8_t *)path) != 0
                                          : ReplayV2_Load((const uint8_t *)path) != 0;
    if (failed) {
        again();
        for (int32_t k = 0; k < s_numAll; k++)
            if (same(s_all[k].path, path)) {
                ModApi_ShowError("NOT A MATCH REPLAY");
                return;
            }
        ModApi_ShowError("THIS REPLAY IS NO LONGER THERE");
        return;
    }
    ShowHighlights();
    DosReplay_ClearRpl();
    ReplayV2_Unload();
}

static void matchReplays_Sort(void)
{
    s_oldest = !s_oldest;
    make_view();
    s_top = s_chosen = 0;
}

/* ---- FILTER ---- */

static void filter_by(const char *text)
{
    char find[sizeof s_find];
    size_t n;
    while (*text == ' ')
        text++;
    snprintf(find, sizeof find, "%s", text);
    for (n = strlen(find); n && find[n - 1] == ' '; )
        find[--n] = 0;
    if (same(find, s_find))
        return;
    snprintf(s_find, sizeof s_find, "%s", find);
    s_exact = 0;                        /* (a name typed is any with it, not a player picked) */
    make_view();
    s_top = s_chosen = 0;
}

static void filter_typed(const char *text)
{
    filter_by(text);
    DrawMenu();
}

/* The kind chosen in SEARCH stays. RETURN goes to the first one found, or stays in the field; a
 * click elsewhere takes the text too; ESC puts back what was shown before. */
static void matchReplays_Filter(void)
{
    static char text[21];
    char was[sizeof s_find];
    const int32_t wasExact = s_exact, wasTop = s_top, wasChosen = s_chosen;
    snprintf(was, sizeof was, "%s", s_find);
    snprintf(text, sizeof text, "%s", s_find);
    s_typing = 1;
    InputText_OnTyped(filter_typed);
    const int32_t typed = ModApi_MenuInputText(L_filter, text, (int32_t)sizeof text - 1);
    InputText_OnTyped(NULL);
    s_typing = 0;
    _fireResetFlag = 1;                 /* (that RETURN is not the row's too) */
    if (typed) {
        if (strncmp(was, text, sizeof text - 1) != 0 || !same(was, s_find))
            filter_by(text);
        SetCurrentEntry((uint16_t)(s_num && !InputText_EndedByClick() ? L_row : L_filter));
    } else if (!same(was, s_find)) {
        snprintf(s_find, sizeof s_find, "%s", was);
        s_exact = wasExact;
        make_view();
        s_top = wasTop;
        s_chosen = wasChosen;
    }
}

/* DELETE: choosing a row deletes it instead of showing it, one after another, until DELETE is
 * pressed again. */
static void matchReplays_Delete(void)
{
    s_deleting = !s_deleting && s_num > 0;
    if (s_deleting)
        SetCurrentEntry((uint16_t)(L_row + (s_chosen >= s_top && s_chosen < s_top + kRows ? s_chosen - s_top : 0)));
}

static void matchReplays_Up(void)   { s_top -= kRows; }
static void matchReplays_Down(void) { s_top += kRows; }

/* ---- SEARCH ---- */

typedef struct { const char *name; int32_t games; } Player;
static Player *s_players;
static int32_t s_numPlayers, s_playersTop, s_newShow, s_newStyle;
static int32_t s_nothing;              /* the last search found none: said under the text */
static const char *s_own;              /* the player himself, NULL when it cannot be told */
static char    s_newFind[40];

static int by_name(const void *a, const void *b) { return strcmp(((const Player *)a)->name, ((const Player *)b)->name); }

static int by_games(const void *a, const void *b)
{
    const Player *x = a, *y = b;
    return x->games != y->games ? y->games - x->games : strcmp(x->name, y->name);
}

/* Everybody in the matches of a kind (SHOW_*) and style, those met most first, but the player himself. Who is in
 * most of all the replays is he (the name set now would miss the matches played under another). */
static void count_players(int32_t show, int32_t style)
{
    int32_t n = 0, games = 0;
    free(s_players);
    s_numPlayers = s_playersTop = 0;
    s_players = (Player *)malloc(((size_t)s_numAll * 2 + 1) * sizeof *s_players);
    if (!s_players)
        return;
    for (int32_t i = 0; i < s_numAll; i++) {
        if (!is_kind(&s_all[i], show, style) || is_copy(&s_all[i]) || !s_all[i].f.player[0][0] || !s_all[i].f.player[1][0])
            continue;
        games++;
        for (int32_t k = 0; k < 2; k++) {
            if (s_own && same(s_all[i].f.player[k], s_own))
                continue;
            s_players[n].name = s_all[i].f.player[k];
            s_players[n++].games = 1;
        }
    }
    if (n)
        qsort(s_players, (size_t)n, sizeof *s_players, by_name);
    for (int32_t i = 0; i < n; i++)
        if (s_numPlayers && same(s_players[s_numPlayers - 1].name, s_players[i].name))
            s_players[s_numPlayers - 1].games++;
        else
            s_players[s_numPlayers++] = s_players[i];
    if (s_numPlayers)
        qsort(s_players, (size_t)s_numPlayers, sizeof *s_players, by_games);
    if (show == SHOW_ALL && !style && !s_own && s_numPlayers > 2 && s_players[0].games * 2 > games &&
        s_players[0].games > s_players[1].games) {
        s_own = s_players[0].name;
        memmove(s_players, s_players + 1, (size_t)--s_numPlayers * sizeof *s_players);
    }
}

static uintptr_t s_hint;                    /* the menu's own text there */

static void searchReplays_OnInit(void)
{
    keep_colours(s_searchBack, S_search + 1);
    if (!s_all && getenv("SWOS_REPLAYS_FAKE")) {        /* (this menu alone, for its picture) */
        s_fake = getenv("SWOS_REPLAYS_FAKE");
        fake_replays();
        if (is_fake("filter")) {
            snprintf(s_find, sizeof s_find, "BRAZIL");
            s_show = SHOW_ONLINE;
        }
    }
    s_own = NULL;
    count_players(SHOW_ALL, 0);
    s_newShow = s_show;
    s_newStyle = s_style;
    if (s_newShow != SHOW_ALL || s_newStyle)
        count_players(s_newShow, s_newStyle);
    snprintf(s_newFind, sizeof s_newFind, "%s", s_find);
    s_nothing = 0;
    s_hint = at(S_textLabel)->fg;
    SetCurrentEntry((uint16_t)(s_numPlayers ? S_player : S_text));
}

/* The one of the `n` entries `of` that is nearest to `from` in height (-1: none). */
static int32_t beside(int32_t from, const int32_t *of, int32_t n)
{
    int32_t best = -1, least = 0;
    for (int32_t i = 0; i < n; i++) {
        const int32_t d = abs((int16_t)at(of[i])->y * 2 + at(of[i])->dwHeight
                              - (int16_t)at(from)->y * 2 - at(from)->dwHeight);
        if (best < 0 || d < least) {
            best = of[i];
            least = d;
        }
    }
    return best;
}

static void searchReplays_OnDraw(void)
{
    static char page[24], label[40], name[kPlayers][44], games[kPlayers][12];
    const int32_t most = s_numPlayers ? (s_numPlayers - 1) / kPlayers * kPlayers : 0;    /* (the last page's first) */
    int32_t rows, last, kind[kShowKinds], row[kPlayers];

    s_playersTop = s_playersTop > most ? most : s_playersTop < 0 ? 0 : s_playersTop;
    rows = s_numPlayers - s_playersTop < kPlayers ? s_numPlayers - s_playersTop : kPlayers;
    last = rows ? S_player + rows - 1 : -1;
    snprintf(label, sizeof label, "%s (%d)", (s_own ? "YOUR OPPONENTS" : "PLAYERS"), (int)s_numPlayers);
    ModApi_MenuText(S_playersLabel, label);
    ModApi_MenuText(S_text, s_newFind);
    ModApi_MenuText(S_textLabel, s_nothing ? "NO REPLAY LIKE THAT" : (const char *)s_hint);
    /* (the chosen one's colour: the first one's "state_colors", "selected") */
    for (int32_t i = 0; i < kShowKinds; i++)
        ModApi_MenuColour(S_kind + i, i == s_newShow ? kGold
                                                     : s_searchBack[S_kind + i]);
    ModApi_MenuText(S_style, kStyles[s_newStyle]);
    for (int32_t i = 0; i < kShowKinds; i++) {       /* the kinds from the top down, as the menu places them */
        int32_t j = i;
        for (; j && (int16_t)at(kind[j - 1])->y > (int16_t)at(S_kind + i)->y; j--)
            kind[j] = kind[j - 1];
        kind[j] = S_kind + i;
    }
    for (int32_t i = 0; i < kPlayers; i++) {
        const int32_t e = S_player + i;
        ModApi_MenuVisible(e, i < rows);
        ModApi_MenuVisible(S_games + i, i < rows);
        if (i >= rows)
            continue;
        snprintf(name[i], sizeof name[i], "%s", s_players[s_playersTop + i].name);
        ReplaysMenu_Fit(e, name[i], sizeof name[i]);
        snprintf(games[i], sizeof games[i], "%d", (int)s_players[s_playersTop + i].games);
        ModApi_MenuText(e, name[i]);
        ModApi_MenuText(S_games + i, games[i]);
        ModApi_MenuNav4(e, i ? beside(e, kind, kShowKinds) : S_text,
                        arrow_beside(i, kPlayers, S_up, S_down, s_playersTop > 0, s_playersTop < most), i ? e - 1 : -1, i + 1 < rows ? e + 1 : S_search);
    }
    show_arrows(S_up, S_down, s_playersTop > 0, s_playersTop < most);
    snprintf(page, sizeof page, "%d / %d", (int)(s_playersTop / kPlayers + 1), (int)(most / kPlayers + 1));
    ModApi_MenuText(S_page, page);
    ModApi_MenuVisible(S_page, most > 0);
    ModApi_MenuNav4(S_text, -1, rows ? S_player : -1, -1, kind[0]);
    for (int32_t i = 0; i < rows; i++)
        row[i] = S_player + i;
    for (int32_t i = 0; i < kShowKinds; i++)
        ModApi_MenuNav4(kind[i], -1, beside(kind[i], row, rows), i ? kind[i - 1] : S_text, i < kShowKinds - 1 ? kind[i + 1] : S_exit);
    ModApi_MenuNav4(S_up, S_player, -1, -1, s_playersTop < most ? S_down : S_search);
    ModApi_MenuNav4(S_down, last, -1, s_playersTop > 0 ? S_up : -1, S_search);
    ModApi_MenuNav4(S_exit, -1, S_style, kind[kShowKinds - 1], -1);
    ModApi_MenuNav4(S_style, S_exit, S_all, kind[kShowKinds - 1], -1);
    ModApi_MenuNav4(S_all, S_style, S_search, kind[kShowKinds - 1], -1);
    ModApi_MenuNav4(S_search, S_all, -1, rows ? last : kind[kShowKinds - 1], -1);
}

/* The list shows what is found; when that is nothing it stays as it was, and this screen up. */
static void search(const char *text, int32_t exact, int32_t showKind, int32_t style)
{
    char was[sizeof s_find];
    const int32_t wasExact = s_exact, wasShow = s_show, wasStyle = s_style, wasTop = s_top, wasChosen = s_chosen;
    snprintf(was, sizeof was, "%s", s_find);
    snprintf(s_find, sizeof s_find, "%s", text);
    s_exact = exact;
    s_show = showKind;
    s_style = style;
    make_view();
    s_nothing = !s_num && (s_find[0] || s_show || s_style);
    if (s_nothing) {
        snprintf(s_find, sizeof s_find, "%s", was);
        s_exact = wasExact;
        s_show = wasShow;
        s_style = wasStyle;
        make_view();
        s_top = wasTop;
        s_chosen = wasChosen;
        SetCurrentEntry(S_text);
        return;
    }
    s_top = s_chosen = 0;
    SetExitMenuFlag();
}

static void searchReplays_Now(void)    { search(s_newFind, s_exact && same(s_newFind, s_find), s_newShow, s_newStyle); }

/* (RETURN after the text searches at once, TAB goes on to the kinds, the text kept; ESC leaves the
 * text as it was, and this screen up) */
static void searchReplays_Text(void)
{
    extern int32_t InputText_EndedByTab(void);
    s_nothing = 0;
    if (!ModApi_MenuInputText(S_text, s_newFind, 30))
        return;
    _fireResetFlag = 1;                 /* (that RETURN is not the list's too) */
    if (InputText_EndedByTab()) {
        SetCurrentEntry((uint16_t)at(S_text)->downEntry);
        return;
    }
    searchReplays_Now();
}
static void searchReplays_Kind(void)            /* (the players of such matches) */
{
    s_newShow = ModApi_MenuCurrentEntry() - S_kind;
    s_nothing = 0;
    count_players(s_newShow, s_newStyle);
}
static void searchReplays_Style(void)           /* (the next one there are replays of, then ALL) */
{
    int32_t found = 0;
    while (!found && ++s_newStyle < kNumStyles)
        for (int32_t i = 0; i < s_numAll && !found; i++)
            found = !strcmp(s_all[i].f.style, kStyles[s_newStyle]);
    if (!found)
        s_newStyle = 0;
    s_nothing = 0;
    count_players(s_newShow, s_newStyle);
}
static void searchReplays_Player(void)
{
    const int32_t i = s_playersTop + ModApi_MenuCurrentEntry() - S_player;
    if (i >= 0 && i < s_numPlayers)
        search(s_players[i].name, 1, s_newShow, s_newStyle);
}
/* Up on the first row or down on the last one (menu_system.c MenuSystem_ScrollAtEdge asks): the page
 * before or after, the cursor on its last or first row. 1 when it did; at the list's end the cursor
 * goes on as ever. */
static int32_t ReplaysMenu_Turn(int32_t *top, int32_t total, int32_t n, int32_t row, int32_t down)
{
    if (ModApi_MenuCurrentEntry() != row + (down ? n - 1 : 0) || (down ? *top + n >= total : *top <= 0))
        return 0;
    *top = down ? *top + n : *top > n ? *top - n : 0;
    SetCurrentEntry((uint16_t)(row + (down ? 0 : n - 1)));
    return 1;
}

int32_t ReplaysMenu_ScrollAtEdge(int32_t down)
{
    extern uint8_t _currentMenu[];
    const MenuVoidFn drawn = ((const Menu *)_currentMenu)->onDraw;
    return drawn == matchReplays_OnDraw ? ReplaysMenu_Turn(&s_top, s_num, kRows, L_row, down)
         : drawn == searchReplays_OnDraw ? ReplaysMenu_Turn(&s_playersTop, s_numPlayers, kPlayers, S_player, down)
         : 0;
}

static void searchReplays_Up(void)     { s_playersTop -= kPlayers; }
static void searchReplays_Down(void)   { s_playersTop += kPlayers; }
static void searchReplays_All(void)    { search("", 0, SHOW_ALL, 0); }

static void matchReplays_Search(void)
{
    ModApi_ShowMenu("openswos/searchReplaysMenu");
    SetCurrentEntry((uint16_t)(s_num ? L_row : L_search));
}

/* ---- */

static void ReplaysMenu_Register(void)
{
    static const MenuSymbol kHandlers[] = {
#define H(f) { #f, (void *)f, SYM_FUNC }
        H(matchReplays_OnInit), H(matchReplays_OnDraw), H(matchReplays_Row), H(matchReplays_Sort),
        H(matchReplays_Search), H(matchReplays_Delete), H(matchReplays_Up), H(matchReplays_Down),
        H(matchReplays_Filter),
        H(searchReplays_OnInit), H(searchReplays_OnDraw), H(searchReplays_Text), H(searchReplays_Kind),
        H(searchReplays_Player), H(searchReplays_Up), H(searchReplays_Down), H(searchReplays_All),
        H(searchReplays_Now), H(searchReplays_Style),
#undef H
    };
    static int32_t done;
    if (!done)
        MenuJson_RegisterSymbols(kHandlers, (int)(sizeof kHandlers / sizeof kHandlers[0]));
    done = 1;
}

void ReplaysMenu_Show(void)
{
    ReplaysMenu_Register();
    ModApi_ShowMenu("openswos/matchReplaysMenu");
    ReplayFiles_End();
    s_all = NULL;
    s_numAll = s_busy = 0;
    free(s_view);
    free(s_players);
    s_view = NULL;
    s_players = NULL;
    s_num = s_numPlayers = 0;
}
