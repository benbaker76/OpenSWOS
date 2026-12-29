/* ======================================================================
 * menu_load_json.c — JSON menu loader (SDL build), docs/MENUS.md §2d
 *
 * Reads bin/data_json/menus/<name>.json and builds the packed "§0"
 * byte-stream that UnpackMenu (menu_system.c) walks — the SAME stream the
 * compiled static `Menu_Foo fooMenu = {…}` initializers lay down. Pointer
 * payloads (callbacks, strings, string-tables, sprite-copy structs, buffers)
 * are stored in the JSON as SYMBOL NAMES and re-resolved here through the
 * generated registry (menu_symbols.c / menu_resolve) — the menu analogue of
 * the save format's "no addresses on disk" rule.
 *
 * This increment is VERIFY-FIRST (the SWOS_SAVE_FORMAT_JSON_VERIFY discipline):
 * MenuJson_VerifyAll() builds each menu from JSON and memcmp's it against the
 * compiled static bytes. A zero-diff across all 47 menus is the green light to
 * retire the static menu_data.c initializers (MENUS.md §2d/§3b). Gated on env
 * SWOS_MENU_JSON; without it nothing runs and the static menus stay
 * authoritative, so the migration is incremental and reversible.
 *
 * Byte order is HOST-NATIVE here: UnpackMenu reads words natively and pointers
 * via memcpy of sizeof(uintptr_t).
 *
 * The Amiga parses no JSON for its menus (docs/DATA_BSON.md: JSON is too slow on a
 * 68k; the game's own Amiga menus are the Python emitter's, docs/MENUS.md §3). The
 * menus of the mods it runs (docs/MODS.md §30) are BAKED: tools/menu_bake.c builds
 * this file with MENU_BAKE, which runs the same builder below but writes big-endian
 * words and 4-byte pointer slots, and records each pointer slot as a symbol name or a
 * literal string (MenuBakedReloc) instead of an address. Makefile.amiga compiles what
 * it emits (obj/menus_baked.c) into SWOS2, and MenuJson_Load there copies a baked
 * menu and fills its pointers from the symbols the mods registered.
 * ====================================================================== */

#if defined(SWOS_SDL_BUILD) || defined(MENU_BAKE)
#define MENU_JSON_BUILD 1      /* (the JSON builder: the SDL game, and the Amiga's bake tool) */
#endif

#include "mjson.h"
#include "menu_baked.h"
#include "swos_io.h"   /* swos_data_path — rom:/ on the Switch */
#include "menu_symbols.h"
#include "menu_load_json.h"
#include "translations.h"
#include "menu_system.h"   /* MENU_FLAGS_MARKER; UnpackMenu for MenuJson_VerifyDynamic */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- packed-stream markers / opcode count (mirror UnpackMenu) ---- */
#define MK_END        0xFC19u   /* 64537 */
#define MK_SET_ORIGIN 0xFC1Au   /* 64538 */
#define MK_TEMPLATE   0xFC1Bu   /* 64539 — start template */
#define MK_RESET_TMPL 0xFC1Cu   /* 64540 — reset template */
#define MK_COORDS_BYTE 0xFFFFu  /* compact coords */
#define MK_COORDS_WIDE 0xFFFEu  /* word coords (default) */

#ifdef MENU_JSON_BUILD
/* ======================================================================
 * Byte writer — host-native little-endian on the SDL build; big-endian with
 * 4-byte pointer slots when baking for the Amiga (MENU_BAKE).
 * ====================================================================== */
typedef struct { uint8_t *p; uint8_t *end; int overflow; } MWriter;

#ifdef MENU_BAKE
/* A pointer slot's meaning while baking: what mj_sym / wfield_literal hand wptr. */
typedef struct { uint8_t kind; char *text; } BakeTok;
static uint8_t        *s_bakeBase;
static MenuBakedReloc  s_bakeRelocs[1024];
static int             s_bakeRelocCount, s_bakeOverflow;

static void *bake_token(uint8_t kind, const char *text)
{
    BakeTok *t = (BakeTok *)malloc(sizeof *t);
    const size_t n = strlen(text) + 1;
    t->kind = kind;
    t->text = (char *)malloc(n);
    memcpy(t->text, text, n);
    return t;
}

int MenuJson_BakeRelocs(const MenuBakedReloc **relocs)
{
    *relocs = s_bakeRelocs;
    return s_bakeOverflow ? -1 : s_bakeRelocCount;
}
#endif

static void w8(MWriter *w, unsigned v)
{
    if (w->p + 1 > w->end) { w->overflow = 1; return; }
    *w->p++ = (uint8_t)v;
}
static void w16(MWriter *w, unsigned v)
{
    if (w->p + 2 > w->end) { w->overflow = 1; return; }
#ifdef MENU_BAKE
    w->p[0] = (uint8_t)(v >> 8);        /* the Amiga's order */
    w->p[1] = (uint8_t)v;
#else
    const uint16_t n = (uint16_t)v;     /* host order: UnpackMenu reads words natively */
    memcpy(w->p, &n, 2);
#endif
    w->p += 2;
}
static void w32(MWriter *w, uint32_t v)
{
    if (w->p + 4 > w->end) { w->overflow = 1; return; }
#ifdef MENU_BAKE
    w->p[0] = (uint8_t)(v >> 24);
    w->p[1] = (uint8_t)(v >> 16);
    w->p[2] = (uint8_t)(v >> 8);
    w->p[3] = (uint8_t)v;
#else
    memcpy(w->p, &v, 4);
#endif
    w->p += 4;
}
/* Native pointer-width slot — UnpackMenu reads these via memcpy(sizeof(uintptr_t)).
 * Baking: a 4-byte zero slot, its meaning recorded as a reloc. */
static void wptr(MWriter *w, void *ptr)
{
#ifdef MENU_BAKE
    if (ptr && w->p + 4 <= w->end) {
        if (s_bakeRelocCount == (int)(sizeof s_bakeRelocs / sizeof s_bakeRelocs[0])) {
            s_bakeOverflow = 1;
        } else {
            const BakeTok *t = (const BakeTok *)ptr;
            s_bakeRelocs[s_bakeRelocCount].offset = (uint32_t)(w->p - s_bakeBase);
            s_bakeRelocs[s_bakeRelocCount].kind = t->kind;
            s_bakeRelocs[s_bakeRelocCount].text = t->text;
            s_bakeRelocCount++;
        }
    }
    w32(w, 0);
#else
    if (w->p + sizeof(uintptr_t) > w->end) { w->overflow = 1; return; }
    memcpy(w->p, &ptr, sizeof(uintptr_t));
    w->p += sizeof(uintptr_t);
#endif
}

/* ---- packed-stream reader: walk a compiled static menu to its end marker to
 *      learn its byte length (the in-place install's overflow bound). Mirrors
 *      the parse in UnpackMenu / the build above, payload-width for payload-
 *      width, so it can never disagree about how far a menu extends. ---- */
static unsigned rd16(const uint8_t *p) { uint16_t n; memcpy(&n, p, 2); return n; }

static int op_payload_width(int op)
{
    switch (op) {
    case 1:  return 0;                              /* invisible */
    case 2:  return 4;                              /* nav: 4×i8 */
    case 4: case 5: case 6: case 9: return 2;       /* colors/sprite_bg/invalid/sprite_fg: u16 */
    case 12: return 4;                              /* number: u16+u16 */
    case 17: case 18: case 19: case 20: return 2;   /* skips: u8+u8 */
    case 22: return 2;                              /* text_no_ptr: u16 */
    case 3: case 7: case 13: case 15: case 16: case 21:
        return (int)sizeof(uintptr_t);              /* ptr-only opcodes */
    case 8: case 10: case 11: case 14:
        return 2 + (int)sizeof(uintptr_t);          /* u16 flags/mask + ptr */
    default: return 0;
    }
}

