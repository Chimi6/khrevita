/* Adapted from khdays-port port/gfx/g3d_interp.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; without khdays-port's model-draw keys (this port's lists key a polygon by its material
 * and its place among that material's), mod models and selection markers. */
/* A picture between two of the game's 3D lists, for frame rates above the game's: the polygons the
 * newer list shares with the older one get their vertices placed between the two at `alpha` (0 the
 * older, 1 the newer), linearly in clip space -- their places, colours and alpha; their texture
 * coordinates are the newer's --; then the list is finished like the game's, so at 1 it is exactly the
 * newer list. A polygon that moved more than an eighth of the view (a cut, a wrong match) is drawn
 * where the newer list has it. Plain C, no shared state (docs/port/render.md, "60 fps"). */
#ifndef KHR_GFX_G3D_INTERP_H
#define KHR_GFX_G3D_INTERP_H

#include "g3d.h"

typedef struct KhrG3dInterp {
    int32_t *slots; /* the older list's polygons by key: index + 1, 0 free */
    int32_t slot_capacity;
    int32_t matched, polygons, jumped; /* the last picture's: placed between, of all, moved too far */
} KhrG3dInterp;

/* The picture at `alpha` between `older` and `newer` into `out`; 0 when there is no memory (`out` then
 * holds the newer list as it is, or nothing). */
int khr_g3d_interpolate(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                        KhrG3dList *out);

/* The same picture given polygon by polygon in drawing order, not as a list: `each` gets a polygon and its vertices (its
 * `first` means nothing), good until it returns. `spare` holds what must wait (the translucent ones). 0: no memory. */
int khr_g3d_interpolate_each(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                             KhrG3dList *spare, void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg),
                             void *arg);

void khr_g3d_interp_free(KhrG3dInterp *work);

#endif
