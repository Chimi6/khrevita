/* Between the mod files (khr_mods.h is what the port sees). */
#ifndef KHR_MODS_INT_H
#define KHR_MODS_INT_H

#include "khr_mods.h"

#include <stddef.h>
#include <stdio.h>

/* What a mod holds. */
enum { MODS_FILES = 1, MODS_TEXT = 2, MODS_TEXTURES = 4, MODS_GRAPHICS = 8, MODS_SOUNDS = 16 };
#define MODS_ROM (MODS_FILES | MODS_TEXT | MODS_GRAPHICS) /* what changes the game's files */

/* A mod stays where it is in memory, with its files, once it was found: threads may be at work on them. */
typedef struct Mod {
    char folder[64], name[64], author[64], version[24], description[160];
    int order;
    int on;      /* as the settings have it */
    int applied; /* its textures and sounds are in use */
    int in_rom;  /* its files, text and pictures are what the game finds on its card */
    int gone;    /* its folder is no longer there */
    int rank;    /* its place in the load order */
    int walked, kinds, file_count;
    int listed;  /* kinds of which the textures' and sounds' parts have its files */
    struct ModFile *files; /* in order of their paths, once it was on */
    int set;     /* its files belong together (khr_mods_rom.c): changed only while the game holds none of them */
    int *targets, target_count; /* the card's files it changes; -1: not looked at yet */
    int want;    /* khr_mods_rom.c, while it works */
} Mod;

typedef struct ModFile {
    Mod *mod;
    uint32_t size;
    char *path; /* inside the mod's folder, with '/' */
} ModFile;

/* The mods there are, in load order: of two files for the same thing the later mod's wins. */
extern Mod *const *volatile mods_list;
extern volatile int mods_count;
static inline int mods_used(const Mod *m) { return m->on && !m->gone; }
/* Load order of two files (for qsort). */
int mods_by_load(const ModFile *a, const ModFile *b);

#if defined(__GNUC__)
#define MODS_PRINTF(a, b) __attribute__((format(printf, a, b)))
#else
#define MODS_PRINTF(a, b)

/* khr_mods_texmake.c: a decoded picture (its w and h set; `rgba` from malloc, given up) into what goes to the GPU, `times` the
 * original's size. Returns its bytes (malloc) and fills in the rest. */
uint8_t *mods_tex_make(KhrModPicture *p, uint8_t *rgba, int how, int alpha, int times);
/* A block of 16 texels whose colours are off by more than this (squares summed) could be seen; with more than one in
 * MODS_TEX_BAD such blocks a picture keeps all its colours. */
#define MODS_TEX_SEEN 3072
#define MODS_TEX_BAD 200
int mods_tex_levels(int w, int h, int least); /* sizes down to one with a side of `least` */
uint32_t mods_tex_place(int x, int y, int w, int h, int swizzled);
/* What was made ready, kept in files: the folder (NULL: none), a picture's name there (0: none), read (NULL: not there)
 * and written. The decoder's thread only. */
#define MODS_TEX_CACHE_MB 512
void mods_tex_cache(const char *path);
uint64_t mods_tex_key(const ModFile *file, int width, int height, int alpha, int how);
uint8_t *mods_tex_load(uint64_t key, KhrModPicture *p);
void mods_tex_save(uint64_t key, const KhrModPicture *p, const uint8_t *data);

#endif
/* A line naming the mod and the file. */
void mods_log(const ModFile *f, const char *format, ...) MODS_PRINTF(2, 3);
FILE *mods_open(const ModFile *f);
/* The whole file (malloc, a NUL after it), NULL and a line when it cannot be read. */
uint8_t *mods_load(const ModFile *f, uint32_t *size);
/* The part of a path after `folder`/ ("files", "text"...), NULL when it is not in it. */
const char *mods_in(const ModFile *f, const char *folder);
/* Whether files are decoded on threads: not headless, where pictures must not depend on them (KHR_MODS_THREADS=1: tests). */
int mods_threads(void);
uint32_t mods_crc(uint32_t crc, const void *data, size_t size); /* zlib's crc32: 0 to start */

