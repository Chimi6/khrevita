/* Adapted from khdays-port port/sound/channels.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: names renamed; khr_sound_hw_step_channel, _render_channel and _skip_channel added. */
/* The DS's sixteen sound channels, as GBATEK describes them: their registers and what each plays; and the
 * voices the PC's mixer adds past them, channels alike that the DS did not have.
 * Plain C, no operating system and no SDL, so the tests, the offline tools and the sound driver each
 * keep a set of their own. The mixers read the channels' current samples. */
#ifndef KHR_SOUND_CHANNELS_H
#define KHR_SOUND_CHANNELS_H

#include <stdint.h>

/* The sound registers, 0x04000400-0x0400051f, as offsets from 0x04000400:
 * the channels' at 16 each (CNT +0, SAD +4, TMR +8, PNT +0xa, LEN +0xc),
 * SOUNDCNT 0x100, SOUNDBIAS 0x104, the capture registers 0x108-0x11f. */
#define KHR_SOUND_REG_SIZE 0x120u

typedef struct KhrSoundChannel {
    uint32_t sad, pnt, len; /* as they were when the channel started */
    int busy;               /* the status bit */
    int playing;            /* still producing samples (the last one outlives busy) */
    int ended;              /* a one-shot sound that ran to its end (not stopped by the driver) */
    int32_t position;       /* the sample from SAD (ADPCM: the nibble); < 0 while starting */
    uint32_t counter;       /* the timer: a sample each time it passes 0xffff */
    int32_t sample;         /* what the channel outputs, PCM16 */
    int32_t history[3];     /* the samples before it, the last first (khr_sound_hw_smooth_sample) */
    int32_t pcm, index;     /* ADPCM */
    int32_t loop_pcm, loop_index;
    int loop_saved;
    uint32_t noise;
    int source;      /* its samples' source's handle (KhrSoundSource), -1: its data in memory */
    uint64_t played; /* samples taken since it started */
    uint32_t starts; /* how many times it has started */
} KhrSoundChannel;

/* Where a channel's sample data is: the bytes at a DS address, or NULL for
 * an address the channel cannot read (it plays silence). */
typedef const uint8_t *(*KhrSoundMemory)(uint32_t address, int channel);

/* Samples from elsewhere than a channel's data in memory: a music stream the port reads itself
 * (stream_reader.h), a wave a mod replaces (runtime/sound/sound_mods.h). At each start of a PCM or
 * ADPCM channel the source is asked whether that data is its own; if so the channel's samples come
 * from it until it answers 0. */
typedef struct KhrSoundSource {
    void *context;
    int (*bind)(void *context, int channel, uint32_t sad, uint32_t len, int format); /* a handle, or -1 */
    int (*sample)(void *context, int handle, uint64_t index, int32_t *sample);       /* PCM16 */
} KhrSoundSource;

typedef struct KhrSoundHw {
    uint8_t regs[KHR_SOUND_REG_SIZE];
    KhrSoundChannel channels[16];
    /* The voices past the sixteen (khr_sound_hw_add_voice): channel 16 + v, its registers at offset
     * KHR_SOUND_REG_SIZE + 16 v, laid out as a channel's. The driver adds them when `allow_voices` (the
     * PC's output: its mixer plays them, the DS's does not). */
    int voices;
    uint8_t *voice_regs;
    KhrSoundChannel *voice_channels;
    int allow_voices;
    KhrSoundMemory memory;
    const KhrSoundSource *source; /* NULL: every channel reads its memory */
    int trace;                       /* each channel start, on stderr */
    int smooth;                      /* the PC's mixer reads each channel between its samples */
    uint64_t clock;                  /* the cycle the trace prints, kept by the owner */
    uint32_t half;                   /* a cycle left over: the timers count at half the clock */
} KhrSoundHw;

/* The channels: the DS's sixteen, then the voices. */
static inline int khr_sound_hw_count(const KhrSoundHw *hw)
{
    return 16 + hw->voices;
}

static inline KhrSoundChannel *khr_sound_hw_channel(KhrSoundHw *hw, int n)
{
    return n < 16 ? &hw->channels[n] : &hw->voice_channels[n - 16];
}

static inline const KhrSoundChannel *khr_sound_hw_channel_of(const KhrSoundHw *hw, int n)
{
    return n < 16 ? &hw->channels[n] : &hw->voice_channels[n - 16];
}

