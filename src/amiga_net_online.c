/*
 * amiga_net_online.c -- MULTIPLAYER on the Amiga through the matchmaking server
 * (docs/AMIGA_NETPLAY.md, "The server"): one screen, bin/data_json/menus/amiga/amigaOnline.json,
 * for what logInMenu, matchMakingMenu, hostGameMessageMenu and mpWaitingMenu are on the PC. The
 * client is the PC's (mm_client.c), and so are the link and the lobby it hands over to.
 */
#include "swos_types.h"

#if !defined(SWOS_SDL_BUILD) && defined(SWOS_AMIGA_NETPLAY)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "amiga_bsd.h"
#include "input_text.h"
#include "menu_load_json.h"
#include "menu_symbols.h"
#include "menu_system.h"
#include "mm_client.h"
#include "online_menus.h"
#include "p2p_link.h"
#include "p2p_menu.h"
#include "sim_state.h"
#include "test_rules.h"
#include "world.h"

enum { kRows = 8, kGray = 7, kRed = 12, kLightBlue = 13, kGreen = 14 };
/* amigaOnline.json's entries, in its order. */
enum { O_header, O_status, O_nameLabel, O_name, O_list, O_row0, O_main = O_row0 + kRows, O_direct, O_exit };

/* The name, kept between sessions. */
static char s_nameFile[] = "save/ONLINE.NAM";
static char s_name[13];
static const char k_prompt[] = "TYPE IT HERE";

static char s_status[56], s_row[kRows][MM_NAME_MAX + 8], s_title[40];
static char s_said[56];                 /* what the last thing done had to say, until the next */
static char s_asker[MM_NAME_MAX];       /* who wants into our game */
static char s_joining[MM_NAME_MAX];     /* whose game we asked to join */
static char s_peer[MM_NAME_MAX];
static int32_t s_connect;               /* frames until the connection starts (it may stop the picture) */
static int32_t s_rowGame[kRows], s_shown;     /* the open games this Amiga can join; how many */
static int32_t s_slow;                 /* 1: too slow, not said yet; 2: said, and the player goes on */
static int32_t s_linking, s_player;     /* the server has paired us: the link to the other game */

#ifdef AMIGA_NET_TEST
#ifndef AMIGA_NET_TEST_SERVER
#define AMIGA_NET_TEST_SERVER "127.0.0.1:19655"
#endif
static const char *test_role(void)
{
    static const char role[] = AMIGA_NET_TEST;
    return strncmp(role, "mm-", 3) == 0 ? role + 3 : NULL;
}
#endif

static MenuEntry *entry_at(int32_t ordinal) { return CalcMenuEntryAddress((uint16_t)ordinal); }

static void set_entry(int32_t ordinal, const char *text, int32_t enabled, int32_t colour)
{
    MenuEntry *e = entry_at(ordinal);
    e->fg = (uintptr_t)text;
    e->isInvisible = text ? 0 : 1;
    e->isDisabled = enabled ? 0 : 1;
    e->bgColor = (uint16_t)colour;
}

/* The menu font has capitals only. */
static void capitals(char *s)
{
    for (; *s; s++)
        if (*s >= 'a' && *s <= 'z') *s -= 'a' - 'A';
        else if (*s & 0x80) *s = '?';
}

static void name_load(void)
{
    extern uint32_t Resload_FileSize(const char *name);
    extern uint32_t Resload_ReadSmallFile(const char *name, uint8_t *dest, uint32_t cap);
    const uint32_t n = Resload_FileSize(s_nameFile);
    if (s_name[0] || n == 0 || n >= sizeof s_name)
        return;
    if (Resload_ReadSmallFile(s_nameFile, (uint8_t *)s_name, n) != n)
        s_name[0] = 0;
    s_name[n] = 0;
}

