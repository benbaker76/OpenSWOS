/* weather_wind.h -- the Weather mod's wind and what it carries (src/weather_wind.c). SDL builds; drawing only. */
#ifndef SWOS_WEATHER_WIND_H
#define SWOS_WEATHER_WIND_H
#include <stdint.h>

void WeatherWind_Init(void);
void WeatherWind_MatchStart(void);
void WeatherWind_MatchFrame(void);      /* (its test) */
void WeatherWind_SpritesEnd(int32_t calm);  /* a frame's sprites are drawn. calm: fog, hardly a breath */
void WeatherWind_Way(float *x, float *y);   /* this match's: a unit's step along it (the fog's too) */
#endif
