/*
 * phone_fetch_ini_test.c -- unit tests for ini_set()/ini_value() in src/phone_fetch.c:
 * the phone's end of the Wi-Fi copy from OpenSWOS Setup rewrites its SWOS.ini with the
 * GAME OPTIONS and [mods] lists the setup sent.
 *
 * Bug under test (fixed on branch fix/phone-fetch-ini-set-oob, 2026-12-31): ini_set()
 * assembled "key=value\n" into a fixed char add[256] and then used snprintf()'s RETURN
 * VALUE -- the length it WOULD have written -- for the memcpy into the result. The mods
 * lists arrive over the network and can be up to MODS_LIST_MAX (2048) characters, so a
 * value over 255 characters read past the stack buffer (ASan: stack-buffer-overflow) and
 * the NUL inside add truncated the rewritten SWOS.ini at the insertion point, silently
 * losing everything after it.
 *
 * ini_set/ini_value are static, so the test includes the .c and stubs the three
 * non-libc symbols it references (never reached from the ini functions).
 *
 * Build and run (ASan+UBSan catch the original bug):
 *   gcc -O1 -g -std=gnu11 -fsanitize=address,undefined -DSWOS_SDL_BUILD \
 *       -Iinclude -Isrc tests/unit/phone_fetch_ini_test.c -o build/unit/phone_fetch_ini_test
 *   ./build/unit/phone_fetch_ini_test
 *
 * Convention: tests/mjson_index.c -- standalone main(), asserts, no framework.
 */
#define SWOS_SDL_BUILD 1

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The three symbols src/phone_fetch.c needs at link time (its copy/HTTP paths are not
 * exercised here; ini_set/ini_value touch neither). */
const char *Mods_Root(void) { return "mods"; }
const char *swos_user_dir(void) { return "user"; }
const char *swos_assets_dir(void) { return "assets"; }

#include "../../src/phone_fetch.c"

static int s_failures;

#define CHECK(cond, ...)                                                        \
    do {                                                                         \
        if (!(cond)) {                                                            \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                  \
            fprintf(stderr, __VA_ARGS__);                                         \
            fputc('\n', stderr);                                                  \
            s_failures++;                                                         \
        }                                                                          \
    } while (0)

/* A value of n characters, letters only: ini_value cuts at ';' and whitespace, and the
 * mods lists the setup sends are comma-separated names, so no spaces inside. */
static char *long_value(size_t n)
{
    char *v = malloc(n + 1);
    size_t i;
    if (!v)
        exit(2);
    for (i = 0; i < n; i++)
        v[i] = (char)('a' + (int)(i % 26));
    v[n] = 0;
    return v;
}

/* The key already exists in its section: replaced in place, the rest untouched. */
static void test_replace_short_value(void)
{
    char *text = strdup("[mods]\nenabled=old-mod\n[other]\nx=1\n");
    char *out = ini_set(text, "mods", "enabled", "new-mod");
    CHECK(out && !strcmp(out, "[mods]\nenabled=new-mod\n[other]\nx=1\n"),
          "replace short: got <%s>", out ? out : "(null)");
    free(out);
}

/* The key is absent but its section exists: added at the end of the section. */
static void test_insert_short_value(void)
{
    char *text = strdup("[mods]\nother-key=1\n[other]\nx=1\n");
    char *out = ini_set(text, "mods", "enabled", "new-mod");
    CHECK(out && !strcmp(out, "[mods]\nother-key=1\nenabled=new-mod\n[other]\nx=1\n"),
          "insert short: got <%s>", out ? out : "(null)");
    free(out);
}

/* THE BUG: a 300-character value on the insertion path. Unfixed: stack OOB read in the
 * memcpy of add[al] and the result truncated at the inserted line's NUL. */
