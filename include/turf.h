/* turf.h -- the turf mod's mud for a mod that draws the men its own way (the 3D view). SDL builds. */
#ifndef SWOS_TURF_H
#define SWOS_TURF_H
#include <stdint.h>
struct Sprite; struct SpriteGraphics;

/* 1 in `mask` (stride bytes a row, over the picture g) where the man's mud is. How many. */
int32_t Turf_Mud(const struct Sprite *m, const struct SpriteGraphics *g, uint8_t *mask, int32_t stride);

#endif
