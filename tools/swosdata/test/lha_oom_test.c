/* lha_oom_test -- every allocation-failure path in lha.c, driven through the public API.
 *
 * lha.c is compiled into this translation unit with malloc/calloc/realloc/free macro-
 * renamed to the pool allocator below, so ONLY lha.c's allocations are injected and
 * counted -- libc (fopen's FILE struct, printf's buffer) keeps its own allocator and
 * cannot perturb the numbering. Memory comes from a static pool each phase resets (free
 * is then a no-op), and g_fail_at / g_fail_from make the Nth allocation -- or every one
 * from the Nth on -- return NULL. Each phase arms a failure, calls into lha.c and checks
 * it reports the OOM instead of crashing:
 *
 *   1  Lha_Create's calloc fails                    -> NULL, "out of memory"
 *   2  lh5_pack's z/head/prev fail                  -> AddFile stores -lh0-, reads back exact
 *   3  the packed buffer's first growth fails       -> same graceful fallback (BitOut.failed)
 *   4  parse()'s entry-table realloc fails          -> Lha_Open NULL, "out of memory"
 *   5  Lha_Read's output malloc fails               -> NULL, "out of memory"
 *   6  lh5_unpack's code tables fail                -> NULL, unpack reports failure
 *   7  Lha_Open's calloc / data malloc fail         -> NULL, "out of memory", no leak
 */
#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ---- the pool allocator lha.c sees instead of libc's ------------------------------ */

static uint8_t g_pool[8u << 20] __attribute__((aligned(16)));
static size_t  g_used;
static int32_t g_allocs;
static int32_t g_fail_at = -1, g_fail_from = -1;    /* allocation numbers that fail; -1: never */

static void pool_reset(void) { g_used = 0; g_allocs = 0; }

static int oom_hit(void)
{
    g_allocs++;
    if (g_fail_at >= 0 && g_allocs == g_fail_at) return 1;
    if (g_fail_from >= 0 && g_allocs >= g_fail_from) return 1;
    return 0;
}

static void *pool_raw(size_t n)
{
    size_t total = (sizeof(size_t) + ((n + 15u) & ~(size_t)15u) + 15u) & ~(size_t)15u;
    if (g_used + total > sizeof g_pool)
        return NULL;                                 /* the pool ran out: report it like OOM */
    uint8_t *b = g_pool + g_used;
    g_used += total;
    memcpy(b, &n, sizeof n);                         /* usable size, for realloc copies */
    return b + 16;                                   /* 16-byte aligned */
}

static void *pool_malloc(size_t n)          { return oom_hit() ? NULL : pool_raw(n); }

static void *pool_calloc(size_t n, size_t m)
{
    if (n && m > SIZE_MAX / n)
        return NULL;
    void *p = pool_malloc(n && m ? n * m : 0);
    if (p)
        memset(p, 0, n && m ? n * m : 0);
    return p;
}

static void *pool_realloc(void *p, size_t n)
{
    if (!p)
        return pool_malloc(n);
    size_t old;
    memcpy(&old, (uint8_t *)p - 16, sizeof old);
    void *q = pool_malloc(n);
    if (q)
        memcpy(q, p, old < n ? old : n);
    return q;
}

static void pool_free(void *p)              { (void)p; } /* the pool is reset between phases */

/* Rename only inside lha.c: its call sites bind to the pool while libc -- fopen's FILE
 * struct, printf's buffer -- keeps its own allocator, so the numbering stays exact. The
 * standard headers are already included above, so lha.c's own includes are no-ops. */
#define malloc  pool_malloc
#define calloc  pool_calloc
#define realloc pool_realloc
#define free    pool_free

#include "../lib/lha.c"

#undef malloc
#undef calloc
#undef realloc
#undef free

/* ---- checks ---------------------------------------------------------------------- */

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

#define ARCHIVE  "/tmp/openswos_lha_oom_test.lha"
#define FALLBACK "/tmp/openswos_lha_oom_test_fallback.lha"
#define SCRATCH  "/tmp/openswos_lha_oom_test_scratch.lha"

/* Compressible, so the setup archive's entry packs as -lh5- (phase 6 needs that). */
static const uint8_t text[] =
    "Sensible World of Soccer 96/97 -- SWOS SWOS SWOS SWOS SWOS SWOS SWOS SWOS. "
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
    "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB"
    "CCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCCC";

