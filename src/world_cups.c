/*
 * world_cups.c -- a world's national cups as the SWOS 96/97 Mod's packs have them
 * (include/world_cups.h; docs/WORLD_2026_27.md, phase 4).
 */
#include "ic2026.h"
#include "game_types.h"
#include "uefa_coef.h"
#include "conti_season.h"
#include "world_playoff.h"
#include "swos_types.h"
#include "world_cups.h"
#include "league_playoffs.h"   /* (the rules library: swosrules.h) */
#include "world_cupd.h"
#include "world_supercup.h"
#include "endian_helpers.h"
#include "league_groups.h"

extern void *_competitionsTable[];
extern DIYCompetitionEx _diyCompetitionStart;
extern TeamFileEx _careerTeam;
extern uint8_t _diyLeagueSeasonStateTable[];
extern uint16_t _teamsCountryNumbers[];
extern void Comp_Register(Competition *c);
extern void DIY_ShuffleTeamGridPairs(void);
extern uint16_t _internationalAutoAdvanceFlag;
extern void SaveSelectedTeams(void);
extern void RestoreSelectedTeams(void);
extern void Career_AutoAdvanceCupCompetitionFromRecord(uint8_t *record);

/* The world cup a record is (0: none, or 96/97's). */
static const WorldCup *cup_of(const uint8_t *record)
{
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++)
        if ((const uint8_t *)cups[i].record == record)
            return &cups[i];
    return 0;
}

/* The world cup under way in the DIY competition, by its id. */
static const WorldCup *cup_under_way(void)
{
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    const uint8_t id = (uint8_t)_diyCompetitionStart.base.field_2E;
    for (int32_t i = 0; i < count; i++)
        if ((uint8_t)((const Competition *)cups[i].record)->compId == id)
            return &cups[i];
    return 0;
}

/* The round to come's ties, by club (the team file's ordinals), for the log. */
static void log_round(const char *what, int32_t ties)
{
    const DIYCompetitionEx *x = &_diyCompetitionStart;
    const uint8_t *grid = x->teamGridPairings;
    SWOS_DBG("[world-cup] %u %s:", (unsigned)(uint8_t)x->base.field_2E, what);
    for (int32_t k = 0; k < ties && k < 32; k++)
        SWOS_DBG(" %u-%u", (unsigned)(BE_READ_U16(&x->cupTeamIds[grid[2 * k]]) & 0xFF),
                 (unsigned)(BE_READ_U16(&x->cupTeamIds[grid[2 * k + 1]]) & 0xFF));
    SWOS_DBG("\n");
}

WorldCupsState g_worldCups;

void WorldCups_Reset(void)
{
    uint8_t *p = (uint8_t *)&g_worldCups;
    for (uint32_t i = 0; i < sizeof g_worldCups; i++)
        p[i] = 0;
}

void WorldCups_SeasonEnded(void)
{
    if (g_worldCups.seasons < 255)
        g_worldCups.seasons++;
}

/* The world's first season (to its season end's background cups): the real draw. */
static int32_t first_season(void)
{
    return g_worldCups.seasons == 0;
}

/* Each cup's real list (its record's, as installed: the first season's). */
#define WORLD_CUPS_MAX 128
#define WORLD_CUP_CLUBS 64
static TeamId s_real[WORLD_CUPS_MAX][WORLD_CUP_CLUBS];

static int32_t cup_index(const WorldCup *c)
{
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    return (int32_t)(c - cups);
}

/* A division's level among the country's levels of groups (Serie C's three groups: one). */
static int32_t level_of(const LeagueGroups *lg, int32_t division)
{
    for (int32_t i = 0; lg && i < lg->levels; i++)
        if (division >= lg->level[i].first && division < lg->level[i].first + lg->level[i].groups)
            return i;
    return division;
}

/* This season's clubs of a cup (the rules library's sr_cup_entrants: gplay.c cf_build, CF_SEED 1):
 * 0 when it plays the real list (the first season; a division with fewer clubs than its quota). */
