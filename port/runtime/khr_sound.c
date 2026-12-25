/* The ARM7's sound, played (docs/port/sound.md): the bridge between the game's PXI sound tag and the
 * native ARM7 sound driver (port/sound/snd7_*.c, from khdays-port), the DS's sixteen channels it drives
 * (port/sound/channels.c) and the host's output.
 *
 * Time is the DS bus clock (khr_bus_cycles, 33.513982 MHz): the driver's alarms, its 5.21 ms sequencer
 * step and the channels' timers all run on it, so what the game reads back (the shared work: the finished
 * command tag, the players playing, the sequences' variables) depends only on that clock.
 *
 * - A command list the game sends (khr_pxi.c) is taken at once: the driver is brought up to now, the list
 *   is queued and the driver's thread woken, as SND_FlushCommand with SND_COMMAND_IMMEDIATE has it run
 *   (the finished tag moves at once, as it did with the stub before).
 * - The ARM9's sound alarms (the streams' and the movies' refills) stay in khr_pxi.c, timed in bus
 *   cycles as before; before one is delivered the channels are brought up to now, so a ring's quarter is
 *   played before the game refills it.
 * - Fast clock (headless, scripted runs): everything runs on the game's thread at those points and at
 *   delivery points (every 1/1000 s of bus time at most), so runs are deterministic. Nothing is heard;
 *   KHR_SOUND_WAV=<file> writes what would be (48 kHz stereo 16-bit).
 * - Host clock with an output (SDL2 audio, the Vita's sceAudioOut): the host's audio thread brings the
 *   driver up to now before each buffer it hands the device (khr_sound_fill), and mixes; the game's
 *   thread only takes its lists and the alarm points. One lock (a spin lock) guards the driver.
 *
 * KHR_SOUND=0 turns the driver off (the stub's answers, as before: lists marked finished, no sound). */
#include "khr_runtime.h"
#include "../mods/khr_mods.h"
#include "khr_prof.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#include "../sound/channels.h"
#include "../sound/snd7_native.h"
#include "../sound/snd7_os.h"

#define BUS_HZ 33513982ull
#define RING 8192u /* output frames buffered (a power of two) */
#define POLL_CYCLES (BUS_HZ / 1000u)

static int state; /* 0 not started, 1 running, -1 off */
static KhrSoundHw hw;
static uint8_t segment[KHR_SND7_SEGMENT_SIZE];
static uint64_t hw_cycle;    /* the channels have run to here */
static uint64_t last_bus;    /* the bus clock last seen (it goes back after a hold: kept monotonic) */
static uint64_t bus_offset;  /* added to the bus clock: what holds took back */
static uint64_t last_poll;   /* the game thread's last advance at a delivery point */

/* output */
static unsigned int rate = 48000;
static int mixing;           /* samples are made (an output or a WAV file wants them) */
static uint64_t out_next;    /* the next output sample's cycle: BUS_HZ / rate apart, the remainder kept */
static uint32_t out_step, out_step_frac, out_frac;
static int16_t ring[RING][2];
static volatile unsigned int ring_write, ring_read;
static volatile int output_on; /* the host's audio thread pulls (khr_sound_fill) */
static volatile int held;      /* the game is held (the settings menu): nothing advances */
static float limiter_gain = 1.0f, limiter_release;
static float gain_master = 1.0f, gain_music = 1.0f, gain_sfx = 1.0f;
static FILE *wav;
static unsigned long wav_frames;
static unsigned long wav_from, wav_to = ~0ul; /* KHR_SOUND_WAV_FRAMES=a-b: only while frames a to b show */
static unsigned long stat_underruns, stat_skipped, stat_fills, stat_dropped;
static unsigned long long stat_mix_us, stat_game_us, stat_window_start;
static unsigned long stat_underruns_total;

static unsigned long long stat_lock_ticks, stat_run_ticks, stat_prep_ticks, stat_block_ticks;
static unsigned long stat_runs, stat_mixed;
extern unsigned long khr_sound_hw_advances;

/* The driver's lock: a spin lock (a host semaphore costs a system call, ~7 us on the Vita, at each of the
 * audio thread's ~400 runs a second); its holders keep it for at most one step's mixing, and a waiter gives
 * its core away (a sleep of 0) after the first spins. */
static volatile int lock_word;

static void lock_driver(void)
{
    if (__sync_lock_test_and_set(&lock_word, 1)) {
        const unsigned long long t = khr_host_counter();
        int spins = 0;
        while (__sync_lock_test_and_set(&lock_word, 1))
            if (++spins > 200)
                khr_host_sleep_ms(0);
        stat_lock_ticks += khr_host_counter() - t;
    }
}

static void unlock_driver(void)
{
    __sync_lock_release(&lock_word);
}

void khr_sound_lock(void)
{
    lock_driver();
}

void khr_sound_unlock(void)
{
    unlock_driver();
}

/* the bus clock, never going back (khr_clock_hold takes the held time back on the host clock) */
static uint64_t now(void)
{
    unsigned long long bus;
    if (!khr_bus_cycles_sound(&bus)) /* the console slept: no time has passed */
        return last_bus;
    if (bus + bus_offset < last_bus)
        bus_offset = last_bus - bus;
    last_bus = bus + bus_offset;
    return last_bus;
}