static void test_insert_long_value(void)
{
    const size_t n = 300;
    char *value = long_value(n);
    char *text = strdup("[mods]\nother-key=1\n[other]\nx=1\n");
    char *expected = malloc(strlen("[mods]\nother-key=1\n") + strlen("enabled=") + n +
                            strlen("\n[other]\nx=1\n") + 1);
    char back[512];
    char *out;
    if (!expected)
        exit(2);
    sprintf(expected, "[mods]\nother-key=1\nenabled=%s\n[other]\nx=1\n", value);
    out = ini_set(text, "mods", "enabled", value);
    CHECK(out && !strcmp(out, expected),
          "insert long (%zu): expected the full value and the intact tail, got <%s>",
          n, out ? out : "(null)");
    CHECK(out && strlen(out) == strlen(expected),
          "insert long (%zu): nothing truncated (strlen %zu, expected %zu)", n,
          out ? strlen(out) : (size_t)0, strlen(expected));
    /* Round trip: reading the key back gives exactly what was written. */
    CHECK(out && ini_value(out, "mods", "enabled", back, sizeof back) && !strcmp(back, value),
          "insert long (%zu): ini_value round trip", n);
    free(expected);
    free(value);
    free(out);
}

/* The worst case take_options can produce: a MODS_LIST_MAX-1 character mods list. */
static void test_insert_mods_list_max_value(void)
{
    const size_t n = MODS_LIST_MAX - 1;
    char *value = long_value(n);
    char *text = strdup("[mods]\n");
    char *out = ini_set(text, "mods", "enabled", value);
    size_t want = strlen("[mods]\nenabled=") + n + 1;   /* + the '\n' */
    CHECK(out && strlen(out) == want,
          "insert MODS_LIST_MAX: strlen %zu, expected %zu", out ? strlen(out) : (size_t)0, want);
    CHECK(out && !strncmp(out + strlen("[mods]\nenabled="), value, n),
          "insert MODS_LIST_MAX: the full value is present");
    free(value);
    free(out);
}

/* The replacement path with a long value (was already in bounds; regression guard). */
static void test_replace_long_value(void)
{
    const size_t n = 400;
    char *value = long_value(n);
    char *text = strdup("[mods]\nenabled=old\n[other]\nx=1\n");
    char *expected = malloc(strlen("[mods]\nenabled=") + n + strlen("\n[other]\nx=1\n") + 1);
    char *out;
    if (!expected)
        exit(2);
    sprintf(expected, "[mods]\nenabled=%s\n[other]\nx=1\n", value);
    out = ini_set(text, "mods", "enabled", value);
    CHECK(out && !strcmp(out, expected), "replace long (%zu)", n);
    free(expected);
    free(value);
    free(out);
}

/* The section is absent: appended at the end. */
static void test_new_section(void)
{
    char *text = strdup("[other]\nx=1\n");
    char *out = ini_set(text, "mods", "enabled", "new-mod");
    CHECK(out && !strcmp(out, "[other]\nx=1\n\n[mods]\nenabled=new-mod\n"),
          "new section: got <%s>", out ? out : "(null)");
    free(out);
}

/* A file whose last line has no newline still gets the inserted line on its own line. */
static void test_insert_no_trailing_newline(void)
{
    char *text = strdup("[mods]\nx=1");
    char *out = ini_set(text, "mods", "enabled", "m1");
    CHECK(out && !strcmp(out, "[mods]\nx=1\nenabled=m1\n"),
          "insert without trailing newline: got <%s>", out ? out : "(null)");
    free(out);
}

int main(void)
{
    test_replace_short_value();
    test_insert_short_value();
    test_insert_long_value();
    test_insert_mods_list_max_value();
    test_replace_long_value();
    test_new_section();
    test_insert_no_trailing_newline();
    if (s_failures) {
        fprintf(stderr, "phone_fetch_ini_test: %d check(s) FAILED\n", s_failures);
        return 1;
    }
    printf("phone_fetch_ini_test: all checks passed\n");
    return 0;
}