/* Fast enough? The worst a late guess can cost is a state loaded and eight frames played again,
 * each saved and one of them summed: as long as twelve saves and a sum (a load is a save, a frame
 * played again a third of one: docs/AMIGA_NETPLAY.md's times, 10 ms on FS-UAE's fast 68040, this
 * says the same). Longer than a whole frame, 20 ms, the match cannot keep up. The state is only
 * read, so it can be done in a menu. A warning, not a refusal: no 68060 has been timed. */
static void speed_check(void)
{
    enum { kTimes = 6, kFrameUs = 20000 };
    static int32_t done;
    volatile uint32_t sum = 0;
    uint32_t save = ~0u, add = ~0u, t;          /* the best of a few: an interrupt is not the CPU's speed */
    uint8_t *state;
    if (done || !(state = (uint8_t *)malloc(SimState_Size(SIM_TIER_SIM))))
        return;
    done = 1;
    for (int32_t i = 0; i < kTimes; i++) {
        t = Bsd_Microseconds();
        SimState_Save(state, SIM_TIER_SIM);
        t = Bsd_Microseconds() - t;
        if (t < save) save = t;
        t = Bsd_Microseconds();
        sum += SimState_Checksum(SIM_TIER_SIM);
        t = Bsd_Microseconds() - t;
        if (t < add) add = t;
    }
    free(state);
    t = 12 * save + add;
    s_slow = t > kFrameUs;
    fprintf(stderr, "[online] speed: a save %u us, a sum %u, the worst rollback %u%s\n", (unsigned)save,
            (unsigned)add, (unsigned)t, s_slow ? ": TOO SLOW" : "");
}

/* The first try to go online on a slow Amiga is answered with why not; the second goes. */
static int32_t slow_warned(void)
{
    if (s_slow != 1)
        return 0;
    s_slow = 2;
    snprintf(s_said, sizeof s_said, "THIS AMIGA IS TOO SLOW ONLINE. PRESS AGAIN TO TRY");
    return 1;
}

static int32_t online(void) { return MmClient_State() == MM_CONNECTING || MmClient_State() == MM_CONNECTED; }

static void server_leave(void)
{
    s_connect = 0;
    s_asker[0] = s_joining[0] = 0;
    MmClient_Disconnect();
}

/* START: the server has paired us (online_menus.c OnlineMenus_StartMatchFromMatchmaking): both
 * sides punch to all of the other's addresses, from the port the server saw -- which the client's
 * own socket holds, so that is closed first. Or both play through the server. */
static void link_start(void)
{
    static MmStartInfo st;
    const char *list[MM_MAX_PEER_ADDRS];
    int32_t n = 0;

    st = *MmClient_StartInfo();
    MmClient_ClearStart();
    s_player = st.playerNumber;
    snprintf(s_peer, sizeof s_peer, "%s", st.peerName);
    capitals(s_peer);
    if (st.relay) {
        list[n++] = st.relayAddr;
        P2PLink_SetRelay(st.relayToken, st.playerNumber);
        P2PLink_SetRelayFallback(0, 0, NULL);
    } else {
        for (; n < st.numAddrs; n++)
            list[n] = st.addrs[n];
        P2PLink_SetRelay(0, st.playerNumber);
        P2PLink_SetRelayFallback(st.relayFallbackToken, st.playerNumber, st.serverAddr);
    }
    P2PLink_SetServer(st.serverAddr);       /* the lobby asks it about the two teams (team_proto.h) */
    server_leave();
    s_linking = 1;
    if (n == 0 || P2PLink_Punch(list, n, st.localPort) != 0) {
        s_linking = 0;
        snprintf(s_said, sizeof s_said, "NO WAY TO REACH %.16s", s_peer);
        s_connect = 2;
    }
}

/* The link is over, the match played or not: back to the list of games. */
static void link_end(void)
{
    P2PLink_Close();
    P2PLink_SetServer("");
    P2PLink_SetRelay(0, 0);
    P2PLink_SetRelayFallback(0, 0, NULL);
    s_linking = 0;
    s_connect = 2;
}