static int packed_source_len(const uint8_t *m)
{
    const uint8_t *p = m + 3 * sizeof(uintptr_t) + 4;   /* header: 3 ptr + u32 defaultEntry */
    if (rd16(p) == MENU_FLAGS_MARKER) p += 4;           /* optional flags word (§0a) */
    int byteMode = 0;
    for (;;) {
        unsigned w = rd16(p);
        if (w == MK_END)        { p += 2; break; }
        if (w == MK_SET_ORIGIN) { p += 6; continue; }
        if (w == MK_RESET_TMPL) { p += 2; continue; }
        if (w == MK_TEMPLATE)   { p += 2; }            /* then parse the template entry */
        unsigned w0 = rd16(p);
        if (w0 == MK_COORDS_BYTE) { byteMode = 1; p += 2; }
        else if (w0 == MK_COORDS_WIDE) { byteMode = 0; p += 2; }
        p += byteMode ? 4 : 8;                          /* coords */
        for (;;) {
            unsigned op = rd16(p); p += 2;
            if (op == 0) break;                         /* MENU_CMD_END */
            p += op_payload_width((int)op);
        }
    }
    return (int)(p - m);
}

/* ======================================================================
 * mjson field readers — integers may be JSON numbers OR hex strings ("0x10").
 * Uses mjson_get_long (integer-only; works on the FPU-less m68k back-port too).
 * ====================================================================== */
static int mj_long(const char *j, int jl, const char *path, long *out)
{
    const char *tp; int tl;
    int t = mjson_find(j, jl, path, &tp, &tl);
    if (t == MJSON_TOK_NUMBER)
        return mjson_get_long(j, jl, path, out);
    if (t == MJSON_TOK_STRING) {
        char tmp[24];
        if (mjson_get_string(j, jl, path, tmp, (int)sizeof tmp) <= 0) return 0;
        *out = strtol(tmp, NULL, 0);        /* base 0 → 0x.. and decimal */
        return 1;
    }
    return 0;
}
static long mj_long_def(const char *j, int jl, const char *path, long def)
{
    long v;
    return mj_long(j, jl, path, &v) ? v : def;
}
static int mj_bool_def(const char *j, int jl, const char *path, int def)
{
    int v;
    return mjson_get_bool(j, jl, path, &v) ? v : def;
}

/* Emit a pointer payload from a field that is a symbol NAME (resolved via the
 * registry), a literal INTEGER (a small deferred-string sentinel 1..255 that
 * UnpackMenu rewrites to 0xFFFFFFFF), or null/absent (a NULL pointer). */
static void wfield_ptr(MWriter *w, const char *j, int jl, const char *path,
                       const char *menuName, int translate, int isFunc);

/* When set (during MenuJson_VerifyAll), wfield_ptr resolves text symbols to their
 * COMPILED address (mj_sym) instead of the translated string, so the JSON-built menu
 * byte-matches the untranslated static menu_data.c. This proves 1:1 faithfulness: the
 * runtime tr() pointers are an i18n display detail, and the Amiga JSON->C bake emits the
 * symbol name (reproducing the original menu_data.c regardless of translation). */
static int s_menu_verify_raw = 0;

#endif /* MENU_JSON_BUILD */

/* Symbol tables registered at run time by modules whose menus exist only as JSON
 * (MenuJson_RegisterSymbols), searched after the generated registry. As many as are registered:
 * a fixed 32 filled up once SWOS United's screens and mods had all registered theirs (CHALLENGES
 * opened, then SETTINGS), and every menu loaded after that got its handlers as no-ops -- buttons
 * that took the mouse and fire but did nothing. A table given again is kept once. */
typedef struct { const MenuSymbol *syms; int count; } ExtraSymbols;
static ExtraSymbols *s_extraSymbols;
static int s_numExtraSymbolTables, s_capExtraSymbolTables;

void MenuJson_RegisterSymbols(const MenuSymbol *syms, int count)
{
    for (int t = 0; t < s_numExtraSymbolTables; t++)
        if (s_extraSymbols[t].syms == syms) {
            s_extraSymbols[t].count = count;
            return;
        }
    if (s_numExtraSymbolTables == s_capExtraSymbolTables) {
        const int cap = s_capExtraSymbolTables ? s_capExtraSymbolTables * 2 : 32;
        ExtraSymbols *grown = (ExtraSymbols *)realloc(s_extraSymbols, (size_t)cap * sizeof *grown);
        if (!grown) {
            fprintf(stderr, "[menu-json] RegisterSymbols: out of memory, %d symbols NOT registered\n", count);
            return;
        }
        s_extraSymbols = grown;
        s_capExtraSymbolTables = cap;
    }
    s_extraSymbols[s_numExtraSymbolTables].syms = syms;
    s_extraSymbols[s_numExtraSymbolTables].count = count;
    s_numExtraSymbolTables++;
}

#ifndef SWOS_SDL_BUILD
/* The Amiga has no registry of the game's symbols (menu_symbols.c is the SDL build's): a mod's
 * menu names its own handlers (ModApi_RegisterHandlers) and only these of the game's. A mod menu
 * that names another gets it unresolved, logged -- add it here. */
extern void SetExitMenuFlag(void);
extern char _aExit[];
void *menu_resolve(const char *name)
{
    static const MenuSymbol k_core[] = {
        { "SetExitMenuFlag", (void *)SetExitMenuFlag, SYM_FUNC },
        { "_aExit", (void *)_aExit, SYM_STRING },
    };
    for (uint32_t i = 0; i < sizeof k_core / sizeof k_core[0]; i++)
        if (strcmp(k_core[i].name, name) == 0)
            return k_core[i].ptr;
    return NULL;
}
#endif

static void *resolve_symbol(const char *name)
{
    void *p = menu_resolve(name);
    for (int t = 0; !p && t < s_numExtraSymbolTables; t++) {
        for (int i = 0; i < s_extraSymbols[t].count; i++) {
            if (strcmp(s_extraSymbols[t].syms[i].name, name) == 0) {
                p = s_extraSymbols[t].syms[i].ptr;
                break;
            }
        }
    }
    return p;
}

/* Set while MenuJson_Load builds a menu that has no compiled counterpart. There an
 * unresolved HANDLER becomes a no-op instead of NULL: an imported SWOS 2020 menu
 * names handlers OpenSWOS has not ported yet, and a NULL custom-draw function
 * would be called. Compiled menus keep NULL, byte-identical to menu_data.c. */
static int s_dynamicBuild = 0;

static void unported_handler(void)
{
}

/* Returns 1 the first time a handler name is seen, so each unported handler is
 * logged once however many entries name it (a list row repeats one handler). */
static int first_unported_sighting(const char *name)
{
#ifdef SWOS_SDL_BUILD
    static char seen[256][80];      /* mj_sym's name buffer is 80 */
#else
    static char seen[16][80];       /* (the Amiga: a mod's menu names only its own handlers) */
#endif
    static int numSeen;
    for (int i = 0; i < numSeen; i++)
        if (strcmp(seen[i], name) == 0)
            return 0;
    if (numSeen < (int)(sizeof seen / sizeof seen[0]))
        snprintf(seen[numSeen++], sizeof seen[0], "%s", name);
    return 1;
}

#ifdef MENU_JSON_BUILD
/* Resolve a name field ("$.func"/"$.str"/…) to its address; NULL if the field
 * is absent / JSON null / unresolved (a missing symbol is logged, not fatal). */
static void *mj_sym(const char *j, int jl, const char *path, const char *menuName, int isFunc)
{
    const char *tp; int tl;
    if (mjson_find(j, jl, path, &tp, &tl) != MJSON_TOK_STRING)
        return NULL;
    char name[80];
    if (mjson_get_string(j, jl, path, name, (int)sizeof name) <= 0)
        return NULL;
#ifdef MENU_BAKE
    (void)menuName;
    return bake_token(isFunc ? MENU_BAKED_FUNC : MENU_BAKED_DATA, name);
#endif
    void *p = resolve_symbol(name);
    if (!p) {
        if (isFunc && s_dynamicBuild) {
            if (first_unported_sighting(name))
                fprintf(stderr, "[menu-json] %s: handler '%s' not ported yet (no-op)\n", menuName, name);
            return (void *)unported_handler;
        }
        fprintf(stderr, "[menu-json] %s: unresolved symbol '%s'\n", menuName, name);
    }
    return p;
}

