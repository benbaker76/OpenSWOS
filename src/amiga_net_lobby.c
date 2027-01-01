/*
 * amiga_net_lobby.c -- MULTIPLAYER on the Amiga (docs/AMIGA_NETPLAY.md): the way in (AmigaDOS
 * back under the game, its TCP/IP stack opened), the lobby's screen and the start of a match.
 * The link and the lobby themselves are the PC's (p2p_link.c, netplay_lobby.c), and so is the
 * direct connection's menu (p2p_menu.c); what is here is online_menus.c's part, on one screen of
 * the Amiga's: bin/data_json/menus/amiga/amigaLobby.json, baked into the program.
 */
#include "display.h"
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amiga_bsd.h"
#include "amiga_net_files.h"
#include "amiga_os_alive.h"
#include "custom_team.h"
#include "game_types.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "net_clock.h"
#include "netplay_lobby.h"
#include "netplay_match.h"
#include "netplay_setup.h"
#include "online_menus.h"
#include "p2p_link.h"
#include "p2p_menu.h"
#include "team_db.h"
#include "team_proto.h"
#include "play_match_menu.h"
#include "world.h"

/* amigaLobby.json's entries, in its order. */
enum {
    L_header, L_notice, L_link, L_name1, L_team1, L_tactic1, L_ready1, L_name2, L_team2, L_tactic2,
    L_ready2, L_pick, L_lineup, L_go, L_lengthLabel, L_length, L_pitchLabel, L_pitch, L_maxSubsLabel,
    L_maxSubs, L_minSubsLabel, L_minSubs, L_legsLabel, L_legs, L_tieLabel, L_tie, L_chat,
    L_start, L_exit
};
enum { ROW = L_name2 - L_name1 };
enum { kGray = 7, kRed = 12, kLightBlue = 13, kGreen = 14 };    /* mnu2h/Constants.py */

extern TeamFileEx _selectedTeams[SELECTED_TEAMS_MAX];
extern uint16_t _statsTeam1Goals, _statsTeam2Goals;

static int32_t s_again;                 /* the lobby is shown afresh: a match had the screen */
static char s_link[56], s_chat[LOBBY_NAME_MAX + LOBBY_CHAT_TEXT + 4], s_team[2][18], s_tactic[2][10];
static char s_name[2][LOBBY_NAME_MAX + 1], s_max[4], s_min[4];

/* What the shared link asks of parts the Amiga has not: a joiner never borrows a style here (a
 * host of another one is refused, P2P_FAIL_STYLE_FIXED), no arcade cabinet, no recorder. */
int  _gArcadeMode;
void GameplayStyle_Borrow(int style) { (void)style; }
void GameplayStyle_GiveBack(void) {}
void MatchRecord_SetArrangedByServer(int32_t on) { (void)on; }

/* ---- the way in ---- */

/* AmigaDOS running and its network open; it stays so until the game is left. NULL, or why not. */
static const char *network_open(void)
{
    extern int32_t Resload_UnderWhdload(void);
    static int32_t open;
    if (open)
        return NULL;
    if (Resload_UnderWhdload())
        return "START THE GAME FROM WORKBENCH, NOT WHDLOAD";
    if (!Bsd_HaveFpu())
        return "ONLINE PLAY NEEDS A 68060 WITH AN FPU";
    OsAlive_Enter();
    switch (Bsd_Open()) {
    case 0:  open = 1; return NULL;
    case 3:  return "START YOUR TCP/IP STACK (ROADSHOW...) FIRST";
    default: return "THE NETWORK COULD NOT BE STARTED";
    }
}

/* Every frame of every menu, the ones over the lobby too: the other player waits for an answer. */
static void menu_hook(void)
{
    static int32_t in;
#ifdef AMIGA_NET_TEST
    { extern void AmigaNet_TestLog(void); AmigaNet_TestLog(); }
#endif
    if (in)
        return;
    in = 1;
    if (NetplayLobby_IsOpen()) NetplayLobby_Poll();
    in = 0;
}

/* ---- the team check (custom_team.c's rule) ----
 * A team from the other player is the database's, player for player: only names, faces, kits and
 * the order may differ. Read from its country's file again, not the one a team list has loaded. */
