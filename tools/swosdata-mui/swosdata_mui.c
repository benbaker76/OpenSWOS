/*
 * swosdata_mui.c -- OpenSWOS Setup for AmigaOS 4: makes the game's data from the player's own
 * copy of Sensible World of Soccer, with a MUI window. The conversion is tools/swosdata/lib (the
 * same code the command-line `swosdata` and the PC setup use); this is only the front end.
 *
 *   1. Your copy of the game: Add file... (an .adf, .hdf, .lha, a CD image, a Jaguar cartridge, a
 *      world package) or Add folder... (searched: the PC game, SWOS 2020, ...). What was found,
 *      and what will be made from it, is listed.
 *   2. Where to put the data, and whether worlds are installed as mods.
 *   3. Make game data: runs in a thread of its own, with a gauge and a log.
 *
 * Plain MUI and ASL: nothing but what AmigaOS 4.1 ships.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <pthread.h>

#include "swosdata.h"
#include "download.h"
#include "project_identity.h"      /* PROJECT_WORLD_PACKAGE_URL ... */
extern int32_t Sg_MakeDirs(const char *path);

#include <exec/types.h>
#include <dos/dos.h>
#include <libraries/mui.h>
#include <libraries/asl.h>
#include <libraries/gadtools.h>      /* NM_BARLABEL */
#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/asl.h>
#include <proto/muimaster.h>
#include <clib/alib_protos.h>

#ifndef AMIGA_VERSION
#define AMIGA_VERSION "1.0"
#endif
#ifndef RELEASE_DATE
#define RELEASE_DATE "unknown"
#endif
#define VSTRING "OpenSWOS Setup " AMIGA_VERSION " (" RELEASE_DATE ")"
static const char version[] __attribute__((used)) = "\0$VER: " VSTRING;
static const char stackCookie[] __attribute__((used)) = "$STACK:1000000";

#ifndef MAKE_ID
#define MAKE_ID(a, b, c, d) ((ULONG)(a) << 24 | (ULONG)(b) << 16 | (ULONG)(c) << 8 | (ULONG)(d))
#endif

struct Library *MUIMasterBase;
struct MUIMasterIFace *IMUIMaster;

enum { ID_NONE = 100, ID_ADDFILE, ID_ADDDIR, ID_CLEAR, ID_CHOOSEOUT, ID_RUN, ID_CANCEL, ID_GET2627, ID_GET8485, ID_RECHECK, ID_ABOUT };
enum { JOB_SCAN = 1, JOB_RUN = 2, JOB_DOWNLOAD = 3 };

static Object *app, *win;
static Object *lvSources, *lvLog, *gauge, *strOut, *chkMods;
static Object *miAbout, *miQuit;
static Object *btnAddFile, *btnAddDir, *btnClear, *btnChooseOut, *btnRun, *btnCancel, *btnGet2627, *btnGet8485;
static int g_netOk;                 /* AmiSSL and the network are there: a download can work */
static char g_netText[300];

static SdJob g_job;                 /* the sources, the paths and the callbacks */
static pthread_t g_thread;
static volatile int g_busy;         /* a job's thread is running */
static volatile int g_cancel;       /* a scan is to stop */
static int g_jobKind;
static char g_scanDir[1024];
static char g_dlUrl[800], g_dlDest[1200];
static char g_err[256];
static char g_lastDrawer[1024];

static struct Hook hLog, hProgress, hDone;

/* ---- the program's own folder, as a path: PROGDIR: is not one a "/" can be joined to ---------- */

static int progdir(char *out, unsigned long cap)
{
    BPTR lock = GetProgramDir();
    return lock && NameFromLock(lock, (STRPTR)out, (LONG)cap) ? 0 : -1;
}

