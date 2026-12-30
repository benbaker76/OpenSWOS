/* festejos.h -- where the Goal celebrations mod (src/mod_festejos.c) shows a man, for the mods that draw on
 * the men or at their feet. SDL. All 0 when he is where the game has him. */
#ifndef FESTEJOS_H
#define FESTEJOS_H
#include <stdint.h>
struct Sprite;
struct SpriteGraphics;

/* Where he is drawn (his height above the grass taken off y). */
int32_t Festejos_Where(const struct Sprite *s, float *x, float *y);
/* His feet on the grass. */
int32_t Festejos_Feet(const struct Sprite *s, float *x, float *y);
/* The frame of his set under whatever pose he strikes, and the way he faces, 0..7 clockwise from up. */
const struct SpriteGraphics *Festejos_Frame(const struct Sprite *s, int32_t *dir);
/* The ball is the celebrations' to show. */
int32_t Festejos_HasBall(void);
#endif
