/* The 3D drawn with GL ES 2 (render/khr_gl3d.c): a polygon list of the geometry engine
 * (gfx/g3d.h) into a framebuffer object of its own, as the DS's rendering engine draws it as far
 * as GL ES 2 goes (docs/port/render.md lists what is approximated). Only GL ES 2.0 core features,
 * so that vitaGL runs it on the Vita. A GL ES 2 context must be current. */
#ifndef KHR_GL3D_H
#define KHR_GL3D_H

#include <stdint.h>

#include "../gfx/g3d.h"
#include "../gfx/g3d_interp.h"
#include "../gpu/vram_map.h"

/* Draws `list` with the rendering registers in `io` (0x04000000: DISP3DCNT, the rear plane, the
 * fog, the toon table, the alpha test) and textures and palettes from `vram`'s texture slots, at
 * `scale` times 256x192. When `out` is not NULL the picture is read back into it at 256x192 (every
 * scale-th pixel), as gpu/gpu3d.h's output: RGB 6 bits each in bits 0-5/8-13/16-21, alpha 0-31 in
 * bits 24-28, 0 transparent. Returns 0 when GL could not be set up (nothing drawn). */
int khr_gl3d_draw(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, int scale, uint32_t *out);

/* The textures `list` uses (as khr_gl3d_draw would draw it with `io`), checked against `vram` and decoded and
 * uploaded where they changed, so that the next khr_gl3d_draw reads no VRAM: with a render thread this runs
 * while the game waits (render/khr_display.c), the drawing while it runs on. Optional. */
void khr_gl3d_prepare(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram);

/* The vertices of `list` built ahead of its draw (the largest part of the drawing's CPU work), on any thread: a
 * draw of the same list (its serial), with the same texture bit of DISP3DCNT and the same columns, takes them
 * from the KhrGl3dBuilt given it with khr_gl3d_use_built just before, else builds them itself. Made (_new) and
 * drawn on the thread that draws; between one draw and the next one thread may build into it. 0: no room. */
typedef struct KhrGl3dBuilt KhrGl3dBuilt;
KhrGl3dBuilt *khr_gl3d_built_new(void);
int khr_gl3d_build(KhrGl3dBuilt *built, const KhrG3dList *list, int textures_on, int columns);
/* The same for the picture halfway between two lists, made on the way (gfx/g3d_interp.h); `spare` a list of the caller's for
 * the work: what to draw afterwards, with this serial and khr_gl3d_use_built(built). Its polygons are
 * in it (npolys not 0) only when `built` had no room for them. 0: nothing to draw. */
int khr_gl3d_build_between(KhrGl3dBuilt *built, KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer,
                           KhrG3dList *spare, uint32_t serial, int textures_on, int columns);
/* Whether what was built is for the size, the columns and the texture switch of the draw to come (else a draw builds anew
 * from the list, which must then have its polygons). */
/* The same by two threads, each a half (khr_g3d_between_plan before, _end when both are done; `second` is the one to use) */
typedef struct KhrGl3dHalf {
    void *room[24];
} KhrGl3dHalf;
void khr_gl3d_between_half(KhrGl3dBuilt *built, KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int second,
                           KhrG3dList *spare, int textures_on, int columns, KhrGl3dHalf *half);
int khr_gl3d_between_end(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, KhrG3dList *spare, KhrG3dList *spare2,
                         KhrGl3dHalf *half, KhrGl3dHalf *half2, uint32_t serial);
int khr_gl3d_built_fits(const KhrGl3dBuilt *built, const uint8_t *io, int scale);
/* For KHR_TRACE_MOTION: builds hash their polygons' places on the screen while it is set; khr_gl3d_places gives the hash of
 * the picture to be drawn next, 0 when `list` was not built ahead. */
extern int khr_gl3d_hash_places;
int khr_gl3d_places(const KhrG3dList *list, uint32_t *hash);
void khr_gl3d_use_built(KhrGl3dBuilt *built);

/* A host whose GPU shares its memory (the Vita) may lend it for those vertices, so that they are not copied:
 * `alloc` gives a buffer (`free` takes it back), `use` makes the bound buffer object draw from it. NULL: not. */
extern void *(*khr_gl3d_stream_alloc)(unsigned int size);
extern void (*khr_gl3d_stream_use)(unsigned int target, void *memory);
extern void (*khr_gl3d_stream_free)(void *memory);

/* Non-zero while a mod's texture of the last picture is still being read: the original was drawn for it. */
int khr_gl3d_mods_waiting(void);

/* A host with an order of its own for a texture's bytes (the Vita) takes the mods' larger pictures as they were made ready
 * (mods/khr_mods.h): into the bound texture, `levels` sizes one after the other; 0: no memory. NULL: they go through GL. */
extern int (*khr_gl3d_mod_texture)(const void *data, unsigned int bytes, int form, int w, int h, int levels);

/* Widescreen: the pictures drawn from now on cover `columns` more DS columns on each side (the game's
 * projection widened to match, render/khr_layout.c), stretched over a framebuffer that much wider; no
 * read-back then. 0: the DS's 256. */
void khr_gl3d_set_columns(int columns);

/* The sharper 3D (docs/port/render.md "Sharper 3D"): the pictures drawn from now on are `w` x `h` pixels, whatever the
 * scale, their colours without the DS's steps; no read-back then. 0 0: by the scale (1: the DS's own). */
void khr_gl3d_set_size(int w, int h);

/* The last picture as a GL texture (RGBA, premultiplied alpha, rows bottom up), 0 before the first;
 * for a compositor that draws the 2D layers over it on the GPU. */
unsigned int khr_gl3d_texture(int *width, int *height);

/* The 3D program's GLSL sources (for a host's shader compiler checks). */
void khr_gl3d_sources(const char **vertex, const char **fragment);

/* Textures decoded and uploaded so far (for the tests and traces). */
unsigned long khr_gl3d_uploads(void);
/* A number for the texture khr_gl3d_prepare found for these parameters: another when they name another picture now, unless one was uploaded. */
unsigned int khr_gl3d_prepared(uint32_t tex, uint32_t pltt);

/* Batches drawn in two parts (a texture with opaque and translucent texels), so far: a draw call more each. */
unsigned long khr_gl3d_twice(void);

/* Counts the pictures drawn: the same number, the same picture (a list shown again with the same registers and
 * textures is not drawn again). */
unsigned int khr_gl3d_version(void);

#endif
