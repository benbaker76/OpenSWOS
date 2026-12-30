/* importancia.h -- how much a match matters (src/mod_importancia.c, the Big Matches mod), for the mods that
 * show it: the line-ups, the supporters, the flares, the walk out, the coaches. All weak: a build without
 * that mod has none. SDL. */
#ifndef IMPORTANCIA_H
#define IMPORTANCIA_H

#include <stdint.h>

struct TeamFileEx;
enum { IMPORTANCIA_NONE = -1, IMPORTANCIA_ROUTINE, IMPORTANCIA_COMMON, IMPORTANCIA_BIG };

/* The match on: NONE with the mod off (each mod as it is by itself). */
int32_t     Importancia_Level(void) __attribute__((weak));
int32_t     Importancia_IsFinal(void) __attribute__((weak));
/* What the bar before the match says ("SUPERCLASICO"), NULL nothing. */
const char *Importancia_Title(void) __attribute__((weak));
/* What it settles for the career's club ("WIN AND YOU ARE CHAMPIONS"), NULL nothing certain; *fear: something to lose. */
const char *Importancia_Stakes(int32_t *fear) __attribute__((weak));
/* The career's record in it: won by the first side, drawn, won by the second. 0 when there is none. */
int32_t     Importancia_Record(int32_t *first, int32_t *drawn, int32_t *second) __attribute__((weak));

/* The engine's: the career club's match is over (won: 1, 0, -1), and its row in the fixtures. */
void        Importancia_Result(const struct TeamFileEx *us, const struct TeamFileEx *them, int32_t ours, int32_t theirs, int32_t won);
void        Importancia_FixtureMark(const struct TeamFileEx *a, const struct TeamFileEx *b, const char *shown, int32_t x, int32_t y);
/* Two clubs of a big derby (the living career's job offers). */
int32_t     Importancia_BigRivals(uint16_t a, const char *nameA, uint16_t b, const char *nameB) __attribute__((weak));

static inline int32_t match_level(void) { return Importancia_Level ? Importancia_Level() : IMPORTANCIA_NONE; }

#endif