static void amigaOnline_OnInit(void)
{
    name_load();
    s_said[0] = 0;
}

static void draw_linking(void)
{
    P2PLink_Poll();
    if (P2PLink_State() == P2P_CONNECTED && P2PLink_AgreedDelay() >= 0) {
        OnlineMenus_EnterLobby(s_player, s_name);
        link_end();
    } else if (P2PLink_State() == P2P_FAILED) {
        const char *line1, *line2;
        P2PLink_FailureText(P2PLink_Failure(), &line1, &line2);
        snprintf(s_said, sizeof s_said, "%s", line1[0] ? line1 : "CONNECTION FAILED");
        fprintf(stderr, "[online] link failed: %s\n", s_said);
        link_end();
    }
    snprintf(s_status, sizeof s_status, "CONNECTING TO %.16s%s", s_peer, P2PLink_FellBackToRelay() ? " VIA SERVER" : "");
}

static void draw_server(void)
{
    const MmGameInfo *gi;
    int32_t users;
    char who[MM_NAME_MAX];

    if (s_connect && --s_connect == 0)
        MmClient_Connect(MmClient_DefaultHost(), MmClient_DefaultPort(), s_name, NULL);
    MmClient_Poll();
    if (MmClient_StartInfo()) {
        link_start();
        return;
    }
    if (MmClient_TakeJoinRequest(who, sizeof who)) {
        if (s_asker[0]) MmClient_Eject(who);        /* (one at a time) */
        else snprintf(s_asker, sizeof s_asker, "%s", who);
    }
    if (MmClient_TakeRemoved()) {
        s_asker[0] = s_joining[0] = 0;
        snprintf(s_said, sizeof s_said, "THE HOST DID NOT LET YOU IN");
    }
    gi = MmClient_GameInfo();
    if (!gi) s_asker[0] = 0;
    (void)MmClient_Users(&users);

    if (s_connect || MmClient_State() == MM_CONNECTING)
        snprintf(s_status, sizeof s_status, "CONNECTING TO THE SERVER");
    else if (MmClient_State() == MM_FAILED)
        snprintf(s_status, sizeof s_status, "%s", MmClient_FailureText());
    else if (MmClient_State() != MM_CONNECTED)
        snprintf(s_status, sizeof s_status, "%s", s_said[0] ? s_said : s_name[0] ? "FIND A GAME ONLINE" : "TYPE YOUR NAME FIRST");
    else if (s_asker[0])
        snprintf(s_status, sizeof s_status, "%.20s WANTS TO PLAY YOU", s_asker);
    else if (s_joining[0])
        snprintf(s_status, sizeof s_status, "WAITING FOR %.20s TO SAY YES", s_joining);
    else if (gi)
        snprintf(s_status, sizeof s_status, "YOUR GAME IS OPEN: WAITING FOR A PLAYER");
    else if (s_said[0])
        snprintf(s_status, sizeof s_status, "%s", s_said);
    else
        snprintf(s_status, sizeof s_status, "%d PLAYER%s ONLINE", (int)users, users == 1 ? "" : "S");
}

#ifdef AMIGA_NET_TEST
/* mm-host, mm-join: what a player would press. mm-hand: only the test's server, a player presses. */
static void amigaOnline_main_OnSelect(void);
static void amigaOnline_row_OnSelect(MenuEntry *entry);
static void test_step(void)
{
    static int32_t acted;
    int32_t n;
    extern int32_t AmigaNet_TestDone(void);
    if (!strcmp(test_role(), "hand")) {
        MmClient_SetConfiguredServer(AMIGA_NET_TEST_SERVER);
        return;
    }
    if (AmigaNet_TestDone() || s_linking || s_connect)
        return;
    if (MmClient_State() == MM_IDLE && !acted) {
        MmClient_SetConfiguredServer(AMIGA_NET_TEST_SERVER);
        snprintf(s_name, sizeof s_name, "AMIGA");
        amigaOnline_main_OnSelect();
    } else if (MmClient_State() == MM_CONNECTED && !acted) {
        if (!strcmp(test_role(), "host")) {
            acted = 1;
            amigaOnline_main_OnSelect();
        } else if ((void)MmClient_OpenGames(&n), n > 0 && s_shown > 0) {
            acted = 1;
            amigaOnline_row_OnSelect(entry_at(O_row0));
        }
    } else if (s_asker[0])
        amigaOnline_row_OnSelect(entry_at(O_row0));
}
#endif