static int32_t build(const WorldCup *c, TeamId *out)
{
    const LeagueGroups *lg = LeagueGroups_ForCountry(c->country);
    if (!lg) {
        /* a classic world's country without groups (Europe 1984-85): its clubs, a division its
         * level -- unless a cup-only club plays (255): the Mod keeps that cup's real list */
        lg = World_CupClubs(c->country);
        for (int32_t g = 0; lg && g < c->groups; g++)
            if (c->quota[g][0] == 255)
                lg = 0;
    }
    const int32_t ranked = g_worldCups.placesCountry == c->country &&
                           (uint8_t)(g_worldCups.placesSeason + 1) == g_worldCups.seasons;
    static uint16_t slot[WORLD_SLOTS];          /* (slots: include/world.h) */
    static uint8_t division[WORLD_SLOTS];
    sr_quota q[LEAGUE_MAX_DIVISIONS];
    uint8_t level[LEAGUE_MAX_DIVISIONS];
    uint16_t list[SR_CUP_CLUBS];
    int32_t career = -1, n;
    if (first_season() || !lg || !c->groups || c->groups > LEAGUE_MAX_DIVISIONS || lg->clubs > WORLD_SLOTS)
        return 0;
    for (int32_t g = 0; g < c->groups; g++) {
        q[g].division = c->quota[g][0]; q[g].clubs = c->quota[g][1]; q[g].byes = c->quota[g][2];
    }
    for (int32_t d = 0; d < LEAGUE_MAX_DIVISIONS; d++)
        level[d] = (uint8_t)level_of(lg, d);
    /* the clubs this season (their base, moved by the league's table) */
    for (int32_t i = 0; i < lg->clubs; i++) {
        const LeagueGroupClub *k = &lg->club[i];
        const uint16_t glob = (uint16_t)(_teamsCountryNumbers[c->country] + k->slot);
        slot[i] = k->slot;
        division[i] = (uint8_t)(k->base + (int8_t)_diyLeagueSeasonStateTable[glob]);
    }
    if (World_FileCountry(_careerTeam.team.countryNumber) == c->country)    /* the career club first */
        career = World_Slot(_careerTeam.team.countryNumber, _careerTeam.team.teamOrdinal);
    n = sr_cup_entrants(q, c->groups, c->n, lg->clubs, slot, division, ranked ? g_worldCups.place : 0, level,
                        career, list);
    for (int32_t k = 0; k < n && k < WORLD_CUP_CLUBS; k++) {
        const uint16_t w = World_SlotTeam(c->country, list[k]);
        out[k].countryNumber = (uint8_t)(w >> 8);
        out[k].teamOrdinal = (uint8_t)w;
    }
    return n;
}

/* The country's divisions as the cups see them: its groups, else its cup clubs' (0: a division its
 * level). */
static const LeagueGroups *cup_groups(uint8_t country)
{
    const LeagueGroups *lg = LeagueGroups_ForCountry(country);
    return lg ? lg : World_CupClubs(country);
}

/* A cup's levels (its quotas' divisions'): the lowest and the highest; hi -1 none. */
static void cup_levels(const WorldCup *c, int32_t *lo, int32_t *hi)
{
    const LeagueGroups *lg = cup_groups(c->country);
    *lo = 99;
    *hi = -1;
    for (int32_t g = 0; g < c->groups; g++) {     /* (level_of: no groups, the division) */
        const int32_t lv = level_of(lg, c->quota[g][0]);
        if (lv < *lo) *lo = lv;
        if (lv > *hi) *hi = lv;
    }
}

/* A cup a club of `level` plays when the list leaves it out (Playa, 2026-11-17, every country
 * checked with SWOS_TEST_CUP_ENTRY): a level between the cup's own (the EFL Cup's Championship:
 * its real last 16 had none), or the one just below a cup that is the whole country's, from the top
 * (the FA Cup's League Two, the Scottish League Cup's League Two, Copa Argentina's second level)
 * -- not a league cup of the top flight alone (the Taca da Liga) --, unless that level has a lower
 * league's own cup (Serie C its Coppa Italia Serie C: not the
 * Coppa Italia), and never a lower league's own cup above it (the Coppa Serie C is not Inter's). */
static int32_t cup_open_to(const WorldCup *c, int32_t level)
{
    int32_t lo, hi;
    cup_levels(c, &lo, &hi);
    if (level < 0 || hi < 0)
        return 0;
    if (level >= lo && level <= hi)
        return 1;
    if (lo != 0 || level != hi + 1)
        return 0;
    if (c->slot == 2 && hi == 0)
        return 0;                       /* (a league cup of the top flight alone: the Taca da Liga, 2026-27's) */
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++) {
        int32_t l2, h2;
        if (cups[i].country != c->country || &cups[i] == c)
            continue;
        cup_levels(&cups[i], &l2, &h2);
        if (l2 > 0 && level >= l2 && level <= h2)
            return 0;                   /* (its own cup) */
    }
    return 1;
}

