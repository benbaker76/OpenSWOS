/*
 * mod_player.c -- a ProTracker module played on the audio thread. See include/mod_player.h.
 *
 * Written for MOON's menu music, the SWOS Moon demo's MENMUSIC.MOD (SWOS United; in OpenSWOS any
 * mod's menu music, ModDef menuMusic -- the moon mod's, src/mod_moon.c): a
 * 31-sample, four-channel "M.K." module. What it plays: the samples with their volumes and loops,
 * a row's speed and tempo (F), a pattern break (D), a position jump (B), the volume (C), a volume
 * slide (A), the portamentos (1, 2, 3), a sample offset (9), a note cut (EC) and the fine volume
 * slides (EA, EB). The demo's song uses B, D and F only; the rest is cheap, and enough for a module
 * of its kind. Not played: arpeggio, vibrato, tremolo, the pattern loop and delay, finetune.
 *
 * The four voices are mixed at the device's rate (Paula's clock over a note's period, linearly
 * interpolated), the Amiga's left/right/right/left, each side a quarter of the other's in, as on
 * headphones; the song repeats from its start.
 */
#ifdef SWOS_SDL_BUILD

#include "mod_player.h"
#include "endian_helpers.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern const char *swos_data_path(const char *rel, char *buf, uint32_t buf_sz);

#define MOD_SAMPLES     31
#define MOD_CHANNELS    4
#define MOD_ROWS        64
#define MOD_HEADER      1084            /* titles, sample headers, song, "M.K." */
#define PAULA_CLOCK     3546895u        /* PAL */

typedef struct {
    const int8_t *data;
    uint32_t len, rep, replen;          /* bytes; replen > 2: it loops */
    uint8_t  vol;
} ModSample;

typedef struct {
    const ModSample *s;
    uint32_t pos, frac;                 /* in the sample; frac 16 bits */
    int32_t  playing;
    int32_t  period, target;            /* target: tone portamento (3) */
    int32_t  vol;                       /* 0..64 */
    uint8_t  eff, par, porta, offset;   /* porta: 3's speed, offset: 9's last */
} ModChannel;

static uint8_t    *s_file;
static uint32_t    s_size;
static ModSample   s_smp[MOD_SAMPLES];
static ModChannel  s_ch[MOD_CHANNELS];
static const uint8_t *s_patterns;
static uint8_t     s_songLen, s_order[128];
static int32_t     s_playing;
static int32_t     s_pos, s_row, s_tick, s_speed, s_tempo;
static int32_t     s_jump, s_break;     /* -1: none this row */
static int32_t     s_tickLeft;          /* output frames till the next tick */

void ModPlayer_Stop(void)
{
    s_playing = 0;
    free(s_file);
    s_file = NULL;
}

int32_t ModPlayer_Playing(void)
{
    return s_playing;
}

static uint32_t be16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }

int32_t ModPlayer_Start(const char *rel)
{
    char path[1024];
    FILE *f;
    long size;
    uint32_t i, patterns = 0, at;

    ModPlayer_Stop();
    f = fopen(swos_data_path(rel, path, (uint32_t)sizeof path), "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > MOD_HEADER && size < 4 * 1024 * 1024 && (s_file = (uint8_t *)malloc((size_t)size)) != NULL &&
        fread(s_file, 1, (size_t)size, f) != (size_t)size) {
        free(s_file);
        s_file = NULL;
    }
    fclose(f);
    if (!s_file)
        return 0;
    if (size > 18 && s_file[0] == 'R' && s_file[1] == 'N' && s_file[2] == 'C' &&
        (s_file[3] == 1 || s_file[3] == 2)) {
        /* RNC-packed, as on the demo's disk (OpenSWOS keeps its files as they were): unpacked here,
         * by the game's own unpacker (src/rnc.c) */
        extern void RncDecompressV1(uint8_t *src, uint8_t *dst);
        extern void RncDecompressV2(uint8_t *src, uint8_t *dst);
        const uint32_t unpacked = BE_READ_U32(s_file + 4);
        uint8_t *raw = unpacked > MOD_HEADER && unpacked < 4 * 1024 * 1024 ? (uint8_t *)malloc(unpacked) : NULL;
        if (!raw) {
            fprintf(stderr, "[music] %s: an RNC file this cannot unpack\n", rel);
            ModPlayer_Stop();
            return 0;
        }
        if (s_file[3] == 1)
            RncDecompressV1(s_file, raw);
        else
            RncDecompressV2(s_file, raw);
        free(s_file);
        s_file = raw;
        size = (long)unpacked;
    }
    s_size = (uint32_t)size;
    if (memcmp(s_file + 1080, "M.K.", 4) != 0 || s_file[950] == 0 || s_file[950] > 128) {
        fprintf(stderr, "[music] %s is not a module this can play\n", rel);
        ModPlayer_Stop();
        return 0;
    }
    s_songLen = s_file[950];
    memcpy(s_order, s_file + 952, 128);
    for (i = 0; i < s_songLen; i++)
        if (s_order[i] + 1u > patterns)
            patterns = s_order[i] + 1u;
    s_patterns = s_file + MOD_HEADER;
    at = MOD_HEADER + patterns * MOD_ROWS * MOD_CHANNELS * 4;
    for (i = 0; i < MOD_SAMPLES; i++) {
        const uint8_t *h = s_file + 20 + 30 * i;
        ModSample *s = &s_smp[i];
        s->len = be16(h + 22) * 2;
        s->vol = h[25] > 64 ? 64 : h[25];
        s->rep = be16(h + 26) * 2;
        s->replen = be16(h + 28) * 2;
        if (at > s_size) at = s_size;
        if (s->len > s_size - at)                  /* (a file cut short: what is there) */
            s->len = s_size - at;
        if (s->rep >= s->len) s->replen = 0;
        else if (s->rep + s->replen > s->len) s->replen = s->len - s->rep;
        s->data = (const int8_t *)(s_file + at);
        at += s->len;
    }
    memset(s_ch, 0, sizeof s_ch);
    s_pos = s_row = s_tick = 0;
    s_speed = 6;
    s_tempo = 125;
    s_jump = s_break = -1;
    s_tickLeft = 0;
    s_playing = 1;
    return 1;
}

static void play_row(void)
{
    const uint8_t *r = s_patterns + ((uint32_t)s_order[s_pos] * MOD_ROWS + (uint32_t)s_row) * MOD_CHANNELS * 4;
    for (int32_t c = 0; c < MOD_CHANNELS; c++, r += 4) {
        ModChannel *ch = &s_ch[c];
        const int32_t smp = (r[0] & 0xF0) | r[2] >> 4, period = (r[0] & 0x0F) << 8 | r[1];
        ch->eff = r[2] & 0x0F;
        ch->par = r[3];
        if (smp >= 1 && smp <= MOD_SAMPLES) {
            ch->s = &s_smp[smp - 1];
            ch->vol = ch->s->vol;
        }
        if (period) {
            if (ch->eff == 3) {
                ch->target = period;
            } else {
                ch->period = period;
                ch->pos = ch->frac = 0;
                ch->playing = ch->s != NULL;
                if (ch->eff == 9) {
                    if (ch->par)
                        ch->offset = ch->par;
                    ch->pos = (uint32_t)ch->offset * 256u;
                    if (ch->s && ch->pos >= ch->s->len)
                        ch->playing = 0;
                }
            }
        }
        switch (ch->eff) {
        case 0x3: if (ch->par) ch->porta = ch->par; break;
        case 0xB: s_jump = ch->par < s_songLen ? ch->par : 0; s_break = s_break < 0 ? 0 : s_break; break;
        case 0xC: ch->vol = ch->par > 64 ? 64 : ch->par; break;
        case 0xD: s_break = (ch->par >> 4) * 10 + (ch->par & 15); if (s_break >= MOD_ROWS) s_break = 0; break;
        case 0xE:
            if ((ch->par >> 4) == 0xA) ch->vol = ch->vol + (ch->par & 15) > 64 ? 64 : ch->vol + (ch->par & 15);
            if ((ch->par >> 4) == 0xB) ch->vol = ch->vol < (ch->par & 15) ? 0 : ch->vol - (ch->par & 15);
            if (ch->par == 0xC0) ch->vol = 0;
            break;
        case 0xF:
            if (ch->par && ch->par < 32) s_speed = ch->par;
            else if (ch->par >= 32) s_tempo = ch->par;
            break;
        default: break;
        }
    }
}