static int32_t same_player(const PlayerFile *a, const PlayerFile *b)
{
    return (a->positionAndFace & PF_POSITION_MASK) == (b->positionAndFace & PF_POSITION_MASK) &&
           a->passing == b->passing && a->velocityHeading == b->velocityHeading &&
           a->tacklingControl == b->tacklingControl && a->speedFinishing == b->speedFinishing &&
           a->price == b->price;
}

/* Are they the same sixteen? `ordered`: a's, each in his place in b's order. */
static int32_t same_players(const TeamFileEx *a, const TeamFileEx *b, TeamFileEx *ordered)
{
    uint32_t taken = 0;
    for (int32_t i = 0; i < 16; i++) {
        int32_t j = i;
        if ((taken & (1u << j)) || !same_player(&a->players[i], &b->players[j]))
            for (j = 0; j < 16; j++)
                if (!(taken & (1u << j)) && same_player(&a->players[i], &b->players[j]))
                    break;
        if (j == 16)
            return 0;
        taken |= 1u << j;
        ordered->players[j] = a->players[i];
    }
    return 1;
}

uint8_t *AmigaNet_ReadFile(const char *name, uint32_t *size)
{
    extern uint32_t Resload_FileSize(const char *name);
    extern uint32_t Resload_ReadSmallFile(const char *name, uint8_t *dest, uint32_t cap);
    extern void RncDecompressV1(uint8_t *src, uint8_t *dest), RncDecompressV2(uint8_t *src, uint8_t *dest);
    const uint32_t n = Resload_FileSize(name);
    uint8_t *raw = n >= 18 ? (uint8_t *)malloc(n) : NULL, *out;
    if (!raw)
        return NULL;
    if (Resload_ReadSmallFile(name, raw, n) != n) {
        free(raw);
        return NULL;
    }
    *size = n;
    if (raw[0] != 'R' || raw[1] != 'N' || raw[2] != 'C' || (raw[3] != 1 && raw[3] != 2))
        return raw;
    *size = *(const uint32_t *)(raw + 4);
    out = (uint8_t *)malloc(*size);
    if (out) (raw[3] == 1 ? RncDecompressV1 : RncDecompressV2)(raw, out);
    free(raw);
    return out;
}

/* What is known of a team: the lobby asks of the same two many times a second. */
typedef struct {
    TeamFileEx team;
    int32_t    known, allowed;
    uint8_t    uuid[16], checksum[8];
} AskedTeam;

static const AskedTeam *ask(const TeamFileEx *team)
{
    static AskedTeam asked[2];
    static TeamFileEx ordered;
    static int32_t next;
    AskedTeam *a = asked;
    char name[16], id[TEAM_UUID_TEXT], sum[TEAM_CHECKSUM_TEXT];
    uint8_t *file;
    uint32_t size = 0;

    for (int32_t i = 0; i < 2; i++)
        if (asked[i].known && memcmp(&asked[i].team, team, sizeof *team) == 0)
            return &asked[i];
    a = &asked[next ^= 1];
    a->team = *team;
    a->known = 1;
    a->allowed = 0;
    ordered = *team;
    snprintf(name, sizeof name, "data/team.%03u", (unsigned)(uint8_t)team->team.countryNumber);
    file = AmigaNet_ReadFile(name, &size);
    if (file) {
        const uint16_t n = *(const uint16_t *)file;
        const TeamFileEx *t = (const TeamFileEx *)(file + 2);
        for (uint16_t i = 0; i < n && 2 + (i + 1u) * sizeof *t <= size && !a->allowed; i++, t++)
            a->allowed = t->team.countryNumber == team->team.countryNumber &&
                         t->team.teamOrdinal == team->team.teamOrdinal && same_players(team, t, &ordered);
        free(file);
    }
    if (!a->allowed) {
        ordered = *team;
        fprintf(stderr, "[lobby] %.16s is not that team of the database\n", (const char *)team->team.teamName);
    }
    TeamDb_DerivedTeamUuid(team->team.countryNumber, team->team.teamOrdinal, id);
    TeamDb_Checksum(&ordered, sum);
    TeamCheck_Hex(id, a->uuid, 16);
    TeamCheck_Hex(sum, a->checksum, 8);
    return a;
}

