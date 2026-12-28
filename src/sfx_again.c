/*
 * sfx_again.c -- sound during a rollback, for every target that plays online.
 *
 * A frame GGPO plays again already played once, and the effects it started were heard
 * then: a re-simulation that started them again would repeat every kick, whistle and
 * crowd chant in the rolled-back frames, up to eight frames late and once per rollback.
 *
 * So every effect a frame starts is written down against that frame, and a frame played
 * again starts only what is not written down yet -- an effect that happens only once the
 * corrected input is known, which then plays a few frames late rather than never. What
 * the mispredicted frames started and the corrected ones do not cannot be taken back;
 * those effects are short. Count matters, not just kind: a frame that started the same
 * effect twice starts it twice.
 *
 * The filter decides only what reaches the speakers. The match reads nothing back from
 * the mixer (the one gate that looks, GateKickSampleAndCrowd's _audioDbgFlagA bit 7, is
 * never set on SDL and is not asked in the Amiga's online build), so the state both peers
 * compare is the same with sound on or off.
 */
#include "swos_types.h"
#include "sfx_again.h"

#ifdef AUDIO_SFX_FILTERED

#define SOUND_FRAMES    32      /* a power of two, well past the deepest rollback */
#define SOUND_EVENTS    16      /* effects one frame starts; more are played, not written down */

typedef struct {
    int32_t  frame;             /* -1: empty */
    uint32_t count;
    uint32_t event[SOUND_EVENTS];
    uint32_t matched;           /* this pass over the frame: entries already accounted for */
} SoundFrame;

static SoundFrame    s_sound[SOUND_FRAMES];
static int32_t       s_frame = -1;      /* the frame being stepped; -1 outside a step */
static int32_t       s_again;           /* ... and it is a re-simulation */
static SfxAgainHeard s_heard;
struct SfxAgainCounts g_sfxAgain;

void SfxAgain_Reset(SfxAgainHeard heard)
{
    uint32_t i;
    for (i = 0; i < SOUND_FRAMES; i++)
        s_sound[i].frame = -1;
    s_frame = -1;
    s_again = 0;
    s_heard = heard;
    g_sfxAgain.played = g_sfxAgain.late = g_sfxAgain.repeats = 0;
}

int32_t SfxAgain_Filter(uint8_t kind, uint8_t channel, uint16_t id)
{
    SoundFrame *f;
    uint32_t ev = (uint32_t)kind << 24 | (uint32_t)channel << 16 | id, i;

    if (s_frame < 0)
        return 1;               /* not a frame of the match: the pre-match screens */
    f = &s_sound[(uint32_t)s_frame & (SOUND_FRAMES - 1)];
    for (i = 0; i < f->count; i++) {
        if (f->event[i] == ev && !(f->matched & (1u << i))) {
            f->matched |= 1u << i;
            g_sfxAgain.repeats++;
            return 0;           /* heard when this frame was first played */
        }
    }
    if (f->count < SOUND_EVENTS) {
        f->matched |= 1u << f->count;
        f->event[f->count++] = ev;
    }
    g_sfxAgain.played++;
    if (s_again)
        g_sfxAgain.late++;
    if (s_heard)
        s_heard(s_frame, kind, channel, id, s_again);
    return 1;
}

void SfxAgain_Begin(int32_t frame, int32_t again)
{
    SoundFrame *f = &s_sound[(uint32_t)frame & (SOUND_FRAMES - 1)];
    if (f->frame != frame) {
        f->frame = frame;
        f->count = 0;
    }
    f->matched = 0;
    s_frame = frame;
    s_again = again;
}

void SfxAgain_End(void)
{
    s_frame = -1;
    s_again = 0;
}

#endif /* AUDIO_SFX_FILTERED */
