/* matchday_ballboys.h -- the Matchday mod's ball boys (src/matchday_ballboys.c): what
 * src/mod_matchday.c calls. */
#ifndef MATCHDAY_BALLBOYS_H
#define MATCHDAY_BALLBOYS_H

#include "game_types.h"

void BallBoys_SetsRaw(void);            /* playerSetsRaw: the players' frames they are drawn from */
void BallBoys_Start(int32_t on);        /* a match starts: at their places, or none */
void BallBoys_Begin(void);              /* spritesBegin: their moves for the frames played since */
int32_t BallBoys_Sprite(const Sprite *spr, const SpriteGraphics *gfx, int16_t *x);  /* spriteDraw */
void BallBoys_Outside(const Sprite *spr);      /* spriteOutside */
void BallBoys_End(void);                /* spritesEnd: those nearer the camera than everyone */
void BallBoys_Counts(int32_t *drawn, int32_t *given, int32_t *fetched);     /* (the test) */

/* 1 while the match's ball is out of the picture -- a boy has it, or it waits for one to bring it:
 * the Floodlights mod casts no shadow for it then. */
int32_t BallBoys_HideBall(void);

/* Where a boy is (0 no such boy, or none this match), and whether he runs: the Touchline mod's. */
int32_t BallBoys_At(int32_t i, float *x, float *y, int32_t *moving);

#endif
