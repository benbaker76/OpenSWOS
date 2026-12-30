/* weather_fog.h -- the Weather mod's fog and lightning (src/weather_fog.c). SDL builds; drawing only. */
#ifndef SWOS_WEATHER_FOG_H
#define SWOS_WEATHER_FOG_H
#include <stdint.h>

void WeatherFog_Init(void);
void WeatherFog_MatchStart(void);
void WeatherFog_MatchFrame(void);       /* (its test) */
void WeatherFog_SpritesEnd(void);       /* a frame's sprites are drawn: live or a replay's */
void WeatherFog_ReplayBall(float x, float y);

/* The 3D view's: is there fog on this frame, and its colour (0..1); how thick it is over a point of the pitch. */
int32_t WeatherFog_Shown(float rgb[3]);
float WeatherFog_At(float wx, float wy);
#endif
