/* The 3D layer for the display (render/khr_render3d.c) and the GL ES 2 pieces the host uses. */
#ifndef KHR_RENDER3D_H
#define KHR_RENDER3D_H

#include <stdint.h>

#include "../gfx/g3d.h"
#include "../gpu/vram_map.h"

/* `list` drawn with the registers in `io` and the textures in `vram` into `out` (256x192, RGB 6 bits
 * each in bits 0-5/8-13/16-21, alpha 0-31 in bits 24-28, 0 transparent: gpu2d's layer3d): by GL ES
 * 2 (render/khr_gl3d.c) when the host has a context, by the software reference rasteriser
 * (gpu/gpu3d.c) otherwise. KHR_RENDER3D=soft forces the software one; KHR_RENDER3D=check draws
 * with both and reports how many pixels differ (the GL picture is used). */
void khr_render3d(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, uint32_t *out);

/* The same list drawn by GL ES 2 only, at `scale` x 256x192, left in the renderer's texture for the GPU
 * compositor (render/khr_gl2d.c): returns that texture (and its size), or 0 when GL could not draw it
 * (no context, or KHR_RENDER3D=soft). With `out` not NULL the picture is also read back into it. */
unsigned int khr_render3d_gl(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, int scale,
                             uint32_t *out, int *w, int *h);

/* The host: makes a GL ES 2 context current for the 3D (the window's, or an offscreen one); 0 when
 * there is none. */
int khr_host_gl_current(void);

/* An offscreen GL ES 2 context (host/linux/gl_offscreen.c); 0 when there is none. */
int khr_gl_offscreen_current(void);

/* The picture (w x h words 0x00RRGGBB) on the current GL ES 2 drawable, its aspect kept. 0 when GL
 * could not be set up. */
int khr_gl_present(const unsigned int *pixels, int w, int h, int drawable_w, int drawable_h);

#endif