static const uint8_t *memory(uint32_t address, int channel)
{
    (void)channel;
    return address < 0x10000u ? NULL : (const uint8_t *)(uintptr_t)address;
}

/* the channels run to `cycle` with nothing heard (counted, not decoded: khr_sound_hw_skip_channel) */
static void step_to(uint64_t cycle)
{
    while (cycle > hw_cycle) {
        uint64_t d = cycle - hw_cycle;
        uint32_t counts;
        if (d > 0x40000000u)
            d = 0x40000000u;
        counts = ((uint32_t)d + hw.half) / 2; /* the timers count at half the clock (khr_sound_hw_step) */
        hw.half = ((uint32_t)d + hw.half) & 1;
        for (int n = 0; n < 16; ++n)
            khr_sound_hw_skip_channel(&hw, n, counts);
        hw_cycle += d;
    }
}

static void wav_header(void)
{
    uint8_t h[44];
    uint32_t bytes = (uint32_t)(wav_frames * 4u);
    memcpy(h, "RIFF", 4);
    h[4] = (uint8_t)(bytes + 36), h[5] = (uint8_t)((bytes + 36) >> 8), h[6] = (uint8_t)((bytes + 36) >> 16),
    h[7] = (uint8_t)((bytes + 36) >> 24);
    memcpy(h + 8, "WAVEfmt ", 8);
    h[16] = 16, h[17] = h[18] = h[19] = 0;
    h[20] = 1, h[21] = 0, h[22] = 2, h[23] = 0;
    h[24] = (uint8_t)rate, h[25] = (uint8_t)(rate >> 8), h[26] = (uint8_t)(rate >> 16), h[27] = (uint8_t)(rate >> 24);
    h[28] = (uint8_t)(rate * 4), h[29] = (uint8_t)((rate * 4) >> 8), h[30] = (uint8_t)((rate * 4) >> 16),
    h[31] = (uint8_t)((rate * 4) >> 24);
    h[32] = 4, h[33] = 0, h[34] = 16, h[35] = 0;
    memcpy(h + 36, "data", 4);
    h[40] = (uint8_t)bytes, h[41] = (uint8_t)(bytes >> 8), h[42] = (uint8_t)(bytes >> 16), h[43] = (uint8_t)(bytes >> 24);
    fseek(wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof h, wav);
    fseek(wav, 0, SEEK_END);
}

static void wav_close(void)
{
    if (!wav)
        return;
    wav_header();
    fclose(wav);
    wav = NULL;
}

/* Music or effects: what a channel plays, for the volumes (docs/port/sound.md "Volumes"). The sound
 * archive's players (SDAT INFO; this ROM's names) are 0 PLAYER_BGM, 1 PLAYER_BGM_EVENT (music), 2-6 the
 * effects' (PLAYER_SE, _SE_AW, _WEAPON, _GIMMICK, _SE_EVENT), 7-10 PLAYER_VO1-4 (voices, with the effects).
 * A note's ARM7 sequence player is NitroSystem's sequence player of that number (data_0205d8b8, 16 of
 * 0x44 bytes: its archive player at +4, a pointer into data_0205dcf8's 32 of 0x24, its ARM7 player at
 * +0x3c). Channels the game sets up itself: the stream players' (archive: 6-7 PLAYER_STRM_BGM and 13-14
 * PLAYER_STRM, music; 11-12 PLAYER_STRM_V01, the voice lines) and the movies' (0-1, music). */
extern uint8_t data_0205d8b8[];
extern uint8_t data_0205dcf8[];
static float channel_gain[16];
static int8_t channel_music[16] = {-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1};
/* -1: the game set the channel up (SND_SetupChannelPcm), else the last note's: 1 music, 0 effects */

/* the sound archive's player NitroSystem put each ARM7 sequence player on, -1 none */
static void archive_players(int out[16])
{
    const uintptr_t base = (uintptr_t)data_0205dcf8;
    for (int n = 0; n < 16; ++n)
        out[n] = -1;
    for (int i = 0; i < 16; ++i) {
        const uint8_t *sp = data_0205d8b8 + 0x44 * i;
        const uintptr_t player = *(const uintptr_t *)(sp + 4);
        if (sp[0x3c] < 16 && out[sp[0x3c]] < 0 && player >= base && player < base + 32 * 0x24)
            out[sp[0x3c]] = (int)((player - base) / 0x24);
    }
}

static int archive_player(int arm7_player)
{
    int a[16];
    archive_players(a);
    return arm7_player >= 0 && arm7_player < 16 ? a[arm7_player] : -1;
}

/* The mods' sounds (port/mods/khr_mods_sound.c): the originals they replace are made as ever but not heard. */
extern uint8_t data_0205e6e0[]; /* NitroSystem's 4 stream players, 0x17c bytes each */
static unsigned int seq_starts[16];     /* the starts each ARM7 player was given, */
static unsigned char seq_stopped[16];   /* and whether the last was stopped */
static unsigned char channel_quiet[16]; /* a replaced sound's note, also after its track let it go */
static int seq_player_of[16];           /* the NitroSystem player on each ARM7 player */

