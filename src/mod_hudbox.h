/*
 * mod_hudbox.h -- a mod's box over the match, drawn at the present (SDL builds).
 *
 * SWOS 2020 drew its HUD boxes (the new scoreboard, the speedrun's timer, target and difficulty)
 * over its output, after the scroll. Written into the frame buffer they go with the pitch -- the
 * frame scrolls under the camera by the sub-pixel residual and the scroll blit keeps rows from the
 * last frame -- so they flickered as the camera moved (Playa, 2026-11-11/12). A HudBox is drawn
 * over the finished picture instead (gfx.h, the picture's space): what the mod draws in it (text,
 * kits: ModApi_DrawText / D8 at the box's own (0, 0)) opaque, the rest
 *
 *   HUDBOX_SOLID  one colour (SWOS 2020's putPixelDirect(..., 180): the VGA palette's 180)
 *   HUDBOX_SHADE  the picture under it shaded as SWOS 2020's index + 128 shades it: its VGA
 *                 palette's upper half is the lower half less 15 of 63 a channel (dos_graphics.c,
 *                 kDosGamePalette), so each colour less 61 of 255 -- not the Amiga palette's
 *                 upper half, near black on grass and nothing on what is up there already.
 *
 * HudBox_Draw from matchDrawn (each match frame that shows it), HudBox_Present from frameUnder,
 * HudBox_Kept from frameKept (paused: the frame shown again). A box not drawn for 100 ms goes,
 * as the HUD layer's rule (platform_sdl.c); HudBox_Off takes it away at once.
 */
#ifndef MOD_HUDBOX_H
#define MOD_HUDBOX_H

#ifdef SWOS_SDL_BUILD
#include <stdint.h>

enum { HUDBOX_SOLID, HUDBOX_SHADE, HUDBOX_CLEAR,    /* (CLEAR: only what the contents drew) */
       HUDBOX_HALF,                                 /* (the picture under it at half its brightness) */
       HUDBOX_CHECKER };                            /* (the game's grid: every other pixel `checker`'s
                                                     *  colour, the picture between them as it is) */

struct GfxTexture;

typedef struct {
    int32_t   x, y, w, h, mode;
    int32_t   scale;                /* drawn this many times its size (HudBox_Draw sets 1) */
    const uint16_t *pal16;          /* set after HudBox_Draw: colours 0..15 from this Amiga palette
                                     * (0x0RGB) -- a menu picture drawn over the match -- not the
                                     * match's; NULL the match's (HudBox_Draw sets NULL) */
    int32_t   black;                /* set after HudBox_Draw: a palette index drawn black (SWOS 2020's
                                     * VGA 3, whatever the match's palette has there); -1 none */
    uint8_t   bg[3];                /* HUDBOX_SOLID's colour */
    const uint8_t *cut;             /* set after HudBox_Draw: a picture-sized 8bpp layer (the HUD
                                     * layer); where it has a pixel the box is left out, so what is
                                     * drawn there shows through; NULL none */
    int32_t   cutStride;
    int32_t   radius;               /* set after HudBox_Draw: the corners rounded off; 0 square */
    int32_t   checker, parity;      /* set after HudBox_Draw: HUDBOX_CHECKER's palette index, and the
                                     * picture pixels' (x + y) & 1 it is drawn on */
    uint16_t *px;                   /* w * h: a palette index, 0xFFFF the background */
    int32_t   cap;
    uint64_t  ms;                   /* the last match frame that drew it; 0 off */
    uint8_t  *rgba, *less;          /* (less: what HUDBOX_SHADE takes off the picture, shade its texture) */
    struct GfxTexture *tex, *shade;
    int32_t   texW, texH;
} HudBox;

/* The box at (x, y), w x h, in picture pixels; `draw(ctx)` draws its contents at the box's own
 * (0, 0) through the frame buffer calls (they are pointed at a scratch buffer meanwhile). */
void HudBox_Draw(HudBox *b, int32_t x, int32_t y, int32_t w, int32_t h, int32_t mode,
                 uint8_t r, uint8_t g, uint8_t bl, void (*draw)(void *ctx), void *ctx);
void HudBox_Present(HudBox *b);
void HudBox_Kept(HudBox *b);
void HudBox_Off(HudBox *b);

/* SWOS 2020's shading of one colour (HUDBOX_SHADE's): each channel less 61, at least 0. */
enum { HUDBOX_SHADE_LESS = 61 };
static inline uint8_t HudBox_ShadeChannel(uint8_t c) { return (uint8_t)(c > HUDBOX_SHADE_LESS ? c - HUDBOX_SHADE_LESS : 0); }
#endif

#endif /* MOD_HUDBOX_H */