static void amigaOnline_OnDraw(void)
{
    const MmGame *games;
    int32_t numGames, on, i;

    if (s_linking) draw_linking();
    else draw_server();
    capitals(s_status);
    entry_at(O_status)->fg = (uintptr_t)s_status;

    on = !s_linking && MmClient_State() == MM_CONNECTED;
    set_entry(O_name, s_name[0] ? s_name : k_prompt, !online() && !s_linking && !s_connect,
              !online() && !s_linking && !s_connect ? kLightBlue : kGray);

    for (i = 0; i < kRows; i++)
        set_entry(O_row0 + i, NULL, 0, kGray);
    games = MmClient_OpenGames(&numGames);
    s_title[0] = 0;
    if (on && s_asker[0]) {
        set_entry(O_row0, "YES, PLAY", 1, kGreen);
        set_entry(O_row0 + 1, "NO", 1, kRed);
    } else if (on && !MmClient_GameInfo() && !s_joining[0]) {
        s_shown = 0;
        for (i = 0; i < numGames && s_shown < kRows; i++) {
            if (!P2PLink_CanJoinTag(games[i].about))
                continue;               /* (a PC's of another style, world or mods) */
            snprintf(s_row[s_shown], sizeof s_row[s_shown], "%.20s%s", games[i].owner,
                     P2PLink_TagIsAmiga(games[i].about) ? " (AMIGA)" : "");
            capitals(s_row[s_shown]);
            set_entry(O_row0 + s_shown, s_row[s_shown], 1, kLightBlue);
            s_rowGame[s_shown++] = i;
        }
        snprintf(s_title, sizeof s_title, s_shown ? "JOIN A GAME" : numGames ? "NO GAMES FOR AN AMIGA: HOST ONE"
                                                                             : "NO GAMES OPEN: HOST ONE");
    }
    entry_at(O_list)->fg = (uintptr_t)s_title;

    set_entry(O_main, s_linking || s_connect || MmClient_State() == MM_CONNECTING ||
                      (on && (MmClient_GameInfo() || s_joining[0])) ? "CANCEL" : on ? "HOST A GAME" : "CONNECT", 1, kGreen);
    set_entry(O_direct, "BY IP ADDRESS", !s_linking, s_linking ? kGray : kLightBlue);
    /* Asked to let somebody in: the cursor goes to the answer (it stood on CANCEL, and fire closed the
     * game), and back when the row it is on goes. The whole menu again: the old one's frame goes too. */
    {
        extern uint8_t  _currentMenu[];
        extern volatile uint16_t _menuStatus;
        static int32_t  asked;
        Menu *menu = (Menu *)_currentMenu;
        const int32_t asking = on && s_asker[0];
        MenuEntry *to = asking && !asked ? entry_at(O_row0)
                      : menu->selectedEntry && menu->selectedEntry->isInvisible ? entry_at(O_main) : NULL;
        asked = asking;
        if (to && to != menu->selectedEntry) {
            menu->selectedEntry = to;
            _menuStatus = 1;
        }
    }
#ifdef AMIGA_NET_TEST
    if (test_role()) test_step();
#endif
}