static float player_gain(const uint8_t *record) /* its volume (squared, as the driver's table) and its offset in 0.1 dB */
{
    const float v = (float)record[5] / 127.0f;
    const int offset = (int16_t)(record[6] | record[7] << 8);
    return v * v * (offset ? powf(10.0f, (float)offset / 200.0f) : 1.0f);
}

static void mods_gains(const int player[16], const int archive[16])
{
    int quiet[16], n;
    for (n = 0; n < 16; ++n)
        seq_player_of[n] = -1;
    for (n = 0; n < 16; ++n) {
        const uint8_t *sp = data_0205d8b8 + 0x44 * n;
        if (*(const uint32_t *)(sp + 4) && sp[0x3c] < 16)
            seq_player_of[sp[0x3c]] = n;
    }
    for (n = 0; n < 16; ++n) {
        const uint8_t *record = khr_snd7_native.player_record(n);
        const int started = (record[0] & 3) == 3, music = archive[n] == 0 || archive[n] == 1;
        int sound = -1;
        if (started && seq_player_of[n] >= 0) {
            const uint16_t *id = (const uint16_t *)(data_0205d8b8 + 0x44 * seq_player_of[n] + 0x34);
            sound = khr_mods_sound_find(id[0], id[2], id[0] == KHR_MODS_SEQARC ? id[3] : 0);
        }
        quiet[n] = khr_mods_sound_drive(n, sound, seq_starts[n], started, seq_stopped[n], (record[0] & 4) != 0,
                                        player_gain(record) * (music ? gain_music : gain_sfx) * gain_master);
    }
    for (n = 0; n < 16; ++n)
        if (player[n] >= 0)
            channel_quiet[n] = (unsigned char)quiet[player[n]];
    for (n = 0; n < 4; ++n) {
        const uint8_t *sp = data_0205e6e0 + 0x17c * n;
        const int on = (sp[280] & 3) == 3, count = sp[280] & 0x40 ? 1 : 2; /* taken and playing; one channel */
        static unsigned int serial[4];
        static unsigned char was[4];
        const int first = sp[302] < 16 ? sp[302] : 0;
        const uint32_t cnt = khr_sound_hw_control(&hw, first);
        const int playing = on && hw.channels[first].playing;
        static const float divider[4] = {1.0f, 0.5f, 0.25f, 1.0f / 16.0f};
        const int voice = first == 11 || first == 12; /* PLAYER_STRM_V01 */
        const float volume = (float)(cnt & 0x7f) / 127.0f * divider[(cnt >> 8) & 3];
        int k;
        if (playing && !was[n])
            serial[n]++;
        was[n] = (unsigned char)playing;
        k = khr_mods_sound_drive(16 + n, playing ? khr_mods_sound_find(KHR_MODS_STRM, *(const int32_t *)(sp + 332), 0) : -1,
                                 serial[n], playing, !on, 0, volume * (voice ? gain_sfx : gain_music) * gain_master);
        if (on)
            for (int c = 0; c < count; ++c)
                if (sp[302 + c] < 16)
                    channel_quiet[sp[302 + c]] = (unsigned char)k;
    }
    for (n = 0; n < 16; ++n)
        if (channel_quiet[n])
            channel_gain[n] = 0.0f;
}

static void update_gains(void)
{
    int player[16], archive[16];
    khr_snd7_channel_players(player);
    archive_players(archive);
    for (int n = 0; n < 16; ++n) {
        const int p = player[n];
        int music;
        if (p >= 0)
            channel_music[n] = (int8_t)(archive[p] == 0 || archive[p] == 1);
        music = channel_music[n] < 0 ? n != 11 && n != 12 : channel_music[n];
        channel_gain[n] = music ? gain_music : gain_sfx;
    }
    if (KHR_MODS_SOUND())
        mods_gains(player, archive);
}

/* The mixer (the PC's way, as khdays-port's mix_pc.c: each channel read at the instant of each output
 * sample, between its samples by a Catmull-Rom cubic over its last four, its volume, divider and pan at full
 * precision, summed in floats; then a limiter instead of a clip), made cheap for the Vita: what a channel's
 * registers give (its gains, its timer's reciprocal) is worked out once per run of the channels (the driver
 * changes registers only between runs), and only channels that sound are visited. SOUNDCNT's output
 * selectors (channels 1 and 3 routed apart) are not modelled: the game leaves them 0. */
typedef struct {
    KhrSoundChannel *c;
    float gl, gr;  /* volume x divider x pan x category x master, each side */
    float inv;     /* 1 / (0x10000 - the timer's reload): how far between two samples */
    uint32_t reload;
    int cubic;     /* how PCM or ADPCM is read between its samples (hw.smooth; PSG and noise as they are) */
} MixChannel;
static MixChannel mixch[16];
static int mix_count;

static float factor(uint32_t value) /* 7-bit volume and pan: 0..126 are N/128, 127 is 128/128 */
{
    return (value == 127 ? 128.0f : (float)value) / 128.0f;
}

