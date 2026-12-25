/* The HUD and the speech bubbles drawn larger (docs/port/layouts.md "Text and HUD size"): where each part of engine A's
 * 2D, and of the flat 3D under it, stands in the picture, and how large. The picture's pixels are cut into rectangles once,
 * each reading the 2D from its place, so nothing is drawn twice and no pixel is added but those of the plates in the 3D. */
#ifndef KHR_HUDSIZE_H
#define KHR_HUDSIZE_H

#include <stdint.h>

#include "khr_hud.h"

extern int khr_hudsize_hud;  /* the setting: 0 normal, 1 large, 2 extra large */
extern int khr_hudsize_talk; /* the setting: 0 normal, 1 large */

typedef struct {
    float x0, y0, x1, y1;
} KhrRect;

/* What the plan is made for. Pixels are those of the picture the upper screen's shape fills, from its top left. */
typedef struct KhrHudRoom {
    int cols;       /* DS columns drawn beyond the DS's 256 on each side */
    int edges;      /* the HUD stands at the edges: it may grow from there */
    int scene;      /* a talk scene: nothing but bubbles, kept inside the DS's own columns */
    float w, h;     /* pixels */
    int has_map;    /* the minimap's box, which nothing may grow under */
    int has_box;    /* it shows now: the bubbles leave it free too, though it may go back to its normal size for them */
    KhrRect map, map_normal;
} KhrHudRoom;

/* Where a bubble points: the end of its tail (DS dots), from its box of dots; 0 when it has none. */
typedef int (*KhrHudTip)(void *ctx, int x0, int y0, int x1, int y1, float *tx, float *ty);

/* Fills plan->size from the cells (khr_hud_plan's) and, for the parts at the edges, the plan. */
void khr_hudsize_plan(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan, const KhrHudRoom *room, KhrHudTip tip, void *ctx);

/* The picture as rectangles, side by side: `to` in the 2D picture's dots (0 0 256+2*cols 192), `from` the dots of the 2D read
 * there. Returns how many; no more than `most`. */
typedef struct {
    KhrRect to, from;
} KhrHudPiece;
#define KHR_HUDSIZE_PIECES 400
int khr_hudsize_pieces(const KhrHudPlan *plan, KhrHudPiece *out, int most);

/* The flat 3D polygon at (xc, yc) on the DS's screen, which goes with an edge (`to`: KHR_HUD_LEFT or KHR_HUD_RIGHT): its x and
 * y in the picture drawn (256 x 192 over all of it) become x * m[0] + m[1], y * m[2] + m[3]. 0: as they are. */
int khr_hudsize_polygon(const KhrHudPlan *plan, int to, float yc, float m[4]);

/* The minimap's box grown for the setting; `own_place`: it stands where the layout's file has it. */
void khr_hudsize_map(float *x, float *y, float *w, float *h, int own_place, float picture_w, float picture_h);

#endif
