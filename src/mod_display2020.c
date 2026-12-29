/*
 * mod_display2020.c -- SWOS 2020's result display, as a canonical mod (bin/mods/display2020;
 * Playaveli's for SWOS United, brought into OpenSWOS 2026-11-10 -- the owner's decision -- with its
 * slug and uuid, so SWOS United's copy is this one). SWOS 2020's --new-show-result and
 * --remove-darken-banner, as two settings (OPTIONS -> MODS -> SWOS 2020 RESULT DISPLAY, or
 * OPTIONS -> SETTINGS -> DISPLAY; SWOS.ini [mod.display2020]):
 *
 *   kits = on | off      on the result (half time, full time, a goal) each side's kit, 10 x 15
 *                        (Redhair's drawing, SWOS United 1.0C), above its team's name at the score's
 *                        end of it. Till 2026-12-29 SWOS 2020's --new-show-result: the scoreboard's
 *                        kits at twice their size, far out under the flags.
 *   band = smooth | game | off
 *                        the result's band: "smooth" darkened evenly across the width (SWOS 2020's
 *                        drawDarkenRect over the wide screen's sides, render.cpp:4183), in place
 *                        of the Amiga's checker baked into its grid sprites; "game" the game's own
 *                        grid; "off" no band at all -- SWOS 2020's --remove-darken-banner, which
 *                        turns its darkening off (render.cpp:4180), with the grid gone too so
 *                        nothing darkens the pitch under the result.
 *
 * Online the players' names are small under their teams' on the result, always.
 *
 * SWOS 2020's scoreboard (--new-scoreboard; SWOS United's first display2020 drew its top-left
 * corner) is the scoreboard mod's (src/mod_scoreboard.c, every corner): not drawn here twice.
 *
 * How: the engine's hooks (include/mod_api.h). spriteDraw leaves the grid sprites out of the
 * picture (band smooth or off), notes the band's rows (and the frame buffer's pixels there before
 * the result's text) and moves the names; frameUnder (under the other mods: the flags go over it)
 * draws the band's darkening and the kits into an RGBA layer the picture's size, over the finished
 * picture through gfx.h -- either presenter. Halving a colour is black at half alpha over it; the
 * band's text (what changed in the frame buffer since the snapshot, or what the HUD layer holds
 * with the sub-pixel scroll on) is left clear, so it stays bright. Drawing only: no sprite, no match
 * state changes. SDL builds.
 */
#include "team_colors.h"
#include "mod_api.h"

#ifdef SWOS_SDL_BUILD

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "game_types.h"
#include "display.h"            /* _screen_width, _screen_height, FRONTBUFFER_ROW_STRIDE_BYTES */
#include "gfx.h"
#include "mod_micro.h"
#include "netplay_lobby.h"
#include "netplay_match.h"
#include "platform_sdl.h"       /* Platform_FrameShown, Platform_HudLayerBuffer, Platform_PaletteRgb */

#define SLUG "display2020"

extern TeamGame  _topTeamInGame, _bottomTeamInGame;
extern uint16_t  _trainingGame, _replayState;
extern uint16_t  _playGame;
extern volatile uintptr_t _frontbufferBasePtr;
extern Sprite    _team2NameSprite;
extern Sprite    _gridUpperRowLeftSprite, _gridUpperRowRightSprite, _gridMiddleRowLeftSprite,
                 _gridMiddleRowRightSprite, _gridBottomRowLeftSprite, _gridBottomRowRightSprite,
                 _gridUpperRowExtraSprite, _gridMiddleRowExtraSprite, _gridBottomRowExtraSprite;

enum { BAND_SMOOTH, BAND_GAME, BAND_OFF };

static int32_t s_test, s_testBand, s_testKits;     /* SWOS_DISPLAY2020_TEST (below) */

static int32_t kits_on(void) { return ModApi_SettingInt(SLUG, "kits", 1); }

static int32_t band_mode(void)
{
    const char *b = ModApi_Setting(SLUG, "band", "smooth");
    return strcmp(b, "game") == 0 ? BAND_GAME : strcmp(b, "off") == 0 ? BAND_OFF : BAND_SMOOTH;
}

/* When the match last drew its sprites. `_playGame` is match state and stays set when a live match
 * ends early and goes back to the lobby, so the band is drawn only while the match is still drawing
 * (or paused: frameKept) -- the HUD layer's 100 ms rule (platform_sdl.c). */