static int file_exists(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

/* The game's own files (setup/, data/credits_icons.bmp), laid out as the release's bin/ is:
 * beside this program. */
static int find_res(char *res, unsigned long cap)
{
    char probe[1100];
    if (progdir(res, cap) != 0)
        return 0;
    snprintf(probe, sizeof probe, "%s/setup/glyphs.txt", res);
    return file_exists(probe);
}

/* ---- messages from the worker thread to the window: PushMethod is the thread-safe way ------- */

static void push_log(const char *line)
{
    char *copy = strdup(line);
    if (copy)
        DoMethod(app, MUIM_Application_PushMethod, app, 3, MUIM_CallHook, &hLog, (ULONG)copy);
}

static void on_log(void *user, const char *line)
{
    (void)user;
    push_log(line);
}

static void on_progress(void *user, int32_t done, int32_t total)
{
    (void)user;
    DoMethod(app, MUIM_Application_PushMethod, app, 4, MUIM_CallHook, &hProgress, (ULONG)done, (ULONG)total);
}

static int32_t on_scan(void *user, int32_t folders, const char *dir)
{
    (void)user;
    if (folders % 25 == 0) {
        char line[1200];
        snprintf(line, sizeof line, "Searching... %d folders (%s)", (int)folders, dir);
        push_log(line);
    }
    return g_cancel ? 1 : 0;
}

static void on_download(void *user, long done, long total)
{
    (void)user;
    DoMethod(app, MUIM_Application_PushMethod, app, 4, MUIM_CallHook, &hProgress, (ULONG)done, (ULONG)total);
}

static void *worker(void *arg)
{
    int kind = (int)(intptr_t)arg;
    int rc = 0;
    g_err[0] = '\0';
    if (kind == JOB_SCAN)
        SdSources_ScanEx(&g_job.src, g_scanDir, on_scan, NULL);
    else if (kind == JOB_DOWNLOAD)
        rc = Download_Get(g_dlUrl, g_dlDest, on_download, NULL, &g_cancel, g_err, sizeof g_err);
    else
        rc = SwosData_Run(&g_job, g_err);
    DoMethod(app, MUIM_Application_PushMethod, app, 4, MUIM_CallHook, &hDone, (ULONG)kind, (ULONG)rc);
    return NULL;
}

static int start_job(int kind)
{
    pthread_attr_t at;
    int rc;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 1024 * 1024);
    g_busy = 1;
    g_cancel = 0;
    g_jobKind = kind;
    rc = pthread_create(&g_thread, &at, worker, (void *)(intptr_t)kind);
    pthread_attr_destroy(&at);
    if (rc != 0)
        g_busy = 0;
    return rc == 0;
}

/* ---- what is found, and what will be made ---------------------------------------------------- */

static const char *base_name(const char *p)
{
    const char *s = strrchr(p, '/'), *c = strrchr(p, ':');
    if (c && (!s || c > s))
        s = c;
    return s ? s + 1 : p;
}

