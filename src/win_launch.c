/*
 * win_launch.c -- another program started from the Windows (Cygwin) build with no console window.
 *
 * SWOS.exe is a windowed program and has no console. Cygwin's posix_spawn and spawnv make one for
 * what they start, and without Cygwin's own cygwin-console-helper.exe, which a player's machine does
 * not have, it is a window on the screen for as long as the program runs: seen beside the setup's
 * data update (2026-12-29). Windows' CreateProcess makes none for a windowed program.
 *
 * Its own file because <windows.h> must not meet the game's headers.
 */
#include "win_launch.h"

#if defined(__CYGWIN__)

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <sys/cygwin.h>

/* arg after *out as the Microsoft C runtime reads a command line: in quotes, a quote inside with a
 * backslash, the backslashes before a quote doubled. (Cygwin's reads it so too, but for backslashes
 * at an argument's very end, which stay doubled: a folder's, where one more does no harm.) Always
 * in quotes: Cygwin's looks for files matching a * or ? outside them. */
static WCHAR *put_arg(WCHAR *out, const WCHAR *arg)
{
    size_t slashes = 0;
    *out++ = L'"';
    for (; *arg; arg++) {
        if (*arg == L'\\') {
            slashes++;
        } else {
            if (*arg == L'"')
                for (slashes++; slashes; slashes--)
                    *out++ = L'\\';
            slashes = 0;
        }
        *out++ = *arg;
    }
    for (; slashes; slashes--)
        *out++ = L'\\';
    *out++ = L'"';
    return out;
}

static WCHAR *wide(const char *s)
{
    const int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    WCHAR *w = n > 0 ? (WCHAR *)malloc((size_t)n * sizeof *w) : NULL;
    if (w)
        MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

uint32_t WinLaunch(char *const *argv)
{
    WCHAR *program = (WCHAR *)cygwin_create_path(CCP_POSIX_TO_WIN_W | CCP_ABSOLUTE, argv[0]);
    WCHAR *folder = (WCHAR *)cygwin_create_path(CCP_POSIX_TO_WIN_W | CCP_ABSOLUTE, ".");
    WCHAR *line = NULL, *out;
    size_t room = 1;
    uint32_t pid = 0;
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    if (!program || !folder)
        goto done;
    room += 2 * wcslen(program) + 3;
    for (int i = 1; argv[i]; i++)
        room += 2 * strlen(argv[i]) + 3;                /* (never fewer bytes than UTF-16 units) */
    line = out = (WCHAR *)malloc(room * sizeof *line);
    if (!line)
        goto done;
    out = put_arg(out, program);
    for (int i = 1; argv[i]; i++) {
        WCHAR *w = wide(argv[i]);
        if (!w)
            goto done;
        *out++ = L' ';
        out = put_arg(out, w);
        free(w);
    }
    *out = 0;
    cygwin_internal(CW_SYNC_WINENV);    /* (setenv is Cygwin's own until told: SWOS_RELAUNCH_PARENT) */
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (CreateProcessW(program, line, NULL, NULL, FALSE, 0, NULL, folder, &si, &pi)) {
        pid = (uint32_t)pi.dwProcessId;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else
        fprintf(stderr, "[launch] %s: Windows error %lu\n", argv[0], (unsigned long)GetLastError());
done:
    free(line);
    free(folder);
    free(program);
    return pid;
}

void WinLaunch_ForgetEnv(const char *name)
{
    SetEnvironmentVariableA(name, NULL);
}

#else
typedef int win_launch_is_the_windows_builds;           /* (an empty file is not C) */
#endif