static void wfield_ptr(MWriter *w, const char *j, int jl, const char *path,
                       const char *menuName, int translate, int isFunc)
{
    const char *tp; int tl;
    int t = mjson_find(j, jl, path, &tp, &tl);
    if (t == MJSON_TOK_NUMBER) {           /* literal deferred-string sentinel (e.g. 4) */
        long v = 0;
        mjson_get_long(j, jl, path, &v);
#ifdef MENU_BAKE
        w32(w, (uint32_t)v);
        return;
#endif
        if (w->p + sizeof(uintptr_t) > w->end) { w->overflow = 1; return; }
        uintptr_t pv = (uintptr_t)(intptr_t)v;
        memcpy(w->p, &pv, sizeof pv);
        w->p += sizeof pv;
        return;
    }
    if (t == MJSON_TOK_STRING) {           /* symbol name */
#ifndef MENU_BAKE   /* (baked: the symbol, as the Amiga's compiled menus are) */
        if (translate && !s_menu_verify_raw) {
            /* Display text: resolve the symbol's text for the active language
             * from translations/<lang>.json; fall back to the compiled string. */
            char name[80];
            if (mjson_get_string(j, jl, path, name, (int)sizeof name) > 0) {
                const char *txt = tr(name);
                if (txt) { wptr(w, (void *)txt); return; }
            }
        }
#else
        (void)translate;
#endif
        wptr(w, mj_sym(j, jl, path, menuName, isFunc));   /* → compiled string/symbol address */
    } else {
        wptr(w, NULL);                     /* null / absent → NULL pointer */
    }
}

/* SWOS 2020 menus carry their text inline -- `"literal": "EXIT"` -- where ours
 * name a compiled string symbol. Emit a pointer to a permanent heap copy; returns
 * 0 (nothing written) when the command has no literal. Only JSON-only menus have
 * literals, and MenuJson_Load builds each of those exactly once. */
static int wfield_literal(MWriter *w, const char *j, int jl)
{
    const char *tp; int tl;
    if (mjson_find(j, jl, "$.literal", &tp, &tl) != MJSON_TOK_STRING)
        return 0;
    char *text = (char *)malloc((size_t)tl);   /* decoded length < token length (quotes) */
    if (!text || mjson_get_string(j, jl, "$.literal", text, tl) < 0) {
        fprintf(stderr, "[menu-json] cannot decode literal %.*s\n", tl, tp);
        free(text);
        wptr(w, NULL);
        return 1;
    }
#ifdef MENU_BAKE
    wptr(w, bake_token(MENU_BAKED_LITERAL, text));
    free(text);
#else
    wptr(w, text);
#endif
    return 1;
}

/* ---- opcode-name -> number (MENU_CMD_*; see UnpackMenu cases 0..22) ---- */
static int op_num(const char *op)
{
    if (!strcmp(op, "invisible"))      return 1;
    if (!strcmp(op, "nav"))            return 2;
    if (!strcmp(op, "bg_func"))        return 3;
    if (!strcmp(op, "colors"))         return 4;
    if (!strcmp(op, "sprite_bg"))      return 5;
    if (!strcmp(op, "invalid"))        return 6;
    if (!strcmp(op, "fg_func"))        return 7;
    if (!strcmp(op, "text"))           return 8;
    if (!strcmp(op, "sprite_fg"))      return 9;
    if (!strcmp(op, "string_table"))   return 10;
    if (!strcmp(op, "multiline"))      return 11;
    if (!strcmp(op, "number"))         return 12;
    if (!strcmp(op, "onselect_fire"))  return 13;
    if (!strcmp(op, "input_func"))     return 14;
    if (!strcmp(op, "before_draw"))    return 15;
    if (!strcmp(op, "after_draw"))     return 16;
    if (!strcmp(op, "up_skip"))        return 17;   /* MENU_CMD_UP_SKIP    = 0x11 */
    if (!strcmp(op, "down_skip"))      return 18;   /* MENU_CMD_DOWN_SKIP  = 0x12 */
    if (!strcmp(op, "left_skip"))      return 19;   /* MENU_CMD_LEFT_SKIP  = 0x13 */
    if (!strcmp(op, "right_skip"))     return 20;   /* MENU_CMD_RIGHT_SKIP = 0x14 */
    if (!strcmp(op, "sprite_copy"))    return 21;
    if (!strcmp(op, "text_no_ptr"))    return 22;
    return -1;
}

/* Emit one command (op word + its payload). cmd/cmdl is the command object slice. */
static void emit_command(MWriter *w, const char *cmd, int cmdl, const char *menuName)
{
    char op[24];
    if (mjson_get_string(cmd, cmdl, "$.op", op, (int)sizeof op) <= 0) return;
    int n = op_num(op);
    if (n < 0) { fprintf(stderr, "[menu-json] %s: unknown op '%s'\n", menuName, op); return; }
    w16(w, (unsigned)n);
    switch (n) {
    case 1:  /* invisible — no payload */
        break;
    case 2:  /* nav: i8 left,right,up,down */
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.left",  0));
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.right", 0));
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.up",    0));
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.down",  0));
        break;
    case 3:  /* bg_func: ptr */
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 4: {  /* colors: u16 — hi nibble = frame color, lo nibble = background color */
        long val;
        if (mj_long(cmd, cmdl, "$.value", &val)) {        /* back-compat: packed key */
            w16(w, (unsigned)val);
        } else {
            long fr = mj_long_def(cmd, cmdl, "$.frame_color", 0);
            long bg = mj_long_def(cmd, cmdl, "$.background_color", 0);
            w16(w, (unsigned)(((fr & 0x0F) << 4) | (bg & 0x0F)));
        }
        break;
    }
    case 5:  /* sprite_bg: u16 */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.index", mj_long_def(cmd, cmdl, "$.value", 0)));
        break;
    case 6:  /* invalid: u16 */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.value", 0));
        break;
    case 7:  /* fg_func: ptr */
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 8:  /* text: u16 flags, ptr str (a symbol, or SWOS 2020's inline "literal") */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.flags", 0));
        if (!wfield_literal(w, cmd, cmdl))
            wfield_ptr(w, cmd, cmdl, "$.str", menuName, 1, 0);
        break;
    case 9:  /* sprite_fg: u16 index */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.index", 0));
        break;
    case 10: /* string_table: u16 flags, ptr table */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.flags", 0));
        wfield_ptr(w, cmd, cmdl, "$.table", menuName, 0, 0);
        break;
    case 11: /* multiline: u16 flags, ptr str (a symbol, or an inline "literal") */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.flags", 0));
        if (!wfield_literal(w, cmd, cmdl))
            wfield_ptr(w, cmd, cmdl, "$.str", menuName, 1, 0);
        break;
    case 12: /* number: u16 flags, u16 value */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.flags", 0));
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.value", 0));
        break;
    case 13: /* onselect_fire: ptr */
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 14: /* input_func: u16 mask, ptr */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.mask", 0));
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 15: /* before_draw: ptr */
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 16: /* after_draw: ptr */
        wfield_ptr(w, cmd, cmdl, "$.func", menuName, 0, 1);
        break;
    case 17: case 18: case 19: case 20: /* *_skip: u8 skip, u8 dir */
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.skip", 0));
        w8(w, (unsigned)mj_long_def(cmd, cmdl, "$.dir",  0));
        break;
    case 21: /* sprite_copy: ptr */
        wfield_ptr(w, cmd, cmdl, "$.sprite", menuName, 0, 0);
        break;
    case 22: /* text_no_ptr: u16 flags (deferred string; UnpackMenu sets fg=0xFFFFFFFF) */
        w16(w, (unsigned)mj_long_def(cmd, cmdl, "$.flags", 0));
        break;
    default:
        break;
    }
}

/* Emit one entry's coords (current byte/word mode) + its command list + the
 * MENU_CMD_END (opcode 0) terminator. `it`/`itl` is the entry object slice. */
static int is_stream_marker(unsigned word)
{
    return word == MK_COORDS_BYTE || word == MK_COORDS_WIDE || word == MENU_FLAGS_MARKER ||
           (word >= MK_END && word <= MK_RESET_TMPL);
}

