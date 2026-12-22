/* Adapted from khdays-port port/sound/snd7_tables.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: names renamed; the volume table from Re:coded's data_02052c08. */
/* The two BIOS tables the ARM7's sound driver calls (GBATEK "BIOS Sound Functions"): GetPitchTable
 * (0x10000 x (2^(i/768) - 1) rounded, matching a dump in all 768 entries) and GetVolumeTable (the
 * ARM9's own copy, the BIOS's byte for byte). */
#include "snd7_internal.h"
#include "snd7_native.h"

#include <math.h>

static uint16_t pitch_table[768];
static int pitch_ready;

uint16_t khr_snd7_pitch_table(int index)
{
    if (!pitch_ready) {
        for (int i = 0; i < 768; ++i) {
            pitch_table[i] = (uint16_t)floor(65536.0 * (pow(2.0, i / 768.0) - 1.0) + 0.5);
        }
        pitch_ready = 1;
    }
    return pitch_table[index];
}

uint16_t snd7_pitch_table(int index)
{
    return khr_snd7_pitch_table(index);
}

uint8_t snd7_volume_table(int index)
{
    return data_02052c08[index];
}