static void src_line(const char *fmt, ...)
{
    char line[1400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    DoMethod(lvSources, MUIM_List_InsertSingle, line, MUIV_List_Insert_Bottom);
}

/* A world package's name ("Europe 1984-85"), read from its WORLD.ini; else its file's name. */
static const char *world_name(const char *path, char *out, unsigned long cap)
{
    SdWorldInfo w;
    if (SdSources_OpenWorld(path, &w, NULL, 0) == 0 && w.name[0])
        snprintf(out, cap, "%s", w.name);
    else
        snprintf(out, cap, "%s", base_name(path));
    return out;
}

static void refresh_sources(void)
{
    char wn[100];
    SdSources *s = &g_job.src;
    SdStepInfo info[SD_STEP_COUNT];
    char first[300];
    int32_t missing;

    set(lvSources, MUIA_List_Quiet, TRUE);
    DoMethod(lvSources, MUIM_List_Clear);

    if (s->adf1[0] || s->adf2[0] || s->hdf[0] || s->lha[0]) {
        const char *season = SdSources_HaveAmiga(s) ? SdSources_AmigaSeason(s) : NULL;
        if (s->adf1[0]) src_line("Amiga disk 1:  %s", base_name(s->adf1));
        if (s->adf2[0]) src_line("Amiga disk 2:  %s", base_name(s->adf2));
        if (s->hdf[0])  src_line("Amiga hard disk image:  %s", base_name(s->hdf));
        if (s->lha[0])  src_line("Amiga .lha:  %s", base_name(s->lha));
        if (SdSources_HaveAmiga(s))
            src_line("   season: %s", season ? season : "(cannot read the team data)");
        if (SdSources_AmigaProblem()[0])
            src_line("   note: %s", SdSources_AmigaProblem());
    } else {
        src_line("Amiga game:  not added");
    }
    if (s->dosDir[0])
        src_line("PC game:  %s", s->dosDir);
    else if (s->dosFloppy1[0] || s->dosFloppy2[0])
        src_line("PC floppies:  %s, %s", s->dosFloppy1[0] ? base_name(s->dosFloppy1) : "(disk 1 missing)",
                 s->dosFloppy2[0] ? base_name(s->dosFloppy2) : "(disk 2 missing)");
    else
        src_line("PC game:  not added");
    missing = SdSources_DosMissing(s, first, sizeof first);
    if (missing)
        src_line("   note: not complete: %d of the game's files are missing (%s ...)", (int)missing, first);
    if (s->dosCd[0])
        src_line("PC CD:  %s", base_name(s->dosCd));
    if (s->dosDir[0] || s->dosCd[0])
        src_line("PC commentary:  %s", SdSources_HaveCommentary(s) ? "found" : "not found (it is on the CD, or in GOG's SFX folder)");
    if (s->jagRom[0])    src_line("Atari Jaguar cartridge:  %s", base_name(s->jagRom));
    if (s->s2020Dir[0])  src_line("SWOS 2020:  %s", s->s2020Dir);
    if (s->world[0])     src_line("World:  %s  (%s)", world_name(s->world, wn, sizeof wn), base_name(s->world));
    for (int32_t i = 0; i < SD_WORLDS_MORE; i++)
        if (s->worldMore[i][0])
            src_line("World:  %s  (%s)", world_name(s->worldMore[i], wn, sizeof wn), base_name(s->worldMore[i]));
    if (s->moonDemo[0])  src_line("Moon demo disk:  %s", base_name(s->moonDemo));

    src_line("");
    src_line("What will be made:");
    SwosData_Plan(&g_job, info);
    for (int32_t i = 0; i < SD_STEP_COUNT; i++) {
        if (i == SD_STEP_WORLD) {
            /* the library names its one step after World 2026-27; each package found is its own line */
            int32_t any = 0;
            if (s->world[0]) {
                src_line("   [x] %s", world_name(s->world, wn, sizeof wn));
                any = 1;
            }
            for (int32_t w = 0; w < SD_WORLDS_MORE; w++)
                if (s->worldMore[w][0]) {
                    src_line("   [x] %s", world_name(s->worldMore[w], wn, sizeof wn));
                    any = 1;
                }
            if (!any)
                src_line("   [ ] World 2026-27, Europe 1984-85 -- need their packages (optional)");
        } else if (info[i].ready) {
            src_line("   [x] %s", info[i].name);
        } else {
            src_line("   [ ] %s -- needs %s", info[i].name, info[i].needs);
        }
    }

    set(lvSources, MUIA_List_Quiet, FALSE);
}

static void append_log(const char *line)
{
    DoMethod(lvLog, MUIM_List_InsertSingle, line, MUIV_List_Insert_Bottom);
    set(lvLog, MUIA_List_Active, MUIV_List_Active_Bottom);
}

static void set_busy_ui(int busy, int kind)
{
    set(btnCancel, MUIA_Disabled, !(busy && (kind == JOB_SCAN || kind == JOB_DOWNLOAD)));
    set(btnGet2627, MUIA_Disabled, busy || !g_netOk || !PROJECT_WORLD_PACKAGE_URL[0]);
    set(btnGet8485, MUIA_Disabled, busy || !g_netOk || !PROJECT_WORLD8485_PACKAGE_URL[0]);
    set(btnAddFile, MUIA_Disabled, busy);
    set(btnAddDir, MUIA_Disabled, busy);
    set(btnClear, MUIA_Disabled, busy);
    set(btnChooseOut, MUIA_Disabled, busy);
    set(btnRun, MUIA_Disabled, busy);
    set(strOut, MUIA_Disabled, busy);
    set(chkMods, MUIA_Disabled, busy);
}

/* Is a download possible now: the TCP/IP stack, the network and AmiSSL? The two buttons are
 * enabled only then; the reason goes to the log, once, when it changes. */
static void refresh_net(void)
{
    static int shown = -1;
    char why[200];
    g_netOk = Download_Available(why, sizeof why);
    snprintf(g_netText, sizeof g_netText, "%s", g_netOk ? "" : why);
    if (!g_netOk && shown != 0) {
        char line[300];
        snprintf(line, sizeof line, "Downloads are not available: %s.", why);
        append_log(line);
    }
    shown = g_netOk;
    set(btnGet2627, MUIA_Disabled, g_busy || !g_netOk || !PROJECT_WORLD_PACKAGE_URL[0]);
    set(btnGet8485, MUIA_Disabled, g_busy || !g_netOk || !PROJECT_WORLD8485_PACKAGE_URL[0]);
}

/* ---- hooks, run in the window's own task ------------------------------------------------------ */

static ULONG hook_log(struct Hook *h, Object *obj, ULONG *msg)
{
    char *line = (char *)msg[0];
    (void)h; (void)obj;
    append_log(line);
    free(line);
    return 0;
}

static ULONG hook_progress(struct Hook *h, Object *obj, ULONG *msg)
{
    LONG done = (LONG)msg[0], total = (LONG)msg[1];
    (void)h; (void)obj;
    set(gauge, MUIA_Gauge_Max, total > 0 ? total : 1);
    set(gauge, MUIA_Gauge_Current, done);
    return 0;
}

static ULONG hook_done(struct Hook *h, Object *obj, ULONG *msg)
{
    int kind = (int)msg[0], rc = (int)msg[1];
    (void)h; (void)obj;
    pthread_join(g_thread, NULL);
    g_busy = 0;
    set_busy_ui(FALSE, 0);
    if (kind == JOB_RUN) {
        char line[400];
        if (rc == 0) {
            append_log("Done: the game data is made.");
            MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK",
                        "The game data is made.\nStart OpenSWOS from its icon.%s",
                        (g_job.src.world[0] || g_job.src.worldMore[0][0])
                            ? "\n\nTo play a world: OPTIONS, then WORLD, in the game."
                            : "");
        } else {
            snprintf(line, sizeof line, "Failed: %s", g_err[0] ? g_err : "(no reason given)");
            append_log(line);
            MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "The game data could not be made:\n%s",
                        g_err[0] ? g_err : "(no reason given)");
        }
    } else if (kind == JOB_DOWNLOAD) {
        char line[1300];
        if (rc == 0) {
            if (SdSources_AddFile(&g_job.src, g_dlDest) == 0) {
                snprintf(line, sizeof line, "Downloaded and added: %s", base_name(g_dlDest));
                append_log(line);
            } else {
                snprintf(line, sizeof line, "Downloaded %s, but it is not a world package.", base_name(g_dlDest));
                append_log(line);
                MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "%s", line);
            }
        } else {
            snprintf(line, sizeof line, "Download failed: %s", g_err);
            append_log(line);
            if (strcmp(g_err, "cancelled") != 0)
                MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "%s", line);
        }
        set(gauge, MUIA_Gauge_Current, 0);
    } else {
        append_log("Search finished.");
    }
    refresh_sources();
    return 0;
}