static void emit_entry(MWriter *w, const char *it, int itl, int byteMode, const char *menuName)
{
    long x = mj_long_def(it, itl, "$.coords.x", 0);
    long y = mj_long_def(it, itl, "$.coords.y", 0);
    long cw = mj_long_def(it, itl, "$.coords.w", 0);
    long ch = mj_long_def(it, itl, "$.coords.h", 0);

    /* UnpackMenu tells a marker from an entry by the entry's first word, so an entry
     * whose coordinates START with a marker's bytes would be misread -- and SWOS 2020
     * places entries at x = -1, which is 0xFFFF, the byte-coords marker. DOS never had
     * byte coords, so there it was legal. Restate the current coords mode first:
     * UnpackMenu consumes that marker and then reads the coordinates without looking.
     * No compiled menu has such an entry (it would never have unpacked), so their
     * bytes are unchanged. */
    const uint8_t xy[2] = { (uint8_t)(x & 0xFF), (uint8_t)(y & 0xFF) };
    unsigned first = byteMode ? rd16(xy) : (unsigned)(x & 0xFFFF);     /* as w16/w8 lay it down */
    if (is_stream_marker(first))
        w16(w, byteMode ? MK_COORDS_BYTE : MK_COORDS_WIDE);
    if (byteMode) {
        w8(w, (unsigned)(x & 0xFF));  w8(w, (unsigned)(y & 0xFF));
        w8(w, (unsigned)(cw & 0xFF)); w8(w, (unsigned)(ch & 0xFF));
    } else {
        w16(w, (unsigned)(x & 0xFFFF));  w16(w, (unsigned)(y & 0xFFFF));
        w16(w, (unsigned)(cw & 0xFFFF)); w16(w, (unsigned)(ch & 0xFFFF));
    }
    const char *cmds; int cmdsl;
    if (mjson_find(it, itl, "$.commands", &cmds, &cmdsl) == MJSON_TOK_ARRAY) {
        int off = 0, ko, kl, vo, vl, vt;
        while ((off = mjson_next(cmds, cmdsl, off, &ko, &kl, &vo, &vl, &vt)) != 0) {
            if (vt != MJSON_TOK_OBJECT) continue;
            emit_command(w, cmds + vo, vl, menuName);
        }
    }
    w16(w, 0);   /* MENU_CMD_END */
}

/* ======================================================================
 * MenuJson_BuildPacked — JSON object -> packed §0 byte-stream.
 * Returns the byte length (incl. the trailing end marker), or -1 on error.
 * ====================================================================== */
int MenuJson_BuildPacked(const char *j, int jl, uint8_t *out, int outcap)
{
    MWriter w = { out, out + outcap, 0 };
    char menuName[64];
#ifdef MENU_BAKE
    s_bakeBase = out;
    s_bakeRelocCount = 0;
    s_bakeOverflow = 0;
#endif
#ifdef SWOS_SDL_BUILD
    extern void MenuExtras_Begin(void);
    extern void MenuExtras_DescriptionEntry(int32_t entry);
    extern void MenuExtras_Entry(int32_t ordinal, const char *description, const char *image, int32_t imageX,
                                 int32_t imageY);
    int32_t extrasOrdinal = 0;
    MenuExtras_Begin();
    if (mj_long_def(j, jl, "$.description_entry", -1) >= 0)
        MenuExtras_DescriptionEntry((int32_t)mj_long_def(j, jl, "$.description_entry", -1));
    if (mj_long_def(j, jl, "$.ticker_entry", -1) >= 0) {
        extern void MenuExtras_TickerEntryIs(int32_t entry);
        MenuExtras_TickerEntryIs((int32_t)mj_long_def(j, jl, "$.ticker_entry", -1));
    }
#endif
    if (mjson_get_string(j, jl, "$.name", menuName, (int)sizeof menuName) <= 0)
        menuName[0] = '\0';

    /* Header: onInit, onReturn, onDraw (native ptr), then u32 defaultEntry. */
    wptr(&w, mj_sym(j, jl, "$.onInit",   menuName, 1));
    wptr(&w, mj_sym(j, jl, "$.onReturn", menuName, 1));
    wptr(&w, mj_sym(j, jl, "$.onDraw",   menuName, 1));
    w32(&w, (uint32_t)mj_long_def(j, jl, "$.defaultEntry", 0));

    /* OpenSWOS extension (docs/MENUS.md §0a): the flags word goes straight after
     * the header, the only place UnpackMenu looks for it. None of the compiled
     * menus has one, so their bytes are unchanged. */
    if (mj_bool_def(j, jl, "$.menu_flags.dos_redraw", 0)) {
        w16(&w, MENU_FLAGS_MARKER);
        w16(&w, MENU_FLAG_DOS_REDRAW);
    }

    const char *items; int itemsl;
    if (mjson_find(j, jl, "$.items", &items, &itemsl) != MJSON_TOK_ARRAY)
        return -1;

    int byteMode = 0;       /* 0 = word coords (default), persists like UnpackMenu */
    int sawEnd = 0;
    int off = 0, ko, kl, vo, vl, vt;
    while ((off = mjson_next(items, itemsl, off, &ko, &kl, &vo, &vl, &vt)) != 0) {
        if (vt != MJSON_TOK_OBJECT) continue;
        const char *it = items + vo; int itl = vl;
        char kind[24];
        if (mjson_get_string(it, itl, "$.kind", kind, (int)sizeof kind) <= 0) continue;

        if (!strcmp(kind, "entry")) {
#ifdef SWOS_SDL_BUILD
            {   /* (docs/MENUS.md §13: what the packed format has no room for) */
                char desc[160] = "", image[160] = "";
                mjson_get_string(it, itl, "$.description", desc, (int)sizeof desc);
                mjson_get_string(it, itl, "$.image", image, (int)sizeof image);
                {
                    extern void MenuExtras_EntryFlat(int32_t ordinal, int32_t on);
                    MenuExtras_EntryFlat(extrasOrdinal, mj_bool_def(it, itl, "$.flat", 0));
                }
                MenuExtras_Entry(extrasOrdinal++, desc, image, (int32_t)mj_long_def(it, itl, "$.image_x", -1),
                                 (int32_t)mj_long_def(it, itl, "$.image_y", -1));
            }
#endif
            emit_entry(&w, it, itl, byteMode, menuName);
        } else if (!strcmp(kind, "set_origin")) {
            w16(&w, MK_SET_ORIGIN);
            w16(&w, (unsigned)(mj_long_def(it, itl, "$.x", 0) & 0xFFFF));
            w16(&w, (unsigned)(mj_long_def(it, itl, "$.y", 0) & 0xFFFF));
        } else if (!strcmp(kind, "coords_mode")) {
            int wide = mj_bool_def(it, itl, "$.wide", 1);
            byteMode = !wide;
            w16(&w, wide ? MK_COORDS_WIDE : MK_COORDS_BYTE);
        } else if (!strcmp(kind, "start_template")) {
            w16(&w, MK_TEMPLATE);
        } else if (!strcmp(kind, "reset_template")) {
            w16(&w, MK_RESET_TMPL);
        } else if (!strcmp(kind, "end")) {
            w16(&w, MK_END);
            sawEnd = 1;
            break;
        } else {
            fprintf(stderr, "[menu-json] %s: unknown item kind '%s'\n", menuName, kind);
        }
    }
    if (!sawEnd)
        w16(&w, MK_END);     /* defensively terminate if the JSON omitted it */

    if (w.overflow) return -1;
    return (int)(w.p - out);
}
#endif /* MENU_JSON_BUILD */

#ifdef SWOS_SDL_BUILD
/* (SDL) Where menu_slurp last read from; s_slurpOwn: the game's own beside the binary, not a mod's. */
static char s_slurpWhere[1024];
static int  s_slurpOwn;

