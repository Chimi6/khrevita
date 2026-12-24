/* Adapted from khdays-port port/gfx/g3d_interp.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; without khdays-port's model-draw keys (this port's lists key a polygon by its material
 * and its place among that material's), mod models and selection markers. */
/* A picture between two of the game's 3D lists, for frame rates above the game's: the polygons the
 * newer list shares with the older one get their vertices placed between the two at `alpha` (0 the
 * older, 1 the newer), linearly in clip space -- their places, colours and alpha; their texture
 * coordinates are the newer's --; then the list is finished like the game's, so at 1 it is exactly the
 * newer list. How the camera moved is worked out from the polygons that both lists have, and what stands still
 * without a (right) partner in the older list is placed by that; at a cut the newer list is drawn as it is. Where
 * the camera's way cannot be told, a polygon that moved more than an eighth of the view is drawn where the newer
 * list has it. Plain C, no shared state (docs/port/render.md, "60 fps"). */
#ifndef KHR_GFX_G3D_INTERP_H
#define KHR_GFX_G3D_INTERP_H

#include "g3d.h"

typedef struct KhrG3dInterp {
    int32_t *slots; /* the older list's polygons by key: index + 1, 0 free */
    int32_t slot_capacity;
    int32_t matched, polygons, jumped; /* the last picture's: placed between, of all, moved too far */
    int32_t *match; /* for each of the newer list's polygons its place in the older list, -1 none */
    uint8_t *how; /* and how each is placed */
    int32_t match_capacity;
    int32_t *taken; /* the older list's polygons: -1 what stood with its own partner */
    void *spots;    /* where the rest of them are */
    uint32_t *stood_by, round; /* the picture (counted) that found it standing */
    void *lone; /* polygons without a partner that go with what they touch */
    int lones;
    int32_t taken_capacity;
    int32_t camera; /* 1: `back` holds, 0: it could not be told, -1: a cut */
    float back[16]; /* what stands still: the older list's clip space from the newer's (rows of 4) */
    int32_t stood;  /* polygons placed by it, having no polygon of their own in the older list */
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

/* The picture halfway in parts, for two threads: the plan by one; then each half of the list (`second`), with a `spare` and an `each` of its own,
 * which gets the opaque polygons; then, both done, the translucent ones of both in drawing order. 0: no memory. */
int khr_g3d_between_plan(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer);
void khr_g3d_between_part(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int second, KhrG3dList *spare,
                          void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg), void *arg);
int khr_g3d_between_end(KhrG3dList *first, const KhrG3dList *second, void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg),
                        void *arg);

void khr_g3d_interp_free(KhrG3dInterp *work);

#endif