static uint64_t s_drawnMs;

/* The match's last frame is drawn with `_playGame` already 0 -- the final whistle, or online the
 * session's end, which can come with the statistics up -- and that frame stays on the screen while
 * the match fades out (game_loop.c end_of_match_flow), online after the session has closed too.
 * Still the match's: its statistics get the band, not the game's grid (the grid came up there,
 * after a whole match of the band). */
static int32_t match_drawing(void) { return _playGame || ModApi_InMatch(); }

/* The match is over and its last frame fades out (matchEnded until the fade is done): the band
 * stays on it. */
static int32_t s_endFade;
extern volatile uint16_t _fadeState;

static int32_t fresh(void)
{
    if (s_endFade) {
        if (_fadeState != 0 || ModApi_InMatch())
            return s_drawnMs != 0;
        s_endFade = 0;                  /* (faded out: the menus come, without it) */
        s_drawnMs = 0;
    }
    if (!_playGame && ModApi_InMatch())
        return s_drawnMs != 0;          /* (its last frame, held while an online match's session ends) */
    return s_drawnMs && Platform_NowMs() - s_drawnMs <= 100;
}

static void match_ended(const ModMatchResult *result)
{
    (void)result;
    s_endFade = s_drawnMs != 0;
}

static void frame_kept(void)
{
    if (s_drawnMs)
        s_drawnMs = Platform_NowMs();
}

/* ---- the layer: RGBA, the picture's size, drawn over it ---- */

static uint32_t   *s_layer;                     /* 0xAARRGGBB, _screen_width a row */
static int32_t     s_layerW, s_layerH;
static GfxTexture *s_tex;
static int32_t     s_texW, s_texH;
static uint8_t    *s_rgba;                      /* (the texture's bytes: R, G, B, A) */
static int32_t     s_dirty;                     /* the layer holds something this frame */

static int32_t layer_ready(void)
{
    if (s_layer && s_layerW == _screen_width && s_layerH == _screen_height)
        return 1;
    free(s_layer);
    free(s_rgba);
    s_layerW = _screen_width;
    s_layerH = _screen_height;
    s_layer = (uint32_t *)calloc((size_t)s_layerW * s_layerH, 4);
    s_rgba = (uint8_t *)malloc((size_t)s_layerW * s_layerH * 4);
    return s_layer && s_rgba;
}