static uint8_t *menu_slurp(const char *path, int *out_len)
{
    /* Anchored at the data root — rom:/ on the Switch (swos_io.h). */
    char anchored[1024];
    const char *where = s_slurpOwn ? path : swos_data_path(path, anchored, (uint32_t)sizeof anchored);
    {   /* Never the assets folder's: it holds what the setup makes from the player's own game,
         * and menus are the project's own (the setup writes none) -- so one there is a stale
         * copy, and it took a beta's MODS row and MODES button (2026-11-05). A mod's menu
         * (the overlay) and the game's own beside the binary are what a menu can come from. */
        const char *assets = swos_assets_dir();
        const size_t n = assets ? strlen(assets) : 0;
        if (n && strncmp(where, assets, n) == 0 && (where[n] == '/' || where[n] == '\\')) {
            fprintf(stderr, "[menu-json] %s: not read (a stale copy in the assets folder) -- the game's own\n",
                    where);
            where = path;
        }
    }
    snprintf(s_slurpWhere, sizeof s_slurpWhere, "%s", where);
    FILE *f = fopen(where, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)n);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) { free(buf); return NULL; }
    *out_len = (int)n;
    return buf;
}
#endif

#ifdef SWOS_SDL_BUILD   /* (the game's own menus from JSON: the SDL build's only) */
/* ======================================================================
 * Verify: build every menu from JSON and compare against the compiled static
 * bytes (MENUS.md §2d/§3b). Pointer slots match exactly because menu_resolve
 * returns the same link-time addresses the static initializers baked in.
 * ====================================================================== */

/* --- the 47 compiled static menus, by name (still authoritative until the
 *     round-trip is proven green and menu_data.c is retired) --- */
extern uint8_t _buyOtherPlayersMenu[];       extern uint8_t _buyPlayerMenu[];             extern uint8_t _careerMenu[];
extern uint8_t _careerOverMenu[];            extern uint8_t _chairmanMemosMenu[];         extern uint8_t _chooseTacticsMenu[];
extern uint8_t _chooseTeamsFriendlyMenu[];   extern uint8_t _chooseTeamsFriendlyMenu2[];  extern uint8_t _chooseTeamsMenu[];
extern uint8_t _clubBusinessMenu[];          extern uint8_t _competitionStatsMenu[];      extern uint8_t _competitionTopGoalScorersMenu[];
extern uint8_t _contestMenu[];               extern uint8_t _continueAbortMenu[];         extern uint8_t _continueMenu[];
extern uint8_t _designDiyCupMenu[];          extern uint8_t _designDiyLeagueMenu[];       extern uint8_t _designDiyTournamentMenu[];
extern uint8_t _diyCupMenu[];                extern uint8_t _diyLeagueTournamentMenu[];   extern uint8_t _editTacticsMenu[];
extern uint8_t _editTeamsMenu[];             extern uint8_t _friendlyGameMenu[];          extern uint8_t _gotJobOfferMenu[];
extern uint8_t _highlightsMenu[];            extern uint8_t _importTacticsMenu[];         extern uint8_t _jobOffersMenu[];
extern uint8_t _managementRecordMenu[];      extern uint8_t _nationalTeamAddPlayerMenu[]; extern uint8_t _offersMenu[];
extern uint8_t _optionsMenu[];               extern uint8_t _playMatchMenu[];             extern uint8_t _playerOffersMenu[];
extern uint8_t _playerTransferMenu[];        extern uint8_t _selectFilesMenu[];           extern uint8_t _selectNationalTeamMenu[];
extern uint8_t _selectTeamsForTacticsMenu[]; extern uint8_t _selectTeamsMenu[];           extern uint8_t _showPlayerMarketMenu[];
extern uint8_t _squadMenu[];                 extern uint8_t _stadiumMenu[];               extern uint8_t _swosMainMenu[];
extern uint8_t _thirdPartyOfferMenu[];       extern uint8_t _topGoalScorersMenu[];        extern uint8_t _transferMarketMenu[];
extern uint8_t _viewCompetitionsMenu[];      extern uint8_t _viewSquadMenu[];

static const struct { const char *name; uint8_t *menu; } s_staticMenus[] = {
    { "buyOtherPlayersMenu", _buyOtherPlayersMenu },
    { "buyPlayerMenu", _buyPlayerMenu },
    { "careerMenu", _careerMenu },
    { "careerOverMenu", _careerOverMenu },
    { "chairmanMemosMenu", _chairmanMemosMenu },
    { "chooseTacticsMenu", _chooseTacticsMenu },
    { "chooseTeamsFriendlyMenu", _chooseTeamsFriendlyMenu },
    { "chooseTeamsFriendlyMenu2", _chooseTeamsFriendlyMenu2 },
    { "chooseTeamsMenu", _chooseTeamsMenu },
    { "clubBusinessMenu", _clubBusinessMenu },
    { "competitionStatsMenu", _competitionStatsMenu },
    { "competitionTopGoalScorersMenu", _competitionTopGoalScorersMenu },
    { "contestMenu", _contestMenu },
    { "continueAbortMenu", _continueAbortMenu },
    { "continueMenu", _continueMenu },
    { "designDiyCupMenu", _designDiyCupMenu },
    { "designDiyLeagueMenu", _designDiyLeagueMenu },
    { "designDiyTournamentMenu", _designDiyTournamentMenu },
    { "diyCupMenu", _diyCupMenu },
    { "diyLeagueTournamentMenu", _diyLeagueTournamentMenu },
    { "editTacticsMenu", _editTacticsMenu },
    { "editTeamsMenu", _editTeamsMenu },
    { "friendlyGameMenu", _friendlyGameMenu },
    { "gotJobOfferMenu", _gotJobOfferMenu },
    { "highlightsMenu", _highlightsMenu },
    { "importTacticsMenu", _importTacticsMenu },
    { "jobOffersMenu", _jobOffersMenu },
    { "managementRecordMenu", _managementRecordMenu },
    { "nationalTeamAddPlayerMenu", _nationalTeamAddPlayerMenu },
    { "offersMenu", _offersMenu },
    { "optionsMenu", _optionsMenu },
    { "playMatchMenu", _playMatchMenu },
    { "playerOffersMenu", _playerOffersMenu },
    { "playerTransferMenu", _playerTransferMenu },
    { "selectFilesMenu", _selectFilesMenu },
    { "selectNationalTeamMenu", _selectNationalTeamMenu },
    { "selectTeamsForTacticsMenu", _selectTeamsForTacticsMenu },
    { "selectTeamsMenu", _selectTeamsMenu },
    { "showPlayerMarketMenu", _showPlayerMarketMenu },
    { "squadMenu", _squadMenu },
    { "stadiumMenu", _stadiumMenu },
    { "swosMainMenu", _swosMainMenu },
    { "thirdPartyOfferMenu", _thirdPartyOfferMenu },
    { "topGoalScorersMenu", _topGoalScorersMenu },
    { "transferMarketMenu", _transferMarketMenu },
    { "viewCompetitionsMenu", _viewCompetitionsMenu },
    { "viewSquadMenu", _viewSquadMenu },
};
#define NUM_STATIC_MENUS ((int)(sizeof s_staticMenus / sizeof s_staticMenus[0]))

/* The built-in menus, by name (SWOS_TEXT_FIT's sweep: menu_system.c). */
int MenuJson_StaticCount(void) { return NUM_STATIC_MENUS; }
const char *MenuJson_StaticName(int i) { return i >= 0 && i < NUM_STATIC_MENUS ? s_staticMenus[i].name : NULL; }
uint8_t *MenuJson_StaticMenu(int i) { return i >= 0 && i < NUM_STATIC_MENUS ? s_staticMenus[i].menu : NULL; }


/* Build menu `name` from JSON and memcmp vs its compiled static bytes.
 * Returns 0 = identical, 1 = differs, -1 = error. */
static int menu_verify_one(const char *name, const uint8_t *staticMenu)
{
    char path[160];
    snprintf(path, sizeof path, "data_json/menus/%s.json", name);
    int jl = 0;
    uint8_t *j = menu_slurp(path, &jl);
    if (!j) { fprintf(stderr, "[menu-json] %s: cannot open %s\n", name, path); return -1; }

    static uint8_t packed[16384];   /* largest static menu is well under this */
    int len = MenuJson_BuildPacked((const char *)j, jl, packed, (int)sizeof packed);
    free(j);
    if (len < 0) { fprintf(stderr, "[menu-json] %s: build failed (overflow/parse)\n", name); return -1; }

    if (memcmp(packed, staticMenu, (size_t)len) != 0) {
        int off;
        for (off = 0; off < len; off++)
            if (packed[off] != staticMenu[off]) break;
        fprintf(stderr, "[menu-json] %-30s DIFF at +%d (json=%02X static=%02X) len=%d\n",
                name, off, packed[off], staticMenu[off], len);
        int lo = off - 12; if (lo < 0) lo = 0;
        fprintf(stderr, "   json  :");
        for (int k = lo; k < off + 12 && k < len; k++) fprintf(stderr, " %02X", packed[k]);
        fprintf(stderr, "\n   static:");
        for (int k = lo; k < off + 12 && k < len; k++) fprintf(stderr, " %02X", staticMenu[k]);
        fprintf(stderr, "\n");
        return 1;
    }
    return 0;
}

