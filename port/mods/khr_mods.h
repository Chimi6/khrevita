/* Mods (docs/mods.md, docs/port/mods.md): what the rest of the port calls. The mods folder is looked through when the
 * game card is opened and when the menu's Mods page is; with no mods every entry point here is one test of a variable.
 * Folder layout and file naming follow khdays-port's (README.md "HD graphics from mods", "Mods made for the DS
 * game", "Replacing sounds"); the code is our own. */
#ifndef KHR_MODS_H
#define KHR_MODS_H

#include "../gpu/vram_map.h"

#include <stdint.h>

/* Looks through the mods folder ($KHR_MODS; "0" or empty: none) and prepares what the mods that are on replace.
 * `folder` is where the host keeps mods when KHR_MODS is not set. `rom_read` reads the card itself. */
typedef unsigned int (*KhrRomRead)(void *dst, unsigned int offset, unsigned int length);
void khr_mods_start(KhrRomRead rom_read, unsigned int rom_size);
extern const char *khr_mods_folder; /* set by the host before the card is opened; NULL: beside the program */

/* --- the list (the settings menu's Mods page) --- */
int khr_mods_count(void);
const char *khr_mods_name(int i);
const char *khr_mods_info(int i); /* its description, or its author */
int khr_mods_on(int i);           /* as the settings have it */
void khr_mods_toggle(int i);      /* saved at once; used from khr_mods_apply on */
/* When a change made to it counts, for the menu's line; NULL when there is none to wait for. */
const char *khr_mods_when(int i);
int khr_mods_restart(void);       /* some change waits for a restart */
void khr_mods_keep(void);         /* before a restart on a host without a settings file: which are on goes along */
void khr_mods_look(void);         /* the Mods page is opened: folders copied in since are found */
void khr_mods_apply(void);        /* the menu is closed: the changes count, each from when it can */

/* --- where the game's files may change (port/patches: AdvancePendingScene, EnterPendingRoom) --- */
void khr_mods_scene(int scene); /* a scene is about to begin, the one before is gone with its heap */
void khr_mods_room(void);       /* the field session enters a room */
/* KHR_MODS_SHAKE=<seed>[,<frames>] (testing): mods switched at random, every <frames> frames on average (300). */
void khr_mods_shake(unsigned long frame);

/* --- game files, text and 2D art: the card's reads (khr_mods_rom.c) --- */
extern int khr_mods_rom; /* mods were installed when the game started: its files can be theirs, its memory is larger */
/* The game reads its scripts (events, sessions, subtitles) into buffers of a fixed size, unchecked: with mods' files the
 * buffers are this much larger (runtime/khr_arena.c), and no script may grow by more. */
#define KHR_MODS_SCRIPT_MORE 0x4000u
/* Answers a read of [offset, offset + length) if any of it is a mod's; 0: the card's own. */
int khr_mods_rom_read(void *dst, unsigned int offset, unsigned int length);

/* --- 3D textures (khr_mods_tex.c); the GL renderer only --- */
extern int khr_mods_tex; /* some mod has textures, or they are being dumped (set by the game's thread) */
#define KHR_MODS_TEX() __atomic_load_n(&khr_mods_tex, __ATOMIC_ACQUIRE)
/* What a mod names a texture by: a checksum of its texels (with its format and size) and one of the palette's
 * colours it uses, so neither where the game put it nor what lies beside it matters. */
typedef struct {
    uint32_t texels, palette;
} KhrTexId;

/* The mods that are on have changed since the last call: every texture is to be looked up anew (the drawing side). */
int khr_mods_tex_changed(void);
KhrTexId khr_mods_tex_id(const KhrVramPages *vram, uint32_t param, uint32_t pltt);
/* The replacement's number for it, -1 for none. */
int khr_mods_tex_find(KhrTexId id);
/* Whether a mod that is on replaces a texture with these texels, whatever its palette, or textures are being dumped (the game's thread). */
int khr_mods_tex_has(uint32_t texels);
/* A replacement as it goes to the GPU: `levels` sizes, each half of the one before, one after the other. */
enum { KHR_TEX_RGBA, KHR_TEX_DXT1, KHR_TEX_DXT5 };
typedef struct KhrModPicture {
    const uint8_t *data;
    uint32_t bytes;
    int form, levels, w, h;
    int swizzled;            /* its texels (or blocks) lie as the Vita's GPU likes them */
    int solid;               /* no texel is transparent */
    int full, partial;       /* it has texels the DS would draw opaque; translucent ones */
} KhrModPicture;
int khr_mods_tex_level_bytes(int form, int w, int h);
/* How replacements larger than the original are made ready; set by the drawing side before it asks for the first (0: one
 * size, all its colours). */
enum { KHR_TEX_MIPS = 1, KHR_TEX_SMALLER = 2, KHR_TEX_SWIZZLED = 4 };
extern int khr_mods_tex_how;
extern const char *khr_mods_tex_folder; /* where the host keeps what was made ready ($KHR_MODS_CACHE else); NULL: nowhere */
extern unsigned int khr_mods_tex_frame; /* the drawing side's count: a picture not asked for in the last ones is not decoded */

/* The replacement's picture when it is ready, else NULL: `*state` 0 not yet (asked for by the first call), -1 it cannot
 * be used. `width`, `height`, `alpha` (its format has more than on and off) are the original's. The caller frees it with
 * khr_mods_tex_done. */
const KhrModPicture *khr_mods_tex_get(int n, int width, int height, int alpha, int *state);
void khr_mods_tex_done(int n);
unsigned int khr_mods_tex_in_hand(void); /* bytes of pictures ready or handed out and not yet freed */
/* So many of those that the decoder rests until some are freed: a picture handed out for which there is no room is to be
 * given back then (khr_mods_tex_forget) and asked for again later, or it would wait for a room that only the decoder can make. */
int khr_mods_tex_crowded(void);
void khr_mods_tex_forget(int n); /* no longer wanted: freed if it was handed out */
/* KHR_TEX_DUMP=<folder>: a texture the game draws, written under the name a mod gives it. */
void khr_mods_tex_seen(KhrTexId id, const uint8_t *rgba, int width, int height);

/* --- sound (khr_mods_sound.c); called by runtime/khr_sound.c with the driver's lock held --- */
extern int khr_mods_sound; /* some mod has sounds (set by the game's thread) */
#define KHR_MODS_SOUND() __atomic_load_n(&khr_mods_sound, __ATOMIC_ACQUIRE)
enum { KHR_MODS_SEQ = 1, KHR_MODS_SEQARC = 2, KHR_MODS_STRM = 3 };
/* The mods' file for a sequence (its number), a sequence archive's entry (the archive's number, the entry) or a stream,
 * -1 none (or not usable, or not looked at yet: the original is heard). */
int khr_mods_sound_find(int kind, int number, int entry);
/* One of the 20 voices (0-15 the ARM7 driver's sequence players, 16-19 the stream players): it plays `sound` for the
 * start number `serial` (a new number starts it again) at `gain`; `playing`: the original still does; `stopped`: the
 * game stopped it. Returns 1 when the original is not to be heard. */
int khr_mods_sound_drive(int voice, int sound, unsigned int serial, int playing, int stopped, int paused, float gain);
/* Adds the voices to a block at `rate`. */
void khr_mods_sound_mix(float *l, float *r, int samples, unsigned int rate);

#endif
