/*
 * light_layer.h -- a layer of light over the match's picture (SDL builds; src/light_layer.c,
 * docs/RENDERING.md "The light layer").
 *
 * Two images the size of the picture: SHADE, which the picture is multiplied by (white = as it
 * is), and GLOW, which is added to it (black = nothing). Both go on the WORLD only -- under the
 * HUD, shifted with it by the sub-pixel scroll -- on either presenter (the GPU's: a draw with a
 * multiplying and an adding blend; SDL's renderer: SDL_BLENDMODE_MOD and _ADD), and into the
 * captures (screenshots, frame dumps), so what a tester's PNG shows is what the player saw.
 * Smooth in true colour: no palette between the light and the screen.
 *
 * Mods write it (include/mod_api.h, ModApi_Light*) while a frame's sprites are drawn: the engine
 * starts a frame's layer at spritesBegin (all white, all black) and hands it to the presenters at
 * spritesEnd. A frame no mod lit is not lit: the presenters draw nothing more, and the picture is
 * byte for byte what it was. Drawing only: nothing here is match state.
 */
#ifndef SWOS_LIGHT_LAYER_H
#define SWOS_LIGHT_LAYER_H

#include <stdint.h>

#ifdef SWOS_SDL_BUILD

/* The engine's side (mod_hooks.c). */
struct Sprite;
struct SpriteGraphics;
void Light_GroundKeep(void);            /* the pitch is drawn, no sprite yet (live or a replay's) */
void Light_SpriteOver(const struct Sprite *spr, const struct SpriteGraphics *g, int32_t x, int32_t y);
void Light_FrameBegin(void);
void Light_FrameOpen(void);              /* (spritesEnd: Begin, when the frame had none -- a replay's) */
void Light_FrameEnd(void);
void Light_Reset(void);                 /* (no light from here, until a mod lights a frame again) */

/* The presenters' side. The finished layer, when the frame shown has one: 0xAARRGGBB words, the
 * picture's size (w x h), shade and glow (glow NULL: nothing added). `serial` changes when the
 * layer does. Under Light_Lock, as the game thread may finish the next meanwhile. */
void Light_Lock(void);
void Light_Unlock(void);
int32_t Light_Get(const uint32_t **shade, const uint32_t **glow, int32_t *w, int32_t *h, uint32_t *serial);

/* The captures: the layer on an RGBA frame (0xAARRGGBB words, `pitch` words a row), in place. */
void Light_ApplyToArgb(uint32_t *fb, int32_t w, int32_t h, int32_t pitch);

#endif
#endif
