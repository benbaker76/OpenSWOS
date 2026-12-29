/*
 * replay_dir.c -- Windows: a folder's files with their sizes and times in one go.
 *
 * Asking for each file on its own (stat) opens each of them: 1200 replays took over eleven seconds
 * the first time after the computer was started. The folder's own list has it all, in a few
 * milliseconds. Its own file because <windows.h> must not meet the game's headers.
 */
#include <stdint.h>

int32_t ReplayDir_Each(const char *dir, void (*each)(const char *name, int64_t size, int64_t mtime, void *ctx), void *ctx);

#if (defined(_WIN32) || defined(__CYGWIN__)) && !defined(SWOS_OGXBOX_BUILD)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#ifdef __CYGWIN__
#include <sys/cygwin.h>
#endif

/* Each file (no folders) of `dir`; size -1 for one to be asked for on its own (a link). 0 when the
 * folder could not be listed so. */
int32_t ReplayDir_Each(const char *dir, void (*each)(const char *name, int64_t size, int64_t mtime, void *ctx), void *ctx)
{
    enum { kLong = 2048 };
    WCHAR path[kLong + 4];
    WIN32_FIND_DATAW f;
    HANDLE h;
#ifdef __CYGWIN__
    if (cygwin_conv_path(CCP_POSIX_TO_WIN_W, dir, path, kLong * sizeof path[0]) != 0)
        return 0;
#else
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, dir, -1, path, kLong))
        return 0;
#endif
    wcscat(path, L"\\*");
    h = FindFirstFileExW(path, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        char name[1024];
        const int64_t ticks = (int64_t)f.ftLastWriteTime.dwHighDateTime << 32 | f.ftLastWriteTime.dwLowDateTime;
        const int32_t link = (f.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_SYSTEM)) != 0;
        if ((f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ||
            !WideCharToMultiByte(CP_UTF8, 0, f.cFileName, -1, name, sizeof name, NULL, NULL))
            continue;
        each(name, link ? -1 : (int64_t)f.nFileSizeHigh << 32 | f.nFileSizeLow,
             (ticks - 116444736000000000LL) / 10000000, ctx);       /* (100 ns since 1601: seconds since 1970) */
    } while (FindNextFileW(h, &f));
    FindClose(h);
    return 1;
}
#else
int32_t ReplayDir_Each(const char *dir, void (*each)(const char *name, int64_t size, int64_t mtime, void *ctx), void *ctx)
{
    (void)dir; (void)each; (void)ctx;
    return 0;
}
#endif
