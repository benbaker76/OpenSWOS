/*
 * mod_micro.h -- text in the micro font (include/micro_font.h, 3 x 5) and the small kits for what
 * the display2020 mod draws over a match (src/mod_scoreboard.c, src/mod_display2020.c): each pixel
 * through a callback, as the one draws in the frame buffer's indices and the other in an RGBA layer.
 */
#ifndef MOD_MICRO_H
#define MOD_MICRO_H

#include "micro_font.h"

#include <stdint.h>
#include <string.h>

/* One pixel: `ink` 1 the letter's, 0 its shadow's (1 right and 1 down of it). */
typedef void (*MicroDot)(void *ctx, int32_t x, int32_t y, int32_t ink);

/* The next character as the font has it -- capitals; a name's umlauts from UTF-8 or Latin-1. */
static inline int32_t Micro_Next(const char **t)
{
    const uint8_t *p = (const uint8_t *)*t;
    int32_t c = *p++;
    if (c == 0xC3 && *p >= 0x80 && *p < 0xC0)
        c = 0xC0 | (*p++ & 0x3F);
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7))
        c -= 32;
    *t = (const char *)p;
    return c;
}

static inline int32_t Micro_Glyph(int32_t code)
{
    for (int32_t g = 0; g < (int32_t)(sizeof k_microFontGlyphs / sizeof k_microFontGlyphs[0]); g++)
        if (k_microFontGlyphs[g].code == code)
            return g;
    return -1;                          /* (a space, and what the font has not: a gap) */
}

static inline int32_t Micro_Width(const char *t)
{
    int32_t w = 0;
    while (*t) {
        const int32_t g = Micro_Glyph(Micro_Next(&t));
        w += g < 0 ? MICRO_FONT_UNKNOWN : k_microFontGlyphs[g].width + MICRO_FONT_GAP;
    }
    return w > 0 ? w - MICRO_FONT_GAP : 0;
}

/* The text with its left end at x, its top at y: the shadow first, the letters over it. */
static inline void Micro_Text(int32_t x0, int32_t y, const char *text, MicroDot dot, void *ctx)
{
    for (int32_t ink = 0; ink < 2; ink++) {
        int32_t x = x0;
        for (const char *t = text; *t;) {
            const int32_t g = Micro_Glyph(Micro_Next(&t));
            if (g < 0) {
                x += MICRO_FONT_UNKNOWN;
                continue;
            }
            for (int32_t r = 0; r < MICRO_FONT_HEIGHT; r++)
                for (int32_t c = 0; c < k_microFontGlyphs[g].width; c++)
                    if (k_microFontRows[r][k_microFontGlyphs[g].x + c] == '2')
                        dot(ctx, x + c + !ink, y + r + !ink, ink);
            x += k_microFontGlyphs[g].width + MICRO_FONT_GAP;
        }
    }
}

/* `name` no wider than `room`: cut, a full stop after what is left. */
static inline void Micro_Fit(char *out, int32_t cap, const char *name, int32_t room)
{
    int32_t n = 0;
    for (; name[n] && n + 2 < cap; n++)
        out[n] = name[n];
    out[n] = '\0';
    if (Micro_Width(out) <= room)
        return;
    while (n > 1) {
        n--;
        while (n > 1 && ((uint8_t)out[n] & 0xC0) == 0x80 && (uint8_t)out[n - 1] == 0xC3)
            n--;                        /* (not half a letter) */
        while (n > 1 && (out[n - 1] == ' ' || out[n - 1] == '.' || out[n - 1] == '-'))
            n--;
        out[n] = '.';
        out[n + 1] = '\0';
        if (Micro_Width(out) <= room)
            return;
    }
}

#endif /* MOD_MICRO_H */