static void amigaOnline_name_OnSelect(void)
{
    extern void WriteFile(uint8_t *name, uint8_t *data, uint32_t size);
    extern void CallDrawMenuItem(MenuEntry *entry);
    MenuEntry *e = entry_at(O_name);
    if (online() || s_linking || s_connect)
        return;
    s_said[0] = 0;
    e->fg = (uintptr_t)s_name;          /* the name itself, not the prompt */
    InputText(sizeof s_name, (uint8_t *)e);
    for (char *p = s_name; *p; p++)     /* the server's own separators */
        if (*p == ':' || *p == ',') *p = '-';
    if (!s_name[0]) {                   /* (still empty: nothing has changed to have it drawn) */
        e->fg = (uintptr_t)k_prompt;
        CallDrawMenuItem(e);
    } else
        WriteFile((uint8_t *)s_nameFile, (uint8_t *)s_name, (uint32_t)strlen(s_name));
}

/* CONNECT; HOST A GAME; or CANCEL of whatever is going on. */
static void amigaOnline_main_OnSelect(void)
{
    s_said[0] = 0;
    if (s_linking) {
        link_end();
    } else if (s_connect || MmClient_State() == MM_CONNECTING) {
        server_leave();
    } else if (MmClient_State() != MM_CONNECTED) {
        if (s_name[0] && slow_warned()) return;
        if (s_name[0]) s_connect = 2;       /* CONNECTING is drawn first: the look-up may take seconds */
        else amigaOnline_name_OnSelect();
    } else if (MmClient_GameInfo() || s_joining[0]) {
        s_asker[0] = s_joining[0] = 0;
        MmClient_LeaveGame();
    } else {
        MmClient_CreateGame();
    }
}

static void amigaOnline_row_OnSelect(MenuEntry *entry)
{
    int32_t row = 0, n;
    const MmGame *games = MmClient_OpenGames(&n);
    while (row < kRows && entry_at(O_row0 + row) != entry) row++;
    if (row >= kRows || MmClient_State() != MM_CONNECTED || s_linking)
        return;
    s_said[0] = 0;
    if (s_asker[0]) {
        if (row == 0) MmClient_Approve(s_asker);
        else MmClient_Eject(s_asker);
        s_asker[0] = 0;
    } else if (!MmClient_GameInfo() && !s_joining[0] && row < s_shown && s_rowGame[row] < n) {
        snprintf(s_joining, sizeof s_joining, "%s", games[s_rowGame[row]].owner);
        MmClient_JoinGame(s_joining);
    }
}

static void amigaOnline_direct_OnSelect(void)
{
    if (s_linking || slow_warned())
        return;
    server_leave();
    P2PMenu_Show();
    World_OnlineEnter();                /* (it leaves as it closes) */
}

static void amigaOnline_exit_OnSelect(void) { SetExitMenuFlag(); }

#define HANDLER(fn) { #fn, (void *)fn, SYM_FUNC }
static const MenuSymbol k_handlers[] = {
    HANDLER(amigaOnline_OnInit), HANDLER(amigaOnline_OnDraw), HANDLER(amigaOnline_name_OnSelect),
    HANDLER(amigaOnline_row_OnSelect), HANDLER(amigaOnline_main_OnSelect),
    HANDLER(amigaOnline_direct_OnSelect), HANDLER(amigaOnline_exit_OnSelect),
};
#undef HANDLER

void AmigaOnline_Show(void)
{
    static int32_t registered;
    uint8_t *menu;
#ifdef AMIGA_NET_TEST
    if (!test_role()) {                 /* (a test by address) */
        P2PMenu_Show();
        return;
    }
#endif
    if (!registered) {
        registered = 1;
        MenuJson_RegisterSymbols(k_handlers, (int)(sizeof k_handlers / sizeof k_handlers[0]));
    }
    menu = MenuJson_Load("amiga/amigaOnline");
    if (!menu)
        return;
    TestRules_Online(1);
    World_OnlineEnter();
    speed_check();
    ShowMenu(menu);
    World_OnlineLeave();
    if (s_linking) link_end();
    server_leave();
}

#endif