int32_t CustomTeam_Allowed(const TeamFileEx *team) { return ask(team)->allowed; }

/* What the matchmaking server is asked about a team (custom_team.c's: docs/TEAM_IDS.md): its id,
 * the 96/97 database's, and the checksum of its players as they came, in the database's order. */
void CustomTeam_Claim(const TeamFileEx *team, uint8_t uuid[16], uint8_t checksum[8])
{
    const AskedTeam *a = ask(team);
    memcpy(uuid, a->uuid, 16);
    memcpy(checksum, a->checksum, 8);
}

/* ---- the screen ---- */

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static void set_entry(int32_t ordinal, const char *text, int32_t enabled, int32_t colour)
{
    MenuEntry *e = entry_at(ordinal);
    e->fg = (uintptr_t)text;
    e->isDisabled = enabled ? 0 : 1;
    e->bgColor = (uint16_t)colour;
}

static const char *pitch_name(uint16_t pitch)
{
    extern const char _aRandom[], _aFrozen[], _aMuddy[], _aWet[], _aSoft[], _aNormal[], _aDry[], _aHard[];
    static const char *const names[7] = { _aFrozen, _aMuddy, _aWet, _aSoft, _aNormal, _aDry, _aHard };
    return pitch < 7 ? names[pitch] : _aRandom;
}

static const char *length_name(uint16_t length)
{
    extern const char _a3Mins[], _a5Mins[], _a7Mins[], _a10Mins[];
    static const char *const names[4] = { _a3Mins, _a5Mins, _a7Mins, _a10Mins };
    return names[length < 4 ? length : 0];
}

static void rows(void)
{
    extern void *_tacticsStringTable[];
    for (int32_t i = 0; i < 2; i++) {
        const LobbyPlayer *p = NetplayLobby_Player(i + 1);
        snprintf(s_name[i], sizeof s_name[i], "%s", p->name[0] ? p->name : i ? "PLAYER 2" : "PLAYER 1");
        snprintf(s_team[i], sizeof s_team[i], "%.16s", p->hasTeam ? (const char *)p->team.team.teamName : "-");
        snprintf(s_tactic[i], sizeof s_tactic[i], "%.8s", !p->hasTeam ? "-" :
                 p->tactic < TACTIC_USER_A ? (const char *)_tacticsStringTable[p->tactic] : "USER");
        set_entry(L_name1 + i * ROW, s_name[i], 0, i + 1 == NetplayLobby_LocalPlayer() ? kLightBlue : kGray);
        set_entry(L_team1 + i * ROW, s_team[i], 0, kGray);
        set_entry(L_tactic1 + i * ROW, s_tactic[i], 0, kGray);
        set_entry(L_ready1 + i * ROW, p->ready ? "READY" : "-", 0, p->ready ? kGreen : kGray);
    }
}

static void run_match(void);

static void amigaLobby_OnInit(void) {}

