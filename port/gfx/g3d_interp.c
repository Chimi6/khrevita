/* Adapted from khdays-port port/gfx/g3d_interp.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; polygons matched by their material key alone (no model-draw groups, mod models or
 * markers in this port's lists); each polygon placed between and finished in one go, the older list's
 * looked for first where the last one was found. */
/* A picture between two of the game's 3D lists (see g3d_interp.h). */
#include "g3d_interp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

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

/* find_older() for a polygon expected at `*next` (the lists mostly hold the same polygons in the same order, and
 * a key is once in a list): the older list is indexed only when one is not there. `*size` 0: not indexed yet;
 * -1: no memory for the index. */
static int32_t find_older_near(KhrG3dInterp *work, int32_t *size, int32_t *next, const KhrG3dList *older,
                               const KhrG3dPreInfo *info, const KhrG3dPolygon *p)
{
    int32_t i = *next;
    if (i < older->npre && same_key(&older->pre_info[i], info)) {
        const KhrG3dPolygon *q = &older->pre[i];
        *next = i + 1;
        return q->tex != p->tex || q->pltt != p->pltt || ((q->attr ^ p->attr) & ~(0x1fu << 16)) != 0 ? -1 : i;
    }
    if (*size == 0 && (*size = index_older(work, older)) == 0)
        *size = -1;
    if (*size < 0)
        return -1;
    i = find_older(work, *size, older, info, p);
    if (i >= 0)
        *next = i + 1;
    return i;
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
#if defined(__ARM_NEON)
    if (a->word[3] > 0 && b->word[3] > 0) {
        /* the test below in one look (the A9 waits ~20 cycles for each comparison): 1/w to some 16 bits, enough to tell */
        const float32x4_t pa = vcvtq_f32_s32(vld1q_s32(a->word)), pb = vcvtq_f32_s32(vld1q_s32(b->word));
        const float32x2_t w = vzip_f32(vget_high_f32(pb), vget_high_f32(pa)).val[1]; /* b's, a's */
        const float32x2_t e = vrecpe_f32(w), r = vmul_f32(e, vrecps_f32(e, w)), far = vdup_n_f32(64.0f);
        const float32x2_t at = vmul_lane_f32(vget_low_f32(pa), r, 1), from = vmul_lane_f32(vget_low_f32(pb), r, 0);
        const float32x2_t d = vsub_f32(at, from), d2 = vmul_f32(d, d);
        const uint32x2_t near = vand_u32(vcalt_f32(at, far), vclt_f32(vpadd_f32(d2, d2), vdup_n_f32(0.06f)));
        if (vget_lane_u32(vpmin_u32(near, near), 0))
            return 0;
    }
#endif
    if (a->word[3] > 0 && b->word[3] > 0) {
        /* clearly near (most): single precision is enough to tell */
        const float ia = 1.0f / (float)a->word[3], ib = 1.0f / (float)b->word[3];
        const float x = (float)a->word[0] * ia, y = (float)a->word[1] * ia;
        const float dx = x - (float)b->word[0] * ib, dy = y - (float)b->word[1] * ib;
        if (x < 64.0f && x > -64.0f && y < 64.0f && y > -64.0f && dx * dx + dy * dy < 0.06f)
            return 0;
    }
    if (!view_place(a, &ax, &ay) || !view_place(b, &bx, &by))
        return 0;
    if (ax > 1.0 || ax < -1.0 || ay > 1.0 || ay < -1.0 || bx > 1.0 || bx < -1.0 || by > 1.0 || by < -1.0) {
        /* Beside the view, places on its plane run away: a corner of the floor under the camera crosses many views' widths in a step, and
         * its polygon, not placed between while its neighbours were, left a black crack. So the angle between the two as the eye sees them. */
        const double la = sqrt(ax * ax + ay * ay + 1.0), lb = sqrt(bx * bx + by * by + 1.0);
        const double dx = ax / la - bx / lb, dy = ay / la - by / lb, dz = 1.0 / la - 1.0 / lb;
        return dx * dx + dy * dy + dz * dz > FAR;
    }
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

/* `out` = the vertex between a (0) and b (1) at t: place (words 0-3), colour (4-6) and alpha (9); the texture
 * coordinates (7, 8) are b's. */
static void between_vertex(const KhrG3dPreVertex *a, const KhrG3dPreVertex *b, double t, KhrG3dPreVertex *out)
{
    int w;
    if (t == 0.5) {
#if defined(__ARM_NEON)
        /* between_fixed's halves: the floor of the half sum, and one more where the sum is odd and not negative */
        const int32x4_t a0 = vld1q_s32(a->word), b0 = vld1q_s32(b->word);
        const int32x4_t a1 = vld1q_s32(a->word + 4), b1 = vld1q_s32(b->word + 4), one = vdupq_n_s32(1);
        int32x4_t h0 = vhaddq_s32(a0, b0), h1 = vhaddq_s32(a1, b1);
        h0 = vaddq_s32(h0, vbicq_s32(vandq_s32(veorq_s32(a0, b0), one), vshrq_n_s32(h0, 31)));
        h1 = vaddq_s32(h1, vbicq_s32(vandq_s32(veorq_s32(a1, b1), one), vshrq_n_s32(h1, 31)));
        vst1q_s32(out->word, h0);
        vst1q_s32(out->word + 4, h1);
        out->word[7] = b->word[7];
#else
        for (w = 0; w < 7; ++w)
            out->word[w] = between_fixed(a->word[w], b->word[w], t);
        out->word[7] = b->word[7];
#endif
        out->word[8] = b->word[8];
        out->word[9] = between_fixed(a->word[9], b->word[9], t);
        return;
    }
    for (w = 0; w < 10; ++w)
        out->word[w] = w == 7 || w == 8 ? b->word[w] : between_fixed(a->word[w], b->word[w], t);
}

typedef struct Each {
    void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg);
    void *arg;
} Each;

