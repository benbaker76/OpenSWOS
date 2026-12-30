/*
 * floodlights.h -- the floodlights mod's light for a mod that draws the pitch its own way (the 3D
 * view, src/mod_view3d.c). SDL builds. World coordinates; drawing only.
 */
#ifndef SWOS_FLOODLIGHTS_H
#define SWOS_FLOODLIGHTS_H
#include <stdint.h>

/* The mod is on and has a light for the frame being shown. */
int32_t Floodlights_Lit(void);
/* What the ground at wx, wy is multiplied by, r g b, 0 .. 1: the sky, the towers, the stands' shade. */
void    Floodlights_LightAt(float wx, float wy, float rgb[3]);
/* The shadows of what stands at wx, wy, one a light (at most 5): each where the shadow of a point one
 * pixel up falls (x, y) and how dark it is, 0 .. 1. How many. */
int32_t Floodlights_Shadows(float wx, float wy, float out[5][3]);

#endif
