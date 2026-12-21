/* Adapted from khdays-port port/gfx/g3d_interp.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; polygons matched by their material key alone (no model-draw groups, mod models or
 * markers in this port's lists). */
/* A picture between two of the game's 3D lists (see g3d_interp.h). */
#include "g3d_interp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "../runtime/khr_prof.h"

static uint32_t key_hash(const KhrG3dPreInfo *info)
{
    uint32_t h = info->occurrence * 0x85ebca6bu;
    h ^= info->ordinal * 0xc2b2ae35u;
    return h ^ (h >> 15);
}

static int same_key(const KhrG3dPreInfo *a, const KhrG3dPreInfo *b)
{
    return a->occurrence == b->occurrence && a->ordinal == b->ordinal;
}

/* The older list's polygons in `work->slots`, found by key. */
static int index_older(KhrG3dInterp *work, const KhrG3dList *older)
{
    int32_t size = 64;
    while (size < older->npre * 2)
        size *= 2;
    if (size > work->slot_capacity) {
        int32_t *grown = (int32_t *)realloc(work->slots, sizeof(int32_t) * (size_t)size);
        if (grown == NULL)
            return 0;
        work->slots = grown;
        work->slot_capacity = size;
    }
    memset(work->slots, 0, sizeof(int32_t) * (size_t)size);
    for (int32_t i = 0; i < older->npre; ++i) {
        uint32_t at = key_hash(&older->pre_info[i]) & (uint32_t)(size - 1);
        while (work->slots[at] != 0)
            at = (at + 1) & (uint32_t)(size - 1);
        work->slots[at] = i + 1;
    }
    return size;
}

/* The older list's polygon with `p`'s key, drawn as `p` is -- the same texture, palette and attributes
 * but alpha (a fade) --, or -1. */
static int32_t find_older(const KhrG3dInterp *work, int32_t size, const KhrG3dList *older, const KhrG3dPreInfo *info,
                          const KhrG3dPolygon *p)
{
    uint32_t at = key_hash(info) & (uint32_t)(size - 1);
    while (work->slots[at] != 0) {
        const int32_t i = work->slots[at] - 1;
        const KhrG3dPolygon *q = &older->pre[i];
        if (same_key(&older->pre_info[i], info)) {
            const uint32_t alpha = 0x1fu << 16;
            if (q->tex != p->tex || q->pltt != p->pltt || (q->attr & ~alpha) != (p->attr & ~alpha))
                return -1;
            return i;
        }
        at = (at + 1) & (uint32_t)(size - 1);
    }
    return -1;
}

/* A vertex's place on the view, x/w and y/w (-1..1 the view); 0 when it is behind the eye. */
static int view_place(const KhrG3dPreVertex *v, double *x, double *y)
{
    if (v->word[3] <= 0)
        return 0;
    *x = (double)v->word[0] / (double)v->word[3];
    *y = (double)v->word[1] / (double)v->word[3];
    return 1;
}

#define FAR (0.25 * 0.25) /* an eighth of the view's width (2), squared */

/* Whether a polygon's first vertex moved far between two lists. */
static int moved_far(const KhrG3dPreVertex *a, const KhrG3dPreVertex *b)
{
    double ax, ay, bx, by;
    if (!view_place(a, &ax, &ay) || !view_place(b, &bx, &by))
        return 0;
    return (ax - bx) * (ax - bx) + (ay - by) * (ay - by) > FAR;
}

static int32_t between_fixed(int32_t a, int32_t b, double t)
{
    if (t == 0.5) {
        /* halfway (every 60 fps frame) in integers: llround(a + (b - a) / 2), halves away from zero */
        const int64_t sum = (int64_t)a + (int64_t)b;
        return (int32_t)(sum >= 0 ? (sum + 1) / 2 : (sum - 1) / 2);
    }
    return (int32_t)llround((double)a + ((double)b - (double)a) * t); /* t = 1: b exactly */
}

int khr_g3d_interpolate(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                        KhrG3dList *out)
{
    int32_t size;
    const double t = alpha < 0.0f ? 0.0 : alpha > 1.0f ? 1.0 : (double)alpha;
    work->matched = 0;
    work->jumped = 0;
    work->polygons = newer->npre;
    if (older == NULL || t >= 1.0 || older->npre == 0)
        return khr_g3d_finish(newer, NULL, out);
    if (newer->npre_verts > work->vert_capacity) {
        KhrG3dPreVertex *grown =
            (KhrG3dPreVertex *)realloc(work->verts, sizeof(KhrG3dPreVertex) * (size_t)newer->npre_verts);
        if (grown == NULL) {
            khr_g3d_finish(newer, NULL, out);
            return 0;
        }
        work->verts = grown;
        work->vert_capacity = newer->npre_verts;
    }
    size = index_older(work, older);
    if (size == 0) {
        khr_g3d_finish(newer, NULL, out);
        return 0;
    }
    memcpy(work->verts, newer->pre_verts, sizeof(KhrG3dPreVertex) * (size_t)newer->npre_verts);
    for (int32_t i = 0; i < newer->npre; ++i) {
        const KhrG3dPolygon *p = &newer->pre[i];
        const int32_t j = find_older(work, size, older, &newer->pre_info[i], p);
        const KhrG3dPolygon *q;
        if (j < 0 || (q = &older->pre[j])->count != p->count)
            continue;
        if (moved_far(&older->pre_verts[q->first], &newer->pre_verts[p->first])) {
            ++work->jumped;
            continue;
        }
        ++work->matched;
        for (int32_t k = 0; k < p->count; ++k) {
            const KhrG3dPreVertex *a = &older->pre_verts[q->first + k];
            KhrG3dPreVertex *b = &work->verts[p->first + k];
            /* place (0-3), colour (4-6) and alpha (9); the texture coordinates (7, 8) are the newer's */
            for (int w = 0; w < 10; ++w)
                if (w != 7 && w != 8)
                    b->word[w] = between_fixed(a->word[w], b->word[w], t);
        }
    }
    {
        int ok;
        khr_prof_begin(KHR_PROF_FINISH);
        ok = khr_g3d_finish(newer, work->verts, out);
        khr_prof_end(KHR_PROF_FINISH);
        return ok;
    }
}

void khr_g3d_interp_free(KhrG3dInterp *work)
{
    free(work->verts);
    free(work->slots);
    memset(work, 0, sizeof(*work));
}
