/*
 * view3d.h -- what a mod that draws on the light layer or into the frame gives the 3D view instead
 * (src/mod_view3d.c), while it is drawing (ModApi_PitchTilted). SDL builds; drawing only.
 * World coordinates, z up. The ground's own colours: ModDef.pitchTint. For the frame being drawn.
 */
#ifndef SWOS_VIEW3D_H
#define SWOS_VIEW3D_H
#include <stdint.h>
struct SpriteGraphics;

enum {
    DOT_GLOWS   = 1,    /* gives its own light: else in the light where it is */
    DOT_PUFF    = 2,    /* round and soft, in the game's stepped tones (smoke, breath): else a square */
    DOT_PAINTED = 4     /* x, y are where it is on the pitch's picture: on a stand that stands up, there */
};
/* A dot (grass, paper, smoke) with its middle at x, y, z, `w` x `h` game pixels, r g b a. On the ground
 * (z 0) it lies under everyone; in the air it is over everyone farther away. */
void View3D_Dot(float x, float y, float z, float w, float h, const uint8_t rgba[4], int32_t flags);

/* A figure of a mod's own with its hot spot at x, y, z; `shadow`: it casts one, as the men do (the one
 * painted in its picture, colour 8, is left out). */
void View3D_Figure(const struct SpriteGraphics *g, float x, float y, float z, int32_t shadow);

/* One of the match's men somewhere else than the game has him: `g` his picture, `his` the
 * frame of the game's under it, for what the other mods put on him (hair, mud); NULL, nothing. `key`: where he is among the others, back to front. */
struct Sprite;
void View3D_Man(const struct Sprite *s, const struct SpriteGraphics *g, float x, float y, float z, float key,
                int32_t shadow, const struct SpriteGraphics *his);

#endif