static void mix_prepare(void)
{
    static const float divider[4] = {1.0f, 0.5f, 0.25f, 1.0f / 16.0f};
    const uint32_t soundcnt = khr_sound_hw_read(&hw, 0x100, 2);
    const float master = (soundcnt & 0x8000) ? factor(soundcnt & 0x7f) * gain_master / 32768.0f : 0.0f;
    mix_count = 0;
    update_gains();
    for (int n = 0; n < 16; ++n) {
        KhrSoundChannel *c = &hw.channels[n];
        const uint32_t cnt = khr_sound_hw_control(&hw, n);
        float v, pan;
        MixChannel *m;
        if (!c->playing && c->sample == 0)
            continue;
        v = divider[(cnt >> 8) & 3] * factor(cnt & 0x7f) * channel_gain[n] * master;
        if (v == 0.0f)
            continue;
        pan = factor((cnt >> 16) & 0x7f);
        m = &mixch[mix_count++];
        m->c = c;
        m->gl = v * (1.0f - pan);
        m->gr = v * pan;
        m->reload = khr_sound_hw_read(&hw, (uint32_t)n * 16 + 8, 2);
        m->inv = 1.0f / (float)(0x10000u - m->reload);
        m->cubic = ((cnt >> 29) & 3) != 3 ? hw.smooth : 0;
    }
}

/* One run of the channels with mixing, channel by channel (each channel's state stays in registers through
 * a block of output samples; the channels are independent, so this is the same, sample for sample, as
 * stepping them all to each output sample in turn): the cycles to each output sample in a block become the
 * timers' counts (the timers count at half the clock: khr_sound_hw_step's halving, its odd cycle kept), each
 * channel steps through them adding its share to the block's sums, then the block goes through the limiter. */
#define BLOCK 512
static uint32_t block_counts[BLOCK + 1];
static float block_l[BLOCK], block_r[BLOCK];

static float block_x[BLOCK];
#if defined(__ARM_NEON)
static int16_t block_s[BLOCK];
#endif

static void mix_block(int samples, uint32_t tail_counts)
{
    int m = 0;
    memset(block_l, 0, sizeof(float) * (size_t)samples);
    memset(block_r, 0, sizeof(float) * (size_t)samples);
    for (int n = 0; n < 16; ++n) {
        KhrSoundChannel *c = &hw.channels[n];
        const MixChannel *mc = m < mix_count && mixch[m].c == c ? &mixch[m++] : NULL;
        if (!c->playing && !(mc && c->sample))
            continue;
#if defined(__ARM_NEON)
        if (mc && mc->cubic == 2) {
            /* four samples at a time: to float, times the two gains, onto the sums */
            const float gl = mc->gl, gr = mc->gr;
            int k;
            khr_sound_hw_render_linear(&hw, n, block_counts, samples, block_s);
            for (k = samples; k & 7; ++k)
                block_s[k] = 0;
            for (k = 0; k < samples; k += 8) {
                const int16x8_t x = vld1q_s16(block_s + k);
                const float32x4_t a = vcvtq_f32_s32(vmovl_s16(vget_low_s16(x)));
                const float32x4_t b = vcvtq_f32_s32(vmovl_s16(vget_high_s16(x)));
                vst1q_f32(block_l + k, vmlaq_n_f32(vld1q_f32(block_l + k), a, gl));
                vst1q_f32(block_l + k + 4, vmlaq_n_f32(vld1q_f32(block_l + k + 4), b, gl));
                vst1q_f32(block_r + k, vmlaq_n_f32(vld1q_f32(block_r + k), a, gr));
                vst1q_f32(block_r + k + 4, vmlaq_n_f32(vld1q_f32(block_r + k + 4), b, gr));
            }
            if (tail_counts)
                khr_sound_hw_step_channel(&hw, n, tail_counts);
            continue;
        }
#endif
        khr_sound_hw_render_channel(&hw, n, block_counts, samples, mc ? mc->cubic : 0, mc ? block_x : NULL);
        if (mc) {
            const float gl = mc->gl, gr = mc->gr;
            for (int k = 0; k < samples; ++k) {
                block_l[k] += block_x[k] * gl;
                block_r[k] += block_x[k] * gr;
            }
        }
        if (tail_counts)
            khr_sound_hw_step_channel(&hw, n, tail_counts);
    }
    if (KHR_MODS_SOUND() && samples)
        khr_mods_sound_mix(block_l, block_r, samples, rate);
}

