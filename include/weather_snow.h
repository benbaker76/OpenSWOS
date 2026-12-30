/* weather_snow.h -- the Weather mod's snow over the pitch (src/weather_snow.c). SDL builds; drawing only. */
#ifndef SWOS_WEATHER_SNOW_H
#define SWOS_WEATHER_SNOW_H
#include <stdint.h>

void WeatherSnow_Init(void);
void WeatherSnow_MatchStart(void);
void WeatherSnow_MatchFrame(void);          /* (its test) */
void WeatherSnow_Intensity(float how);      /* the weather's now, 0..1 */
int32_t WeatherSnow_OnPitch(void);          /* `falls = pitch`: these flakes, not the effect's own */
void WeatherSnow_SpritesEnd(void);          /* a frame's sprites are drawn */
#endif
