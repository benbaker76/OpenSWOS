/* sfx_again.h -- the sound effects of a frame a rollback plays again (src/sfx_again.c). */
#ifndef SFX_AGAIN_H
#define SFX_AGAIN_H

#include "audio_sfx_filter.h"

#ifdef AUDIO_SFX_FILTERED

/* Told of each effect that is heard: its frame, and whether a rollback started it. */
typedef void (*SfxAgainHeard)(int32_t frame, uint8_t kind, uint8_t channel, uint16_t id, int32_t late);

extern struct SfxAgainCounts { uint32_t played, late, repeats; } g_sfxAgain;

void    SfxAgain_Reset(SfxAgainHeard heard);            /* a match starts; `heard` may be NULL */
void    SfxAgain_Begin(int32_t frame, int32_t again);   /* around every step of the match */
void    SfxAgain_End(void);
int32_t SfxAgain_Filter(uint8_t kind, uint8_t channel, uint16_t id);    /* for Audio_SetSfxFilter */

#endif
#endif
