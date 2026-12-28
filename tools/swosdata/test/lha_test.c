/* lha_test -- write an archive with Lha_Create/Lha_AddFile/Lha_Close, read every entry back
 * (so valid archives keep parsing), then check that a crafted header cannot slip past the
 * bounds test in parse(). The craft wraps a level-1 entry's packed size so that
 * e.offset + e.packed overflows 32 bits and lands on a NUL byte inside the header: the old
 * `next > len` check passed (the wrapped value is small), while `packed > len - offset`
 * rejects it. Both files go to /tmp and are removed afterwards. Exit 0 when all checks pass. */
#include "lha.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARCHIVE "/tmp/openswos_lha_test.lha"
#define CRAFTED "/tmp/openswos_lha_test_crafted.lha"

static int fails = 0;
#define CHECK(cond, ...) do { if (!(cond)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); fails++; } } while (0)

int main(void)
{
    char err[256];

    /* ---- round trip: what the writer makes, the reader must take back ---- */
    static const uint8_t text[] = "Sensible World of Soccer 96/97 -- the quick brown fox jumps over the lazy dog. "
                                  "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
    static uint8_t big[40000];                       /* compressible, so -lh5- really packs it */
    for (size_t i = 0; i < sizeof big; i++) big[i] = (uint8_t)(i / 97);

    remove(ARCHIVE);
    remove(CRAFTED);
    LhaWriter *w = Lha_Create(ARCHIVE, err);
    CHECK(w != NULL, "Lha_Create: %s", err);
    if (!w) return 1;
    CHECK(Lha_AddFile(w, "Game/data/SWOS2", text, sizeof text - 1, 0, err) == 0, "AddFile small: %s", err);
    CHECK(Lha_AddFile(w, "Game/data/teams.bin", big, sizeof big, 0, err) == 0, "AddFile big: %s", err);
    CHECK(Lha_AddDir(w, "Game/save/", 0, err) == 0, "AddDir: %s", err);
    CHECK(Lha_Close(w, err) == 0, "Lha_Close: %s", err);

    LhaArchive *a = Lha_Open(ARCHIVE, err);
    CHECK(a != NULL, "Lha_Open: %s", err);
    if (a) {
        const char *want[3] = { "Game/data/SWOS2", "Game/data/teams.bin", "Game/save/" };
        uint32_t n;
        uint8_t *d;
        CHECK(Lha_Count(a) == 3, "count %d != 3", (int)Lha_Count(a));
        for (int i = 0; i < Lha_Count(a); i++)
            CHECK(strcmp(Lha_Path(a, i), want[i]) == 0, "path[%d] '%s' != '%s'", i, Lha_Path(a, i), want[i]);
        d = Lha_Read(a, 0, &n, err);
        CHECK(d && n == sizeof text - 1 && !memcmp(d, text, n), "read small: %s", d ? "bytes differ" : err);
        free(d);
        d = Lha_Read(a, 1, &n, err);                 /* CRC-checked unpack */
        CHECK(d && n == sizeof big && !memcmp(d, big, n), "read big: %s", d ? "bytes differ" : err);
        free(d);
        CHECK(Lha_Size(a, 2) == 0, "folder size != 0");
        CHECK(Lha_Find(a, "game/data/swos2") == 0, "Lha_Find is case-insensitive");
        Lha_Free(a);
    }

    /* ---- the craft: wrap the first entry's packed size onto a NUL inside its header ---- */
    static uint8_t buf[1 << 20];
    size_t len = 0;
    FILE *f = fopen(ARCHIVE, "rb");
    CHECK(f != NULL, "reopen %s", ARCHIVE);
    if (f) { len = fread(buf, 1, sizeof buf, f); fclose(f); }

    if (len > 32 && buf[2] == '-' && buf[3] == 'l') {
        /* Walk the level-1 header as parse() does: h[0] is the header size, then the
         * directory extension blocks (each `sz` bytes, 0 terminating the chain). */
        uint32_t base = (uint32_t)buf[0] + 2;
        uint32_t q = base, extBytes = 0;
        uint32_t sz = (uint32_t)buf[base - 2] | ((uint32_t)buf[base - 1] << 8);
        while (sz) {
            if (q + sz > len || sz < 3) break;       /* our own archive: cannot happen */
            extBytes += sz;
            q += sz;
            sz = (uint32_t)buf[q - 2] | ((uint32_t)buf[q - 1] << 8);
        }
        /* A NUL before the entry data, outside the packed field we patch: parse() ends its
         * loop there, so a wrapped `next` landing on it is accepted as "end of archive". */
        uint32_t T = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < base && i < q; i++) {
            if (i >= 7 && i <= 10) continue;         /* the packed field itself */
            if (buf[i] == 0) { T = i; break; }
        }
        if (T == 0xFFFFFFFFu) {
            CHECK(0, "no NUL byte found in the header region of %s", ARCHIVE);
        } else {
            /* e.offset + e.packed == base + skip (mod 2^32), so P = T - base wraps onto T. */
            uint32_t P = T - base;
            buf[7] = (uint8_t)P; buf[8] = (uint8_t)(P >> 8); buf[9] = (uint8_t)(P >> 16); buf[10] = (uint8_t)(P >> 24);
            f = fopen(CRAFTED, "wb");
            CHECK(f != NULL, "write %s", CRAFTED);
            if (f) { fwrite(buf, 1, len, f); fclose(f); }

            LhaArchive *c = Lha_Open(CRAFTED, err);
            CHECK(c == NULL, "crafted archive accepted (%d entries): the wrapped packed size slipped past parse()",
                  c ? (int)Lha_Count(c) : 0);
            if (c) Lha_Free(c);                      /* never Lha_Read it: that is the OOB read */
        }
    } else {
        CHECK(0, "%s does not start with an LhA header", ARCHIVE);
    }

    remove(ARCHIVE);
    remove(CRAFTED);
    printf(fails ? "lha_test: %d check(s) failed\n" : "lha_test: all checks passed\n", fails);
    return fails != 0;
}