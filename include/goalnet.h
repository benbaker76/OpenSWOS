/*
 * goalnet.h -- the goalnet mod's goals for a mod that draws the pitch its own way (the 3D view,
 * src/mod_view3d.c). SDL builds. World coordinates, z up; drawing only.
 */
#ifndef SWOS_GOALNET_H
#define SWOS_GOALNET_H
#include <stdint.h>

/* The mod is on and draws this pitch's goals: they are out of pitchPaint's picture. */
int32_t GoalNet_Shown(void);
/* The threads are dark: the ground is white. */
int32_t GoalNet_Dark(void);
/* A goal's lines (0 the top one, 1 the bottom), x y z to x y z, as the net hangs now. How many. */
enum { NET_BACK, NET_ROOF, NET_SIDES, NET_FRAME };
int32_t GoalNet_Lines(int32_t goal, int32_t part, float (*out)[6], int32_t max);
/* Its goal line, and how far behind it the net's back is, on the ground (up the screen: below 0). */
void    GoalNet_Place(int32_t goal, float *lineY, float *deep);

#endif