static void amigaLobby_OnDraw(void)
{
    const LobbyRules *r;
    const LobbyPlayer *me;
    LobbyState st;
    int32_t open, host;
    char *upper;

    NetplayLobby_Poll();
    st = NetplayLobby_State();
    if (st == LOBBY_KICKOFF) {
        run_match();
        return;
    }
#ifdef AMIGA_NET_TEST
    { extern void AmigaNet_TestLobby(void); AmigaNet_TestLobby(); }
#endif
    r = NetplayLobby_Rules();
    me = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    open = st == LOBBY_OPEN;
    host = open && NetplayLobby_IsHost();
    rows();

    entry_at(L_notice)->fg = (uintptr_t)(
        NetplayLobby_Notice()[0] ? NetplayLobby_Notice() :
        st == LOBBY_STARTING     ? "STARTING THE MATCH" :
        !me->hasTeam             ? "CHOOSE YOUR TEAM" :
        !me->ready               ? "PRESS READY WHEN YOU ARE" :
        NetplayLobby_CanStart()  ? (NetplayLobby_IsHost() ? "BOTH READY: START THE MATCH" : "WAITING FOR THE HOST TO START")
                                 : "WAITING FOR THE OTHER PLAYER");
    if (st == LOBBY_RECONNECTING)
        snprintf(s_link, sizeof s_link, "FINDING THE OTHER PLAYER AGAIN");
    else if (st == LOBBY_FAILED)
        s_link[0] = '\0';
    else if (P2PLink_PingMs() < 0)          /* (not settled yet: p2p_link.c) */
        snprintf(s_link, sizeof s_link, "MEASURING THE PING");
    else
        snprintf(s_link, sizeof s_link, "PING %d MS   INPUT DELAY %d", (int)P2PLink_PingMs(),
                 (int)NetplayLobby_AutoDelay());
    entry_at(L_link)->fg = (uintptr_t)s_link;

    set_entry(L_pick, "TEAM", open && !NetplayLobby_SecondLeg(), open ? kLightBlue : kGray);
    set_entry(L_lineup, "LINE-UP", open && me->hasTeam, open && me->hasTeam ? kLightBlue : kGray);
    set_entry(L_go, me->ready ? "NOT READY" : "READY", open && me->hasTeam, open && me->hasTeam ? kGreen : kGray);

    snprintf(s_max, sizeof s_max, "%u", (unsigned)r->maxSubs);
    snprintf(s_min, sizeof s_min, "%u", (unsigned)r->minSubs);
    set_entry(L_length, length_name(r->gameLength), host, host ? kLightBlue : kGray);
    set_entry(L_pitch, pitch_name(r->pitchType), host, host ? kLightBlue : kGray);
    set_entry(L_maxSubs, s_max, host, host ? kLightBlue : kGray);
    set_entry(L_minSubs, s_min, host, host ? kLightBlue : kGray);
    set_entry(L_legs, !r->legs ? "OFF" : r->legs == 1 ? "1 LEG" : r->leg == 2 ? "2ND LEG" : "2 LEGS",
              host, host ? kLightBlue : kGray);
    set_entry(L_tie, !r->legs ? "-" : r->tieBreak == LOBBY_TIE_PEN_ONLY ? "PEN ONLY" : "ET + PEN",
              host && r->legs, host && r->legs ? kLightBlue : kGray);

    s_chat[0] = '\0';                   /* the last line the other player said */
    for (int32_t i = NetplayLobby_ChatCount() - 1; i >= 0; i--) {
        const LobbyChatLine *l = NetplayLobby_ChatLine(i);
        if (l->who != LOBBY_CHAT_THEM)
            continue;
        snprintf(s_chat, sizeof s_chat, "%s: %s", s_name[2 - NetplayLobby_LocalPlayer()], l->text);
        break;
    }
    for (upper = s_chat; *upper; upper++)       /* the menu font has capitals only */
        if (*upper >= 'a' && *upper <= 'z') *upper -= 'a' - 'A';
        else if (*upper & 0x80) *upper = '?';
    entry_at(L_chat)->fg = (uintptr_t)s_chat;

    host = host && NetplayLobby_CanStart();
    set_entry(L_start, NetplayLobby_IsHost() ? "START" : "HOST STARTS", host, host ? kGreen : kGray);
    if (!NetplayLobby_IsOpen())         /* (never: the lobby outlives its menu) */
        SetExitMenuFlag();
}

/* ---- team and line-up (online_menus.c lineup_begin, lineup_end) ---- */

static TeamTactics s_otherTactic;       /* the other player's own USER tactic, as the lobby has it */
static const TeamTactics *other_tactic(void) { return &s_otherTactic; }