static void emit_block(int samples)
{
    unsigned int w = ring_write, written = 0;
    const int to_wav = wav && khr_frame_number() >= wav_from && khr_frame_number() <= wav_to;
#if defined(__ARM_NEON)
    /* nothing for the limiter to do (as a rule): the samples straight to the ring, as the loop below makes them */
    if (!to_wav && limiter_gain == 1.0f && output_on &&
        w + (unsigned int)samples - ring_read < RING) {
        float32x4_t top = vdupq_n_f32(0);
        float32x2_t top2;
        for (int k = samples; k & 3; ++k)
            block_l[k] = block_r[k] = 0;
        for (int k = 0; k < samples; k += 4)
            top = vmaxq_f32(top, vmaxq_f32(vabsq_f32(vld1q_f32(block_l + k)), vabsq_f32(vld1q_f32(block_r + k))));
        top2 = vpmax_f32(vget_low_f32(top), vget_high_f32(top));
        if (vget_lane_f32(vpmax_f32(top2, top2), 0) <= 0.98f) {
            int k = 0;
            while (k < samples) {
                const unsigned int at = (w + (unsigned int)k) & (RING - 1);
                if (samples - k >= 4 && at + 4 <= RING) {
                    int16x4x2_t s;
                    s.val[0] = vmovn_s32(vcvtq_s32_f32(vmulq_n_f32(vld1q_f32(block_l + k), 32767.0f)));
                    s.val[1] = vmovn_s32(vcvtq_s32_f32(vmulq_n_f32(vld1q_f32(block_r + k), 32767.0f)));
                    vst2_s16(&ring[at][0], s);
                    k += 4;
                } else {
                    ring[at][0] = (int16_t)(int)(block_l[k] * 32767.0f);
                    ring[at][1] = (int16_t)(int)(block_r[k] * 32767.0f);
                    k++;
                }
            }
            __sync_synchronize();
            ring_write = w + (unsigned int)samples;
            return;
        }
    }
#endif
    for (int k = 0; k < samples; ++k) {
        float l = block_l[k], r = block_r[k], peak, needed;
        int16_t s[2];
        /* the limiter: louder than 0.98 of full scale is turned down at once, both sides alike, and back up
         * over a tenth of a second */
        peak = fabsf(l) > fabsf(r) ? fabsf(l) : fabsf(r);
        needed = peak > 0.98f ? 0.98f / peak : 1.0f;
        if (needed < limiter_gain)
            limiter_gain = needed;
        else
            limiter_gain += (needed - limiter_gain) * limiter_release;
        l *= limiter_gain;
        r *= limiter_gain;
        s[0] = (int16_t)(l < -1.0f ? -32767 : l > 1.0f ? 32767 : (int)(l * 32767.0f));
        s[1] = (int16_t)(r < -1.0f ? -32767 : r > 1.0f ? 32767 : (int)(r * 32767.0f));
        if (to_wav) {
            fwrite(s, sizeof s, 1, wav);
            wav_frames++;
        }
        if (output_on) {
            if (w + written - ring_read < RING) {
                ring[(w + written) & (RING - 1)][0] = s[0];
                ring[(w + written) & (RING - 1)][1] = s[1];
                written++;
            } else {
                stat_dropped++;
            }
        }
    }
    if (written) {
        __sync_synchronize();
        ring_write = w + written;
    }
}

/* the driver's host: the channels run to `cycle`, making the output samples due by then */
static void run(void *context, uint64_t cycle)
{
    (void)context;
    hw.clock = khr_frame_number(); /* what the channel trace prints */
    if (!mixing) {
        step_to(cycle);
        return;
    }
    const unsigned long long tm = khr_host_counter();
    mix_prepare();
    stat_prep_ticks += khr_host_counter() - tm;
    stat_runs++;
    stat_mixed += (unsigned long)mix_count;
    while (hw_cycle < cycle) {
        int samples = 0;
        uint64_t at = hw_cycle;
        uint32_t half = hw.half, tail = 0;
        while (samples < BLOCK && out_next <= cycle) {
            const uint32_t d = (uint32_t)(out_next - at) + half;
            block_counts[samples++] = d / 2;
            half = d & 1;
            at = out_next;
            out_next += out_step;
            out_frac += out_step_frac;
            if (out_frac >= rate) {
                out_frac -= rate;
                out_next++;
            }
        }
        if (samples < BLOCK) { /* the rest of the run after the block's last sample */
            const uint32_t d = (uint32_t)(cycle - at) + half;
            tail = d / 2;
            half = d & 1;
            at = cycle;
        }
        const unsigned long long tb = khr_host_counter();
        mix_block(samples, tail);
        stat_block_ticks += khr_host_counter() - tb;
        hw.half = half;
        hw_cycle = at;
        emit_block(samples);
    }
    stat_run_ticks += khr_host_counter() - tm;
}

/* The ARM9 alarms' replies are khr_pxi.c's (timed as before); the driver's own go nowhere. */
static void reply(void *context, uint32_t tag, uint32_t data, uint32_t err)
{
    (void)context;
    (void)tag;
    (void)data;
    (void)err;
}

static const KhrSnd7Host host = {NULL, run, reply};

static int step_speed = 1; /* the speed the steps between samples are for */
static void set_mixing(void)
{
    const int want = wav != NULL || (output_on && !khr_fast_clock());
    if (want && !mixing) { /* the first sample at the channels' time */
        out_next = hw_cycle;
        step_speed = 1;
        out_step = (uint32_t)(BUS_HZ / rate);
        out_step_frac = (uint32_t)(BUS_HZ % rate);
        out_frac = 0;
    }
    if (want && step_speed != khr_speed()) { /* the game sped up: as many samples a second of the host's, further apart in the game's */
        step_speed = khr_speed();
        out_step = (uint32_t)(BUS_HZ * (uint64_t)step_speed / rate);
        out_step_frac = (uint32_t)(BUS_HZ * (uint64_t)step_speed % rate);
    }
    mixing = want;
}

static uint32_t fnv1a(const uint8_t *p, size_t n)
{
    uint32_t h = 0x811c9dc5u;
    while (n--)
        h = (h ^ *p++) * 0x01000193u;
    return h;
}

static void stats_at_exit(void);

