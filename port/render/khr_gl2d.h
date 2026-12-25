/* The DS's two 2D engines composed on the GPU with GL ES 2 (render/khr_gl2d.c): BG and OBJ layers
 * drawn in shaders from VRAM, palettes and OAM uploaded as textures (only the 16 KiB pages that
 * changed), with the DS's priorities, windows, blending and master brightness, and the 3D render
 * target used directly as engine A's BG0 (no read-back). The software engines (gpu/gpu2d.c) stay the
 * reference: KHR_RENDER2D=check compares the two (docs/port/render.md, "2D on the GPU").
 * Only GL ES 2.0 core features, written for vitaGL's shader compiler (no branches on uniforms). A GL
 * ES 2 context must be current. Our own code. */
#ifndef KHR_GL2D_H
#define KHR_GL2D_H

#include <stdint.h>

#include "../gpu/gpu2d.h"

/* Composes engine `engine` (0 = A, 1 = B) into its screen texture, `scale` x 256x192 (the 2D at the
 * DS's dots, the 3D sampled at the finer grid). `tex3d`: the 3D layer (khr_gl3d_texture, rows bottom
 * up, premultiplied alpha, `w3d` x `h3d`), 0 for none. Moves `state` on as khr_gpu2d_frame does.
 * Returns 1 when composed on the GPU; 0 when the frame needs the software engine (the VRAM display
 * mode, the main-memory display, or GL failed), and then nothing was drawn and `state` is as it was.
 * `columns` > 0 (widescreen): the picture is that many DS columns wider on each side, the 3D stretched
 * over all of it (drawn with a widened projection, khr_gl3d_set_columns) and the 2D at the DS's 256 in
 * the middle. */
/* Brings the GPU's copy of VRAM and the palettes up to date for this frame (before khr_gl2d_frame of either
 * engine): what the write paths marked, pages VRAMCNT moved, and a slice of the rest each frame (`check`: all
 * of it, as KHR_RENDER2D=check wants). */
void khr_gl2d_sync(const KhrGpuInput *in, int check);
/* Granules found changed that no write path had marked (khr_vram_written), so far. */
unsigned long khr_gl2d_unmarked(void);

/* Widescreen: which parts of the HUD stand at the picture's edges in the next frame (khr_hud.h), from engine A's registers and the memory
 * just synced; before the 3D is drawn, which moves its own parts by it. In every view: whether a message stands there (khr_hud_message). */
void khr_gl2d_plan_hud(const uint8_t *io, int columns);

int khr_gl2d_frame(const KhrGpuInput *in, KhrGpu2dState *state, int engine, unsigned int tex3d, int w3d, int h3d,
                   int scale, int columns);

/* The part of engine `engine`'s screen that is shown (DS dots): the next frames draw only that (0 0 256 192: all). */
void khr_gl2d_set_3d_version(unsigned int version); /* the 3D picture of the next frames (khr_gl3d_version) */
int khr_gl2d_set_view(int engine, int x, int y, int w, int h);

/* A 3D sharper than the DS's (docs/port/render.md "Sharper 3D"): with `on`, engine A's screen is not put together where
 * it shows the 3D; its texture holds the 2D alone, at the DS's dots, and khr_gl2d_split says so. Whoever shows the screen
 * then draws it with khr_gl2d_lay: `v` four corners as a strip (clip x, y; the screen's u, v), on `w` x `h` pixels, the
 * attribute 0 enabled and no buffer bound; `smooth`: the 2D filtered. */
void khr_gl2d_set_split(int on);
int khr_gl2d_split(int engine);
void khr_gl2d_lay(const float *v, int smooth, int w, int h);

/* Some layers of a screen by themselves, for layouts that take the two screens apart (docs/port/one_screen_menus.md). Before
 * khr_gl2d_frame: the sets of layers wanted of engine `engine` (bit 0-3: BG0-BG3, 4: OBJ), at most KHR_GL2D_PARTS; 1 when they are others
 * than before. khr_gl2d_part: the picture of one of them, 256x192 like the screen's, premultiplied: alpha 0 where none of its layers shows;
 * the DS's windows, blending and fades as in the whole. 0 when it is not there (the screen came from the software engine). */
#define KHR_GL2D_PARTS 4
int khr_gl2d_set_parts(int engine, int n, const unsigned char *masks);
unsigned int khr_gl2d_part(int engine, unsigned int mask);
/* Before khr_gl2d_frame: nobody looks at the whole screen, only at its parts, so its pass is left out where they can be drawn. */
void khr_gl2d_parts_alone(int engine, int on);

/* For whoever keeps a picture made of the screens (the one-screen menus, render/khr_layout.c). With `boxed` a screen of which only some
 * layers changed is composed again only there. khr_gl2d_take_changed: what changed since it was asked last (x0, y0, and the first dot outside
 * x1, y1) of the screen (`mask` 0) or of a part; 0: nothing. With `unfaded` the master brightness is left out, for them to put on at the end.
 * The 3D's box: outside it the 3D picture of this version is the same as the one before. */
void khr_gl2d_set_boxed(int on);
void khr_gl2d_set_unfaded(int on);
void khr_gl2d_set_3d_box(int x0, int y0, int x1, int y1);
int khr_gl2d_take_changed(int engine, unsigned int mask, int box[4]);
/* Whether the last frame changed more of the engine's screen than its sprites and the 3D (a page drawn, a fade): khr_menu_watch */
int khr_gl2d_busy(int engine);

/* Whether engine `engine`'s last khr_gl2d_frame drew anything (0: its layers and composition were all as before). */
int khr_gl2d_drew(int engine);

/* The extra columns on each side of engine `engine`'s screen texture (0: the DS's 256). */
int khr_gl2d_columns(int engine);

/* Puts a picture the software engine made (256x192, 0x00RRGGBB) in engine `engine`'s screen texture. */
void khr_gl2d_set_pixels(int engine, const uint32_t *pixels);

/* Engine `engine`'s screen texture (RGBA8, rows top down: texture row 0 is DS line 0) and its size;
 * 0 before the first frame. */
unsigned int khr_gl2d_screen(int engine, int *w, int *h);

/* Engine `engine`'s screen read back at 256x192 (every scale-th dot) as 0x00RRGGBB. */
void khr_gl2d_read(int engine, uint32_t *out);

/* The fragment shader of the composition for a typical layer set, for the host's shader compile
 * checks. */
const char *khr_gl2d_sample_fragment(void);

#endif