/* A finished polygon given on at once where nothing drawn before it can still come: an opaque one. */
static inline void give(KhrG3dList *out, int32_t *kept, int32_t *kept_verts, const Each *to)
{
    if (out->npolys == *kept)
        return; /* culled */
    if (!out->polys[*kept].translucent) {
        to->each(&out->polys[*kept], &out->verts[out->polys[*kept].first], to->arg);
        out->npolys = *kept;
        out->nverts = *kept_verts;
        return;
    }
    *kept = out->npolys;
    *kept_verts = out->nverts;
}

static inline int interpolate(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                              KhrG3dList *out, const Each *to)
{
    int32_t kept = 0, kept_verts = 0;
    int32_t size = 0, next = 0;
    const double t = alpha < 0.0f ? 0.0 : alpha > 1.0f ? 1.0 : (double)alpha;
    KhrG3dFinish f;
    work->matched = 0;
    work->jumped = 0;
    work->polygons = newer->npre;
    if (!to && (older == NULL || t >= 1.0 || older->npre == 0))
        return khr_g3d_finish(newer, NULL, out);
    khr_g3d_finish_begin(&f, newer, out);
    for (int32_t i = 0; i < newer->npre; ++i) {
        const KhrG3dPolygon *p = &newer->pre[i];
        const KhrG3dPreInfo *info = &newer->pre_info[i];
        const KhrG3dPreVertex *v = &newer->pre_verts[p->first], *from;
        const int32_t j = find_older_near(work, &size, &next, older, info, p);
        KhrG3dPreVertex mid[4];
        int32_t k;
        if (j < 0 || older->pre[j].count != p->count || p->count > 4) {
            khr_g3d_finish_polygon(&f, v, p, info);
            if (to)
                give(out, &kept, &kept_verts, to);
            continue;
        }
        from = &older->pre_verts[older->pre[j].first];
        for (k = 0; k < 4; ++k) { /* the next polygons' */
            __builtin_prefetch((const char *)(v + 8) + 32 * k);
            __builtin_prefetch((const char *)(from + 8) + 32 * k);
        }
        if (moved_far(from, v)) {
            ++work->jumped;
            khr_g3d_finish_polygon(&f, v, p, info);
            if (to)
                give(out, &kept, &kept_verts, to);
            continue;
        }
        ++work->matched;
        for (k = 0; k < p->count; ++k)
            between_vertex(&from[k], &v[k], t, &mid[k]);
        khr_g3d_finish_polygon(&f, mid, p, info);
        if (to)
            give(out, &kept, &kept_verts, to);
    }
    if (!khr_g3d_finish_end(&f))
        return 0;
    for (int32_t i = 0; to && i < out->npolys; ++i)
        to->each(&out->polys[i], &out->verts[out->polys[i].first], to->arg);
    return size >= 0;
}

int khr_g3d_interpolate(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                        KhrG3dList *out)
{
    return interpolate(work, older, newer, alpha, out, NULL);
}

int khr_g3d_interpolate_each(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                             KhrG3dList *spare, void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg),
                             void *arg)
{
    const Each to = {each, arg};
    return interpolate(work, older, newer, alpha, spare, &to);
}

void khr_g3d_interp_free(KhrG3dInterp *work)
{
    free(work->slots);
    memset(work, 0, sizeof(*work));
}
