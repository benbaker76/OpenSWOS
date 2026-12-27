/*
 * audio_sdl.c -- SDL audio backend for the SWOS port.
 *
 * The game's music and SFX are RJP1 modules (Richard Joseph Player) —
 * .sng pattern data plus .ins (sample bank), both Amiga big-endian.
 * We host a ported-to-C RJP1 player (src/rjp1.c) and drive it from
 * the main game-loop tick via SDL_QueueAudio.
 *
 * Output format: signed 16-bit stereo at the device's negotiated rate
 * (usually 44.1 kHz, sometimes 48 kHz on WSL2 / Windows). RJP1_MixSamples
 * accepts the rate per call so resampling stays correct regardless.
 *
 * Why queue mode instead of SDL audio callback mode: on WSL2 and some
 * Windows audio drivers, SDL's callback thread is scheduled extremely
 * unreliably — we measured persistent 91 ms gaps and occasional 2+ s
 * stalls, well beyond any reasonable buffer size. In queue mode we
 * produce audio from the main thread at the game's 50 Hz vblank tick
 * and SDL drains it on its own; the game loop is paced by a
 * high-resolution counter and is very stable.
 */

#include "platform_sdl.h"
#include "rjp1.h"
#include "sfx_debug.h"
#include "dos_music.h"
#include "music_stream.h"
#include "mod_player.h"
#include "audio_sfx_filter.h"     /* AUDIO_SFX_PRESET, AUDIO_SFX_WAVE */

#include <SDL.h>
#include <stdio.h>
#include <string.h>

#define AUDIO_SAMPLE_RATE 44100

static SDL_AudioDeviceID s_audio_dev;
static SDL_AudioSpec     s_audio_spec;
static SDL_mutex        *s_mtx;

static RJP1_Player       s_player;
static int               s_player_active;   /* 1 = RJP1_Load succeeded and a song is selected */

/* Second RJP1 player dedicated to SFX/crowd, so music and SFX can play AT THE
 * SAME TIME (arcade attract "music+sfx": HERO over the reel crowd). When
 * s_sfx_use_second is off, SFX shares s_player exactly as before (music XOR SFX,
 * the normal game) and s_sfx_player stays idle — so the normal game is
 * unaffected. When on, LoadSfxBank/the triggers route here and the tick mixes
 * both players. Toggled via AudioSDL_SetSfxSecondPlayer. */
static RJP1_Player       s_sfx_player;
static int               s_sfx_active;
static int               s_sfx_use_second;

/* Where SFX (bank load + triggers) go right now, and the matching active flag. */
static RJP1_Player *sfx_tgt(void)        { return s_sfx_use_second ? &s_sfx_player : &s_player; }
static int          sfx_act(void)        { return s_sfx_use_second ? s_sfx_active  : s_player_active; }
static void         sfx_set_act(int v)   { if (s_sfx_use_second) s_sfx_active = v; else s_player_active = v; }

static int               s_master_volume;   /* 0..64, scales final output */
static int               s_fade_ticks, s_fade_left, s_fade_from;   /* AudioSDL_FadeOutSong */
static void fade_finish_locked(void);
static void stop_song_locked(void);
/* Down-mix flag. The Amiga's 4 channels are hard-panned (1,2 → left ;
 * 0,3 → right) by Paula and so by the cyxx player ported to rjp1.c. On
 * speakers without strong stereo separation that hard pan sounds
 * unbalanced — set this to 1 (the default) to average L+R back into
 * each lane after the mix. --audio=stereo restores the original Amiga
 * panning. */
static int               s_audio_mono = 1;

/* Song looping. Most SWOS songs (the menus) loop internally, but some — notably
 * the HERO title song used in arcade attract — have no loop-back and just end.
 * When s_loop_song is set, AudioSDL_Tick restarts the song the moment it finishes
 * so it plays continuously. s_loop_subsong remembers which subsong to restart. */
static int               s_loop_song;
static uint8_t           s_loop_subsong;

/* One-shot WAV overlay (e.g. the arcade coin-insert jingle). Loaded once into the
 * device format (S16 stereo at the device rate) and mixed on top of whatever the
 * RJP1 player is producing — completely separate from the player, so it can never
 * disturb the music's channels. s_ovl_pos < 0 means idle. */
static int16_t          *s_ovl_pcm;
static int               s_ovl_len;     /* total int16 samples (interleaved stereo) */
static int               s_ovl_pos = -1;

/* PCM voices: the PC game's sounds (src/dos_sound.c). Each plays one block of
 * unsigned 8-bit mono samples at its own rate, resampled to the device and mixed
 * on top of the RJP1 players, which the PC sounds replace while they are live.
 * The data belongs to the caller and must outlive the voice. */
#define PCM_VOICES 8
#define PCM_HEADROOM 160
/* The PC menu music (src/dos_music.c), /256. An FM voice at a usual velocity is some
 * 12 dB under the chip's full level, and the whole song peaks near 800 of 32768. */
#define PC_MUSIC_GAIN (24 * 256)
typedef struct {
    const uint8_t *data;        /* NULL: idle. Signed 16-bit samples when is16 */
    int            is16;
    uint32_t       len;         /* samples */
    uint64_t       pos;         /* 48.16, in source samples */
    uint32_t       step;        /* 16.16 source samples per device frame */
    int32_t        loops;       /* plays left after this one; -1 for ever */
    int32_t        volume;      /* 0..127, the PC game's scale */
} PcmVoice;
static PcmVoice s_pcm[PCM_VOICES];
static int      s_pcm_master = 64;   /* 0..64: the match's fades */
/* The player's volumes ([audio] music_volume ... effects_volume; SWOS 2020's AUDIO OPTIONS), 0..256:
 * the music (the Amiga's songs, the PC menu music and title song), the crowd, the commentary and
 * the ball and whistle (the effects). The crowd is all of it, as in SWOS 2020 (its sfx.cpp): the
 * noise in the background, the cheers and the sighs with the chants. Until 2026-12-13 only the
 * chants: the rest went with the effects and stayed loud at 0% (SWOS United 759f8367). */
static int      s_vol_music = 256, s_vol_chants = 256, s_vol_comment = 256, s_vol_fx = 256;
static uint8_t  s_crowdCh[RJP1_NUM_CHANNELS] = { 0, 0, 1, 0 };   /* what an Amiga channel plays is the crowd's (2: the chants') */

/* The Amiga's sounds that are its crowd's: the presets the game leaves out of a training game, and
 * the waves -- the background, the cheers, the sighs, the chants. */