static int start(void)
{
    const char *env = getenv("KHR_SOUND");
    uint32_t arm7_offset = 0;
    if (env && *env && atoi(env) == 0) {
        fprintf(stderr, "khrevita: sound off (KHR_SOUND=0)\n");
        return -1;
    }
    /* the ARM7 binary's driver segment, for its tables (snd7_native.h) */
    khr_card_read(&arm7_offset, 0x30, 4);
    khr_card_read(segment, arm7_offset + KHR_SND7_SEGMENT_OFFSET, KHR_SND7_SEGMENT_SIZE);
    if (fnv1a(segment, sizeof segment) != KHR_SND7_SEGMENT_FNV1A) {
        fprintf(stderr, "khrevita: sound off: the ROM's ARM7 sound driver is not the one the port knows "
                        "(FNV-1a 0x%08x)\n", fnv1a(segment, sizeof segment));
        return -1;
    }
    env = getenv("KHR_SOUND_RATE");
    if (env && atoi(env) >= 8000 && atoi(env) <= 96000)
        rate = (unsigned int)atoi(env);
    khr_snd7_native_set_ds_base(0);
    khr_snd7_native_set_segment(segment);
    khr_sound_hw_reset(&hw, memory);
    /* KHR_SOUND_SMOOTH: 0 each channel's sample held (the DS's way), 1 the cubic, 2 linear (the Vita's
     * default: about a third of the mixer's cost less) */
#if defined(__vita__)
    hw.smooth = 2;
#else
    hw.smooth = 1;
#endif
    if (getenv("KHR_SOUND_SMOOTH"))
        hw.smooth = atoi(getenv("KHR_SOUND_SMOOTH"));
    hw.trace = getenv("KHR_TRACE_SOUND") != NULL;
    limiter_release = 1.0f - expf(-1.0f / (0.1f * (float)rate));
    hw_cycle = now();
    if (!khr_snd7_native.start(&hw, &host, hw_cycle))
        return -1;
    khr_sound_volumes();
    env = getenv("KHR_SOUND_WAV");
    if (env && *env) {
        wav = fopen(env, "wb");
        const char *range = getenv("KHR_SOUND_WAV_FRAMES");
        if (range && *range) {
            wav_from = strtoul(range, NULL, 10);
            if (strchr(range, '-'))
                wav_to = strtoul(strchr(range, '-') + 1, NULL, 10);
        }
        if (wav) {
            wav_header();
            atexit(wav_close);
            fprintf(stderr, "khrevita: sound written to %s (%u Hz)\n", env, rate);
        }
    }
    env = getenv("KHR_SOUND_OUT"); /* headless runs open no output unless asked (1: SDL's disk driver, tests) */
    if ((!khr_headless() || (env && atoi(env) == 1)) && khr_host_audio_open(rate)) {
        fprintf(stderr, "khrevita: sound output at %u Hz\n", rate);
        khr_sound_stats(NULL, 0);
        atexit(stats_at_exit);
        khr_prof_sound_line(khr_sound_stats);
    }
    set_mixing();
    return 1;
}

/* brings the driver (its alarms, sequencer and channels) up to now; with the lock held */
static void advance(void)
{
    set_mixing();
    khr_snd7_native.advance(now());
}

#define CATCH_UP_CYCLES (BUS_HZ / 400u) /* 2.5 ms */

/* The audio thread's catch-up: in steps of at most 2.5 ms of sound, the lock let go between them, so that the
 * game's thread (a list, an alarm) never waits for more than one step's mixing. */
static void catch_up(void)
{
    uint64_t target = 0;
    for (;;) {
        uint64_t at;
        lock_driver();
        if (held) { /* the menu opened meanwhile: the clock is about to be held where it is */
            unlock_driver();
            break;
        }
        if (!target)
            target = now();
        set_mixing();
        at = hw_cycle + CATCH_UP_CYCLES < target ? hw_cycle + CATCH_UP_CYCLES : target;
        khr_snd7_native.advance(at);
        unlock_driver();
        if (at >= target)
            break;
    }
}

/* KHR_TRACE_SOUND: the sequences the lists prepare and stop, and each player's tempo when it changes
 * (beside the channel starts) */
static void trace_list(uint32_t data)
{
    const uint32_t *c;
    for (c = (const uint32_t *)(uintptr_t)data; c; c = (const uint32_t *)(uintptr_t)c[0])
        if (c[1] == 2 || c[1] == 1)
            fprintf(stderr, "sound: %lu %s player %u (archive player %d) seq %08x+%x bank %08x\n",
                    khr_frame_number(), c[1] == 2 ? "prepare" : "stop", c[2], archive_player((int)c[2]), c[3],
                    c[4], c[5]);
}

static void trace_players(void)
{
    static uint16_t tempo[16];
    for (int n = 0; n < 16; ++n) {
        const uint8_t *p = khr_snd7_native.player_record(n);
        const uint16_t t = (uint16_t)(p[0x18] | p[0x19] << 8);
        if ((p[0] & 2) && t != tempo[n]) {
            int k;
            fprintf(stderr, "sound: %lu player %d tempo %u", khr_frame_number(), n, t);
            for (k = 0; k < 16; ++k) { /* which sequence: its kind (1 seq, 2 seqarc), number, entry (khr_mods_sound_find) */
                const uint8_t *sp = data_0205d8b8 + 0x44 * k;
                if (*(const uint32_t *)(sp + 4) && sp[0x3c] == n)
                    fprintf(stderr, ", kind %u number %u entry %u", sp[0x34], sp[0x38] | sp[0x39] << 8, sp[0x3a] | sp[0x3b] << 8);
            }
            fputc('\n', stderr);
        }
        tempo[n] = t;
    }
}