static void amigaLobby_lineup_OnSelect(void)
{
    extern const TeamTactics *(*g_playMatchOtherTactic)(void);
    extern uint16_t _numSelectedTeams, _currentTeamNumber, _selTeamNumber, _gameType, _isCareer;
    extern uint16_t _trainingGame, _twoPlayers, _exitGameFlag, _team1SelectedPlayerIndex, _team2SelectedPlayerIndex;
    extern int16_t ShowPlayMatchMenu(int16_t controlFlags, int16_t maxSubstitutes, int16_t excludeFlags,
                                     int16_t isFirstPlayer, int16_t squadChanges, TeamFileEx *t1, TeamFileEx *t2);
    extern const char *g_playMatchStartLabel;
    extern int32_t (*g_playMatchStartRefused)(const TeamFileEx *team);
    static TeamFileEx keep[2], arranged;        /* (off the stack: 684 bytes each) */
    uint16_t *const words[] = { &_numSelectedTeams, &_currentTeamNumber, &_selTeamNumber, &_gameType, &_isCareer,
                                &_trainingGame, &_twoPlayers, &_team1SelectedPlayerIndex, &_team2SelectedPlayerIndex };
    static const uint16_t during[] = { 2, 0xFFFF, 0xFFFF, 0, 0, 0, 0, 0xFFFF, 0xFFFF };
    uint16_t was[sizeof words / sizeof words[0]];
    const LobbyPlayer *me = NetplayLobby_Player(NetplayLobby_LocalPlayer());
    const LobbyPlayer *other = NetplayLobby_Player(3 - NetplayLobby_LocalPlayer());
    uint8_t controls;
    int32_t confirmed;

    if (NetplayLobby_State() != LOBBY_OPEN || !me->hasTeam)
        return;
    NetplayLobby_SetReady(0);
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_ARRANGING_TEAM);
    keep[0] = _selectedTeams[0];
    keep[1] = _selectedTeams[1];
    _selectedTeams[0] = me->team;
    _selectedTeams[1] = other->hasTeam ? other->team : me->team;
    _selectedTeams[1].team.tactics = (uint8_t)(other->hasTeam ? other->tactic : me->tactic);
    _selectedTeams[0].team.tactics = (uint8_t)me->tactic;
    controls = me->team.team.teamControls;
    _selectedTeams[0].team.teamControls = _selectedTeams[1].team.teamControls = TEAM_PLAYER_COACH;
    for (uint32_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        was[i] = *words[i];
        *words[i] = during[i];
    }
    _exitGameFlag = 0;
    g_playMatchStartLabel = "CONFIRM";
    g_playMatchStartRefused = NetplayLobby_LegBlocked;
    if (other->hasTeam && other->tactic >= TACTIC_USER_A) {
        s_otherTactic = other->userTactic;
        s_otherTactic.name[sizeof s_otherTactic.name - 1] = 0;
        g_playMatchOtherTactic = other_tactic;
    }
    ShowPlayMatchMenu(1, (int16_t)NetplayLobby_Rules()->maxSubs, 0, 1, 1, &_selectedTeams[0], &_selectedTeams[1]);
    g_playMatchStartLabel = NULL;
    g_playMatchStartRefused = NULL;
    g_playMatchOtherTactic = NULL;
    confirmed = _exitGameFlag == 0;     /* EXIT sets it */
    _exitGameFlag = 0;
    arranged = _selectedTeams[0];
    arranged.team.teamControls = controls;
    _selectedTeams[0] = keep[0];
    _selectedTeams[1] = keep[1];
    for (uint32_t i = 0; i < sizeof words / sizeof words[0]; i++)
        *words[i] = was[i];
    NetplayLobby_SetTeam(&arranged);
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
    if (confirmed)
        NetplayLobby_SetReady(1);
}

static void amigaLobby_pick_OnSelect(void)
{
    extern void ChooseTeamsDialog(uint16_t showClub, uint16_t showNational, uint16_t showOrigCustom,
                                  uint8_t *title, void *onSelect);
    extern void ShowErrorMenu(uint8_t *text);
    extern uint16_t _selectedTeamCountryNumber;
    extern TeamFileEx *_selectedTeamPtr;
    static char title[] = "CHOOSE YOUR TEAM", refused[] = "ONLY TEAMS OF THE DATABASE CAN BE PLAYED ONLINE";
    static TeamFileEx team;
    int32_t picked = 0;

    if (NetplayLobby_State() != LOBBY_OPEN || NetplayLobby_SecondLeg())
        return;
    NetplayLobby_SetReady(0);
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_CHOOSING_TEAM);
    ChooseTeamsDialog(1, 1, 1, (uint8_t *)title, (void *)0);
    if ((int16_t)_selectedTeamCountryNumber != -1 && _selectedTeamPtr) {
        team = *_selectedTeamPtr;
        picked = CustomTeam_Allowed(&team);
        if (picked) NetplayLobby_SetTeam(&team);
        else ShowErrorMenu((uint8_t *)refused);
    }
    NetplayLobby_SetActivity(LOBBY_ACTIVITY_NONE);
    if (picked)
        amigaLobby_lineup_OnSelect();
}