static int audio_is_crowd(uint8_t kind, uint16_t id)
{
    if (kind == AUDIO_SFX_PRESET)
        return id == 1 || id == 3 || id == 4 || id == 6 || id == 7;
    if (kind == AUDIO_SFX_WAVE)
        return id == 0x01 || id == 0x02 || id == 0x05 || id == 0x06 || id == 0x08 || id == 0x09 ||
               id == 0x0F || id == 0x12 || id == 0x14 || id == 0x37 || id == 0x38 || id == 0x3A || id == 0x3E;
    return 0;
}
static int      s_player_song;       /* the shared player holds a song (else the match's sounds) */
/* A cutscene's sound (src/mod_api.c ModApi_Cutscene*, the PC cutscenes mod): while s_cut_solo is
 * set, nothing else is mixed -- the songs, the effects and the PC music are held where they are
 * (not ticked, so each goes on from there after) -- and this voice plays at the effects' volume,
 * whatever the menus' master volume. Unsigned 8-bit mono, the caller's. */
static int      s_cut_solo;
static PcmVoice s_cut;

/* Queue-mode mix scratch. Sized for one game tick (50 Hz) of stereo S8
 * at the highest plausible negotiated rate (48 kHz) plus a little slack. */
static int32_t           s_mix_buf[48000 * 2 / 50 + 128];
/* Same scratch for the SFX player, summed with s_mix_buf at the 16-bit stage. */
static int32_t           s_sfx_mix_buf[48000 * 2 / 50 + 128];
/* 16-bit output buffer: the 8-bit mix is up-converted here with the master volume
 * applied losslessly (see want.format). One int16 per int8 mix sample. */
static int16_t           s_out_buf[48000 * 2 / 50 + 128];

/* Target queue fill we try to maintain ahead of the playback cursor.
 * 80 ms gives the driver enough cushion to ride out ~4 game frames of
 * main-thread stalls without audibly underrunning, without adding
 * noticeable latency between music events and what you hear.
 *
 * WASM runs single-threaded and pumps audio once per emscripten_sleep frame,
 * which jitters more (browser scheduling / GC) than a native timer thread — a
 * deeper queue rides that out. Android gets it as well: some of its devices take
 * the sound in larger pieces than they are asked to (a TV box over HDMI). */
#if defined(SWOS_WASM_BUILD) || defined(__ANDROID__)
#define QUEUE_TARGET_MS  120
#else
#define QUEUE_TARGET_MS  80
#endif

/* Dedicated audio-pump thread. Keeping the SDL queue full is the audio engine's
 * one hard real-time job, but our only pumps were the game loop (Platform_VBlank)
 * and the render timer — both of which stall under render load, draining the
 * 80 ms queue to silence (the grain/dropouts that make us sound worse than the
 * reference player, which has its own audio-callback thread). This thread does
 * nothing but refill the queue on a tight interval, fully decoupled from
 * rendering. The game-loop/timer pumps stay as harmless backups (AudioSDL_Tick
 * is mutex-guarded and no-ops once the queue is at target). */
static SDL_Thread  *s_pump_thread;
static volatile int s_pump_run;
static int audio_pump_thread(void *unused);


/* What the device does with the queue, for the log (audio_report): with s_mtx held. */
static Uint32 s_lastQueued;     /* the queue as the last look left it, 0 after a clear */
static Uint32 s_maxTaken;       /* the most bytes gone between two looks */
static Uint32 s_lastLook, s_maxLookGap;     /* ms */
static int    s_ranEmpty;       /* times the queue was found empty: a gap in the sound is likely */

static void clear_queue(void)
{
    SDL_ClearQueuedAudio(s_audio_dev);
    s_lastQueued = 0;           /* (emptied on purpose) */
}

static void queue_looked_at(Uint32 queued)
{
    const Uint32 now = SDL_GetTicks();
    if (s_lastLook && now - s_lastLook > s_maxLookGap)
        s_maxLookGap = now - s_lastLook;
    s_lastLook = now;
    if (s_lastQueued > queued && s_lastQueued - queued > s_maxTaken)
        s_maxTaken = s_lastQueued - queued;
    if (s_lastQueued && !queued)
        s_ranEmpty++;
    s_lastQueued = queued;
}

int AudioSDL_Init(int mono)
{
    s_audio_mono = mono ? 1 : 0;
#if SWOS_AUDIO_DISABLED
    /* Audio disabled at compile time — return success so platform init
     * continues; s_audio_dev stays 0 and AudioSDL_Tick early-returns. */
    return 0;
#endif
    s_mtx = SDL_CreateMutex();
    /* SWOS_AUDIO_OFF: no device and no pump thread, for the rollback rig
     * (docs/ROLLBACK.md), which needs every write to game memory to come from the
     * game loop. Every entry point already copes with no device. */
    if (SDL_getenv("SWOS_AUDIO_OFF"))
        return 0;

    SDL_AudioSpec want;
    SDL_zero(want);
    want.freq     = AUDIO_SAMPLE_RATE;
    want.format   = AUDIO_S16SYS;  /* 16-bit out: the RJP1 mix is 8-bit, but the
                                    * master-volume / fade scaling is applied in the
                                    * 8->16 conversion so it's lossless (no 8-bit
                                    * quantisation grain — the Amiga did volume in
                                    * analog after the DAC). */
    want.channels = 2;
    want.samples  = 1024;         /* driver hint only; we use QueueAudio */
    want.callback = NULL;         /* queue mode — we push, SDL pulls */
    want.userdata = NULL;

    /* Accept whatever freq the driver wants to give us so we aren't
     * dependent on exactly 44.1 kHz being available. AudioSDL_Tick uses
     * `s_audio_spec.freq` to compute how many bytes to generate per
     * game tick, so a negotiated rate works transparently. */
    s_audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &s_audio_spec,
                                      SDL_AUDIO_ALLOW_FREQUENCY_CHANGE |
                                      SDL_AUDIO_ALLOW_SAMPLES_CHANGE);
    if (s_audio_dev == 0) {
        fprintf(stderr, "SDL_OpenAudioDevice: %s\n", SDL_GetError());
        return -1;
    }
    fprintf(stderr, "[audio] %s: %d Hz, %d channels, %d samples a buffer (%d ms), %d ms queued ahead\n",
            SDL_GetCurrentAudioDriver(), s_audio_spec.freq, s_audio_spec.channels, s_audio_spec.samples,
            s_audio_spec.freq ? s_audio_spec.samples * 1000 / s_audio_spec.freq : 0, QUEUE_TARGET_MS);
    s_master_volume = 0;
    SDL_PauseAudioDevice(s_audio_dev, 0);

    /* Start the dedicated pump so the queue stays full regardless of render load.
     * Single-threaded on WASM — AudioSDL_Tick is already called from
     * Platform_RenderFrame every frame, so the pump thread is redundant (and
     * pthreads on wasm need SharedArrayBuffer/COOP+COEP). */
    s_pump_run    = 1;