static void tick_effects(void)
{
    for (int32_t c = 0; c < MOD_CHANNELS; c++) {
        ModChannel *ch = &s_ch[c];
        switch (ch->eff) {
        case 0x1: ch->period -= ch->par; if (ch->period < 113) ch->period = 113; break;
        case 0x2: ch->period += ch->par; if (ch->period > 856) ch->period = 856; break;
        case 0x3:
            if (ch->target && ch->period < ch->target)
                ch->period = ch->period + ch->porta > ch->target ? ch->target : ch->period + ch->porta;
            else if (ch->target && ch->period > ch->target)
                ch->period = ch->period - ch->porta < ch->target ? ch->target : ch->period - ch->porta;
            break;
        case 0xA:
            if (ch->par >> 4) ch->vol = ch->vol + (ch->par >> 4) > 64 ? 64 : ch->vol + (ch->par >> 4);
            else ch->vol = ch->vol < (ch->par & 15) ? 0 : ch->vol - (ch->par & 15);
            break;
        case 0xE:
            if ((ch->par >> 4) == 0xC && (ch->par & 15) == s_tick) ch->vol = 0;
            break;
        default: break;
        }
    }
}

static void next_tick(void)
{
    if (s_tick == 0)
        play_row();
    else
        tick_effects();
    if (++s_tick < s_speed)
        return;
    s_tick = 0;
    if (s_jump >= 0 || s_break >= 0) {
        s_pos = s_jump >= 0 ? s_jump : s_pos + 1;
        s_row = s_break >= 0 ? s_break : 0;
        s_jump = s_break = -1;
    } else if (++s_row >= MOD_ROWS) {
        s_row = 0;
        s_pos++;
    }
    if (s_pos >= s_songLen)
        s_pos = 0;                      /* the song again, from its start */
}

/* A voice's next output sample, -128..127 times its volume (0..64); 0 once it has ended. */
static int32_t voice(ModChannel *ch, uint32_t step)
{
    const ModSample *s = ch->s;
    int32_t a, b;
    uint32_t next;
    if (!ch->playing || !s || !s->len || ch->period <= 0)
        return 0;
    if (s->replen > 2 && ch->pos >= s->rep + s->replen)
        ch->pos = s->rep + (ch->pos - s->rep) % s->replen;
    if (ch->pos >= s->len) {
        ch->playing = 0;
        return 0;
    }
    next = ch->pos + 1;
    if (s->replen > 2 && next >= s->rep + s->replen)
        next = s->rep;
    a = s->data[ch->pos];
    b = next < s->len ? s->data[next] : a;
    a += (b - a) * (int32_t)ch->frac / 65536;
    ch->frac += step;
    ch->pos += ch->frac >> 16;
    ch->frac &= 0xFFFF;
    return a * ch->vol;
}

void ModPlayer_Render(int16_t *out, int32_t frames, int32_t rate, int32_t gain)
{
    if (!s_playing || rate <= 0)
        return;
    for (int32_t i = 0; i < frames; i++) {
        int32_t v[MOD_CHANNELS], l, r;
        if (s_tickLeft <= 0) {
            next_tick();
            s_tickLeft = rate * 5 / (2 * s_tempo);
        }
        s_tickLeft--;
        for (int32_t c = 0; c < MOD_CHANNELS; c++) {
            ModChannel *ch = &s_ch[c];
            const uint32_t step = ch->period > 0
                ? (uint32_t)(((uint64_t)PAULA_CLOCK << 16) / ((uint64_t)(uint32_t)ch->period * (uint32_t)rate)) : 0;
            v[c] = voice(ch, step);
        }
        l = v[0] + v[3] + (v[1] + v[2]) / 4;
        r = v[1] + v[2] + (v[0] + v[3]) / 4;
        l = out[i * 2] + l * 3 / 2 * gain / 256;   /* (3/2: as loud as the other menu music) */
        r = out[i * 2 + 1] + r * 3 / 2 * gain / 256;
        out[i * 2]     = (int16_t)(l < -32768 ? -32768 : l > 32767 ? 32767 : l);
        out[i * 2 + 1] = (int16_t)(r < -32768 ? -32768 : r > 32767 ? 32767 : r);
    }
}

#endif /* SWOS_SDL_BUILD */
