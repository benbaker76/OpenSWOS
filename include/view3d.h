/*
 * view3d.h -- what a mod that draws on the light layer or into the frame gives the 3D view instead
 * (src/mod_view3d.c), while it is drawing (ModApi_PitchTilted). SDL builds; drawing only.
 * World coordinates, z up. The ground's own colours: ModDef.pitchTint.
 */
#ifndef SWOS_VIEW3D_H
#define SWOS_VIEW3D_H
#include <stdint.h>

/* A dot (grass, paper, smoke) with its middle at x, y, z, `w` x `h` game pixels, r g b a. In the light
 * where it is, unless `glows`. On the ground (z 0) it lies under everyone; in the air it is over
 * everyone farther away. For the frame being drawn. */
void View3D_Dot(float x, float y, float z, float w, float h, const uint8_t rgba[4], int32_t glows);

#endif