/* A club's level this season (its league's moves), -1 not known. */
static int32_t club_level(uint8_t country, TeamId t)
{
    const LeagueGroups *lg = cup_groups(country);
    if (!lg)
        return -1;
    const int32_t slot = World_Slot(t.countryNumber, t.teamOrdinal);
    for (int32_t i = 0; i < lg->clubs; i++)
        if (lg->club[i].slot == slot) {
            const uint16_t glob = (uint16_t)(_teamsCountryNumbers[country] + slot);
            return level_of(lg, lg->club[i].base + (int8_t)_diyLeagueSeasonStateTable[glob]);
        }
    return -1;
}

/* The cup's clubs this season, in its record's order (round 1's, then the byes). The career
 * club plays its country's cups whatever its division, as the original's (career_teams.c
 * fillCupTeamSelectionFromFile: the career club first, then the rest) -- a cup open to its
 * division (below) -- one the list leaves out takes the place of round 1's club from the lowest
 * division (the last of them) -- a League Two
 * club in the FA Cup and the EFL Cup (Playa, 2026-11-17: Gillingham; the Mod's lists start at the
 * cups' 64 / 16 clubs, its quotas the divisions above). */
static const TeamId *entrants(const WorldCup *c)
{
    extern uint16_t _gameType;
    static TeamId list[WORLD_CUP_CLUBS];
    const int32_t i = cup_index(c);
    const TeamId *got;
    if (build(c, list))
        got = list;
    else
        got = i < WORLD_CUPS_MAX ? s_real[i] : comp_team_seed_list((Competition *)c->record);
    if (_gameType != 4 || World_FileCountry(_careerTeam.team.countryNumber) != c->country || c->n < 2 ||
        c->n > WORLD_CUP_CLUBS)
        return got;
    for (int32_t k = 0; k < c->n; k++)
        if (got[k].countryNumber == _careerTeam.team.countryNumber && got[k].teamOrdinal == _careerTeam.team.teamOrdinal)
            return got;
    {   /* ... only a cup open to its division (cup_open_to) */
        TeamId me;
        me.countryNumber = _careerTeam.team.countryNumber;
        me.teamOrdinal = _careerTeam.team.teamOrdinal;
        extern uint16_t _currentDivisionIndex;      /* (the career club's league's division) */
        int32_t mine = club_level(c->country, me);
        if (mine < 0)
            mine = level_of(cup_groups(c->country), (int32_t)_currentDivisionIndex);
        if (!cup_open_to(c, mine))
            return got;
    }
    if (got != list)
        for (int32_t k = 0; k < c->n; k++)
            list[k] = got[k];
    const int32_t r1 = c->ties > 0 && c->ties * 2 <= c->n ? c->ties * 2 : c->n;
    int32_t at = r1 - 1, low = -2;
    for (int32_t k = 0; k < r1; k++) {
        const int32_t lv = club_level(c->country, list[k]);
        if (lv >= low) {
            low = lv;
            at = k;
        }
    }
    list[at].countryNumber = _careerTeam.team.countryNumber;
    list[at].teamOrdinal = _careerTeam.team.teamOrdinal;
    return list;
}

int32_t WorldCups_Plays(const uint8_t *record)
{
    const WorldCup *c = cup_of(record);
    if (!c)
        return 1;
    const TeamId *list = entrants(c);
    for (int32_t i = 0; i < c->n; i++)
        if (list[i].countryNumber == _careerTeam.team.countryNumber &&
            list[i].teamOrdinal == _careerTeam.team.teamOrdinal)
            return 1;
    return 0;
}