#ifndef SWOS_WASM_BUILD
    s_pump_thread = SDL_CreateThread(audio_pump_thread, "swos-audio-pump", NULL);
#endif
    return 0;
}

/* Silence the audio device immediately. Use this on SDL_QUIT so that
 * crowd chants / music don't continue playing while the game loop
 * unwinds back to Platform_Shutdown — the SDL audio driver buffers
 * 80–250 ms of samples, which is audible enough to leak past the
 * window close. Pausing + clearing the queue stops sound at the
 * driver instantly. The player state (s_player_active, RJP1 channels)
 * is left intact so any post-close cleanup that wants to interact
 * with audio still has a valid device until AudioSDL_Shutdown
 * actually closes it. */
void AudioSDL_PauseAndClear(void)
{
    if (s_audio_dev) {
        SDL_PauseAudioDevice(s_audio_dev, 1);
        clear_queue();
    }
}

void AudioSDL_Shutdown(void)
{
    /* Stop the pump before tearing down the device so it can't queue onto a
     * closed device. */
    if (s_pump_thread) {
        s_pump_run = 0;
        SDL_WaitThread(s_pump_thread, NULL);
        s_pump_thread = NULL;
    }
    if (s_audio_dev) {
        SDL_PauseAudioDevice(s_audio_dev, 1);
        clear_queue();
        SDL_CloseAudioDevice(s_audio_dev);
        s_audio_dev = 0;
    }
    if (s_mtx) { SDL_DestroyMutex(s_mtx); s_mtx = NULL; }
}

/* One 20 ms tick of sound queued: 1, or 0 when the queue is full enough.
 * AudioSDL_Tick calls it until it is. Called once per game tick
 * (50 Hz) from BOTH the main thread (via Platform_RenderFrame) and the
 * SDL_AddTimer worker (tick_timer_cb). Either thread is sufficient;
 * having both means audio keeps flowing even when one is blocked
 * (e.g. main is stuck inside SDL_RenderPresent waiting for monitor
 * vblank with --vsync=on, which can occasionally exceed one game frame
 * on a 60 Hz monitor due to 50→60 pulldown).
 *
 * Rationale for queue mode over callback mode: on WSL2 + PulseAudio the
 * SDL audio callback thread gets scheduled extremely unevenly — we saw
 * callback gaps of 91 ms consistently, spiking to 2+ seconds after a
 * couple of minutes of play. That drains the driver buffer faster than
 * we refill it and produces the "note pause note pause" stutter.
 *
 * With queue mode we drive production ourselves at the game's 50 Hz
 * vsync, which is paced by a high-resolution counter (Platform_VBlank)
 * and is extremely reliable. We only enqueue as much as we need to
 * keep roughly QUEUE_TARGET_MS of audio ahead of the playback cursor,
 * so latency stays low and the queue can absorb short main-thread
 * stalls without underrunning.
 *
 * Concurrency: the queue-fill check and the RJP1 song-advance step
 * (RJP1_HandleTick) are wrapped in s_mtx as one critical section.
 * If both threads arrive simultaneously, the loser sees the queue
 * already topped up and bails out — guaranteeing the song state
 * advances at most once per "queue underflow event", not twice. */
