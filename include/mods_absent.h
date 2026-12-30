/* mods_absent.h -- what mods this build does not have would tell those it has: the big matches, the referee,
 * the coaches, the free kick carrier ... Each is a function that is not there, so `if (X) X(...)` asks
 * nobody. (They were weak declarations; Apple's linker takes none without a definition.) When such a mod
 * comes into the build, its line here goes and its own header is included instead. */
#ifndef SWOS_MODS_ABSENT_H
#define SWOS_MODS_ABSENT_H
#include <stdint.h>
struct Sprite;

#define BallColour_Also ((void (*)(int32_t x, int32_t y, int32_t w, int32_t h))0)
#define Bench_Way ((float (*)(int32_t dugout, int32_t what))0)
#define FreeKick_Where ((int32_t (*)(const struct Sprite *s, float *x, float *y))0)
#define Fulltime_Beaten ((int32_t (*)(void))0)
#define Importancia_BigRivals ((int32_t (*)(uint16_t a, const char *nameA, uint16_t b, const char *nameB))0)
#define Importancia_IsFinal ((int32_t (*)(void))0)
#define Importancia_Level ((int32_t (*)(void))0)
#define Importancia_Record ((int32_t (*)(int32_t *first, int32_t *drawn, int32_t *second))0)
#define Importancia_Stakes ((const char * (*)(int32_t *fear))0)
#define Importancia_Title ((const char * (*)(void))0)
#define Jugadores_Colour ((uint8_t (*)(int32_t face, int32_t raw))0)
#define Medicos_At ((int32_t (*)(int32_t i, float *x, float *y, int32_t *moving))0)
#define RefereeMod_Where ((int32_t (*)(float *x, float *y))0)
#define Suplentes_BoysLane ((float (*)(void))0)
#define Tecnicos_At ((int32_t (*)(int32_t team, float *x, float *y))0)
#define Tecnicos_DrawTo ((void (*)(float y))0)
#define Tecnicos_Out ((int32_t (*)(void))0)
#define TunnelRoof_At ((int32_t (*)(int32_t x, int32_t y))0)
#define TunnelRoof_Over ((void (*)(void))0)
#define TvBoard_Telling ((int32_t (*)(void))0)
#endif
