/* Adapted from khdays-port port/sound/snd7_native.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: names renamed; Re:coded's ARM7 segment and volume table;
 * khr_snd7_channel_players. */
/* The native sound driver: the ARM7 binary's sound driver written in C (snd7_*.c), each function
 * citing its ARM7 address (docs/RUNTIME_MAP.md section 6). Its state is C's; it reaches the DS's
 * memory (the command lists, sequences, banks, waves and the shared work) through `ds_base`. */
#ifndef KHR_SOUND_SND7_NATIVE_H
#define KHR_SOUND_SND7_NATIVE_H

#include "snd7.h"

#include <stdint.h>

extern const KhrSnd7Driver khr_snd7_native;

/* Where the DS's address 0 is in the process. */
void khr_snd7_native_set_ds_base(uintptr_t base);

/* The lockstep check: the sequencer's records, in the ARM7's layout --
 * player n's 0x24 bytes (the ARM7's at 0x03808258 + 0x24 * n) and the
 * first 0x3c bytes of track n (0x03808498 + 0x40 * n; the last word, its
 * notes, is the ARM7's pointer). */
#define KHR_SND7_PLAYERS 0x03808258u
#define KHR_SND7_PLAYER_SIZE 0x24u
#define KHR_SND7_TRACKS 0x03808498u
#define KHR_SND7_TRACK_SIZE 0x40u
#define KHR_SND7_TRACK_COMPARED 0x3cu
const uint8_t *khr_snd7_native_player_record(int n);
const uint8_t *khr_snd7_native_track_record(int n);

/* Re:coded's ARM7 binary (US BK9E rev 0, loaded at 0x02380000): its first
 * autoload segment, which holds the driver, goes to 0x037f8000 (crt0's module
 * parameters at +0x2ac list it: the autoload table at 0x023a6414, the data
 * from 0x023802e4), BSS after it. The driver's tables and initialised data
 * the C reads are in it (their Re:coded addresses: snd7_internal.h); the
 * hash makes sure it is this one. (Days': offset 0x1e8, 0xf4b0 bytes.) */
#define KHR_SND7_ARM7_RAM 0x02380000u
#define KHR_SND7_SEGMENT_OFFSET 0x02e4u /* in the ARM7 binary */
#define KHR_SND7_SEGMENT_ADDRESS 0x037f8000u
#define KHR_SND7_SEGMENT_SIZE 0xfca8u
#define KHR_SND7_SEGMENT_BSS 0x2900u
#define KHR_SND7_SEGMENT_FNV1A 0xe57bd428u

/* The segment as the ROM has it (KHR_SND7_SEGMENT_SIZE bytes, checked),
 * for the tables and the initialised data in it; the runtime reads it. */
void khr_snd7_native_set_segment(const uint8_t *segment);

/* The sequence player whose note each of the sixteen channels plays, -1 none (the same as the driver's
 * channel_player for each, in one pass). */
void khr_snd7_channel_players(int out[16]);

/* The BIOS's pitch table (GetPitchTable, SWI 1Bh), index < 768; both
 * drivers use it (snd7_tables.c). */
uint16_t khr_snd7_pitch_table(int index);

/* The ARM9's copy of the BIOS's volume table (724 bytes): Re:coded's
 * SND_CalcChannelVolume table, data_02052c08 (Days' 0x02041588), read where the
 * game's data has it. */
extern const uint8_t data_02052c08[];

#endif