static void amigaLobby_go_OnSelect(void)
{
    NetplayLobby_SetReady(!NetplayLobby_Player(NetplayLobby_LocalPlayer())->ready);
}

/* ---- the host's rules, as online_menus.c steps them ---- */

static void next_rule(int32_t which)
{
    LobbyRules r = *NetplayLobby_Rules();
    switch (which) {
    case L_length:  r.gameLength = (uint16_t)((r.gameLength + 1) % 4); break;
    case L_pitch:   r.pitchType = r.pitchType == 0xFFFF ? 0 : r.pitchType >= 6 ? 0xFFFF : (uint16_t)(r.pitchType + 1); break;
    case L_maxSubs:
        r.maxSubs = (uint16_t)(r.maxSubs >= 5 ? 0 : r.maxSubs + 1);
        if (!r.maxSubs) r.minSubs = 0;
        else if (!r.minSubs || r.minSubs > r.maxSubs) r.minSubs = 1;
        break;
    case L_minSubs: if (r.maxSubs) r.minSubs = (uint16_t)(r.minSubs >= r.maxSubs ? 1 : r.minSubs + 1); break;
    case L_legs:
        r.legs = (uint16_t)((r.legs + 1) % 3);
        if (r.legs && !r.tieBreak) r.tieBreak = LOBBY_TIE_ET_PEN;
        break;
    case L_tie:     r.tieBreak = r.tieBreak == LOBBY_TIE_ET_PEN ? LOBBY_TIE_PEN_ONLY : LOBBY_TIE_ET_PEN; break;
    }
    NetplayLobby_SetRules(&r);          /* (the host's alone, and only while the lobby is open) */
}
static void amigaLobby_length_OnSelect(void)  { next_rule(L_length); }
static void amigaLobby_pitch_OnSelect(void)   { next_rule(L_pitch); }
static void amigaLobby_maxSubs_OnSelect(void) { next_rule(L_maxSubs); }
static void amigaLobby_minSubs_OnSelect(void) { next_rule(L_minSubs); }
static void amigaLobby_legs_OnSelect(void)    { next_rule(L_legs); }
static void amigaLobby_tie_OnSelect(void)     { next_rule(L_tie); }

static void amigaLobby_start_OnSelect(void)
{
    if (NetplayLobby_IsHost() && NetplayLobby_CanStart())
        NetplayLobby_Start();
}

static void amigaLobby_exit_OnSelect(void) { SetExitMenuFlag(); }

/* ---- the match (online_menus.c run_live_match) ---- */

static void run_match(void)
{
    extern void InitAndPlayGame(TeamFileEx *team1, TeamFileEx *team2);
    char ip[24], notice[64];
    const char *why;
    uint16_t peerPort, localPort;
    int32_t delay, simWidth, finished;
    const LobbyRules *r;

    s_again = 1;
    NetplayLobby_Peer(ip, sizeof ip, &peerPort, &localPort, &delay, &simWidth);
    NetplayLobby_End();
    P2PLink_Close();                    /* GGPO opens the same port */
    if (!ip[0] || NetplayLobby_ApplyMatch() != 0 ||
        NetplayMatch_StartLive(NetplayLobby_LocalPlayer(), ip, peerPort, localPort, delay, simWidth) != 0) {
        NetplaySetup_ArmTieRules(0);
        NetplayLobby_RestoreTactics();
        (void)NetplayLobby_Rematch("COULD NOT START THE MATCH");
        SetExitMenuFlag();
        return;
    }
    InitAndPlayGame(&_selectedTeams[0], &_selectedTeams[1]);

    finished = NetplayMatch_LiveOutcome(&why) == NETPLAY_LIVE_FINISHED;
    r = NetplayLobby_Rules();
    if (!finished && why[0])
        snprintf(notice, sizeof notice, "%s", why);
    else if (finished && r->legs == 2 && r->leg == 1)
        snprintf(notice, sizeof notice, "FIRST LEG %u-%u - READY FOR THE SECOND LEG",
                 (unsigned)_statsTeam1Goals, (unsigned)_statsTeam2Goals);
    else
        snprintf(notice, sizeof notice, "FULL TIME - PRESS READY FOR A REMATCH");
    NetplayLobby_MatchPlayed(finished, _statsTeam1Goals, _statsTeam2Goals);
    NetplayMatch_Finish();
    (void)NetplayLobby_Rematch(notice);
    SetExitMenuFlag();
}