static uint32_t argb_of(int32_t index)
{
    uint8_t r, g, b;
    Platform_PaletteRgb(index & 0xFF, &r, &g, &b);
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

static void put(int32_t x, int32_t y, uint32_t c)
{
    if (x >= 0 && y >= 0 && x < s_layerW && y < s_layerH)
        s_layer[(uint32_t)y * (uint32_t)s_layerW + (uint32_t)x] = c;
}

/* The result's kits (Redhair's drawing, 2026-12-29): '1' the shirt's colour, '2' its second, '3' the
 * shorts, '4' the socks, '+' the shadow. By the shirt's kind: sleeves (the first colour the
 * sleeves', then the other way about), stripes, hoops. */
enum { kKitW = 10, kKitH = 15 };
static const char *const k_shirt[4][6] = {
    { "112222211.", "112222211+", ".+22222+++", "..22222+..", "..22222+..", "..22222+.." },
    { "221111122.", "221111122+", ".+11111+++", "..11111+..", "..11111+..", "..11111+.." },
    { "111212111.", "221212122+", ".+12121+++", "..12121+..", "..12121+..", "..12121+.." },
    { "211111112.", "212222212+", ".+11111+++", "..22222+..", "..11111+..", "..22222+.." },
};
static const char *const k_below[kKitH - 6] = {
    "...+++++..", "..33333...", "..33333+..", "..33+33+..", "...++.++..", "..........",
    "..44.44...", "..44+44+..", "...++.++..",
};
enum { kShadow = 8 };                           /* (the match fonts' shadow, 2 their white) */

static void kit(int32_t x, int32_t y, const TeamGame *t)
{
    for (int32_t j = 0; j < kKitH; j++)
        for (int32_t i = 0; i < kKitW; i++) {
            const char c = (j < 6 ? k_shirt[(uint16_t)t->prShirtType & 3][j] : k_below[j - 6])[i];
            const int32_t col = c == '1' ? TeamColors_PartEntry(t, 0, (uint16_t)t->prShirtCol, 0)
                              : c == '2' ? TeamColors_PartEntry(t, 1, (uint16_t)t->prStripesCol, 0)
                              : c == '3' ? TeamColors_PartEntry(t, 2, (uint16_t)t->prShortsCol, 0)
                              : c == '4' ? TeamColors_PartEntry(t, 3, (uint16_t)t->prSocksCol, 0)
                              : c == '+' ? kShadow : -1;    /* (a kit variant in its own entry) */
            if (col >= 0)
                put(x + i, y + j, argb_of(col));
        }
}

/* ---- the players' names, online ----
 * For the result here and the scoreboard mod's full clock, whichever of the two is on. Kept while the
 * match is shown: the session can close before its last picture goes. */
static char s_players[2][64];
static int32_t match_drawing(void);

static void players_note(void)
{
    if (NetplayMatch_IsLive()) {
        for (int32_t i = 0; i < 2; i++) {
            const LobbyPlayer *p = NetplayLobby_Player(i + 1);
            if (p && p->name[0])
                snprintf(s_players[i], sizeof s_players[i], "%s", p->name);
        }
    } else if (ModApi_MatchFrames() <= 1 || !(match_drawing() || s_endFade)) {
        s_players[0][0] = s_players[1][0] = '\0';       /* (an offline match, or none) */
    }
}

/* Side 0's or 1's player, "" offline. */
const char *HudPlayers_Name(int32_t side)
{
    players_note();
    return s_players[side & 1];
}

/* ---- the result's band ----
 * DrawQueuedSprites leaves the grid sprites out and notes their rows, with the frame buffer's
 * pixels there before the result's text; at the present the band is darkened wherever the text did
 * not draw, and the kits go over it. Two copies, one per frame buffer (the game draws into one
 * while the other is presented). */
typedef struct {
    uintptr_t fb;                   /* the frame buffer it was drawn into */
    int32_t   y0, y1;               /* its rows, y1 exclusive; y1 <= y0: none */
    uint8_t  *snap;                 /* the frame buffer's rows before the result's text */
} Band;
static Band s_band[2];

static int32_t wide_layout(void) { return _screen_width >= 400; }

static Band *band_for(uintptr_t fb, int32_t take)
{
    int32_t i;
    for (i = 0; i < 2; i++)
        if (s_band[i].fb == fb)
            return &s_band[i];
    if (!take)
        return NULL;
    i = s_band[0].fb && !s_band[1].fb ? 1 : (s_band[0].fb ? (s_band[0].y1 > s_band[1].y1 ? 1 : 0) : 0);
    s_band[i].fb = fb;
    s_band[i].y0 = s_band[i].y1 = 0;
    return &s_band[i];
}

static int32_t is_grid(const Sprite *spr)
{
    return spr == &_gridUpperRowLeftSprite || spr == &_gridUpperRowRightSprite ||
           spr == &_gridMiddleRowLeftSprite || spr == &_gridMiddleRowRightSprite ||
           spr == &_gridBottomRowLeftSprite || spr == &_gridBottomRowRightSprite ||
           spr == &_gridUpperRowExtraSprite || spr == &_gridMiddleRowExtraSprite ||
           spr == &_gridBottomRowExtraSprite;
}

/* A grid sprite: left out, its rows noted and copied as they are before the result's text. The band
 * starts kRaise rows higher on a narrow screen, and on a wide one with the kits, which stand 4 rows
 * over the grid. */
enum { kRaise = 7 };
static int32_t band_grid(int16_t y, int32_t h)
{
    Band *b = band_for(_frontbufferBasePtr, 1);
    int32_t y0, y1;
    if (!b->snap)
        b->snap = (uint8_t *)malloc((size_t)PITCH_VIEW_MAX_WIDTH * 288);
    if (!b->snap)
        return 0;                                   /* the game's own band, then */
    y0 = y - (wide_layout() && !kits_on() ? 0 : kRaise);
    y1 = y + h;
    if (y0 < 0) y0 = 0;
    if (y1 > _screen_height) y1 = _screen_height;
    if (y1 <= y0)
        return 1;
    for (int32_t r = y0; r < y1; r++)
        memcpy(b->snap + (size_t)r * _screen_width,
               (const uint8_t *)_frontbufferBasePtr + (size_t)r * FRONTBUFFER_ROW_STRIDE_BYTES,
               (size_t)_screen_width);
    if (b->y1 <= b->y0) {
        b->y0 = y0;
        b->y1 = y1;
    } else {
        if (y0 < b->y0) b->y0 = y0;
        if (y1 > b->y1) b->y1 = y1;
    }
    return 1;
}

/* The band of the frame shown: black at half alpha (a colour halved) on every pixel the result's
 * text did not draw -- the frame buffer's, against the snapshot, and the HUD layer's (the text is
 * there with the sub-pixel scroll on). */
static int32_t draw_band(void)
{
    const uint8_t *fb8 = Platform_FrameShown();
    const uint8_t *hud = Platform_HudLayerBuffer();
    const Band *b = fresh() && fb8 ? band_for((uintptr_t)fb8, 0) : NULL;
    if (!b || b->y1 <= b->y0)
        return 0;
    for (int32_t y = b->y0; y < b->y1 && y < s_layerH; y++) {
        const uint8_t *now = fb8 + (size_t)y * FRONTBUFFER_ROW_STRIDE_BYTES;
        const uint8_t *was = b->snap + (size_t)y * _screen_width;
        const uint8_t *h = hud ? hud + (size_t)y * _screen_width : NULL;
        uint32_t *p = s_layer + (size_t)y * s_layerW;
        for (int32_t x = 0; x < s_layerW; x++)
            if (now[x] == was[x] && !(h && h[x]))
                p[x] = 0x80000000u;
    }
    s_testBand++;
    return 1;
}

/* Over and under the team names, each at the end of its name that is by the score -- where the
 * scorers' lines end and start (game_state.c ShowResult) -- so in one place whatever the names,
 * the goals and the screen: the kits (the setting), and online the players' names. */
static int16_t s_name2X;                /* team 2's name's left edge on the screen */

/* The game's grid (its tiles): its one colour and the (x + y) & 1 of its pixels. */
static void checker_of(const SpriteGraphics *g, int32_t *index, int32_t *parity)
{
    *index = 0;
    *parity = 0;
    const uint8_t *d = g ? (const uint8_t *)(uintptr_t)g->sprData : NULL;
    for (int32_t y = 0; d && y < g->nlines && y < 2; y++)
        for (int32_t x = 0; x < g->pixWidth && x < 2; x++)
            if (d[(size_t)y * g->wquads * 16 + x]) {
                *index = d[(size_t)y * g->wquads * 16 + x];
                *parity = (x + y) & 1;
                return;
            }
}

static void dot_layer(void *ctx, int32_t x, int32_t y, int32_t ink)
{
    (void)ctx;
    put(x, y, argb_of(ink ? 2 : kShadow));
}

/* The game's own grid under the kits: carried on upwards as the smooth band is (band_grid). */
static int16_t s_gridX, s_gridY, s_gridSeen;    /* its first tile's place this frame, */
static int32_t s_gridIndex, s_gridParity;       /* and its colour (checker_of) */

static void raise_grid(void)
{
    const int32_t idx = s_gridIndex, par = s_gridParity;
    if (band_mode() != BAND_GAME || !s_gridSeen || !idx)
        return;
    for (int32_t y = s_gridY - kRaise; y < s_gridY; y++)
        for (int32_t x = 0; x < s_layerW; x++)
            if (((x - s_gridX + y - s_gridY) & 1) == par)
                put(x, y, argb_of(idx));
}

static int32_t draw_sides(void)
{
    ModResultBanner rb;
    players_note();
    const int32_t kits = kits_on(), named = s_players[0][0] && s_players[1][0];
    if (!(kits || named) || _replayState || _trainingGame || !fresh() || !ModApi_ResultBanner(&rb))
        return 0;
    const int32_t x2 = s_name2X, end1 = x2 - 65;        /* (team 1's: the column after its last) */
    if (kits) {
        const int32_t y = rb.nameTop - 18;
        raise_grid();
        kit(end1 - (kKitW - 1), y, &_topTeamInGame);
        kit(x2, y, &_bottomTeamInGame);
        s_testKits++;
    }
    if (named) {
        char name[2][64];
        for (int32_t i = 0; i < 2; i++)
            Micro_Fit(name[i], (int32_t)sizeof name[i], s_players[i], 120);
        Micro_Text(end1 - Micro_Width(name[0]), rb.nameTop + 8, name[0], dot_layer, NULL);
        Micro_Text(x2, rb.nameTop + 8, name[1], dot_layer, NULL);
    }
    return 1;
}

/* ---- the hooks ---- */

static void sprites_begin(void)
{
    Band *b = band_for(_frontbufferBasePtr, 1);
    b->y0 = b->y1 = 0;
    s_gridSeen = 0;
    s_drawnMs = match_drawing() ? Platform_NowMs() : 0;
    s_endFade = 0;
}

static int32_t sprite_draw(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x, int16_t *y)
{
    if (!match_drawing())
        return 0;
    if (spr == &_team2NameSprite) {
        s_name2X = *x;
        return 0;
    }
    if (gfx && is_grid(spr)) {
        const int32_t mode = band_mode();
        if (!s_gridSeen || *y < s_gridY) {
            s_gridX = *x;
            s_gridY = *y;
            s_gridSeen = 1;
            checker_of(gfx, &s_gridIndex, &s_gridParity);
        }
        if (mode == BAND_OFF)
            return 1;                               /* (no band: the result's text on the pitch) */
        if (mode == BAND_SMOOTH)
            return band_grid(*y, gfx->nlines);
    }
    return 0;
}

static void frame_under(void)
{
    if (!(match_drawing() || s_endFade) || !layer_ready())
        return;                         /* (the match's last frame fading out: still the band's) */
    if (s_dirty) {
        memset(s_layer, 0, (size_t)s_layerW * s_layerH * 4);
        s_dirty = 0;
    }
    s_dirty |= draw_band();
    s_dirty |= draw_sides();
    if (!s_dirty)
        return;
    if (!s_tex || s_texW != s_layerW || s_texH != s_layerH) {
        if (s_tex)
            Gfx_DestroyTexture(s_tex);
        s_tex = Gfx_CreateTexture(s_layerW, s_layerH, 0);
        s_texW = s_layerW;
        s_texH = s_layerH;
        if (!s_tex)
            return;
    }
    for (int32_t i = 0; i < s_layerW * s_layerH; i++) {     /* ARGB -> R, G, B, A bytes */
        const uint32_t v = s_layer[i];
        s_rgba[i * 4 + 0] = (uint8_t)(v >> 16);
        s_rgba[i * 4 + 1] = (uint8_t)(v >> 8);
        s_rgba[i * 4 + 2] = (uint8_t)v;
        s_rgba[i * 4 + 3] = (uint8_t)(v >> 24);
    }
    Gfx_UpdateTexture(s_tex, s_rgba, s_layerW * 4);
    {
        const GfxSpace space = Gfx_Space();
        const GfxBlend blend = Gfx_Blend();
        Gfx_SetSpace(GFX_SPACE_PICTURE);
        Gfx_SetBlend(GFX_BLEND_ALPHA);
        Gfx_DrawTexture(s_tex, NULL, NULL);
        Gfx_SetBlend(blend);
        Gfx_SetSpace(space);
    }
}

/* SWOS_DISPLAY2020_TEST=1 (with SWOS_MOD_MATCH_TEST=1, whose match has the kick-off's result up):
 * at frame 600 PASS when, by its settings, the band and the kits were drawn -- or, band game/off
 * and kits off, were not. */
static void match_frame(void)
{
    if (!s_test || ModApi_MatchFrames() != 600)
        return;
    const int32_t wantBand = band_mode() == BAND_SMOOTH, wantKits = kits_on();
    const int32_t ok = (s_testBand > 0) == wantBand && (s_testKits > 0) == wantKits;
    fprintf(stdout, "DISPLAY2020 TEST %s: band %s drawn %d times, kits %s drawn %d times\n", ok ? "PASS" : "FAIL",
            ModApi_Setting(SLUG, "band", "smooth"), (int)s_testBand, wantKits ? "on" : "off", (int)s_testKits);
    exit(ok ? 0 : 1);
}

static void init(void) { s_test = getenv("SWOS_DISPLAY2020_TEST") != NULL; }

const ModDef ModDef_display2020 = {
    .slug = SLUG,
    .init = init,
    .frameUnder = frame_under,      /* under the flags mod and the rest: the band is shading */
    .spritesBegin = sprites_begin,
    .spriteDraw = sprite_draw,
    .frameKept = frame_kept,
    .matchEnded = match_ended,
    .matchFrame = match_frame,
};

#endif /* SWOS_SDL_BUILD */