int khr_sound_word(uint32_t data)
{
    if (state == 0) {
        const int started = start();
        __sync_synchronize(); /* the audio thread goes by it */
        state = started;
    }
    if (state < 0)
        return 0;
    const unsigned long long t0 = khr_host_counter();
    if (data >= 0x10000u) {
        const uint32_t *c;
        for (c = (const uint32_t *)(uintptr_t)data; c; c = (const uint32_t *)(uintptr_t)c[0])
            if (c[1] == 14 && (c[2] & 0xffff) < 16) /* SETUP_CHANNEL_PCM: the game's own channel */
                channel_music[c[2] & 0xffff] = -1;
        for (c = (const uint32_t *)(uintptr_t)data; c && KHR_MODS_SOUND(); c = (const uint32_t *)(uintptr_t)c[0])
            if (c[1] <= 3 && c[2] < 16) { /* START_SEQ, STOP_SEQ, PREPARE_SEQ, START_PREPARED_SEQ */
                seq_starts[c[2]] += c[1] == 0 || c[1] == 2;
                seq_stopped[c[2]] = c[1] == 1;
            }
        if (hw.trace)
            trace_list(data);
    }
    lock_driver();
    /* with the audio thread making the samples, the list is taken where the driver's time is (at most one
     * output buffer, 5-11 ms, before now): the game's thread mixes nothing for it */
    if (!output_on || khr_fast_clock())
        advance();
    khr_snd7_native.word(data, 0);
    if (data != 0) { /* the list runs at once (the driver thread woken, message 2) */
        snd7_os_send_message(2);
        snd7_os_after_interrupt();
    }
    if (hw.trace)
        trace_players();
    unlock_driver();
    stat_game_us += (khr_host_counter() - t0) * 1000000ull / khr_host_counter_hz();
    return 1;
}

void khr_sound_sync(void)
{
    unsigned long long t0;
    if (state <= 0)
        return;
    t0 = khr_host_counter();
    lock_driver();
    advance();
    unlock_driver();
    stat_game_us += (khr_host_counter() - t0) * 1000000ull / khr_host_counter_hz();
}

void khr_sound_poll(void)
{
    uint64_t t;
    if (state <= 0 || (output_on && !khr_fast_clock()))
        return; /* the audio thread keeps it up */
    t = khr_bus_cycles();
    if (t - last_poll < POLL_CYCLES)
        return;
    last_poll = t;
    khr_sound_sync();
}

/* Under the lock: once it is held no step of the audio thread is under way or begins, so that its time does not run ahead of
 * the game's by a little with each opening of the menu (a stream's ring is refilled by the game's time, played by this one's). */
void khr_sound_hold(int on)
{
    lock_driver();
    held = on;
    unlock_driver();
}

/* The host's audio thread: `frames` stereo frames for the device. */
/* KHR_SOUND_TAP=<file>:<frame>:<seconds>: what the device is given from that frame on, kept in memory and written at the end of it (writing as it
 * plays, as KHR_SOUND_WAV does, holds the sound's thread up on the Vita): raw 16-bit stereo. */
static void tap(const int16_t *out, unsigned int frames)
{
    static int16_t *kept;
    static size_t have, want;
    static unsigned long from;
    static char name[200];
    if (!want) {
        const char *env = getenv("KHR_SOUND_TAP"), *colon = env ? strchr(env + 5, ':') : NULL; /* (past ux0:) */
        want = 1;
        if (colon && (size_t)(colon - env) < sizeof name) {
            snprintf(name, sizeof name, "%.*s", (int)(colon - env), env);
            from = strtoul(colon + 1, NULL, 10);
            want = (size_t)rate * (strchr(colon + 1, ':') ? strtoul(strchr(colon + 1, ':') + 1, NULL, 10) : 5);
            kept = malloc(want * 4);
        }
    }
    if (!kept || khr_frame_number() < from)
        return;
    frames = have + frames > want ? (unsigned int)(want - have) : frames;
    memcpy(kept + 2 * have, out, (size_t)frames * 4u);
    have += frames;
    if (have == want) {
        FILE *f = fopen(name, "wb");
        if (f) {
            fwrite(kept, 4, have, f);
            fclose(f);
        }
        fprintf(stderr, "khrevita: sound tap written to %s\n", name);
        free(kept);
        kept = NULL;
    }
}

static void fill(int16_t *out, unsigned int frames);
void khr_sound_fill(int16_t *out, unsigned int frames)
{
    fill(out, frames);
    tap(out, frames);
}