/* Public entry: verify every corpus menu round-trips to the static bytes.
 * Returns the number of mismatches (0 = all green). Gated by the caller on env. */
int MenuJson_VerifyAll(void)
{
    int pass = 0, diff = 0, err = 0;
    s_menu_verify_raw = 1;   /* compare against the untranslated static bytes (raw symbols) */
    for (int i = 0; i < NUM_STATIC_MENUS; i++) {
        int rc = menu_verify_one(s_staticMenus[i].name, s_staticMenus[i].menu);
        if (rc == 0) pass++;
        else if (rc == 1) diff++;
        else err++;
    }
    s_menu_verify_raw = 0;
    fprintf(stderr, "[menu-json] verify: %d/%d byte-identical, %d differ, %d error\n",
            pass, NUM_STATIC_MENUS, diff, err);
    return diff + err;
}

/* Build every menu from JSON and overwrite the compiled static `fooMenu` storage
 * IN PLACE, so editing the per-menu JSON changes the running game with no
 * call-site churn (every `ShowMenu(fooMenu)` keeps reading the same symbol).
 * The overwrite is bounded by the menu's compiled packed length (packed_source_len)
 * so an edit can never spill past the static struct into adjacent globals — a menu
 * that grows beyond its compiled size is left compiled and flagged (growing a menu
 * needs the call-site-repoint step, MENUS.md §1e). Returns the number skipped+errored. */
int MenuJson_InstallAll(void)
{
    /* All menu-json logging goes to stderr (freopen'd to bin/SWOS.log by main.c).
     * stdout is block-buffered and would not flush while the game is running. */
    fprintf(stderr, "[menu-json] SWOS_MENU_JSON set — installing menus from "
                    "data_json/menus/*.json (relative to the binary dir)\n");
    /* Byte-exact round-trip check (JSON-built vs compiled static menus), before the
     * install loop overwrites them. Opt-in via SWOS_MENU_JSON_VERIFY. */
    if (getenv("SWOS_MENU_JSON_VERIFY")) MenuJson_VerifyAll();
    int installed = 0, changed = 0, toobig = 0, err = 0;
    for (int i = 0; i < NUM_STATIC_MENUS; i++) {
        const char *name = s_staticMenus[i].name;
        uint8_t *dst = s_staticMenus[i].menu;
        char path[160];
        snprintf(path, sizeof path, "data_json/menus/%s.json", name);
        int jl = 0;
        uint8_t *j = menu_slurp(path, &jl);
        if (!j) { fprintf(stderr, "[menu-json] %s: cannot open %s\n", name, path); err++; continue; }

        static uint8_t packed[16384];
        int len = MenuJson_BuildPacked((const char *)j, jl, packed, (int)sizeof packed);
        if (len < 0) { free(j); fprintf(stderr, "[menu-json] %s: build failed\n", name); err++; continue; }

        int cap = packed_source_len(dst);
        if (len > cap) {
            free(j);
            fprintf(stderr, "[menu-json] %s: SKIP — JSON build %d B > compiled %d B "
                    "(growing a menu needs the call-site repoint, MENUS.md §1e)\n", name, len, cap);
            toobig++;
            continue;
        }
        /* "Edited" = the JSON STRUCTURALLY differs from the compiled menu. Compare a
         * raw-symbol build (no tr) so translated display text isn't mistaken for an edit;
         * the bytes installed below keep the tr() pointers for i18n. */
        static uint8_t rawpacked[16384];
        s_menu_verify_raw = 1;
        int rawlen = MenuJson_BuildPacked((const char *)j, jl, rawpacked, (int)sizeof rawpacked);
        s_menu_verify_raw = 0;
        free(j);
        int diff = (rawlen < 0) || (rawlen != cap) || memcmp(rawpacked, dst, (size_t)rawlen) != 0;
        memcpy(dst, packed, (size_t)len);   /* JSON is now authoritative for this menu */
        { extern void MenuExtras_Commit(const uint8_t *menu); MenuExtras_Commit(dst); }
        installed++;
        if (diff) {
            changed++;
            {   /* (which file: a stale copy in the assets folder or a mod's beats the game's own,
                 *  and a tester's log must say where -- a beta's OPTIONS lost its MODS row to one) */
                char where[1024];
                fprintf(stderr, "[menu-json]   %s: loaded from JSON (EDITED vs compiled): %s\n", name,
                        swos_data_path(path, where, (uint32_t)sizeof where));
            }
        }
    }
    fprintf(stderr, "[menu-json] install: %d/%d menus loaded from JSON in place "
            "(%d edited vs compiled, %d too-large-skipped, %d error)\n",
            installed, NUM_STATIC_MENUS, changed, toobig, err);
    fflush(stderr);     /* SWOS.log is fully buffered once freopen'd to a file */
    return toobig + err;
}
#endif /* SWOS_SDL_BUILD */

/* ======================================================================
 * Menus with no compiled counterpart (docs/MENUS.md §10) -- the imported
 * SWOS 2020 menus. Each is built from JSON on first use into its own heap buffer
 * and cached for the life of the process, so the pointer handed to ShowMenu stays
 * valid for RestorePreviousMenu to unpack again later.
 * ====================================================================== */
#define MAX_DYNAMIC_MENUS 128   /* (every menu a session opens stays: 68 imported, more to come) */
static struct { char name[64]; uint8_t *packed; } s_dynamicMenus[MAX_DYNAMIC_MENUS];
static int s_numDynamicMenus;

#ifndef MENU_BAKE
#ifndef SWOS_SDL_BUILD
/* The Amiga: a baked menu (tools/menu_bake.c -> obj/menus_baked.c), copied and its pointer
 * slots filled -- a handler or string by the name a mod registered (MenuJson_RegisterSymbols),
 * a literal from the bake. No JSON is read. */
uint8_t *MenuJson_Load(const char *name)
{
    for (int i = 0; i < s_numDynamicMenus; i++)
        if (strcmp(s_dynamicMenus[i].name, name) == 0)
            return s_dynamicMenus[i].packed;
    if (s_numDynamicMenus == MAX_DYNAMIC_MENUS || strlen(name) >= sizeof s_dynamicMenus[0].name) {
        fprintf(stderr, "[menu] Load %s: no slot\n", name);
        return NULL;
    }
    const MenuBaked *m = NULL;
    for (int32_t i = 0; i < g_bakedMenuCount && !m; i++)
        if (strcmp(g_bakedMenus[i].name, name) == 0)
            m = &g_bakedMenus[i];
    if (!m) {
        fprintf(stderr, "[menu] Load %s: not a baked menu (Makefile.amiga BAKED_MENUS)\n", name);
        return NULL;
    }
    uint8_t *copy = (uint8_t *)malloc(m->size);
    if (!copy) {
        fprintf(stderr, "[menu] Load %s: out of memory (%u B)\n", name, (unsigned)m->size);
        return NULL;
    }
    memcpy(copy, m->bytes, m->size);
    for (uint32_t r = 0; r < m->relocCount; r++) {
        const MenuBakedReloc *rel = &m->relocs[r];
        void *p = rel->kind == MENU_BAKED_LITERAL ? (void *)rel->text : resolve_symbol(rel->text);
        if (!p && rel->kind == MENU_BAKED_FUNC) {
            if (first_unported_sighting(rel->text))
                fprintf(stderr, "[menu] %s: handler '%s' not registered (no-op)\n", name, rel->text);
            p = (void *)unported_handler;
        } else if (!p) {
            fprintf(stderr, "[menu] %s: unresolved symbol '%s'\n", name, rel->text);
        }
        memcpy(copy + rel->offset, &p, sizeof p);
    }
    snprintf(s_dynamicMenus[s_numDynamicMenus].name, sizeof s_dynamicMenus[0].name, "%s", name);
    s_dynamicMenus[s_numDynamicMenus].packed = copy;
    s_numDynamicMenus++;
    fprintf(stderr, "[menu] loaded %s (%u B, baked)\n", name, (unsigned)m->size);
    return copy;
}
#else
#ifdef SWOS_SDL_BUILD
#include "mods.h"