static inline uint32_t mods_u16(const uint8_t *p) { return (uint32_t)(p[0] | p[1] << 8); }
static inline uint32_t mods_u32(const uint8_t *p) { return mods_u16(p) | mods_u16(p + 2) << 16; }
static inline void mods_put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static inline void mods_put32(uint8_t *p, uint32_t v) { mods_put16(p, v); mods_put16(p + 2, v >> 16); }

/* khr_mods_rom.c */
int mods_rom_start(KhrRomRead read, unsigned int size); /* mods are installed: the game's files can change; 0: they cannot */
void mods_rom_prepare(void); /* what the mods that are on need is made ready (menu closed) */
/* A point where the game's files may change: `scene` 0 a room is entered, else a scene begins (its number). */
void mods_rom_switch(int scene);
enum { MODS_NOW, MODS_ROOM, MODS_RESTART };
int mods_rom_when(Mod *m); /* when a change of its files counts: MODS_ROOM or MODS_RESTART */
/* The DS's LZ (0x10, 0x11): the decoded size, or -1 when the stream is not whole and valid. `out` may be NULL;
 * at most `limit` bytes are made (then the rest is not checked). */
long mods_lz(const uint8_t *in, uint32_t size, uint8_t *out, uint32_t limit);

/* A file of the card: its place and size; 0 when there is none. */
int mods_card_file(KhrRomRead read, unsigned int size, const char *name, uint32_t *at, uint32_t *length);

/* khr_mods_text.c */
#define TEXT_RAW 0x80000000u
typedef struct TextEdit {
    char *key;
    uint32_t *text; /* characters; with TEXT_RAW a code of the game's from {hex} */
    uint32_t size;
    const ModFile *file;
    int line, used;
} TextEdit;
typedef struct TextEdits {
    TextEdit *e;
    int count, room;
} TextEdits;
void mods_text_read(TextEdits *edits, const ModFile *f);
void mods_text_free(TextEdits *edits);
/* The file `name` (entry `entry` of it, -1: the file itself), decoded in `in`, with the edits in place: a new
 * buffer, NULL when nothing in it can be edited. */
uint8_t *mods_text_apply(const char *name, int entry, const uint8_t *in, uint32_t size, TextEdits *edits, uint32_t *out_size);

/* Whether a file holds scripts (by its name; an entry that is no container of another kind). */
int mods_has_scripts(const char *name);

/* khr_mods_sheet.c: the 2D tile sheet number `n` of a decoded file drawn anew from a PNG, in place */
int mods_sheet_apply(uint8_t *data, uint32_t size, int n, const ModFile *png);

/* The mods that are on have changed (or the program starts): the new index of textures, of sounds. Used from the next
 * look-up on by whoever draws or mixes. */
void mods_tex_update(void);
void mods_sound_update(KhrRomRead read, unsigned int size);
/* A PNG (8 bits: RGBA). NULL and a line when it cannot be read or is not `want` sized (0: any). */
uint8_t *mods_png(const ModFile *f, int *w, int *h);


/* khr_mods_texmake.c: a decoded picture (its w and h set; `rgba` from malloc, given up) into what goes to the GPU, `times` the
 * original's size. Returns its bytes (malloc) and fills in the rest. */
uint8_t *mods_tex_make(KhrModPicture *p, uint8_t *rgba, int how, int alpha, int times);
/* A block of 16 texels whose colours are off by more than this (squares summed) could be seen; with more than one in
 * MODS_TEX_BAD such blocks a picture keeps all its colours. */
#define MODS_TEX_SEEN 3072
#define MODS_TEX_BAD 200
int mods_tex_levels(int w, int h, int least); /* sizes down to one with a side of `least` */
uint32_t mods_tex_place(int x, int y, int w, int h, int swizzled);
/* What was made ready, kept in files: the folder (NULL: none), a picture's name there (0: none), read (NULL: not there)
 * and written. The decoder's thread only. */
#define MODS_TEX_CACHE_MB 512
void mods_tex_cache(const char *path);
uint64_t mods_tex_key(const ModFile *file, int width, int height, int alpha, int how);
uint8_t *mods_tex_load(uint64_t key, KhrModPicture *p);
void mods_tex_save(uint64_t key, const KhrModPicture *p, const uint8_t *data);

#endif
