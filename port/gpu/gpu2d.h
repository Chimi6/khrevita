/* Adapted from khdays-port port/gpu/gpu2d.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names
 * renamed khr_/KHR_; khr_gpu2d_window_lines added; otherwise as it was. */
/* The DS's two 2D display engines (GBATEK, "DS Video" and the GBA's "LCD"
 * chapters it builds on). Pure: it reads the hardware state it is given and
 * writes pixels, so the game runtime and the savestate test share it. */
#ifndef KHR_GPU2D_H
#define KHR_GPU2D_H

#include "vram_map.h"

#include <stdint.h>
#include <stdio.h>

#define KHR_SCREEN_W 256
#define KHR_SCREEN_H 192

typedef struct KhrGpuInput {
    const uint8_t *io;      /* the ARM9 I/O registers from 0x04000000 (engine B's at +0x1000) */
    const uint8_t *palette; /* 0x05000000, 2 KB */
    const uint8_t *oam;     /* 0x07000000, 2 KB */
    const KhrVramPages *vram;
    const uint8_t *bank[4]; /* banks A-D, for the VRAM display mode */
    /* The 3D engine's output for BG0: 256x192, per pixel RGB 6-bit each in
     * bits 0-5/8-13/16-21 and the alpha (0-31) in bits 24-28; alpha 0 is
     * transparent. NULL: no 3D image (the layer is transparent). */
    const uint32_t *layer3d;
    /* Engine A's text layers' cells drawn transparent: a bit per cell, cell (cx, cy) of layer l bit
     * l * 4096 + cy * 64 + cx (gfx/elements.h KE_CELLS), what a picture the window draws apart stands
     * for (ui/elements.h khr_ui_left_out_cell_captured). NULL: none. */
    const uint8_t *left_out_cells;
} KhrGpuInput;

/* What an engine keeps from one frame to the next. */
typedef struct KhrGpu2dState {
    uint8_t win_y[2]; /* WIN0/WIN1 vertically active (GBATEK: "DS Window Glitches") */
} KhrGpu2dState;

/* How a pixel of engine A would come out with the 3D (BG0) opaque there,
 * and with it transparent -- so a 3D drawn at a higher resolution can be
 * composed as the 2D engine composes it (khr_gpu2d_recompose). Colours
 * are BGR555, before master brightness. */
enum {
    KHR_2D_3D_HIDDEN = 0, /* the 3D cannot show here: the pixel is `under` either way */
    KHR_2D_3D_TOP = 1,    /* the 3D is the top layer; `other` is the layer below it */
    KHR_2D_3D_SECOND = 2, /* the 3D is the second layer; `other` is the layer above, `effect` the top's */
};
enum {
    KHR_2D_EFFECT_NONE = 0,
    KHR_2D_EFFECT_BLEND = 1,    /* by EVA and EVB */
    KHR_2D_EFFECT_BRIGHTEN = 2, /* by EVY */
    KHR_2D_EFFECT_DARKEN = 3,
};
typedef struct KhrGpu2dComposition {
    uint16_t under;       /* the pixel with the 3D transparent */
    uint16_t other;       /* the layer the 3D pairs with */
    uint8_t role;         /* KHR_2D_3D_* */
    uint8_t alpha_target; /* TOP: the layer below is a second target (a 3D alpha under 31 blends by it) */
    uint8_t effect;       /* KHR_2D_EFFECT_*: what applies otherwise */
    uint8_t unused;
} KhrGpu2dComposition;

/* A frame's blending coefficients and master brightness, per engine. */
typedef struct KhrGpu2dInfo {
    uint8_t eva, evb, evy;
    uint8_t is3d;           /* engine A shows the 3D on BG0 this frame (and is not blanked) */
    uint16_t master_bright; /* MASTER_BRIGHT */
    uint16_t bg0_hofs;      /* the 3D layer's horizontal scroll (over 512 dots) */
    uint16_t backdrop;      /* the backdrop colour (BG palette 0) */
    uint16_t bldcnt;        /* BLDCNT: which layers blend, and how */
} KhrGpu2dInfo;