static int audio_tick(void)
{
    if (!s_audio_dev) return 0;

    const int freq = s_audio_spec.freq ? s_audio_spec.freq : AUDIO_SAMPLE_RATE;
    const int samples_per_tick = (freq * 2) / 50;        /* mix samples (stereo) per 50 Hz tick */
    if (samples_per_tick > (int)(sizeof s_mix_buf / sizeof s_mix_buf[0])) return 0;   /* safety */
    const Uint32 out_bytes = (Uint32)samples_per_tick * 2;   /* S16 device bytes to queue */

    /* Queue sizes are device (S16) bytes = 4 per stereo frame. */
    Uint32 target_bytes = (Uint32)freq * 4 * QUEUE_TARGET_MS / 1000;

    SDL_LockMutex(s_mtx);

    /* Re-check the queue inside the lock — if the other thread just
     * topped it up, we're done. This is what prevents two threads from
     * both calling RJP1_HandleTick for the same tick (which would
     * double-step the song state). */
    Uint32 queued_bytes = SDL_GetQueuedAudioSize(s_audio_dev);
    queue_looked_at(queued_bytes);
    if (queued_bytes >= target_bytes) {
        SDL_UnlockMutex(s_mtx);
        return 0;
    }

    if (s_cut_solo) {               /* (a cutscene: its sound alone) */
        const int frames = samples_per_tick / 2;
        for (int i = 0; i < frames; i++) {
            int smp = 0;
            if (s_cut.data) {
                const uint32_t at = (uint32_t)(s_cut.pos >> 16);
                if (at >= s_cut.len) {
                    s_cut.data = NULL;
                } else {
                    const uint32_t at1 = at + 1 < s_cut.len ? at + 1 : at;
                    const int frac = (int)(s_cut.pos & 0xFFFF);
                    const int a = (int)s_cut.data[at] - 128, b = (int)s_cut.data[at1] - 128;
                    smp = (a * 256 + (b - a) * frac / 256) * s_vol_fx / 256;
                    s_cut.pos += s_cut.step;
                }
            }
            s_out_buf[i * 2] = s_out_buf[i * 2 + 1] = (int16_t)(smp < -32768 ? -32768 : smp > 32767 ? 32767 : smp);
        }
        SDL_QueueAudio(s_audio_dev, s_out_buf, out_bytes);
        s_lastQueued += out_bytes;
        SDL_UnlockMutex(s_mtx);
        return 1;
    }

    if (s_fade_left > 0) {
        s_fade_left--;
        s_master_volume = s_fade_from * s_fade_left / s_fade_ticks;
        if (s_fade_left == 0)
            stop_song_locked();
    }

    if (s_player_active) {
        SDL_memset(s_mix_buf, 0, (size_t)samples_per_tick * sizeof s_mix_buf[0]);
        RJP1_HandleTick(&s_player);
        if (s_loop_song && RJP1_IsFinished(&s_player)) {
            RJP1_StartSong(&s_player, s_loop_subsong);  /* loop: restart the song... */
            RJP1_HandleTick(&s_player);                 /* ...and tick its first row now (no gap) */
        }
        RJP1_MixSamples(&s_player, freq, s_mix_buf, samples_per_tick);

        /* Down-mix to mono (default). Amiga channels 1,2 are hard-left
         * and 0,3 are hard-right in the cyxx mapping inside rjp1.c —
         * pleasant on stereo headphones, lopsided on a single speaker.
         * Energy-preserving fold-down: (L+R)/sqrt(2) (≈ *181/256) keeps the
         * overall loudness equal to the stereo mix; the old plain (L+R)/2 lost
         * ~3 dB and halved hard-panned content like the HERO vocal. */
        if (s_audio_mono) {
            for (int i = 0; i + 1 < samples_per_tick; i += 2) {
                const int32_t m = (s_mix_buf[i] + s_mix_buf[i + 1]) * 181 / 256;
                s_mix_buf[i]     = m;
                s_mix_buf[i + 1] = m;
            }
        }
    } else {
        SDL_memset(s_mix_buf, 0, (size_t)samples_per_tick * sizeof s_mix_buf[0]);   /* silence */
    }

    /* SFX player — only ticks when music+sfx mixing routed SFX to its own player
     * (s_sfx_active). Idle otherwise, so the normal game (SFX in s_player) is
     * unchanged. No loop handling: the SFX bank is trigger-driven. */
    if (s_sfx_active) {
        SDL_memset(s_sfx_mix_buf, 0, (size_t)samples_per_tick * sizeof s_sfx_mix_buf[0]);
        RJP1_HandleTick(&s_sfx_player);
        RJP1_MixSamples(&s_sfx_player, freq, s_sfx_mix_buf, samples_per_tick);
        if (s_audio_mono) {
            for (int i = 0; i + 1 < samples_per_tick; i += 2) {
                const int32_t m = (s_sfx_mix_buf[i] + s_sfx_mix_buf[i + 1]) * 181 / 256;
                s_sfx_mix_buf[i]     = m;
                s_sfx_mix_buf[i + 1] = m;
            }
        }
    } else {
        SDL_memset(s_sfx_mix_buf, 0, (size_t)samples_per_tick * sizeof s_sfx_mix_buf[0]);
    }

    /* The music's and the effects' mix under the master volume (0..64), to 16-bit: both are on
     * its scale already (rjp1.c), so a quiet level keeps its detail. On loud overlaps the clamp
     * catches the peak. */
    {
        const int mv = s_master_volume;
        for (int i = 0; i < samples_per_tick; ++i) {
            int v = (s_mix_buf[i] + s_sfx_mix_buf[i]) * mv / 64;
            if (v < -32768) v = -32768; else if (v > 32767) v = 32767;
            s_out_buf[i] = (int16_t)v;
        }
    }

    /* The PC sounds. 8-bit unsigned -> 16-bit at volume/127, under the same master
     * volume as the players and the match's own fade. */
    {
        const int frames = samples_per_tick / 2;
        for (int vi = 0; vi < PCM_VOICES; vi++) {
            PcmVoice *pv = &s_pcm[vi];
            if (!pv->data)
                continue;
            /* PCM_HEADROOM/256: the PC game's crowd, a chant, a line of commentary and
             * an effect or two sound together, each recorded near full scale. */
            /* (dos_sound.c's voices: 0 the crowd's noise, 1 a chant, 2 the commentary, 3 a cheer or a sigh) */
            const int kind = vi == 2 ? s_vol_comment : vi >= 4 ? s_vol_fx : s_vol_chants;
            const int gain = pv->volume * s_pcm_master * s_master_volume * PCM_HEADROOM / 256 * kind / 256;
            for (int i = 0; i < frames; i++) {
                uint32_t at = (uint32_t)(pv->pos >> 16);
                if (at >= pv->len) {
                    if (pv->loops == 0) { pv->data = NULL; break; }
                    if (pv->loops > 0) pv->loops--;
                    pv->pos -= (uint64_t)pv->len << 16;
                    at = (uint32_t)(pv->pos >> 16);
                    if (at >= pv->len) { pv->pos = 0; at = 0; }
                }
                {
                    const uint32_t at1 = at + 1 < pv->len ? at + 1 : at;
                    const int frac = (int)(pv->pos & 0xFFFF);
                    int smp;                                                /* 16-bit */
                    if (pv->is16) {
                        const int16_t *d16 = (const int16_t *)(const void *)pv->data;
                        smp = d16[at] + (int)(((int64_t)(d16[at1] - d16[at]) * frac) >> 16);
                    } else {
                        const int a = (int)pv->data[at] - 128, b = (int)pv->data[at1] - 128;
                        smp = a * 256 + (b - a) * frac / 256;
                    }
                    const int add = (int)((int64_t)smp * gain / (127 * 64 * 64));
                    int l = (int)s_out_buf[i * 2] + add, r = (int)s_out_buf[i * 2 + 1] + add;
                    if (l < -32768) l = -32768; else if (l > 32767) l = 32767;
                    if (r < -32768) r = -32768; else if (r > 32767) r = 32767;
                    s_out_buf[i * 2] = (int16_t)l;
                    s_out_buf[i * 2 + 1] = (int16_t)r;
                }
                pv->pos += pv->step;
            }
        }
    }

    /* The PC menu music, under the same master volume: the menus fade it in and out. */
    if (DosMusic_Playing())
        DosMusic_Render(s_out_buf, samples_per_tick / 2, freq, PC_MUSIC_GAIN * s_master_volume / 64 * s_vol_music / 256);
    /* A streamed track (the PC CD's title song), under the master volume too. */
    if (MusicStream_Playing())
        MusicStream_Render(s_out_buf, samples_per_tick / 2, freq, 256 * s_master_volume / 64 * s_vol_music / 256);
    /* A module (a mod's menu music: ModDef menuMusic, src/mod_player.c), the same way. */
    if (ModPlayer_Playing())
        ModPlayer_Render(s_out_buf, samples_per_tick / 2, freq, 256 * s_master_volume / 64 * s_vol_music / 256);

    /* Mix the one-shot WAV overlay (coin-insert jingle etc.) on top at full level,
     * independent of the music's master volume. */
    if (s_ovl_pos >= 0 && s_ovl_pcm) {
        for (int i = 0; i < samples_per_tick && s_ovl_pos < s_ovl_len; i++, s_ovl_pos++) {
            int v = (int)s_out_buf[i] + (int)s_ovl_pcm[s_ovl_pos];
            if (v < -32768) v = -32768; else if (v > 32767) v = 32767;
            s_out_buf[i] = (int16_t)v;
        }
        if (s_ovl_pos >= s_ovl_len) s_ovl_pos = -1;   /* finished */
    }

    /* Enqueue inside the lock so a concurrent caller's queue re-check sees the
     * new size. SDL_QueueAudio is internally locked; nesting s_mtx is safe. */
    SDL_QueueAudio(s_audio_dev, s_out_buf, out_bytes);
    s_lastQueued += out_bytes;

    SDL_UnlockMutex(s_mtx);
    return 1;
}

/* Fill the queue up to its target, with real ticks only: the device plays them in real time, so
 * the song's tempo stays right however late this comes. (Silence was put in here once, when one
 * tick was not enough: a device that takes more than 40 ms at a time then had a hole in the
 * music at every turn.) The bound is for a device that takes them as fast as they come. */
