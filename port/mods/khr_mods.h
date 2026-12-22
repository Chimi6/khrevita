/* Mods (docs/mods.md, docs/port/mods.md): what the rest of the port calls. The mods folder is looked through
 * once, when the game card is opened; with no mod on, every entry point here is one test of a variable.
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
const char *khr_mods_info(int i); /* "version, author" or its description's start */
int khr_mods_on(int i);           /* as the settings have it: counts from the next start */
void khr_mods_toggle(int i);      /* saved at once */
int khr_mods_changed(void);       /* a mod is on or off otherwise than when the game started */

/* --- game files, text and 2D art: the card's reads (khr_mods_rom.c) --- */
extern int khr_mods_rom; /* some read must be answered by a mod */
/* Answers a read of [offset, offset + length) if any of it is a mod's; 0: the card's own. */
int khr_mods_rom_read(void *dst, unsigned int offset, unsigned int length);

/* --- 3D textures (khr_mods_tex.c); the GL renderer only --- */
extern int khr_mods_tex; /* some mod has textures, or they are being dumped */
/* What a mod names a texture by: a checksum of its texels (with its format and size) and one of the palette's
 * colours it uses, so neither where the game put it nor what lies beside it matters. */
typedef struct {
    uint32_t texels, palette;
} KhrTexId;

KhrTexId khr_mods_tex_id(const KhrVramPages *vram, uint32_t param, uint32_t pltt);
/* The replacement's number for it, -1 for none. */
int khr_mods_tex_find(KhrTexId id);
/* The replacement's picture (RGBA8 as glTexImage2D takes it) when it is decoded, else NULL: `*state` 0 not yet (asked
 * for by the first call), -1 it cannot be used. `width`, `height`, `alpha` (its format has more than on and off) are the
 * original's; the picture's go to *w, *h. The caller frees it with khr_mods_tex_done. */
const uint8_t *khr_mods_tex_get(int n, int width, int height, int alpha, int *w, int *h, int *state);
void khr_mods_tex_done(int n);
/* KHR_TEX_DUMP=<folder>: a texture the game draws, written under the name a mod gives it. */
void khr_mods_tex_seen(KhrTexId id, const uint8_t *rgba, int width, int height);

/* --- sound (khr_mods_sound.c) --- */
extern int khr_mods_sound;

#endif