/* ---- in ---- */

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(amigaLobby_OnInit), HANDLER(amigaLobby_OnDraw),
    HANDLER(amigaLobby_pick_OnSelect), HANDLER(amigaLobby_lineup_OnSelect), HANDLER(amigaLobby_go_OnSelect),
    HANDLER(amigaLobby_length_OnSelect), HANDLER(amigaLobby_pitch_OnSelect),
    HANDLER(amigaLobby_maxSubs_OnSelect), HANDLER(amigaLobby_minSubs_OnSelect),
    HANDLER(amigaLobby_legs_OnSelect), HANDLER(amigaLobby_tie_OnSelect),
    HANDLER(amigaLobby_start_OnSelect), HANDLER(amigaLobby_exit_OnSelect),
};
#undef HANDLER

/* The link is up and its delay agreed (p2p_menu.c): the lobby, until it is left. */
void OnlineMenus_EnterLobby(int32_t player, const char *name)
{
    static int32_t registered;
    uint8_t *menu;
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
    menu = MenuJson_Load("amiga/amigaLobby");
    if (!menu)
        return;
    NetplayLobby_Begin(player, name);
    do {
        s_again = 0;
        ShowMenu(menu);
    } while (s_again);
    NetplayLobby_End();
    P2PLink_Close();
}

/* The main menu's MULTIPLAYER. */
void AmigaNet_Multiplayer(void)
{
    extern void AmigaOnline_Show(void);
    extern void ShowErrorMenu(uint8_t *text);
    extern void Pitch_CrowdWarm(void);
    const char *no = World_Current() != WORLD_9697 ? "TURN THE WORLD MOD OFF TO PLAY ONLINE" : network_open();
    if (no) {
        ShowErrorMenu((uint8_t *)no);
        return;
    }
    Pitch_CrowdWarm();                  /* (seconds of unpacking the start of a match must not wait for) */
    g_menuFrameHook = menu_hook;
    g_vsyncPoll = P2PLink_Poll;
    AmigaOnline_Show();
    g_menuFrameHook = NULL;
    g_vsyncPoll = NULL;
}

/* ---- a test's player (scripts/amiga/net_test.sh): AMIGA_NET_TEST ("host", "join:<address>") ----
 * Picks a team, says ready, starts; random sticks; each match's end written to NETTESTn.TXT. */
#ifdef AMIGA_NET_TEST
#include "match_step.h"
#include "sim_state.h"
#ifndef AMIGA_NET_TEST_FRAMES
#define AMIGA_NET_TEST_FRAMES 600
#endif
#ifndef AMIGA_NET_TEST_MATCHES
#define AMIGA_NET_TEST_MATCHES 2
#endif
extern char _gAmigaLog[];
extern void WriteFile(uint8_t *name, uint8_t *data, uint32_t size);
int32_t g_amigaNetTestFrames = AMIGA_NET_TEST_FRAMES;
static int32_t s_matches;
int32_t AmigaNet_TestDone(void) { return s_matches >= 9; }

/* What the log ring has got since, to 127.0.0.1:19781 (FS-UAE's host): net_test.sh listens. */
void AmigaNet_TestLog(void)
{
    extern uint32_t _gAmigaLogPos;
    extern int socket(int, int, int), sendto(int, const void *, int, int, const void *, int);
    static int32_t fd = -1;
    static uint32_t sent;
    static const struct { uint8_t len, family; uint16_t port; uint32_t addr, zero[2]; } to = { 16, 2, 19781, 0x7F000001, { 0, 0 } };
    static char out[512];
    uint32_t n = 0;
    if (fd < 0) fd = socket(2, 2, 0);
    while (sent != _gAmigaLogPos && n < sizeof out) {
        out[n++] = _gAmigaLog[sent++ % 4096];
    }
    if (n) sendto(fd, out, (int)n, 0, &to, 16);
}