void AudioSDL_Tick(void)
{
    for (int i = 0; i < 32 && audio_tick(); i++)
        ;
}

/* How the device takes the sound, once after ten seconds and then each minute it ran dry in. */
static void audio_report(void)
{
    static Uint32 s_next = 10000, s_start;
    const Uint32 now = SDL_GetTicks();
    const int perMs = (s_audio_spec.freq ? s_audio_spec.freq : AUDIO_SAMPLE_RATE) * 4 / 1000;

    if (!s_start)
        s_start = now ? now : 1;
    if (now - s_start < s_next)
        return;
    SDL_LockMutex(s_mtx);
    const int first = s_next == 10000, empty = s_ranEmpty;
    const Uint32 taken = s_maxTaken / (Uint32)perMs, gap = s_maxLookGap;
    s_ranEmpty = 0;
    s_maxTaken = s_maxLookGap = 0;
    SDL_UnlockMutex(s_mtx);
    s_next = now - s_start + 60000;
    if (first || empty)
        fprintf(stderr, "[audio] the device took up to %u ms at once, the queue was looked at every %u ms at worst, "
                "and ran empty %d times\n", (unsigned)taken, (unsigned)gap, empty);
}

/* Dedicated pump loop (see s_pump_thread). Polls faster than the queue drains so
 * an underrun never has time to form; AudioSDL_Tick's own target check stops it
 * from over-filling (it returns early once QUEUE_TARGET_MS is buffered). The 5 ms
 * sleep keeps CPU negligible — most wake-ups just see a full queue and return. */
static int audio_pump_thread(void *unused)
{
    (void)unused;
    while (s_pump_run) {
        AudioSDL_Tick();
        audio_report();
        SDL_Delay(5);
    }
    return 0;
}

/* ---- Public API for audio.c --------------------------------------- *
 *
 * `song_data` / `ins_data` point at raw .sng / .ins file contents that
 * the caller has loaded into one of the big BSS banks (menuSongData /
 * menuInsBank etc.). The player references them by pointer — don't
 * free or move them while a song is active. */
/* The players' channels at the volumes chosen: a song all at the music's; the match's sounds the
 * crowd's at the crowd's, the others at the effects'. With s_mtx held. */
static void apply_player_gains_locked(void)
{
    for (int c = 0; c < RJP1_NUM_CHANNELS; c++) {
        s_player.channel_gain[c] = s_player_song ? s_vol_music : s_crowdCh[c] ? s_vol_chants : s_vol_fx;
        s_sfx_player.channel_gain[c] = s_crowdCh[c] ? s_vol_chants : s_vol_fx;
    }
    s_player.channel_gain_set = s_sfx_player.channel_gain_set = 1;     /* (0 now silence) */
}

/* A sound starts on these channels (a bit each): the crowd's, or another. With s_mtx held. */
static void channels_crowd_locked(unsigned channels, int crowd)
{
    for (int c = 0; c < RJP1_NUM_CHANNELS; c++)
        if (channels & (1u << c))
            s_crowdCh[c] = crowd != 0;
    apply_player_gains_locked();
}

/* The player's volumes, each 0..100 (SWOS.ini [audio] *_volume). */
void AudioSDL_SetKindVolumes(int music, int chants, int commentary, int effects)
{
#define PCT(v) ((v) < 0 ? 0 : (v) > 100 ? 256 : (v) * 256 / 100)
    SDL_LockMutex(s_mtx);
    s_vol_music = PCT(music);
    s_vol_chants = PCT(chants);
    s_vol_comment = PCT(commentary);
    s_vol_fx = PCT(effects);
    apply_player_gains_locked();
    SDL_UnlockMutex(s_mtx);
#undef PCT
}

int AudioSDL_StartSong(const uint8_t *song_data, int song_size,
                       const uint8_t *ins_data,  int ins_size,
                       int subsong)
{
#if SWOS_AUDIO_DISABLED
    (void)song_data; (void)song_size; (void)ins_data; (void)ins_size; (void)subsong;
    return 0;
#endif
    SDL_LockMutex(s_mtx);
    fade_finish_locked();
    DosMusic_Stop();
    MusicStream_Stop();
    ModPlayer_Stop();

    int ok = RJP1_Load(&s_player, song_data, song_size, ins_data, ins_size);
    if (!ok) {
        fprintf(stderr, "[audio] RJP1_Load failed (song_size=%d ins_size=%d)\n",
                song_size, ins_size);
        s_player_active = 0;
        SDL_UnlockMutex(s_mtx);
        return -1;
    }

    /* Pass the caller's subsong number through verbatim — RJP1_StartSong
     * treats it as a 0-based index into the subsong table (matching the
     * cyxx reference player). The previous "if (subsong <= 0) subsong = 1"
     * remap clobbered the loader-intro's deliberate subsong=0 selection
     * for HERO, picking subsong-1 instead — and HERO's record-1 has the
     * vocal channel sequence byte zeroed, so the female vocals went
     * silent. RJP1_StartSong has its own clamp for out-of-range values. */
    if (subsong < 0) subsong = 0;
    RJP1_StartSong(&s_player, (uint8_t)subsong);
    s_player_active = 1;
    s_player_song = 1;
    apply_player_gains_locked();
    s_loop_subsong  = (uint8_t)subsong;  /* remembered so a looping song can restart */
    s_loop_song     = 0;                 /* off by default; caller opts in via AudioSDL_SetSongLoop */

    /* Drop whatever stale audio was queued so the new song starts
     * immediately instead of after the previous song's residual buffer. */
    if (s_audio_dev)
        clear_queue();

    SDL_UnlockMutex(s_mtx);
    return 0;
}

static void stop_song_locked(void)
{
    DosMusic_Stop();
    MusicStream_Stop();
    ModPlayer_Stop();
    if (s_player_active)
        RJP1_StopAll(&s_player);
    s_player_active = 0;
    s_loop_song = 0;
}

void AudioSDL_StopSong(void)
{
#if SWOS_AUDIO_DISABLED
    return;
#endif
    SDL_LockMutex(s_mtx);
    s_fade_left = 0;
    stop_song_locked();
    SDL_UnlockMutex(s_mtx);
}

/* Fade the song out over `ticks` mixer ticks (50 a second), then stop it: StopMusic's
 * fade, run by the mixer so the caller does not wait (OPTIONS -> MENU MUSIC off). */
void AudioSDL_FadeOutSong(int ticks)
{
#if SWOS_AUDIO_DISABLED
    (void)ticks;
    return;
#endif
    SDL_LockMutex(s_mtx);
    s_fade_from = s_master_volume;
    s_fade_ticks = s_fade_left = ticks > 0 ? ticks : 1;
    SDL_UnlockMutex(s_mtx);
}