/* The "items" array of a menu's JSON at the top level: the offsets of its '[' and ']'. 0 if none. */
static int items_span(const char *s, int len, int *open, int *close)
{
    int depth = 0, inStr = 0, i, key = -1;
    for (i = 0; i < len; i++) {
        const char c = s[i];
        if (inStr) {
            if (c == '\\')
                i++;
            else if (c == '"')
                inStr = 0;
            continue;
        }
        if (c == '"') {
            if (depth == 1 && key < 0 && len - i > 8 && !memcmp(s + i, "\"items\"", 7))
                key = i;
            inStr = 1;
        } else if (c == '{' || c == '[') {
            if (c == '[' && depth == 1 && key >= 0 && *open < 0)
                *open = i;
            depth++;
        } else if (c == '}' || c == ']') {
            depth--;
            if (c == ']' && depth == 1 && *open >= 0) {
                *close = i;
                return 1;
            }
        }
    }
    return 0;
}

/* A mod's menu file that names a handler of that mod's ("<slug>.<name>") which its code does not
 * have: a file left over from another version of the mod -- an update that put the new files over
 * the old ones and removed none (an installer run over an older game, a zip unpacked over one, a
 * copy). Built, the entries would call nothing; a whole menu copied (the overlay) would stand for
 * the game's own with them. Such a file is not used, whatever put it there (2026-12-16: 0.9b's
 * MY CUSTOM TEAMS copy, after the mod went to an addition, broke the menu for a tester). */
static int names_missing_handler(const char *slug, const char *j, int jl, const char *file)
{
    const size_t sl = strlen(slug);
    for (int i = 0; i + (int)sl + 2 < jl; i++) {
        char name[80];
        int k = 0, q = i + 1;
        if (j[i] != '"' || strncmp(j + q, slug, sl) != 0 || j[q + (int)sl] != '.')
            continue;
        while (q < jl && j[q] != '"' && k < (int)sizeof name - 1)
            name[k++] = j[q++];
        name[k] = 0;
        if (!resolve_symbol(name)) {
            fprintf(stderr, "[menu-json] %s: not used -- it names %s, which the mod does not have "
                            "(a file of another version of it)\n", file, name);
            return 1;
        }
    }
    return 0;
}

/* The enabled mod whose folder `where` is in, -1 none. */
static int32_t mod_of_file(const char *where)
{
    for (int32_t m = 0; m < Mods_Count(); m++) {
        const char *dir = Mods_Dir(m);
        const size_t n = strlen(dir);
        if (n && strncmp(where, dir, n) == 0 && (where[n] == '/' || where[n] == '\\'))
            return m;
    }
    return -1;
}

/* A mod's additions to a menu (docs/MODS.md "Menu additions"): data_json/menus/<name>.add.json in
 * an enabled mod's folder holds only "items" -- the entries it adds, after the menu's own, so their
 * ordinals follow the menu's last. Each mod's are put in, in the mods' order; the menu itself is
 * the game's (or a mod's whole copy, the overlay). Returns the JSON to build, `j` or a new one. */
static uint8_t *merge_mod_additions(const char *name, uint8_t *j, int *jl)
{
    for (int32_t m = 0; m < Mods_Count(); m++) {
        char mp[1300];
        int al = 0, ao = -1, ac = -1, bo = -1, bc = -1;
        snprintf(mp, sizeof mp, "%s/data_json/menus/%s.add.json", Mods_Dir(m), name);
        FILE *f = fopen(mp, "rb");
        if (!f)
            continue;
        fseek(f, 0, SEEK_END);
        al = (int)ftell(f);
        fseek(f, 0, SEEK_SET);
        char *a = al > 0 ? (char *)malloc((size_t)al) : NULL;
        if (a && fread(a, 1, (size_t)al, f) != (size_t)al) {
            free(a);
            a = NULL;
        }
        fclose(f);
        if (!a || !items_span(a, al, &ao, &ac) || !items_span((const char *)j, *jl, &bo, &bc)) {
            fprintf(stderr, "[menu-json] %s: %s has no \"items\" to add (or the menu none) -- left out\n", name, mp);
            free(a);
            continue;
        }
        if (names_missing_handler(Mods_Id(m), a, al, mp)) {
            free(a);
            continue;
        }
        {   /* the menu's items, a comma if it had any, the mod's, the rest of the menu */
            int k, empty = 1, added = 0;
            for (k = bo + 1; k < bc; k++)
                if ((unsigned char)j[k] > ' ') { empty = 0; break; }
            for (k = ao + 1; k < ac; k++)
                if ((unsigned char)a[k] > ' ') { added = 1; break; }
            if (!added) {
                free(a);
                continue;
            }
            const int nl = *jl + (ac - ao - 1) + 1;
            uint8_t *n = (uint8_t *)malloc((size_t)nl);
            if (!n) {
                free(a);
                continue;
            }
            int w = 0;
            memcpy(n, j, (size_t)bc); w = bc;
            if (!empty) n[w++] = ',';
            memcpy(n + w, a + ao + 1, (size_t)(ac - ao - 1)); w += ac - ao - 1;
            memcpy(n + w, j + bc, (size_t)(*jl - bc)); w += *jl - bc;
            free(j);
            j = n;
            *jl = w;
            fprintf(stderr, "[menu-json] %s: entries added by %s\n", name, mp);
        }
        free(a);
    }
    return j;
}
#endif

/* `name` is the path under data_json/menus/ without ".json", e.g. "swos2020/logInMenu".
 * Returns the packed menu for ShowMenu, or NULL (logged) if it cannot be built. */
#ifdef SWOS_SDL_BUILD
uint8_t *MenuJson_WithAdditions(const char *name, uint8_t *compiled)
{
    for (int32_t m = 0; m < Mods_Count(); m++) {
        char mp[1300];
        FILE *f;
        snprintf(mp, sizeof mp, "%s/data_json/menus/%s.add.json", Mods_Dir(m), name);
        if ((f = fopen(mp, "rb")) != NULL) {
            uint8_t *menu;
            fclose(f);
            menu = MenuJson_Load(name);
            return menu ? menu : compiled;
        }
    }
    return compiled;
}
#endif