/* Channel n's registers' offset (its CNT). */
static inline uint32_t khr_sound_hw_base(int n)
{
    return n < 16 ? (uint32_t)n * 16u : KHR_SOUND_REG_SIZE + (uint32_t)(n - 16) * 16u;
}

/* The register byte at `offset` (a voice's past KHR_SOUND_REG_SIZE). */
static inline const uint8_t *khr_sound_hw_reg(const KhrSoundHw *hw, uint32_t offset)
{
    return offset < KHR_SOUND_REG_SIZE ? hw->regs + offset : hw->voice_regs + (offset - KHR_SOUND_REG_SIZE);
}

/* Adds a voice, stopped: its channel number, or -1 without the memory. */
int khr_sound_hw_add_voice(KhrSoundHw *hw);

/* Power on: every register 0 and every channel stopped, no voices. The owner sets the
 * bias where the SoundBias BIOS call leaves it. */
void khr_sound_hw_reset(KhrSoundHw *hw, KhrSoundMemory memory);

/* The registers, by offset; a write that sets a channel's start bit starts
 * it, one that clears it stops it. */
uint32_t khr_sound_hw_read(const KhrSoundHw *hw, uint32_t offset, int size);
void khr_sound_hw_write(KhrSoundHw *hw, uint32_t offset, int size, uint32_t value);

/* `cycles` of the DS clock pass: each playing channel's timer counts half
 * as many, and takes its next sample each time it overflows. */
void khr_sound_hw_step(KhrSoundHw *hw, uint32_t cycles);

/* One channel through a block of output samples: before sample k its timer counts counts[k] (as
 * khr_sound_hw_step_channel); out[k] (NULL: none) is then its output, read between its samples (`smooth` 1: the cubic
 * of khr_sound_hw_smooth_sample; 2: linear between the same two samples) or held (0). The mixer's hot path: the setup once a block, the common samples inline. */
void khr_sound_hw_render_channel(KhrSoundHw *hw, int n, const uint32_t *counts, int samples, int smooth, float *out);
#if defined(__ARM_NEON)
/* The same for a PCM or ADPCM channel read linearly, in 16-bit integers. */
void khr_sound_hw_render_linear(KhrSoundHw *hw, int n, const uint32_t *counts, int samples, int16_t *out);
#endif

/* As khr_sound_hw_step_channel for the position, busy bit, end and loops, without decoding (nothing heard). */
void khr_sound_hw_skip_channel(KhrSoundHw *hw, int n, uint32_t counts);

/* One channel's timer counts `counts` (half-clock counts, as khr_sound_hw_step works them out): the
 * same as that channel's part of a step (the channels do not depend on each other). */
void khr_sound_hw_step_channel(KhrSoundHw *hw, int n, uint32_t counts);

/* The samples a channel plays from `words` words of data in memory the
 * first time through, as PCM16, into `out`: PCM8 (format 0) times 256,
 * PCM16 (1), or IMA-ADPCM (2) after its header word, decoded as the
 * channel decodes it. Returns how many (4, 2 or 8 a word; ADPCM's header
 * word gives none). */
uint32_t khr_sound_decode(const uint8_t *data, uint32_t words, int format, int16_t *out);

/* A channel's current output, PCM16, and its CNT register. */
static inline int32_t khr_sound_hw_sample(const KhrSoundHw *hw, int n)
{
    return khr_sound_hw_channel_of(hw, n)->sample;
}

/* How far channel `n`'s timer is towards its next sample, 0 to 1. */
float khr_sound_hw_between(const KhrSoundHw *hw, int n);

/* A channel's output now read between its samples, as a PC plays sound rather than holding each sample
 * as the DS does: cubic (Catmull-Rom) from its last four, so two of its samples late; a square wave or
 * noise as it is. */
float khr_sound_hw_smooth_sample(const KhrSoundHw *hw, int n);

static inline uint32_t khr_sound_hw_control(const KhrSoundHw *hw, int n)
{
    const uint8_t *r = khr_sound_hw_reg(hw, khr_sound_hw_base(n));
    return (uint32_t)r[0] | (uint32_t)r[1] << 8 | (uint32_t)r[2] << 16 | (uint32_t)r[3] << 24;
}

#endif