/* Anything else that plays or sets the volume ends a fade at once: the song it was
 * fading is stopped (never left playing at the new volume), and the fade's last tick
 * cannot stop what is started after it (a match's effects share the player). */
static void fade_finish_locked(void)
{
    if (s_fade_left > 0) {
        s_fade_left = 0;
        stop_song_locked();
    }
}

/* Start sound_dos/<name>.mp3 in place of an Amiga song. Returns 0 when it is playing,
 * -1 when there is no such file (the caller starts the Amiga's). */
int AudioSDL_StreamStart(const char *name, int loop)
{
#if SWOS_AUDIO_DISABLED
    (void)name; (void)loop;
    return -1;
#endif
    int ok;
    if (!s_audio_dev || !s_mtx)
        return -1;
    SDL_LockMutex(s_mtx);
    fade_finish_locked();
    DosMusic_Stop();
    ok = MusicStream_Start(name, loop);
    if (ok) {
        if (s_player_active)
            RJP1_StopAll(&s_player);
        s_player_active = 0;
        s_loop_song = 0;
        clear_queue();
    }
    SDL_UnlockMutex(s_mtx);
    return ok ? 0 : -1;
}

/* Start a ProTracker module (a data file, repeating) in place of an Amiga song: a mod's menu music
 * (ModDef menuMusic: the moon mod's). 0 when it plays, -1 when it cannot (the caller plays what it
 * would). */
int AudioSDL_ModStart(const char *rel)
{
#if SWOS_AUDIO_DISABLED
    (void)rel;
    return -1;
#endif
    int ok;
    if (!s_audio_dev || !s_mtx)
        return -1;
    SDL_LockMutex(s_mtx);
    fade_finish_locked();
    DosMusic_Stop();
    MusicStream_Stop();
    ok = ModPlayer_Start(rel);
    if (ok) {
        if (s_player_active)
            RJP1_StopAll(&s_player);
        s_player_active = 0;
        s_loop_song = 0;
        clear_queue();
    }
    SDL_UnlockMutex(s_mtx);
    return ok ? 0 : -1;
}

/* Start the PC game's menu music in place of the Amiga's menu song. Returns 0 when it
 * is playing, -1 when its files are missing (the caller starts the Amiga's). */
int AudioSDL_PcSongStart(const char *stem, int loop);

int AudioSDL_PcMusicStart(void)
{
    return AudioSDL_PcSongStart("menu", 1);
}

/* sound_dos/<stem>.xmi on the emulated chip ("menu" repeats; "title" once, the intro's). */
int AudioSDL_PcSongStart(const char *stem, int loop)
{
#if SWOS_AUDIO_DISABLED
    return -1;
#endif
    if (!s_audio_dev || !s_mtx || !DosMusic_Load() || !DosMusic_LoadSong(stem))
        return -1;
    SDL_LockMutex(s_mtx);
    fade_finish_locked();
    if (s_player_active)
        RJP1_StopAll(&s_player);
    s_player_active = 0;
    s_loop_song = 0;
    MusicStream_Stop();
    ModPlayer_Stop();
    DosMusic_StartSong(stem, loop);
    clear_queue();
    SDL_UnlockMutex(s_mtx);
    return DosMusic_Playing() ? 0 : -1;
}

/* Route SFX (bank load + triggers) to a dedicated second player so music can play
 * simultaneously (arcade "music+sfx"). Off = SFX shares the music player exactly as
 * before. Call BEFORE LoadSfxBank/EnsureSfxLoadedAndStart so the bank lands in the
 * right player. */
void AudioSDL_SetSfxSecondPlayer(int on)
{
#if SWOS_AUDIO_DISABLED
    (void)on; return;
#endif
    SDL_LockMutex(s_mtx);
    s_sfx_use_second = on ? 1 : 0;
    SDL_UnlockMutex(s_mtx);
}

/* Stop + deactivate the dedicated SFX player (no effect on the music player). */
void AudioSDL_StopSfx(void)
{
#if SWOS_AUDIO_DISABLED
    return;
#endif
    SDL_LockMutex(s_mtx);
    if (s_sfx_active)
        RJP1_StopAll(&s_sfx_player);
    s_sfx_active = 0;
    SDL_UnlockMutex(s_mtx);
}

/* Every sound effect playing now stops, and the player stays ready for the next one --
 * unlike AudioSDL_StopSfx, which deactivates it. The recordings player calls it when it
 * seeks or pauses: a jump skips whatever would have ended a looping effect, which then
 * played on for ever. */
void AudioSDL_SilenceSfx(void)
{
#if SWOS_AUDIO_DISABLED
    return;
#endif
    SDL_LockMutex(s_mtx);
    if (sfx_act())
        RJP1_StopAll(sfx_tgt());
    SDL_UnlockMutex(s_mtx);
}

/* Enable/disable auto-restart of the current song when it finishes. Used for the
 * arcade HERO title song, which has no internal loop-back. Reset by StartSong. */
void AudioSDL_SetSongLoop(int loop)
{
#if SWOS_AUDIO_DISABLED
    (void)loop;
    return;
#endif
    SDL_LockMutex(s_mtx);
    s_loop_song = loop ? 1 : 0;
    SDL_UnlockMutex(s_mtx);
}

/* Load a PCM .wav into the one-shot overlay slot, converted to the device format
 * (S16 stereo at the device rate). Replaces any previously-loaded overlay. Returns
 * 0 on success. */
int AudioSDL_LoadOverlaySample(const char *path)
{
#if SWOS_AUDIO_DISABLED
    (void)path; return -1;
#endif
    if (!s_audio_dev || !path) return -1;

    SDL_AudioSpec ws;
    Uint8 *wbuf = NULL;
    Uint32 wlen = 0;
    if (!SDL_LoadWAV(path, &ws, &wbuf, &wlen)) {
        fprintf(stderr, "[audio] SDL_LoadWAV(%s): %s\n", path, SDL_GetError());
        return -1;
    }
    SDL_AudioCVT cvt;
    int rc = SDL_BuildAudioCVT(&cvt, ws.format, ws.channels, ws.freq,
                               AUDIO_S16SYS, 2, s_audio_spec.freq);
    if (rc < 0) {
        fprintf(stderr, "[audio] SDL_BuildAudioCVT(%s): %s\n", path, SDL_GetError());
        SDL_FreeWAV(wbuf);
        return -1;
    }
    cvt.len = (int)wlen;
    cvt.buf = (Uint8 *)SDL_malloc((size_t)cvt.len * (cvt.len_mult > 0 ? cvt.len_mult : 1));
    if (!cvt.buf) { SDL_FreeWAV(wbuf); return -1; }
    SDL_memcpy(cvt.buf, wbuf, wlen);
    SDL_FreeWAV(wbuf);
    int conv_bytes = cvt.len;              /* rc==0: already device format */
    if (rc == 1) { SDL_ConvertAudio(&cvt); conv_bytes = cvt.len_cvt; }

    SDL_LockMutex(s_mtx);
    if (s_ovl_pcm) SDL_free(s_ovl_pcm);
    s_ovl_pcm = (int16_t *)cvt.buf;
    s_ovl_len = conv_bytes / (int)sizeof(int16_t);
    s_ovl_pos = -1;
    SDL_UnlockMutex(s_mtx);
    return 0;
}