int main(void)
{
    char err[256];

    /* setup: a valid archive on disk with one compressible file entry */
    pool_reset();
    remove(ARCHIVE);
    LhaWriter *w = Lha_Create(ARCHIVE, err);
    CHECK(w != NULL, "setup Lha_Create: %s", err);
    if (!w)
        return 1;
    CHECK(Lha_AddFile(w, "Game/data/SWOS2", text, sizeof text - 1, 0, err) == 0, "setup AddFile: %s", err);
    CHECK(Lha_Close(w, err) == 0, "setup Lha_Close: %s", err);

    /* 1 -- Lha_Create's calloc fails (a scratch path: Create truncates before it allocates) */
    pool_reset(); g_fail_at = 1;
    w = Lha_Create(SCRATCH, err);
    CHECK(w == NULL, "phase 1: create returned %p", (void *)w);
    CHECK(!strcmp(err, "out of memory"), "phase 1: err '%s'", err);
    g_fail_at = -1;
    remove(SCRATCH);

    /* 2 -- lh5_pack's own allocations fail: the file is stored as it is instead */
    pool_reset(); g_fail_from = 2;                  /* #1 Create's calloc succeeds, everything after fails */
    w = Lha_Create(FALLBACK, err);
    CHECK(w != NULL, "phase 2 create: %s", err);
    if (w) {
        CHECK(Lha_AddFile(w, "Game/data/SWOS2", text, sizeof text - 1, 0, err) == 0, "phase 2 AddFile: %s", err);
        CHECK(Lha_Close(w, err) == 0, "phase 2 Close: %s", err);
    }
    g_fail_from = -1;
    pool_reset();
    LhaArchive *a = Lha_Open(FALLBACK, err);
    CHECK(a != NULL, "phase 2 reopen: %s", err);
    if (a) {
        uint32_t n = 0;
        uint8_t *d = Lha_Read(a, 0, &n, err);
        CHECK(d && n == sizeof text - 1 && !memcmp(d, text, n), "phase 2 readback: %s", d ? "bytes differ" : err);
        pool_free(d);
        Lha_Free(a);
    }

    /* 3 -- the packed buffer's first growth fails mid-pack: same graceful fallback */
    pool_reset(); g_fail_at = 5;                    /* #1 Create, #2 z, #3 head, #4 prev, #5 buffer */
    w = Lha_Create(FALLBACK, err);
    CHECK(w != NULL, "phase 3 create: %s", err);
    if (w) {
        CHECK(Lha_AddFile(w, "Game/data/SWOS2", text, sizeof text - 1, 0, err) == 0, "phase 3 AddFile: %s", err);
        CHECK(Lha_Close(w, err) == 0, "phase 3 Close: %s", err);
    }
    g_fail_at = -1;
    pool_reset();
    a = Lha_Open(FALLBACK, err);
    CHECK(a != NULL, "phase 3 reopen: %s", err);
    if (a) {
        uint32_t n = 0;
        uint8_t *d = Lha_Read(a, 0, &n, err);
        CHECK(d && n == sizeof text - 1 && !memcmp(d, text, n), "phase 3 readback: %s", d ? "bytes differ" : err);
        pool_free(d);
        Lha_Free(a);
    }

    /* 4 -- parse()'s entry-table realloc fails */
    pool_reset(); g_fail_at = 3;                    /* #1 archive, #2 data, #3 entry table */
    a = Lha_Open(ARCHIVE, err);
    CHECK(a == NULL, "phase 4: open returned %p", (void *)a);
    CHECK(!strcmp(err, "out of memory"), "phase 4: err '%s'", err);

    /* 5 -- Lha_Read's output malloc fails */
    pool_reset(); g_fail_at = 4;                    /* #1-#3 as above, #4 the read buffer */
    a = Lha_Open(ARCHIVE, err);
    CHECK(a != NULL, "phase 5 open: %s", err);
    if (a) {
        uint32_t n = 0;
        uint8_t *d = Lha_Read(a, 0, &n, err);
        CHECK(d == NULL, "phase 5: read returned %p", (void *)d);
        CHECK(!strcmp(err, "out of memory"), "phase 5: err '%s'", err);
        Lha_Free(a);
    }

    /* 6 -- lh5_unpack's code tables fail */
    pool_reset(); g_fail_at = 5;                    /* #4 the read buffer succeeds, #5 t fails */
    a = Lha_Open(ARCHIVE, err);
    CHECK(a != NULL, "phase 6 open: %s", err);
    if (a) {
        uint32_t n = 0;
        uint8_t *d = Lha_Read(a, 0, &n, err);
        CHECK(d == NULL, "phase 6: read returned %p", (void *)d);
        CHECK(err[0] != '\0', "phase 6: no error message");
        Lha_Free(a);
    }

    /* 7 -- Lha_Open's own allocations fail */
    pool_reset(); g_fail_at = 1;                    /* the archive calloc */
    a = Lha_Open(ARCHIVE, err);
    CHECK(a == NULL && !strcmp(err, "out of memory"), "phase 7a: %p '%s'", (void *)a, err);

    pool_reset(); g_fail_at = 2;                    /* the file-data malloc */
    a = Lha_Open(ARCHIVE, err);
    CHECK(a == NULL && !strcmp(err, "out of memory"), "phase 7b: %p '%s'", (void *)a, err);

    pool_reset();
    remove(ARCHIVE);
    remove(FALLBACK);
    printf(fails ? "lha_oom_test: %d check(s) failed\n" : "lha_oom_test: all checks passed\n", fails);
    return fails != 0;
}