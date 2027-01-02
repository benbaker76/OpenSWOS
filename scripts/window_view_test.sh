#!/usr/bin/env bash
# Exercise the real view-change handler without a window manager or second monitor.
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^void Platform_ViewChanged(void)$/,/^}/p' src/platform_sdl.c > "$tmp/view.inc"
"${CC:-cc}" -std=c99 -I"$tmp" -x c -o "$tmp/test" - <<'C'
#include <stdio.h>
enum { SDL_WINDOW_MAXIMIZED = 0x80 };
static int s_renderer = 1, s_gpu, s_window = 1, s_pinned_w, s_win_scale_current = 3;
static int _screen_width = 484, _screen_height = 272;
static int flags, fullscreen, scaled, resized, width, height;

static int full_screen_now(void) { return fullscreen; }
static int SDL_GetWindowFlags(int window) { return flags; }
static void apply_picture_scaling(void) { scaled++; }
static void SDL_SetWindowSize(int window, int w, int h)
{
    resized++;
    width = w;
    height = h;
}
#include "view.inc"

int main(void)
{
    int failed = 0;
    for (int i = 0; i < 4; i++) {
        const char *names[] = {"windowed", "maximized", "fullscreen", "pinned"};
        flags = i == 1 ? SDL_WINDOW_MAXIMIZED : 0;
        fullscreen = i == 2;
        s_pinned_w = i == 3 ? 900 : 0;
        scaled = resized = 0;
        Platform_ViewChanged();
        if (scaled != 1 || resized != (i == 0) ||
            (resized && (width != 1452 || height != 816))) {
            fprintf(stderr, "%s: scaling calls=%d, resize calls=%d\\n", names[i], scaled, resized);
            failed++;
        }
    }
    return failed;
}
C
"$tmp/test"