void WorldCups_KeepPlace(uint8_t country, uint16_t division, uint16_t team, uint8_t place)
{
    int32_t count = 0, ours = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++)
        if (cups[i].country == country)
            ours = 1;
    if (!ours || World_FileCountry((uint8_t)(team >> 8)) != country)
        return;
    if (g_worldCups.placesCountry != country || g_worldCups.placesSeason != g_worldCups.seasons) {
        for (int32_t i = 0; i < WORLD_SLOTS; i++)
            g_worldCups.place[i] = 0;
        g_worldCups.placesCountry = country;
        g_worldCups.placesSeason = g_worldCups.seasons;
    }
    g_worldCups.place[World_Slot((uint8_t)(team >> 8), (uint8_t)team)] = (uint8_t)((place > 31 ? 31 : place) |
                                               level_of(LeagueGroups_ForCountry(country), division) << 5);
}

/* Each world country's own table (its 96/97 one has no room for a cup it lacked): its
 * leagues as they were, -2, its national cup, its league cup, -1. */
#define WORLD_CUP_COUNTRIES 96
static Competition *s_tables[WORLD_CUP_COUNTRIES][12];
static uint8_t s_tableCountry[WORLD_CUP_COUNTRIES];
static int32_t s_tables_n;

static Competition **own_table(uint8_t country)
{
    for (int32_t i = 0; i < s_tables_n; i++)
        if (s_tableCountry[i] == country)
            return s_tables[i];
    if (s_tables_n >= WORLD_CUP_COUNTRIES)
        return 0;
    Competition **old = (Competition **)_competitionsTable[country], **t = s_tables[s_tables_n];
    int32_t k = 0;
    while (old && (intptr_t)old[k] != -1 && k < 11) {
        t[k] = old[k];
        k++;
    }
    t[k] = (Competition *)(intptr_t)-1;
    s_tableCountry[s_tables_n++] = country;
    _competitionsTable[country] = t;
    return t;
}

void WorldCups_Install(void)
{
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++) {
        Competition **tbl = own_table(cups[i].country);
        int32_t sep = 0, end;
        if (!tbl)
            continue;
        while ((intptr_t)tbl[sep] != -2)
            sep++;
        for (end = sep + 1; (intptr_t)tbl[end] != -1; end++)
            ;
        /* [leagues, -2, national cup, league cup, -1] */
        if (sep + cups[i].slot >= end) {
            if (end < sep + cups[i].slot)
                continue;                       /* (a league cup without a national cup: none) */
            tbl[sep + cups[i].slot + 1] = (Competition *)(intptr_t)-1;
        }
        tbl[sep + cups[i].slot] = (Competition *)cups[i].record;
        Comp_Register((Competition *)cups[i].record);
        const TeamId *list = comp_team_seed_list((Competition *)cups[i].record);
        for (int32_t k = 0; i < WORLD_CUPS_MAX && k < cups[i].n && k < WORLD_CUP_CLUBS; k++)
            s_real[i][k] = list[k];
    }
    World_SyncSecondFiles();            /* (a second team file's clubs: their country's tables) */
}

uint16_t WorldCups_Entrants(const uint8_t *record, uint16_t count)
{
    const WorldCup *c = cup_of(record);
    if (!c)
        return count;
    /* this season's clubs into the record, where the loader reads them */
    const TeamId *list = entrants(c);
    TeamId *seeds = comp_team_seed_list((Competition *)record);
    SWOS_DBG("[world-cup] %u's clubs (season %u):", (unsigned)(uint8_t)((const Competition *)record)->compId,
             (unsigned)g_worldCups.seasons);
    for (int32_t k = 0; k < c->n; k++) {
        seeds[k] = list[k];
        SWOS_DBG(" %u", (unsigned)list[k].teamOrdinal);
    }
    SWOS_DBG("\n");
    return c->n;
}

#ifdef SWOS_SDL_BUILD
#include <stdio.h>
/* SWOS_TEST_CUP_ENTRY=1 (frontend.c, after the world's install): every world cup and, per division
 * of its country's league, whether a career club there plays it (in: the cup's own levels; added:
 * below them, the cup the whole country's; out) -- cup_open_to, as entrants decides it. */