/* Trigger the loaded overlay sample from the start (mixed over the music). */
void AudioSDL_PlayOverlaySample(void)
{
#if SWOS_AUDIO_DISABLED
    return;
#endif
    SDL_LockMutex(s_mtx);
    if (s_ovl_pcm) s_ovl_pos = 0;
    SDL_UnlockMutex(s_mtx);
}

/* ---- PCM voices (the PC game's sounds, src/dos_sound.c) ---- */

/* Start `len` unsigned 8-bit mono samples at `rate` Hz on a voice, replacing what it
 * was playing. `loops` more plays follow the first; -1 repeats until stopped. */
static void pcm_play(int voice, const uint8_t *data, int is16, uint32_t len, int rate, int volume, int loops);

void AudioSDL_PcmPlay(int voice, const uint8_t *data, uint32_t len, int rate, int volume, int loops)
{
    pcm_play(voice, data, 0, len, rate, volume, loops);
}

/* The same for `len` signed 16-bit mono samples (a commentary file of the player's own). */
void AudioSDL_PcmPlay16(int voice, const int16_t *data, uint32_t len, int rate, int volume, int loops)
{
    pcm_play(voice, (const uint8_t *)(const void *)data, 1, len, rate, volume, loops);
}

static void pcm_play(int voice, const uint8_t *data, int is16, uint32_t len, int rate, int volume, int loops)
{
#if SWOS_AUDIO_DISABLED
    (void)voice; (void)data; (void)is16; (void)len; (void)rate; (void)volume; (void)loops;
    return;
#endif
    if (voice < 0 || voice >= PCM_VOICES || !s_audio_dev || !s_mtx)
        return;
    SDL_LockMutex(s_mtx);
    s_pcm[voice].data = NULL;
    if (data && len) {
        const int freq = s_audio_spec.freq ? s_audio_spec.freq : AUDIO_SAMPLE_RATE;
        s_pcm[voice].len = len;
        s_pcm[voice].pos = 0;
        s_pcm[voice].step = (uint32_t)(((uint64_t)rate << 16) / (uint32_t)freq);
        s_pcm[voice].loops = loops;
        s_pcm[voice].volume = volume < 0 ? 0 : volume > 127 ? 127 : volume;
        s_pcm[voice].is16 = is16;
        s_pcm[voice].data = data;
    }
    SDL_UnlockMutex(s_mtx);
}

void AudioSDL_PcmVolume(int voice, int volume)
{
    if (voice < 0 || voice >= PCM_VOICES)
        return;
    s_pcm[voice].volume = volume < 0 ? 0 : volume > 127 ? 127 : volume;
}

void AudioSDL_PcmStop(int voice)
{
    int i;
    if (!s_mtx)
        return;
    SDL_LockMutex(s_mtx);
    for (i = 0; i < PCM_VOICES; i++)
        if (voice < 0 || voice == i)
            s_pcm[i].data = NULL;
    SDL_UnlockMutex(s_mtx);
}

int AudioSDL_PcmPlaying(int voice)
{
    return voice >= 0 && voice < PCM_VOICES && s_pcm[voice].data != NULL;
}

/* ---- a cutscene's sound (see s_cut_solo) ---- */
int AudioSDL_Available(void) { return s_audio_dev != 0; }

void AudioSDL_CutsceneSolo(int on)
{
    if (!s_mtx)
        return;
    SDL_LockMutex(s_mtx);
    s_cut_solo = on != 0;
    if (!on)
        s_cut.data = NULL;
    SDL_UnlockMutex(s_mtx);
}

void AudioSDL_CutscenePlay(const uint8_t *data, uint32_t len, int rate)
{
    if (!s_mtx)
        return;
    SDL_LockMutex(s_mtx);
    s_cut.data = NULL;
    if (data && len && rate > 0) {
        const int freq = s_audio_spec.freq ? s_audio_spec.freq : AUDIO_SAMPLE_RATE;
        s_cut.len = len;
        s_cut.pos = 0;
        s_cut.step = (uint32_t)(((uint64_t)rate << 16) / (uint32_t)freq);
        s_cut.data = data;
    }
    SDL_UnlockMutex(s_mtx);
}

int AudioSDL_CutscenePlaying(void) { return s_cut.data != NULL; }

/* 0..64: the match's fades (half time, full time) on every PCM voice at once. */
void AudioSDL_PcmMaster(int vol_0_64)
{
    s_pcm_master = vol_0_64 < 0 ? 0 : vol_0_64 > 64 ? 64 : vol_0_64;
}

/* ---- SFX ---- *
 *
 * The SFX bank (sound/sfx.sng + sound/sfx.in1) uses the same RJP1
 * file format as music. SWOS' Amiga m68k audio engine (audio.c +
 * audio_irq.c) is the byte-poking engine that would normally parse
 * the bank section pointers and trigger samples — that engine is
 * stubbed out on SDL because the bank layout is big-endian and we
 * haven't byte-swapped it. Instead of porting all of audio_irq.c
 * we short-circuit the trigger calls into the existing RJP1 player
 * via RJP1_TriggerSample.
 *
 * We re-use the single s_player instance: when LoadSfxBank is called
 * (after sound/sfx.sng/in1 are read into BSS) it overwrites whatever
 * music was loaded. This matches the Amiga, which routes both music
 * and SFX through the same channel state — entering match mode
 * stops the menu music and hands the player to SFX. If we ever want
 * music _during_ a match we'll need a second RJP1_Player. */