void exit(int code) { fprintf(stderr, "[test] exit %d\n", code); for (;;) AmigaNet_TestLog(); }
void abort(void) { exit(1); }

uint8_t AmigaNet_TestInput(void)
{
    static uint32_t r = 0x2545F491;
    static uint8_t in, left;
    if (left) { left--; return in; }
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    left = (uint8_t)(3 + (r & 15));
    in = (uint8_t)((r >> 8) & (MATCH_UP | MATCH_DOWN | MATCH_LEFT | MATCH_RIGHT));
    if ((in & (MATCH_UP | MATCH_DOWN)) == (MATCH_UP | MATCH_DOWN)) in &= (uint8_t)~MATCH_UP;
    if ((in & (MATCH_LEFT | MATCH_RIGHT)) == (MATCH_LEFT | MATCH_RIGHT)) in &= (uint8_t)~MATCH_LEFT;
    if (((r >> 20) & 3) == 0) in |= MATCH_FIRE;
    return in;
}

void AmigaNet_TestLog(void);
static void test_write(const char *text)
{
    static char name[] = "NETTEST0.TXT", out[4096];
    name[7] = (char)('0' + s_matches);
    snprintf(out, sizeof out, "%s\n---- log\n%.3000s\n", text, _gAmigaLog);
    WriteFile((uint8_t *)name, (uint8_t *)out, (uint32_t)strlen(out));
}

void AmigaNet_TestEnd(int32_t outcome, const char *why, uint32_t frames, uint32_t loads, uint32_t resims)
{
    char text[160];
    snprintf(text, sizeof text, "outcome %d %s frames %u rollbacks %u again %u checksum %08x", (int)outcome,
             why ? why : "", (unsigned)frames, (unsigned)loads, (unsigned)resims,
             (unsigned)SimState_Checksum(SIM_TIER_SIM));
    s_matches++;
    test_write(text);
}

void AmigaNet_TestLobby(void)
{
    static TeamFileEx team;
    static uint32_t since;
    static uint8_t s_shot;
    const int32_t me = NetplayLobby_LocalPlayer();
    if (NetplayLobby_State() == LOBBY_FAILED || (s_matches >= AMIGA_NET_TEST_MATCHES &&
        NetplayLobby_State() == LOBBY_OPEN && (since ? SDL_GetTicks() - since > 6000 : !(since = SDL_GetTicks())))) {
        s_matches = 9;                  /* (left: NETTEST9.TXT) */
        test_write(NetplayLobby_Notice());
        SetExitMenuFlag();
        return;
    }
    if (NetplayLobby_State() == LOBBY_OPEN && s_matches == AMIGA_NET_TEST_MATCHES && !s_shot &&
        SDL_GetTicks() - since > 3000) {        /* the lobby as it is drawn, for a look */
        extern volatile uintptr_t _frontbufferBaseAltPtr;
        extern uint16_t _menuPalette[];
        s_shot = 1;
        WriteFile((uint8_t *)"LOBBY.BIN", (uint8_t *)_frontbufferBaseAltPtr, 272 * ROW_STRIDE_BYTES);
        WriteFile((uint8_t *)"LOBBY.PAL", (uint8_t *)_menuPalette, 1024);
    }
    if (NetplayLobby_State() != LOBBY_OPEN || s_matches >= AMIGA_NET_TEST_MATCHES)
        return;
    if (!NetplayLobby_Player(me)->hasTeam) {
        uint32_t size = 0;
        uint8_t *file = AmigaNet_ReadFile(me == 1 ? "data/team.080" : "data/team.082", &size);
        team = ((const TeamFileEx *)(file + 2))[me == 1 ? 11 : 2];
        free(file);
        if (CustomTeam_Allowed(&team)) NetplayLobby_SetTeam(&team);
    }
    if (!NetplayLobby_Player(me)->ready) NetplayLobby_SetReady(1);
    if (NetplayLobby_CanStart() && me == 1) NetplayLobby_Start();
}
#endif

#endif