uint8_t *MenuJson_Load(const char *name)
{
    for (int i = 0; i < s_numDynamicMenus; i++)
        if (strcmp(s_dynamicMenus[i].name, name) == 0)
            return s_dynamicMenus[i].packed;

    if (s_numDynamicMenus == MAX_DYNAMIC_MENUS) {
        fprintf(stderr, "[menu-json] Load %s: all %d dynamic menu slots used\n", name, MAX_DYNAMIC_MENUS);
        return NULL;
    }
    if (strlen(name) >= sizeof s_dynamicMenus[0].name) {
        fprintf(stderr, "[menu-json] Load: name too long: %s\n", name);
        return NULL;
    }

    char path[160];
    snprintf(path, sizeof path, "data_json/menus/%s.json", name);
    int jl = 0;
    uint8_t *j = menu_slurp(path, &jl);
#ifdef SWOS_SDL_BUILD
    {   /* (a mod's whole copy of the menu that names a handler the mod no longer has: the game's own) */
        const int32_t m = j ? mod_of_file(s_slurpWhere) : -1;
        if (m >= 0 && names_missing_handler(Mods_Id(m), (const char *)j, jl, s_slurpWhere)) {
            free(j);
            s_slurpOwn = 1;
            j = menu_slurp(path, &jl);
            s_slurpOwn = 0;
        }
    }
#endif
    if (!j) {
        fprintf(stderr, "[menu-json] Load %s: cannot open %s\n", name, path);
        return NULL;
    }
#ifdef SWOS_SDL_BUILD
    j = merge_mod_additions(name, j, &jl);
#endif

#ifdef SWOS_SDL_BUILD
    static uint8_t packed[32768];
    const int packedCap = (int)sizeof packed;
#else
    /* (the Amiga: a scratch the size of the JSON, which is always longer than what it packs to --
     *  a coordinate is a word there, a dozen characters here -- rather than 32 KB kept for ever) */
    const int packedCap = jl + 64;
    uint8_t *packed = (uint8_t *)malloc((size_t)packedCap);
    if (!packed) {
        free(j);
        fprintf(stderr, "[menu-json] Load %s: out of memory\n", name);
        return NULL;
    }
#endif
    s_dynamicBuild = 1;
    int len = MenuJson_BuildPacked((const char *)j, jl, packed, packedCap);
    s_dynamicBuild = 0;
    free(j);
    uint8_t *copy = len < 0 ? NULL : (uint8_t *)malloc((size_t)len);
    if (copy)
        memcpy(copy, packed, (size_t)len);
#ifndef SWOS_SDL_BUILD
    free(packed);
#endif
    if (len < 0) {
        fprintf(stderr, "[menu-json] Load %s: build failed (overflow/parse)\n", name);
        return NULL;
    }
    if (!copy) {
        fprintf(stderr, "[menu-json] Load %s: out of memory (%d B)\n", name, len);
        return NULL;
    }
#ifdef SWOS_SDL_BUILD
    { extern void MenuExtras_Commit(const uint8_t *menu); MenuExtras_Commit(copy); }
#endif
    snprintf(s_dynamicMenus[s_numDynamicMenus].name, sizeof s_dynamicMenus[0].name, "%s", name);
    s_dynamicMenus[s_numDynamicMenus].packed = copy;
    s_numDynamicMenus++;
    fprintf(stderr, "[menu-json] loaded %s (%d B packed)\n", name, len);
    return copy;
}
#endif /* SWOS_SDL_BUILD */
#endif /* !MENU_BAKE */

/* Unpack a JSON-only menu into scratch memory -- never the live _currentMenu -- and
 * check what UnpackMenu made of it against the JSON it came from: the entry count,
 * and for every entry its ordinal, screen rectangle, nav links and text (a literal's
 * characters, or a deferred buffer inside the unpacked menu). This runs the new
 * stream features -- the flags word, literals -- through the real unpacker.
 * Returns the number of mismatches, or -1 if the menu would not load. */
#ifdef SWOS_SDL_BUILD
int MenuJson_VerifyDynamic(const char *name, int expectedEntries)
{
    uint8_t *packed = MenuJson_Load(name);
    if (!packed)
        return -1;

    char path[160];
    snprintf(path, sizeof path, "data_json/menus/%s.json", name);
    int jl = 0;
    uint8_t *j = menu_slurp(path, &jl);
    if (!j)
        return -1;

    static uint8_t scratch[8 * 1024 + 80 * 1024];   /* the size of _currentMenu */
    UnpackMenu(packed, scratch);
    Menu *menu = (Menu *)scratch;
    int bad = 0;
#define VFAIL(...) do { if (bad++ < 8) { fprintf(stderr, "[menu-json] verify %s: ", name); \
                                          fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); } } while (0)

    if (menu->numEntries != expectedEntries)
        VFAIL("%u entries unpacked, header says %d", (unsigned)menu->numEntries, expectedEntries);

    const char *items; int itemsl;
    if (mjson_find((const char *)j, jl, "$.items", &items, &itemsl) != MJSON_TOK_ARRAY) {
        free(j);
        VFAIL("no items array");
        return bad;
    }

    int ordinal = 0, originX = 0, originY = 0, template = 0, deferred = 0;
    int off = 0, ko, kl, vo, vl, vt;
    while ((off = mjson_next(items, itemsl, off, &ko, &kl, &vo, &vl, &vt)) != 0) {
        if (vt != MJSON_TOK_OBJECT) continue;
        const char *it = items + vo; int itl = vl;
        char kind[24];
        if (mjson_get_string(it, itl, "$.kind", kind, (int)sizeof kind) <= 0) continue;
        if (!strcmp(kind, "set_origin")) {
            originX = (int)mj_long_def(it, itl, "$.x", 0);
            originY = (int)mj_long_def(it, itl, "$.y", 0);
            continue;
        }
        if (!strcmp(kind, "start_template")) { template = 1; continue; }
        if (strcmp(kind, "entry") != 0) continue;
        if (template) { template = 0; continue; }       /* fills the template, not an ordinal */

        if (ordinal >= menu->numEntries) {
            VFAIL("JSON has more entries than the %u unpacked", (unsigned)menu->numEntries);
            break;
        }
        MenuEntry *e = (MenuEntry *)(scratch + MENU_HEADER_SIZE + (size_t)ordinal * MENUENTRY_STRIDE);
        uint16_t x = (uint16_t)(mj_long_def(it, itl, "$.coords.x", 0) + 24 + originX);
        uint16_t y = (uint16_t)(mj_long_def(it, itl, "$.coords.y", 0) + 36 + originY);
        uint16_t w = (uint16_t)mj_long_def(it, itl, "$.coords.w", 0);
        uint16_t h = (uint16_t)mj_long_def(it, itl, "$.coords.h", 0);
        if (e->ordinal != ordinal)
            VFAIL("entry %d: ordinal %u", ordinal, (unsigned)e->ordinal);
        if (e->x != x || e->y != y || e->dwWidth != w || e->dwHeight != h)
            VFAIL("entry %d: rect %u,%u %ux%u, expected %u,%u %ux%u", ordinal,
                  e->x, e->y, e->dwWidth, e->dwHeight, x, y, w, h);

        const char *cmds; int cmdsl;
        if (mjson_find(it, itl, "$.commands", &cmds, &cmdsl) == MJSON_TOK_ARRAY) {
            int co = 0, cko, ckl, cvo, cvl, cvt;
            while ((co = mjson_next(cmds, cmdsl, co, &cko, &ckl, &cvo, &cvl, &cvt)) != 0) {
                if (cvt != MJSON_TOK_OBJECT) continue;
                const char *c = cmds + cvo; int cl = cvl;
                char op[24], literal[256];
                if (mjson_get_string(c, cl, "$.op", op, (int)sizeof op) <= 0) continue;
                if (!strcmp(op, "nav")) {
                    if (e->leftEntry != (int8_t)mj_long_def(c, cl, "$.left", 0) ||
                        e->rightEntry != (int8_t)mj_long_def(c, cl, "$.right", 0) ||
                        e->upEntry != (int8_t)mj_long_def(c, cl, "$.up", 0) ||
                        e->downEntry != (int8_t)mj_long_def(c, cl, "$.down", 0))
                        VFAIL("entry %d: nav %d,%d,%d,%d", ordinal,
                              e->leftEntry, e->rightEntry, e->upEntry, e->downEntry);
                } else if (!strcmp(op, "text_no_ptr")) {
                    deferred++;
                    if (e->content != ENTRY_STRING || e->fg < (uintptr_t)scratch ||
                        e->fg >= (uintptr_t)scratch + sizeof scratch || *(char *)e->fg != 0)
                        VFAIL("entry %d: deferred text not given an empty buffer in the menu", ordinal);
                } else if (!strcmp(op, "text") &&
                           mjson_get_string(c, cl, "$.literal", literal, (int)sizeof literal) >= 0) {
                    if (e->content != ENTRY_STRING || !e->fg || strcmp((char *)e->fg, literal) != 0)
                        VFAIL("entry %d: literal \"%s\" not unpacked", ordinal, literal);
                }
            }
        }
        ordinal++;
    }
    if (ordinal != menu->numEntries)
        VFAIL("%d JSON entries, %u unpacked", ordinal, (unsigned)menu->numEntries);

    /* Everything UnpackMenu wrote must fit the real _currentMenu. */
    size_t used = MENU_HEADER_SIZE + (size_t)menu->numEntries * MENUENTRY_STRIDE + (size_t)deferred * 0x46;
    if (used > sizeof scratch)
        VFAIL("unpacks to %zu B, _currentMenu holds %zu", used, sizeof scratch);
#undef VFAIL
    free(j);
    return bad;
}

#endif /* SWOS_SDL_BUILD */