int AudioSDL_LoadSfxBank(const uint8_t *song_data, int song_size,
                         const uint8_t *ins_data,  int ins_size)
{
#if SWOS_AUDIO_DISABLED
    (void)song_data; (void)song_size; (void)ins_data; (void)ins_size;
    return 0;
#endif
    SDL_LockMutex(s_mtx);
    fade_finish_locked();

    if (!s_sfx_use_second) {
        MusicStream_Stop();
        ModPlayer_Stop();
    }
    if (!s_sfx_use_second)
        DosMusic_Stop();        /* a match's sounds take the menus' music away, as on the Amiga */
    int ok = RJP1_Load(sfx_tgt(), song_data, song_size, ins_data, ins_size);
    if (ok && !s_sfx_use_second)
        s_player_song = 0;
    if (ok)
        apply_player_gains_locked();
    if (!ok) {
        fprintf(stderr, "[audio] SFX RJP1_Load failed (song_size=%d ins_size=%d)\n",
                song_size, ins_size);
        sfx_set_act(0);
        SDL_UnlockMutex(s_mtx);
        return -1;
    }

    /* SFX bank stays "active" so RJP1_HandleTick runs each frame and
     * advances envelopes / period modulation for any in-flight sample.
     * Without this the player ticks but never plays — even after a
     * trigger sets channel.active=1, play_channel only runs when
     * RJP1_HandleTick is invoked, which is gated on the active flag. */
    sfx_set_act(1);
    if (!s_sfx_use_second) {
        s_loop_song = 0;   /* shared player: SFX is trigger-driven, never auto-restarted.
                            * With the 2nd player s_loop_song belongs to the MUSIC player
                            * (e.g. HERO's loop) — must not clobber it here. */
        /* Drop residual queued audio so the next mix tick starts clean. With the
         * 2nd player the music is mid-flight in the shared output queue — leave it. */
        if (s_audio_dev)
            clear_queue();
    }

    SDL_UnlockMutex(s_mtx);
    return 0;
}

/* Arcade attract suppresses SFX triggers so the HERO attract song isn't corrupted
 * by reel crowd/SFX events firing on the shared RJP1 player (they'd retrigger one
 * of HERO's own samples). Defined in arcade.c (SDL-only); 0 in the normal game. */
extern int _gArcadeSfxSuppressed;

/* Trigger an SFX by note id (the Amiga AudioChannelNoteOnOff path). */
void AudioSDL_TriggerSfxByNoteId(int channel, int note_id)
{
#if SWOS_AUDIO_DISABLED
    (void)channel; (void)note_id;
    return;
#endif
    if (_gArcadeSfxSuppressed) return;
    SWOS_SFX_LOG_TRIGGER_NOTE(channel, note_id);
    SDL_LockMutex(s_mtx);
    if (sfx_act())
        RJP1_StartSequenceByNoteId(sfx_tgt(), channel, note_id);
    SDL_UnlockMutex(s_mtx);
}

/* Trigger an SFX by wave id (the Amiga AudioChannelQueueNextWaveIfEnabled
 * path). Skips the note-record indirection. */
void AudioSDL_TriggerSfxByWaveId(int channel, int wave_id)
{
#if SWOS_AUDIO_DISABLED
    (void)channel; (void)wave_id;
    return;
#endif
    if (_gArcadeSfxSuppressed) return;
    SWOS_SFX_LOG_TRIGGER_WAVE(channel, wave_id);
    SDL_LockMutex(s_mtx);
    if (sfx_act()) {
        channels_crowd_locked(1u << (channel & 3), audio_is_crowd(AUDIO_SFX_WAVE, (uint16_t)wave_id));
        RJP1_StartSequenceByWaveId(sfx_tgt(), channel, wave_id);
    }
    SDL_UnlockMutex(s_mtx);
}

/* A wave started on this channel is still running its script -- what the Amiga's audio
 * interrupt reports in bit 4+channel of its result until the script's end opcode. */
int AudioSDL_SfxChannelBusy(int channel)
{
    int busy = 0;
#if SWOS_AUDIO_DISABLED
    (void)channel;
    return 0;
#endif
    if (channel < 0 || channel >= RJP1_NUM_CHANNELS || !s_mtx)
        return 0;
    SDL_LockMutex(s_mtx);
    if (sfx_act())
        busy = sfx_tgt()->channels[channel].active != 0;
    SDL_UnlockMutex(s_mtx);
    return busy;
}

/* Trigger an SFX preset (the Amiga AudioApplyPresetToChannels path).
 * Reads the 4-byte preset record (one noteId per channel) and fires
 * each non-zero entry on its corresponding channel via the noteId
 * sequence start. */
void AudioSDL_TriggerSfxPreset(int preset_id)
{
#if SWOS_AUDIO_DISABLED
    (void)preset_id;
    return;
#endif
    if (_gArcadeSfxSuppressed) return;
    SDL_LockMutex(s_mtx);
    if (sfx_act()) {
        RJP1_Player *p = sfx_tgt();
        uint8_t note_ids[4];
        RJP1_PresetEntry(p, preset_id, note_ids);
        SWOS_SFX_LOG_TRIGGER_PRESET(preset_id,
                                    note_ids[0], note_ids[1],
                                    note_ids[2], note_ids[3]);
        channels_crowd_locked((note_ids[0] ? 1u : 0) | (note_ids[1] ? 2u : 0) | (note_ids[2] ? 4u : 0) | (note_ids[3] ? 8u : 0),
                              audio_is_crowd(AUDIO_SFX_PRESET, (uint16_t)preset_id));
        for (int ch = 0; ch < 4; ++ch) {
            if (note_ids[ch] != 0)
                RJP1_StartSequenceByNoteId(p, ch, note_ids[ch]);
        }
    }
    SDL_UnlockMutex(s_mtx);
}

void AudioSDL_SetMasterVolume(int vol_0_64)
{
    if (vol_0_64 < 0) vol_0_64 = 0;
    if (vol_0_64 > 64) vol_0_64 = 64;
    if (s_fade_left > 0 && s_mtx) {
        SDL_LockMutex(s_mtx);
        fade_finish_locked();
        SDL_UnlockMutex(s_mtx);
    }
    /* int write is atomic enough for a volume gate — no need to lock. */
    s_master_volume = vol_0_64;
}

/* Per-channel volume gate (Amiga 0..0x40). Routes to RJP1's per-channel
 * attenuation so the chant fade-in/out (and any other single-channel
 * volume control) actually scales the audible output, instead of
 * silently updating audioState.channelVolume[ch] only — the bug that
 * made SFX_CROWD_CHANT_2 appear to loop forever at full volume. */
void AudioSDL_SetChannelVolume(int channel, int vol_0_64)
{
#if SWOS_AUDIO_DISABLED
    (void)channel; (void)vol_0_64;
    return;
#endif
    /* When attract music (HERO) is playing, the reels are match replays whose
     * crowd-chant code (sfx_crowd.c) fades channels 0-3 in/out. The shared player
     * holds HERO, not the SFX bank, so those per-channel fades would mute HERO's
     * channels — the "samples cut out randomly" bug. The trigger path is already
     * suppressed; suppress this volume path too. (Off during an arcade match,
     * where the chant is wanted.) */
    if (_gArcadeSfxSuppressed) return;
    SDL_LockMutex(s_mtx);
    if (sfx_act())
        RJP1_SetChannelAttenuation(sfx_tgt(), channel, vol_0_64);
    SDL_UnlockMutex(s_mtx);
}
