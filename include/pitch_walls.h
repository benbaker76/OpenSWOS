/*
 * pitch_walls.h -- what stands up from a pitch's picture when it is tilted (src/mod_view3d.c):
 * stands, fences, boards. A Tile Map Editor map marks its own with rectangles named "wall"
 * (src/mod_pitchmaps.c, docs/PITCH_MAPS.md "Walls").
 */
#ifndef PITCH_WALLS_H
#define PITCH_WALLS_H
#include <stdint.h>

typedef struct {
    int16_t x, y, w, h;                 /* the painted area, map pixels */
    int16_t up;                         /* how much higher its top is than its foot; 0: from h */
    int16_t tier;                       /* 1: leans back, a stand's seats; 0: upright */
} PitchWall;

int32_t PitchMap_Walls(PitchWall *out, int32_t max);   /* -1: no map, or it marks none */

/* The 3D view is drawing this frame's sprites (src/mod_view3d.c): a map's own picture of one goes to
 * it, not into the frame. It has the sprite already (its hook is called first): _Instead gives that
 * one the map's picture, w x h at the world's x, y (0 of it is see-through), NULL: takes it out.
 * _Stand: one of a mod's own, on the ground at footY, drawn just before a sprite whose y is sortY. */
int32_t View3D_Active(void);
void View3D_Instead(const uint8_t *pixels, int32_t stride, int32_t w, int32_t h, int32_t x, int32_t y);
void View3D_Stand(const uint8_t *pixels, int32_t stride, int32_t w, int32_t h, int32_t x, int32_t y, int32_t footY,
                  int32_t sortY);

#endif