/* ---- the file requester ------------------------------------------------------------------------ */

static int pick(const char *title, int drawersOnly, char *out, unsigned long cap)
{
    struct Window *w = NULL;
    struct FileRequester *fr;
    int ok = 0;
    get(win, MUIA_Window_Window, &w);
    fr = (struct FileRequester *)AllocAslRequestTags(ASL_FileRequest,
            ASLFR_TitleText, title,
            ASLFR_DrawersOnly, drawersOnly ? TRUE : FALSE,
            ASLFR_InitialDrawer, g_lastDrawer,
            ASLFR_Window, w,
            TAG_DONE);
    if (!fr)
        return 0;
    if (AslRequest(fr, NULL)) {
        snprintf(out, cap, "%s", fr->fr_Drawer ? (const char *)fr->fr_Drawer : "");
        snprintf(g_lastDrawer, sizeof g_lastDrawer, "%s", out);
        if (!drawersOnly)
            AddPart((STRPTR)out, fr->fr_File, (ULONG)cap);
        ok = 1;
    }
    FreeAslRequest(fr);
    return ok;
}

static void do_add_file(void)
{
    char path[1100];
    if (!pick("Add a file: .adf, .hdf, .lha, a CD image, a cartridge, a world package", 0, path, sizeof path))
        return;
    if (SdSources_AddFile(&g_job.src, path) != 0 && SdSources_AddDosCd(&g_job.src, path) != 0)
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "Not recognised as part of the game:\n%s", path);
    refresh_sources();
}

static void do_add_dir(void)
{
    if (!pick("Add a folder: it is searched for the game", 1, g_scanDir, sizeof g_scanDir))
        return;
    append_log("Searching...");
    set_busy_ui(TRUE, JOB_SCAN);
    if (!start_job(JOB_SCAN))
        set_busy_ui(FALSE, 0);
}