static void fill(int16_t *out, unsigned int frames)
{
    static int primed;
    unsigned int avail, n, i, r;
    unsigned long long t0;
    output_on = 1;
    if (state <= 0 || held || khr_fast_clock()) {
        memset(out, 0, (size_t)frames * 4u);
        primed = 0;
        return;
    }
    t0 = khr_host_counter();
    if (!primed && getenv("KHR_TRACE_AUDIO"))
        fprintf(stderr, "khrevita: sound fill starts (driver at %llu, bus %llu)\n", (unsigned long long)hw_cycle,
                (unsigned long long)last_bus);
    lock_driver();
    if (!primed) {
        ring_read = ring_write; /* what was made before is old */
        mixing = 0;
        set_mixing();
        primed = 1;
        /* one buffer of silence ahead, for the callbacks' jitter */
        for (i = 0; i < frames && i < RING / 2; i++) {
            ring[(ring_write + i) & (RING - 1)][0] = 0;
            ring[(ring_write + i) & (RING - 1)][1] = 0;
        }
        __sync_synchronize();
        ring_write += i;
    }
    unlock_driver();
    catch_up();
    avail = ring_write - ring_read;
    if (avail < frames) {
        /* the device asks sooner than the host's clock has made its samples (its clock a little fast, or a
         * callback early): wait for them rather than leave a gap */
        stat_mix_us += (khr_host_counter() - t0) * 1000000ull / khr_host_counter_hz();
        khr_host_sleep_ms((unsigned int)((frames - avail) * 1000u / rate) + 1u);
        t0 = khr_host_counter();
        catch_up();
        avail = ring_write - ring_read;
    }
    stat_mix_us += (khr_host_counter() - t0) * 1000000ull / khr_host_counter_hz();
    stat_fills++;
    if (avail > frames * 8u + 2048u) { /* far ahead (the device's clock slower than the host's): catch up */
        stat_skipped += avail - frames * 3u;
        ring_read += avail - frames * 3u;
        avail = frames * 3u;
    }
    n = avail < frames ? avail : frames;
    __sync_synchronize(); /* the samples after ring_write: the game's thread makes some too (khr_sound_sync) */
    r = ring_read;
    for (i = 0; i < n; i++) {
        out[2 * i] = ring[(r + i) & (RING - 1)][0];
        out[2 * i + 1] = ring[(r + i) & (RING - 1)][1];
    }
    __sync_synchronize();
    ring_read = r + n;
    if (n < frames) {
        memset(out + 2 * n, 0, (size_t)(frames - n) * 4u);
        stat_underruns++;
        stat_underruns_total++;
    }
}

static int muted; /* by a hot key; not kept */
int khr_sound_muted(void)
{
    return muted;
}

void khr_sound_mute(int on)
{
    muted = on != 0;
    khr_sound_volumes();
}

void khr_sound_volumes(void)
{
    gain_master = muted ? 0.0f : (float)khr_setting_int("volume", 100) / 100.0f;
    gain_music = (float)khr_setting_int("volume_music", 100) / 100.0f;
    gain_sfx = (float)khr_setting_int("volume_sfx", 100) / 100.0f;
}

int khr_sound_active(void)
{
    return state > 0;
}

/* Since the last call: the audio thread's buffers, underruns (a buffer not filled in time: a gap heard),
 * frames skipped or dropped (the device's clock and the host's apart), and the CPU time the driver and the
 * mixer took on the audio thread and on the game's thread, in ms a second. */
void khr_sound_stats(char *line, unsigned int size)
{
    const unsigned long long now_us = khr_host_counter() * 1000000ull / khr_host_counter_hz();
    const double secs = stat_window_start && now_us > stat_window_start ? (double)(now_us - stat_window_start) / 1e6 : 0.0;
    snprintf(line, size, "sound: %lu buffers, %lu underruns (%lu in all), %lu skipped, %lu dropped; driver and mixer "
             "%.2f ms/s on the audio thread, %.2f ms/s on the game's (%.2f ms/s waiting for the lock, %.2f mixing; "
             "%.0f channel samples/s, %.1f channels mixed; prepare %.2f, channels %.2f, %lu runs/s)",
             stat_fills, stat_underruns, stat_underruns_total, stat_skipped, stat_dropped,
             secs > 0 ? (double)stat_mix_us / 1000.0 / secs : 0.0, secs > 0 ? (double)stat_game_us / 1000.0 / secs : 0.0,
             secs > 0 ? (double)stat_lock_ticks * 1000.0 / (double)khr_host_counter_hz() / secs : 0.0,
             secs > 0 ? (double)stat_run_ticks * 1000.0 / (double)khr_host_counter_hz() / secs : 0.0,
             secs > 0 ? (double)khr_sound_hw_advances / secs : 0.0, stat_runs ? (double)stat_mixed / stat_runs : 0.0,
             secs > 0 ? (double)stat_prep_ticks * 1000.0 / (double)khr_host_counter_hz() / secs : 0.0,
             secs > 0 ? (double)stat_block_ticks * 1000.0 / (double)khr_host_counter_hz() / secs : 0.0,
             secs > 0 ? (unsigned long)(stat_runs / secs) : 0ul);
    stat_prep_ticks = stat_block_ticks = 0;
    khr_sound_hw_advances = 0;
    stat_runs = stat_mixed = 0;
    stat_run_ticks = 0;
    stat_lock_ticks = 0;
    stat_fills = stat_underruns = stat_skipped = stat_dropped = 0;
    stat_mix_us = stat_game_us = 0;
    stat_window_start = now_us;
}

static void stats_at_exit(void)
{
    char line[512];
    khr_sound_stats(line, sizeof line);
    fprintf(stderr, "khrevita: %s\n", line);
}
