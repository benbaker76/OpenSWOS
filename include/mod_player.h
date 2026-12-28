/*
 * mod_player.h -- a ProTracker module (4 channels, "M.K.") played on the audio thread.
 * See src/mod_player.c.
 */
#ifndef MOD_PLAYER_H
#define MOD_PLAYER_H

#ifdef SWOS_SDL_BUILD

#include <stdint.h>

int32_t ModPlayer_Start(const char *rel);  /* a data file (swos_data_path), repeating; 1: it plays */
void    ModPlayer_Stop(void);
int32_t ModPlayer_Playing(void);
void    ModPlayer_Render(int16_t *out, int32_t frames, int32_t rate, int32_t gain);

#endif /* SWOS_SDL_BUILD */
#endif /* MOD_PLAYER_H */