static void do_choose_out(void)
{
    char dir[1100];
    if (pick("Where the game data goes", 1, dir, sizeof dir))
        set(strOut, MUIA_String_Contents, dir);
}

/* The assets folder's parent + "/mods": a world is installed there as a mod. */
static void sibling_dir_of(const char *assets, const char *leaf, char *out, unsigned long cap)
{
    char tmp[1100];
    char *cut;
    snprintf(tmp, sizeof tmp, "%s", assets);
    cut = strrchr(tmp, '/');
    if (cut)
        *cut = '\0';
    else if ((cut = strrchr(tmp, ':')) != NULL)
        cut[1] = '\0';
    snprintf(out, cap, "%s%s%s", tmp, tmp[0] && tmp[strlen(tmp) - 1] != ':' ? "/" : "", leaf);
}

static void do_run(void)
{
    SdStepInfo info[SD_STEP_COUNT];
    char *out = NULL;
    ULONG mods = FALSE;
    int any = 0;

    SwosData_Plan(&g_job, info);
    for (int32_t i = 0; i < SD_STEP_COUNT; i++)
        any |= info[i].ready;
    if (!any) {
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "Nothing can be made yet:\nadd your copy of the game first.");
        return;
    }
    get(strOut, MUIA_String_Contents, &out);
    if (!out || !out[0]) {
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "Choose where the game data goes.");
        return;
    }
    snprintf(g_job.outDir, sizeof g_job.outDir, "%s", out);
    get(chkMods, MUIA_Selected, &mods);
    if (mods)
        sibling_dir_of(g_job.outDir, "mods", g_job.modsDir, sizeof g_job.modsDir);
    else
        g_job.modsDir[0] = '\0';
    if (!find_res(g_job.resDir, sizeof g_job.resDir)) {
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK",
                    "The setup's own files are missing:\nthe folders setup/ and data/ of the release\nmust be next to this program.");
        return;
    }
    g_job.log = on_log;
    g_job.progress = on_progress;
    g_job.user = NULL;
    set(gauge, MUIA_Gauge_Current, 0);
    append_log("Making the game data...");
    set_busy_ui(TRUE, JOB_RUN);
    if (!start_job(JOB_RUN))
        set_busy_ui(FALSE, 0);
}

/* A world's package, from the project's site, into <data folder's parent>/downloads. */
static void do_download(const char *url, const char *name)
{
    char *out = NULL, dir[1100];
    if (!url[0])
        return;
    refresh_net();
    if (!g_netOk) {
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "A download is not possible now:\n%s", g_netText);
        return;
    }
    get(strOut, MUIA_String_Contents, &out);
    if (!out || !out[0]) {
        MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "Choose where the game data goes first:\nthe download goes beside it.");
        return;
    }
    sibling_dir_of(out, "downloads", dir, sizeof dir);
    Sg_MakeDirs(dir);
    snprintf(g_dlUrl, sizeof g_dlUrl, "%s", url);
    snprintf(g_dlDest, sizeof g_dlDest, "%s%s%s", dir, dir[strlen(dir) - 1] == ':' ? "" : "/", name);
    {
        char line[1300];
        snprintf(line, sizeof line, "Downloading %s ...", url);
        append_log(line);
    }
    set(gauge, MUIA_Gauge_Current, 0);
    set_busy_ui(TRUE, JOB_DOWNLOAD);
    if (!start_job(JOB_DOWNLOAD))
        set_busy_ui(FALSE, 0);
}

static void do_about(void)
{
    MUI_Request(app, win, 0, "About OpenSWOS Setup", "*_OK",
                "\033c\033bOpenSWOS Setup\033n\n"
                "Version " AMIGA_VERSION " (" RELEASE_DATE ")\n\n"
                "Makes the game data OpenSWOS needs from your own copy of\n"
                "Sensible World of Soccer: the Amiga disks or .lha, the PC\n"
                "game (GOG, CD or its image), the Jaguar cartridge, SWOS 2020,\n"
                "and the optional World 2026-27 and Europe 1984-85 packages.\n\n"
                "OpenSWOS by Ben Baker and its contributors.\n"
                "https://github.com/benbaker76/OpenSWOS\n\n"
                "AmigaOS 4 port and this setup tool by George Sokianos.\n"
                "https://ko-fi.com/walkero");
}