/* The 2D engine's colour for a pixel whose composition record is `rec`,
 * given the 3D there (BGR555 and alpha 0-31): what compose_line gives. */
uint16_t khr_gpu2d_recompose(const KhrGpu2dComposition *rec, uint16_t color3d, unsigned alpha3d,
                                const KhrGpu2dInfo *info);

/* A composed colour as the screen shows it (0x00RRGGBB): the master
 * brightness applied on the 6-bit intensities. */
uint32_t khr_gpu2d_finish(uint16_t color, const KhrGpu2dInfo *info);

/* Widescreen, engine A: the composition records over `columns` DS pixels, the DS's 256 in the middle,
 * the HUD's pieces (touching 8x8 cells of layers 1-3) moved to the edge of the half they lie in, a
 * piece across the middle staying (docs/RENDERING.md). Filled by khr_gpu2d_frame_ex. */
#define KHR_GPU2D_MAX_COLUMNS 768
#define KHR_GPU2D_MAX_PIECES 64
typedef struct KhrGpu2dPiece {
    uint8_t x0, y0, x1, y1; /* its cells, DS columns and lines / 8 */
    int8_t side;            /* -1 moved left, 0 stays, 1 moved right */
    uint8_t unused[3];
} KhrGpu2dPiece;
typedef struct KhrGpu2dWide {
    int columns;                     /* 256 < columns <= KHR_GPU2D_MAX_COLUMNS, even */
    KhrGpu2dComposition *records; /* columns x 192 */
    int pieces;                      /* what it found, for KHR_TRACE_2D */
    KhrGpu2dPiece piece[KHR_GPU2D_MAX_PIECES];
    int check;      /* also make each record the long way ... */
    int mismatches; /* ... and count those the shortcuts got otherwise */
} KhrGpu2dWide;

/* Renders one engine's frame (0 = A, 1 = B) into `out` as 0x00RRGGBB; if
 * `out555` is not NULL, also as BGR555 (the 6-bit result halved) -- what the
 * savestate test compares with DeSmuME's framebuffer. */
void khr_gpu2d_frame(const KhrGpuInput *in, KhrGpu2dState *state, int engine, uint32_t *out, uint16_t *out555);

/* The same, and when `records` (256x192) is not NULL engine A's
 * composition records where it shows the 3D, when `wide` is not NULL its
 * widescreen records too, and when `info` is not NULL the frame's blending
 * and brightness. */
void khr_gpu2d_frame_ex(const KhrGpuInput *in, KhrGpu2dState *state, int engine, uint32_t *out,
                           uint16_t *out555, KhrGpu2dComposition *records, KhrGpu2dWide *wide,
                           KhrGpu2dInfo *info);

/* Engine A's BG, 3D and OBJ composed as display mode 1 shows them, whatever the display mode, before
 * the master brightness, as BGR555: the display capture's source A. `state` is the windows' state at
 * the frame's start; it is left as it is. */
void khr_gpu2d_graphics(const KhrGpuInput *in, const KhrGpu2dState *state, uint16_t *out555);

/* A frame not drawn (it shows the same as the one before): only what an
 * engine carries into the next frame -- the windows' vertical flags --
 * moves on as if it had been. */
void khr_gpu2d_skip_frame(const KhrGpuInput *in, KhrGpu2dState *state, int engine);

/* A frame's windows' vertical flags per line (WIN0, WIN1), the state moved on over the whole frame as
 * khr_gpu2d_frame moves it: what the GPU compositor (render/khr_gl2d.c) needs of the windows' state. */
void khr_gpu2d_window_lines(const KhrGpuInput *in, KhrGpu2dState *state, int engine, uint8_t flags[KHR_SCREEN_H][2]);

/* What an engine shows, as text (KHR_TRACE_2D): its display control,
 * blending and each BG layer (on or off, kind, priority, scroll), then every
 * OBJ on the screen (not disabled, not parked off it) -- its OAM index,
 * position, size, tiles, palette, priority and mode -- one per line. */
void khr_gpu2d_describe(const KhrGpuInput *in, int engine, FILE *out);

#endif