void WorldCups_EntryReport(void)
{
    extern void *_countriesTable[];
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    printf("[cup-entry] %d cups\n", (int)count);
    for (int32_t i = 0; i < count; i++) {
        const WorldCup *c = &cups[i];
        const CompetitionCup *rec = (const CompetitionCup *)c->record;
        const uint8_t *ce = (const uint8_t *)_countriesTable[c->country];
        Competition **tab = (Competition **)_competitionsTable[c->country];
        const CompetitionLeague *lg = tab && (intptr_t)tab[0] != -1 && (intptr_t)tab[0] != -2 && tab[0] &&
                                      tab[0]->type == 0 ? (const CompetitionLeague *)tab[0] : 0;
        char **names = lg ? comp_name_table((Competition *)lg) : 0;
        printf("[cup-entry] %-14s %-34s levels", ce ? (const char *)ce + 1 : "?", rec->name[0] ? rec->name[0] : "?");
        for (int32_t g = 0; g < c->groups; g++)
            printf(" %d", (int)level_of(cup_groups(c->country), c->quota[g][0]));
        printf("\n");
        for (int32_t d = 0; lg && d < lg->header.divisionsCount && d < LEAGUE_MAX_DIVISIONS; d++) {
            const int32_t lv = level_of(cup_groups(c->country), d);
            int32_t in = 0;
            for (int32_t g = 0; g < c->groups; g++)
                in |= level_of(cup_groups(c->country), c->quota[g][0]) == lv;
            printf("[cup-entry]     div %d (level %d) %-28s %s\n", (int)d, (int)lv,
                   names && names[2 * d] ? names[2 * d] : "?", in ? "in" : cup_open_to(c, lv) ? "ADDED" : "out");
        }
    }
    fflush(stdout);
}
#endif

void WorldCups_Padded(const uint8_t *record)
{
    const WorldCup *c = cup_of(record);
    uint16_t *ids = _diyCompetitionStart.cupTeamIds;
    if (!c)
        return;
    for (int32_t i = c->n; i < ((const CompCupHeader *)record)->teams; i++)
        ids[i] = ids[0];                        /* (BE pairs: copied as they are) */
}

void WorldCups_CupMade(const uint8_t *record)
{
    const WorldCup *c = cup_of(record);
    DIYCompetitionEx *x = &_diyCompetitionStart;
    uint8_t *grid = x->teamGridPairings;
    if (!c)
        return;
    if (!first_season()) {
        /* a later season's draw: round 1's clubs only (lib97 nc_bye), the byes wait */
        const int16_t pairs = x->base.matchPairsPerRound;
        x->base.matchPairsPerRound = c->ties;
        DIY_ShuffleTeamGridPairs();
        x->base.matchPairsPerRound = pairs;
    }
    if (c->ties * 2 == c->n)
        return;
    /* the real ties first, as listed; then each waiting club's tie with itself */
    const int32_t pairs = x->base.matchPairsPerRound;
    for (int32_t k = c->ties; k < pairs; k++) {
        int32_t e = 2 * c->ties + (k - c->ties);
        if (e >= c->n)
            e = c->n - 1;                       /* (a bracket wider than its clubs: never) */
        grid[2 * k] = grid[2 * k + 1] = (uint8_t)e;
    }
    x->base.totalMatchesInRound = c->ties;
    log_round("round 1", c->ties);
}

void WorldCups_ArrangeNextRound(void)
{
    const WorldCup *c = cup_under_way();
    DIYCompetitionEx *x = &_diyCompetitionStart;
    const int32_t played = x->base.currentRoundIndex;   /* (the round just played) */
    if (!c || !first_season() || played + 1 >= c->rounds)
        return;
    /* the draw undone: the winners as gathered, tie by tie (DIY_ReorderTeamGridByOrderList
     * put them in teamShuffleOrder's order) */
    uint8_t *grid = x->teamGridPairings, w[64];
    const int32_t n = x->base.matchPairsPerRound;
    for (int32_t i = 0; i < n && i < 64; i++)
        w[x->teamShuffleOrder[i]] = grid[i];
    for (int32_t i = 0; i < n && i < 64; i++)
        grid[i] = w[i];
    if (played == 0 && c->order1) {             /* (round 1's winners to their bracket places) */
        for (int32_t i = 0; i < n && i < 64; i++)
            w[c->order1[i]] = grid[i];
        for (int32_t i = 0; i < n && i < 64; i++)
            grid[i] = w[i];
    }
    const uint16_t flips = c->flips[played];
    for (int32_t k = 0; 2 * k + 1 < n; k++)
        if (flips & (1u << k)) {
            const uint8_t t = grid[2 * k];
            grid[2 * k] = grid[2 * k + 1];
            grid[2 * k + 1] = t;
        }
    log_round("the next round (the real bracket)", n / 2);
}