static void do_clear(void)
{
    memset(&g_job.src, 0, sizeof g_job.src);
    refresh_sources();
}

/* ---- the window --------------------------------------------------------------------------------- */

static Object *make_list(void)
{
    return ListObject,
        ReadListFrame,
        MUIA_List_ConstructHook, MUIV_List_ConstructHook_String,
        MUIA_List_DestructHook, MUIV_List_DestructHook_String,
    End;
}

static int open_libs(void)
{
    MUIMasterBase = OpenLibrary(MUIMASTER_NAME, MUIMASTER_VMIN);
    if (!MUIMasterBase)
        return 0;
    IMUIMaster = (struct MUIMasterIFace *)GetInterface(MUIMasterBase, "main", 1, NULL);
    return IMUIMaster != NULL;
}

static void close_libs(void)
{
    if (IMUIMaster)
        DropInterface((struct Interface *)IMUIMaster);
    if (MUIMasterBase)
        CloseLibrary(MUIMasterBase);
}

int main(void)
{
    char defOut[1024];
    ULONG sigs = 0;
    int running = 1;

    if (!open_libs()) {
        puts("OpenSWOS Setup needs MUI (muimaster.library).");
        return 20;
    }

    hLog.h_Entry = (HOOKFUNC)hook_log;
    hProgress.h_Entry = (HOOKFUNC)hook_progress;
    hDone.h_Entry = (HOOKFUNC)hook_done;

    SwosData_DefaultAssetsDir(defOut, sizeof defOut);
    snprintf(g_lastDrawer, sizeof g_lastDrawer, "%s", "");

    app = ApplicationObject,
        MUIA_Application_Title, "OpenSWOS Setup",
        MUIA_Application_Version, "$VER: " VSTRING,
        MUIA_Application_Description, "Makes OpenSWOS's game data from your copy of SWOS",
        MUIA_Application_Base, "OPENSWOSSETUP",
        MUIA_Application_Menustrip, MenustripObject,
            Child, MenuObjectT("Project"),
                Child, miAbout = MenuitemObject, MUIA_Menuitem_Title, "About...", MUIA_Menuitem_Shortcut, "?", End,
                Child, MenuitemObject, MUIA_Menuitem_Title, NM_BARLABEL, End,
                Child, miQuit = MenuitemObject, MUIA_Menuitem_Title, "Quit", MUIA_Menuitem_Shortcut, "Q", End,
            End,
        End,
        SubWindow, win = WindowObject,
            MUIA_Window_Title, "OpenSWOS Setup",
            MUIA_Window_ID, MAKE_ID('S', 'W', 'S', 'U'),
            WindowContents, VGroup,
                Child, TextObject, MUIA_Text_Contents,
                    "\033cMakes OpenSWOS's game data from your own copy\nof Sensible World of Soccer.", End,
                Child, HGroup, MUIA_VertWeight, 200,
                    Child, VGroup, GroupFrameT("1. Your copy of the game"), MUIA_HorizWeight, 100,
                        Child, ListviewObject, MUIA_Listview_List, lvSources = make_list(), End,
                        Child, HGroup,
                            Child, btnAddFile = SimpleButton("Add _file..."),
                            Child, btnAddDir = SimpleButton("Add f_older..."),
                            Child, btnClear = SimpleButton("_Clear"),
                        End,
                    End,
                    Child, BalanceObject, End,          /* drag to share the width */
                    Child, VGroup, GroupFrameT("Worlds (optional)"), MUIA_HorizWeight, 40,
                        Child, TextObject, MUIA_Text_Contents,
                            "World 2026-27 is today's football: the clubs,\n"
                            "players and competitions of the 2026-27 season\n"
                            "(the SWOS 96/97 Mod, by Davide Lorigliola).\n"
                            "Europe 1984-85 is another. Each is a download\n"
                            "of its own; the game plays 96/97 until you turn\n"
                            "a world on: OPTIONS, then WORLD, in the game.", End,
                        Child, VGroup,
                            Child, btnGet2627 = SimpleButton("Download World 2026-27"),
                            Child, btnGet8485 = SimpleButton("Download Europe 1984-85"),
                        End,
                        Child, VSpace(0),            /* the group may grow: text and buttons stay at the top */
                    End,
                End,
                Child, VGroup, GroupFrameT("2. Where the data goes"),
                    Child, HGroup,
                        Child, strOut = StringObject, StringFrame, MUIA_String_MaxLen, 1024,
                                        MUIA_String_Contents, defOut, End,
                        Child, btnChooseOut = SimpleButton("Choose..."),
                    End,
                    Child, HGroup,
                        Child, chkMods = CheckMark(TRUE),
                        Child, LLabel1("Install worlds as mods (next to the data, in mods/)"),
                        Child, HSpace(0),
                    End,
                End,
                Child, VGroup, GroupFrameT("3. Make the data"), MUIA_VertWeight, 40,
                    Child, HGroup,
                        Child, btnRun = SimpleButton("_Make game data"),
                        Child, btnCancel = SimpleButton("Cancel"),
                    End,
                    Child, ListviewObject, MUIA_VertWeight, 20, MUIA_Listview_List, lvLog = make_list(), End,
                    Child, gauge = GaugeObject, GaugeFrame, MUIA_Gauge_Horiz, TRUE, MUIA_Gauge_Max, 100, End,
                End,
            End,
        End,
    End;

    if (!app) {
        puts("OpenSWOS Setup: cannot make the window.");
        close_libs();
        return 20;
    }

    DoMethod(win, MUIM_Notify, MUIA_Window_CloseRequest, TRUE, app, 2, MUIM_Application_ReturnID,
             MUIV_Application_ReturnID_Quit);
    DoMethod(miAbout, MUIM_Notify, MUIA_Menuitem_Trigger, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID, ID_ABOUT);
    DoMethod(miQuit, MUIM_Notify, MUIA_Menuitem_Trigger, MUIV_EveryTime, app, 2, MUIM_Application_ReturnID,
             MUIV_Application_ReturnID_Quit);
    DoMethod(btnAddFile, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_ADDFILE);
    DoMethod(btnAddDir, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_ADDDIR);
    DoMethod(btnClear, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_CLEAR);
    DoMethod(btnChooseOut, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_CHOOSEOUT);
    DoMethod(btnRun, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_RUN);
    DoMethod(btnCancel, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_CANCEL);
    DoMethod(btnGet2627, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_GET2627);
    DoMethod(btnGet8485, MUIM_Notify, MUIA_Pressed, FALSE, app, 2, MUIM_Application_ReturnID, ID_GET8485);
    /* the network may come up (or go) meanwhile: look again whenever the window is made active */
    DoMethod(win, MUIM_Notify, MUIA_Window_Activate, TRUE, app, 2, MUIM_Application_ReturnID, ID_RECHECK);
    set(btnCancel, MUIA_Disabled, TRUE);

    /* what an earlier run was made from */
    SwosData_LoadSources(defOut, &g_job.src);

    set(win, MUIA_Window_Open, TRUE);
    refresh_sources();
    refresh_net();

    while (running) {
        LONG id = (LONG)DoMethod(app, MUIM_Application_NewInput, &sigs);
        switch (id) {
        case MUIV_Application_ReturnID_Quit:
            if (g_busy)
                MUI_Request(app, win, 0, "OpenSWOS Setup", "*_OK", "Please wait: a job is still running.");
            else
                running = 0;
            break;
        case ID_ADDFILE:   if (!g_busy) do_add_file(); break;
        case ID_ADDDIR:    if (!g_busy) do_add_dir(); break;
        case ID_CLEAR:     if (!g_busy) do_clear(); break;
        case ID_CHOOSEOUT: if (!g_busy) do_choose_out(); break;
        case ID_RUN:       if (!g_busy) do_run(); break;
        case ID_ABOUT:     do_about(); break;
        case ID_CANCEL:    g_cancel = 1; break;
        case ID_RECHECK:   if (!g_busy) refresh_net(); break;
        case ID_GET2627:   if (!g_busy) do_download(PROJECT_WORLD_PACKAGE_URL, "OpenSWOS-World-2627.zip"); break;
        case ID_GET8485:   if (!g_busy) do_download(PROJECT_WORLD8485_PACKAGE_URL, "OpenSWOS-World-8485.zip"); break;
        default: break;
        }
        if (running && sigs)
            sigs = Wait(sigs | SIGBREAKF_CTRL_C);
        if (sigs & SIGBREAKF_CTRL_C) {
            if (g_busy) g_cancel = 1;
            else running = 0;
        }
    }

    set(win, MUIA_Window_Open, FALSE);
    MUI_DisposeObject(app);
    close_libs();
    return 0;
}