static int32_t lists(const WorldCup *c, uint16_t team)
{
    const TeamId *list = comp_team_seed_list((Competition *)c->record);
    for (int32_t i = 0; i < c->n; i++)
        if (PACK_BE_U16(list[i].countryNumber, list[i].teamOrdinal) == team)
            return 1;
    return 0;
}

void WorldCups_TieDecided(uint16_t team1, uint16_t team2, int32_t team2Won)
{
    const WorldCup *c = cup_under_way();
    const DIYCompetition *b = &_diyCompetitionStart.base;
    /* (the id alone is not enough: a later cup's state can keep it) */
    if (!c || c->slot != 2 || b->currentRoundIndex + 1 != b->numRounds ||
        !lists(c, team1) || !lists(c, team2))
        return;
    g_worldCups.leagueCupWinner = team2Won ? team2 : team1;
    g_worldCups.leagueCupSeason = g_worldCups.seasons;
    SWOS_DBG("[world-cup] %u won by %04X\n", (unsigned)(uint8_t)b->field_2E,
             (unsigned)g_worldCups.leagueCupWinner);
}

static const WorldCup *league_cup(uint8_t country)
{
    int32_t count = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++)
        if (cups[i].country == country && cups[i].slot == 2)
            return &cups[i];
    return 0;
}

uint16_t WorldCups_LeagueCupWinner(uint8_t country)
{
    if (!league_cup(country) || g_worldCups.leagueCupSeason != g_worldCups.seasons)
        return 0;
    return g_worldCups.leagueCupWinner;
}

void WorldCups_PlayLeagueCupEarly(uint8_t country)
{
    const WorldCup *c = league_cup(country);
    if (!c || WorldCups_LeagueCupWinner(country) || WorldCups_Plays((const uint8_t *)c->record))
        return;
    /* as the season end will: the same seeded run (the selected teams parked, as for a
     * group's early season: world_playoff.c simulate_early) */
    _internationalAutoAdvanceFlag = 1;
    SaveSelectedTeams();
    Career_AutoAdvanceCupCompetitionFromRecord((uint8_t *)c->record);
    RestoreSelectedTeams();
    _internationalAutoAdvanceFlag = 0;
}

int32_t WorldCups_RoundStringIndex(uint8_t compId, uint16_t round, uint16_t rounds)
{
    const int32_t wp = WorldPlayoff_RoundStringIndex(compId, round);  /* (a play-off's: world_playoff.c) */
    if (wp >= 0)
        return wp;
    const int32_t cupd = CupD_RoundStringIndex(compId, round);   /* (the Coppa Italia Serie D: world_cupd.c) */
    if (cupd >= 0)
        return cupd;
    const int32_t sc = SuperCup_RoundStringIndex(compId);       /* (a Super Cup tie: world_supercup.c) */
    if (sc >= 0)
        return sc;
    const int32_t ic = Ic2026_RoundStringIndex(compId);         /* (the 2026 Intercontinental: ic2026.c) */
    if (ic >= 0)
        return ic;
    const int32_t uq = UefaQual_RoundStringIndex(compId);       /* (a UEFA qualifying tie: uefa_coef.c) */
    if (uq >= 0)
        return uq;
    const int32_t ct = Conti_RoundStringIndex(compId);          /* (another confederation's tie: conti_season.c) */
    if (ct >= 0)
        return ct;
    int32_t count = 0, ours = 0;
    const WorldCup *cups = World_Cups(&count);
    for (int32_t i = 0; i < count; i++)
        if ((uint8_t)((const Competition *)cups[i].record)->compId == compId)
            ours = 1;
    if (!ours || round + 3 >= rounds)
        return -1;                              /* (the last three: the engine's names) */
    for (int32_t i = 0; i < count; i++)
        if ((uint8_t)((const Competition *)cups[i].record)->compId == compId && cups[i].numbered) {
            const int32_t k = round + cups[i].firstRound - 1;
            return k < 6 ? k : 5;               /* (FIRST .. SIXTH ROUND) */
        }
    if (round + 4 == rounds)
        return 12;                              /* ROUND OF 16 (_cupRoundStringTable) */
    return round;                               /* FIRST ROUND ... */
}

int32_t WorldCups_LeagueCupEurope(const uint8_t *record)
{
    const WorldCup *c = cup_of(record);
    return !c || c->europe;
}
