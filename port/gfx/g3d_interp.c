/* Adapted from khdays-port port/gfx/g3d_interp.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; polygons matched by their material key alone (no model-draw groups, mod models or
 * markers in this port's lists); each polygon placed between and finished in one go, the older list's
 * looked for first where the last one was found. */
/* A picture between two of the game's 3D lists (see g3d_interp.h). */
#include "g3d_interp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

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

/* `out` = the vertex between a (0) and b (1) at t: place (words 0-3) and colour (the bytes of word 4); the texture
 * coordinates (word 5) are b's. */
static void between_vertex(const KhrG3dPreVertex *a, const KhrG3dPreVertex *b, double t, KhrG3dPreVertex *out)
{
    int w;
#if defined(__ARM_NEON)
    if (t == 0.5) {
        /* between_fixed's halves: the floor of the half sum, and one more where the sum is odd and not negative */
        const int32x4_t a0 = vld1q_s32(a->word), b0 = vld1q_s32(b->word);
        const int32x2_t a1 = vld1_s32(a->word + 4), b1 = vld1_s32(b->word + 4);
        const uint8x8_t c = vrhadd_u8(vreinterpret_u8_s32(a1), vreinterpret_u8_s32(b1));
        int32x4_t h0 = vhaddq_s32(a0, b0);
        h0 = vaddq_s32(h0, vbicq_s32(vandq_s32(veorq_s32(a0, b0), vdupq_n_s32(1)), vshrq_n_s32(h0, 31)));
        vst1q_s32(out->word, h0);
        vst1_s32(out->word + 4, vbsl_s32(vcreate_u32(0xffffffffu), vreinterpret_s32_u8(c), b1));
        return;
    }
#endif
    for (w = 0; w < 4; ++w)
        out->word[w] = between_fixed(a->word[w], b->word[w], t);
    out->word[4] = 0;
    for (w = 0; w < 24; w += 8)
        out->word[4] |= between_fixed(a->word[4] >> w & 255, b->word[4] >> w & 255, t) << w;
    out->word[5] = b->word[5];
}

/* --- The camera's way from the older list to the newer ----------------------------------------------------------------
 * For all that stands still, clip space (x, y, z, w) of one list is one linear map of the other's, whatever the camera did. Four
 * corners that both lists have give the map; the one that most others agree with is the camera's. With it a polygon needs no partner
 * in the older list. A partner is found by its place among its material's polygons, and that fails in the middle of play: a box that
 * leaves the view shifts all like it by one, and each was drawn between itself and its neighbour. */
#define SAMPLES 160
#define TRIES 40
#define STILL 0.0045f      /* as an angle seen by the eye (a pixel of 256 is 0.008 in the middle) */
#define FAR_OFF 1.4f       /* in the world's units: hardly anything goes that far in a game frame (Sora runs some 0.2, his hands 0.8) */
#define CUT 0.35f          /* the mean way of what stands still, as an angle: more is another camera */

typedef struct Pair {
    float a[4], b[4]; /* the older's, the newer's */
    float weight, upto; /* by its distance: the world lies around, while a body before the camera has more polygons than a room, and goes with it */
} Pair;

static inline void to_floats(const int32_t *v, float *f)
{
#if defined(__ARM_NEON)
    vst1q_f32(f, vcvtq_n_f32_s32(vld1q_s32(v), 12));
#else
    int k;
    for (k = 0; k < 4; ++k)
        f[k] = (float)v[k] * (1.0f / 4096.0f);
#endif
}

static inline void through(const float *m, const float *v, float *out)
{
#if defined(__ARM_NEON)
    const float32x4x4_t c = vld4q_f32(m); /* its columns */
    float32x4_t r = vmulq_n_f32(c.val[0], v[0]);
    r = vmlaq_n_f32(r, c.val[1], v[1]);
    r = vmlaq_n_f32(r, c.val[2], v[2]);
    vst1q_f32(out, vmlaq_n_f32(r, c.val[3], v[3]));
#else
    int k;
    for (k = 0; k < 4; ++k)
        out[k] = m[4 * k] * v[0] + m[4 * k + 1] * v[1] + m[4 * k + 2] * v[2] + m[4 * k + 3] * v[3];
#endif
}

/* `v` in fixed point, to the nearest. */
static inline void to_fixed(const float *v, int32_t *out)
{
#if defined(__ARM_NEON)
    const float32x4_t w = vmulq_n_f32(vld1q_f32(v), 4096.0f);
    const uint32x4_t sign = vandq_u32(vreinterpretq_u32_f32(w), vdupq_n_u32(0x80000000u));
    vst1q_s32(out, vcvtq_s32_f32(vaddq_f32(w, vreinterpretq_f32_u32(vorrq_u32(sign, vreinterpretq_u32_f32(vdupq_n_f32(0.5f)))))));
#else
    int k;
    for (k = 0; k < 4; ++k) {
        const float w = v[k] * 4096.0f;
        out[k] = (int32_t)(w < 0.0f ? w - 0.5f : w + 0.5f);
    }
#endif
}

/* The squared way between two places, and the squared distance from the eye it is seen at. */
static inline float way(const float *p, const float *q, float *from_eye)
{
    const float dx = p[0] - q[0], dy = p[1] - q[1], dw = p[3] - q[3];
    *from_eye = q[0] * q[0] + q[1] * q[1] + q[3] * q[3];
    return dx * dx + dy * dy + dw * dw;
}

/* m = the map with m * from[k] = to[k], four of them (4 x 4 each, a place a row); 0 when they lie in a plane or nearly. */
static int solve(const double from[4][4], const double to[4][4], float *m)
{
    double w[4][8];
    int r, c, k;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c) {
            w[r][c] = from[r][c];
            w[r][4 + c] = to[r][c];
        }
    for (c = 0; c < 4; ++c) {
        int best = c;
        double size = 0.0;
        for (r = c; r < 4; ++r)
            if (fabs(w[r][c]) > fabs(w[best][c]))
                best = r;
        for (k = 0; k < 4; ++k)
            size += fabs(from[k][c]);
        if (fabs(w[best][c]) <= 1e-4 * size || size == 0.0)
            return 0;
        for (k = 0; k < 8; ++k) {
            const double t = w[c][k];
            w[c][k] = w[best][k];
            w[best][k] = t;
        }
        for (r = 0; r < 4; ++r) {
            const double f = r == c ? 0.0 : w[r][c] / w[c][c];
            for (k = c; k < 8 && f != 0.0; ++k)
                w[r][k] -= f * w[c][k];
        }
    }
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c)
            m[4 * c + r] = (float)(w[r][4 + c] / w[r][r]);
    return 1;
}

static int agree(const float *m, const Pair *p)
{
    float at[4], eye;
    const float d = (through(m, p->b, at), way(at, p->a, &eye));
    return d < STILL * STILL * eye;
}

/* The way of what stands still for a polygon of the newer list: its camera's, or the one that was worked out. */
static inline const float *back_of(const KhrG3dInterp *work, const KhrG3dPolygon *p)
{
    return work->known ? &work->back[16 * (p->flags & 0xff)] : work->back;
}

/* a * b, and the inverse of a (0: it has none); rows, vectors are rows. */
static void product(const double *a, const double *b, double *out)
{
    int r, c;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c)
            out[4 * r + c] = a[4 * r] * b[c] + a[4 * r + 1] * b[4 + c] + a[4 * r + 2] * b[8 + c] + a[4 * r + 3] * b[12 + c];
}

static int inverse(const double *a, double *out)
{
    double w[4][8];
    int r, c, k;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c) {
            w[r][c] = a[4 * r + c];
            w[r][4 + c] = r == c;
        }
    for (c = 0; c < 4; ++c) {
        int best = c;
        for (r = c + 1; r < 4; ++r)
            if (fabs(w[r][c]) > fabs(w[best][c]))
                best = r;
        if (fabs(w[best][c]) < 1e-9)
            return 0;
        for (k = 0; k < 8; ++k) {
            const double t = w[c][k];
            w[c][k] = w[best][k];
            w[best][k] = t;
        }
        for (r = 0; r < 4; ++r) {
            const double f = w[r][c] / w[c][c];
            for (k = c; k < 8 && r != c; ++k)
                w[r][k] -= f * w[c][k];
        }
    }
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c)
            out[4 * r + c] = w[r][4 + c] / w[r][r];
    return 1;
}

void khr_g3d_matrix_product(const double *a, const double *b, double *out)
{
    product(a, b, out);
}

int khr_g3d_matrix_inverse(const double *a, double *out)
{
    return inverse(a, out);
}

/* work->back and work->camera from the pairs of polygons in work->match. */
static void find_camera(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer)
{
    static const float same[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    Pair pairs[SAMPLES];
    double from[4][4], to[4][4];
    float m[16], best[16], turned = 0.0f;
    uint32_t dice = 0x2545f491u;
    int n = 0, i, k, r, c, tries, found = 0;
    float all = 0.0f, all_square = 0.0f, most = 0.0f;
    const int32_t step = newer->npre / SAMPLES + 1;
    work->camera = 0;
    for (i = 0; i < newer->npre && n < SAMPLES; i += step) {
        const int32_t j = work->match[i];
        const KhrG3dPreVertex *v = &newer->pre_verts[newer->pre[i].first];
        if (j < 0 || (v[0].word[3] == v[1].word[3] && v[1].word[3] == v[2].word[3]))
            continue; /* (flat on the screen: no camera's) */
        to_floats(v->word, pairs[n].b);
        to_floats(older->pre_verts[older->pre[j].first].word, pairs[n].a);
        {
            const float *b = pairs[n].b, d = sqrtf(b[0] * b[0] + b[1] * b[1] + b[3] * b[3]), w = d < 24.0f ? d : 24.0f;
            pairs[n].weight = w;
            all += w;
            pairs[n].upto = all_square += w * w;
        }
        ++n;
    }
    if (n < 12)
        return;
    for (tries = 0; tries < TRIES && most < all * 0.8f; ++tries) {
        float agreed = 0.0f;
        if (tries == 0) {
            memcpy(m, same, sizeof m); /* the camera stands */
        } else {
            for (k = 0; k < 4; ++k) {
                const Pair *p;
                dice ^= dice << 13;
                dice ^= dice >> 17;
                dice ^= dice << 5;
                {
                    const float at = (float)(dice >> 8) * (1.0f / 16777216.0f) * all_square;
                    int low = 0, high = n - 1;
                    while (low < high) {
                        const int mid = (low + high) / 2;
                        if (pairs[mid].upto > at)
                            high = mid;
                        else
                            low = mid + 1;
                    }
                    p = &pairs[low];
                }
                for (c = 0; c < 4; ++c) {
                    from[k][c] = p->b[c];
                    to[k][c] = p->a[c];
                }
            }
            if (!solve(from, to, m))
                continue;
        }
        for (i = 0; i < n; ++i)
            if (agree(m, &pairs[i]))
                agreed += pairs[i].weight;
        if (agreed > most) {
            most = agreed;
            memcpy(best, m, sizeof best);
        }
    }
    if (most < all * 0.3f)
        return; /* too few agree */
    /* the best map over all that agree, nearer ones counting more (as angles) */
    memset(from, 0, sizeof from);
    memset(to, 0, sizeof to);
    for (i = 0; i < n; ++i) {
        const Pair *p = &pairs[i];
        float eye;
        double weight;
        if (!agree(best, p))
            continue;
        turned += sqrtf(way(p->b, p->a, &eye) / (eye > 1e-6f ? eye : 1e-6f));
        weight = 1.0 / (eye > 1e-3f ? eye : 1e-3f);
        for (r = 0; r < 4; ++r)
            for (c = 0; c < 4; ++c) {
                from[r][c] += weight * p->b[r] * p->b[c];
                to[r][c] += weight * p->b[r] * p->a[c];
            }
        ++found;
    }
    if (turned > CUT * (float)found) {
        work->camera = -1;
        return;
    }
    if (solve(from, to, m)) {
        float agreed = 0.0f;
        for (i = 0; i < n; ++i)
            if (agree(m, &pairs[i]))
                agreed += pairs[i].weight;
        if (agreed >= most * 0.97f)
            memcpy(best, m, sizeof best);
    }
    memcpy(work->back, best, sizeof best);
    work->camera = 1;
}

static void camera_matrices(const KhrG3dCamera *camera, double *view, double *proj)
{
    int r, c;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c) {
            view[4 * r + c] = c < 3 ? camera->view[3 * r + c] / 4096.0 : r == 3;
            proj[4 * r + c] = camera->proj[4 * r + c] / 4096.0;
        }
}

/* `m` as `through` takes it. */
static void to_way(const double *m, float *way_to)
{
    int r, c;
    for (r = 0; r < 4; ++r)
        for (c = 0; c < 4; ++c)
            way_to[4 * r + c] = (float)m[4 * c + r];
}

/* `half` = the motion that, done twice, is the rigid motion `d`: half the turn about the same axis in space, so that a camera that swings round
 * Sora is on its circle halfway, not on the chord. The whole turn's angle; -1: `d` is no such motion, or turns more than some 150 degrees. */
static double half_motion(const double *d, double *half)
{
    double q[4], size, sum[16], back[16];
    int r, c;
    for (r = 0; r < 3; ++r)
        for (c = 0; c < 3; ++c)
            if (fabs(d[4 * r] * d[4 * c] + d[4 * r + 1] * d[4 * c + 1] + d[4 * r + 2] * d[4 * c + 2] - (r == c)) > 0.01)
                return -1.0;
    if (1.0 + d[0] + d[5] + d[10] < 0.25)
        return -1.0;
    q[0] = 1.0 + d[0] + d[5] + d[10]; /* the turn as a quaternion, at some size */
    q[1] = d[6] - d[9];
    q[2] = d[8] - d[2];
    q[3] = d[1] - d[4];
    size = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (r = 0; r < 4; ++r)
        half[r] = q[r] / size;
    q[0] = half[0] + 1.0; /* halfway to it from no turn at all */
    size = sqrt(q[0] * q[0] + half[1] * half[1] + half[2] * half[2] + half[3] * half[3]);
    {
        const double angle = 2.0 * atan2(sqrt(half[1] * half[1] + half[2] * half[2] + half[3] * half[3]), half[0]);
        const double w = q[0] / size, x = half[1] / size, y = half[2] / size, z = half[3] / size;
        const double turn[16] = {1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y), 0,
                                 2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x), 0,
                                 2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y), 0, 0, 0, 0, 1};
        memcpy(half, turn, sizeof turn);
        /* its way, done twice (the second time after the half turn), is d's */
        memcpy(sum, turn, sizeof turn);
        for (r = 0; r < 3; ++r)
            sum[5 * r] += 1.0;
        if (!inverse(sum, back))
            return -1.0;
        for (c = 0; c < 3; ++c)
            half[12 + c] = d[12] * back[c] + d[13] * back[4 + c] + d[14] * back[8 + c];
        return angle;
    }
}

#define SWING_LEAST 0.25 /* the turns in a list that may be a camera swinging, radians: up to 53 degrees seen */
#define SWING_MOST 1.1
#define SHOVE 3.0        /* and the most it moves with less of a turn, in the world's units */
#define ARC 0.035        /* from this turn on halfway is by the cameras: below, the mean of two places is as good (a part in 6,000) and cheaper */

/* Whether a camera that moved by `d` (from the newer eye to the older) is still the same one, however far what it sees went: it swung round something
 * (a fair turn, and the two looks meet before both eyes, at like distances: the R button brings it behind Sora at up to 53 degrees a list) or was
 * shoved a little. What a cut leaves is mostly no turn at all or a large one. */
static int same_shot(const double *d, double angle)
{
    double eye[3], look[3], b, u = 0.0, v, s, t, gap = 0.0;
    int k;
    if (angle > SWING_MOST)
        return 0;
    if (angle < SWING_LEAST) /* only moved: as when a wall pushes it to Sora */
        return angle >= 0.0 && d[12] * d[12] + d[13] * d[13] + d[14] * d[14] < SHOVE * SHOVE;
    for (k = 0; k < 3; ++k) { /* the older eye and its look as the newer one sees them (which looks along -z from 0) */
        eye[k] = -(d[12] * d[4 * k] + d[13] * d[4 * k + 1] + d[14] * d[4 * k + 2]);
        look[k] = -d[4 * k + 2];
        u -= eye[k] * look[k];
    }
    b = -look[2];
    v = eye[2];
    s = (u - b * v) / (1.0 - b * b); /* so far along the older look and the newer they are nearest */
    t = (b * u - v) / (1.0 - b * b);
    for (k = 0; k < 3; ++k) {
        const double apart = eye[k] + s * look[k] + (k == 2 ? t : 0.0);
        gap += apart * apart;
    }
    return s > 0.3 && t > 0.3 && s < 2.5 * t && t < 2.5 * s && sqrt(gap) < 0.1 * (s + t);
}

/* work->back for each of the newer list's cameras from the cameras themselves: back to the eye by the newer list's, and to the older list's
 * place by the camera that drew there what this one draws here (`votes`: how many polygons with partners each two cameras share). Then what stands
 * still is placed exactly, however few polygons there are. 0: the lists do not say (work->known 0). */
static int know_cameras(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer,
                        int32_t votes[KHR_G3D_CAMERAS + 1][KHR_G3D_CAMERAS + 1])
{
    uint8_t there[KHR_G3D_CAMERAS + 1] = {0};
    int32_t most = 0, i;
    int c, k, main = 0, n = 0, same = 0;
    float turned = 0.0f;
    work->known = work->arc = 0;
    for (c = 1; c <= newer->ncameras; ++c) {
        double view[16], proj[16], was_view[16], was_proj[16], no_view[16], no_proj[16], was_no_proj[16];
        double motion[16], m[16], half[16], mid[16], back_half[16], angle;
        double to_older[16]; /* from the newer list's place to the older's */
        int32_t sum = 0;
        int with = 0;
        for (k = 1; k <= older->ncameras; ++k) {
            sum += votes[c][k];
            if (with == 0 || votes[c][k] > votes[c][with])
                with = k;
        }
        if (sum == 0)
            continue; /* (a camera with nothing of the older list: the main one's, below) */
        camera_matrices(&newer->cameras[c - 1], view, proj);
        camera_matrices(&older->cameras[with - 1], was_view, was_proj);
        if (!inverse(view, no_view) || !inverse(proj, no_proj) || !inverse(was_proj, was_no_proj))
            continue;
        product(no_view, was_view, motion); /* from the newer eye to the older */
        product(motion, was_proj, m);
        product(no_proj, m, to_older);
        to_way(to_older, &work->back[16 * c]);
        there[c] = 1;
        angle = half_motion(motion, half);
        if (angle < 0.0) { /* (no motion to halve: the mean of the two places) */
            for (k = 0; k < 16; ++k)
                mid[k] = (to_older[k] + (k % 5 == 0)) / 2.0;
            to_way(mid, &work->halfway[16 * c]);
            if (inverse(to_older, m))
                for (k = 0; k < 16; ++k)
                    mid[k] = (m[k] + (k % 5 == 0)) / 2.0;
            to_way(mid, &work->forth[16 * c]);
        } else {
            for (k = 0; k < 16; ++k)
                mid[k] = (proj[k] + was_proj[k]) / 2.0;
            product(half, mid, m);
            product(no_proj, m, back_half);
            to_way(back_half, &work->halfway[16 * c]);
            inverse(half, m); /* from the older eye it is the same half the other way */
            product(m, mid, back_half);
            product(was_no_proj, back_half, m);
            to_way(m, &work->forth[16 * c]);
        }
        /* the main one shows the most of the world: not what lies flat on the screen */
        if (newer->cameras[c - 1].proj[11] != 0 && sum > most) {
            most = sum;
            main = c;
            work->arc = angle > ARC;
            same = same_shot(motion, angle);
        }
    }
    if (main == 0)
        return 0;
    for (c = 0; c <= newer->ncameras; ++c)
        if (!there[c]) {
            memcpy(&work->back[16 * c], &work->back[16 * main], 16 * sizeof(float));
            memcpy(&work->halfway[16 * c], &work->halfway[16 * main], 16 * sizeof(float));
            memcpy(&work->forth[16 * c], &work->forth[16 * main], 16 * sizeof(float));
        }
    /* another camera altogether? */
    for (i = 0; i < newer->npre; i += newer->npre / SAMPLES + 1) {
        float b[4], at[4], eye, d;
        if ((newer->pre[i].flags & 0xff) != main)
            continue;
        to_floats(newer->pre_verts[newer->pre[i].first].word, b);
        through(work->back, b, at);
        d = way(at, b, &eye);
        turned += sqrtf(d / (eye > 1e-6f ? eye : 1e-6f));
        ++n;
    }
    work->known = 1;
    work->turned = n > 0 ? turned / (float)n : 0.0f;
    work->camera = work->turned > CUT && !same ? -1 : 1;
    return 1;
}

/* The vertex between where it was, had it stood still, and `b`. */
static void between_still(const float *back, const KhrG3dPreVertex *b, double t, KhrG3dPreVertex *out)
{
    float at[4], was[4];
    int32_t stood[4];
    int k;
    to_floats(b->word, at);
    through(back, at, was);
    to_fixed(was, stood);
    *out = *b;
    for (k = 0; k < 4; ++k)
        out->word[k] = between_fixed(stood[k], b->word[k], t);
}

/* The vertex halfway by the cameras' own way: `v` as it stands to the camera halfway, or the middle of two such places. */
static inline void at_halfway(const float *halfway, const int32_t *v, int32_t *out)
{
    float at[4], mid[4];
    to_floats(v, at);
    through(halfway, at, mid);
    to_fixed(mid, out);
}

static inline void moving_halfway(const KhrG3dInterp *work, const KhrG3dPolygon *p, const KhrG3dPreVertex *a, const KhrG3dPreVertex *b,
                                  KhrG3dPreVertex *out)
{
    const int of = p->flags & 0xff;
    float at[4], was[4], now[4];
    int k;
    between_vertex(a, b, 0.5, out);
    if (of == 0)
        return; /* no camera is known: something that lies on the screen */
    to_floats(a->word, at);
    through(&work->forth[16 * of], at, was);
    to_floats(b->word, at);
    through(&work->halfway[16 * of], at, now);
    for (k = 0; k < 4; ++k)
        now[k] = (was[k] + now[k]) * 0.5f;
    to_fixed(now, out->word);
}

/* The vertex halfway (or at t) of what stands still. */
static inline void standing(const KhrG3dInterp *work, const KhrG3dPolygon *p, const KhrG3dPreVertex *v, double t, KhrG3dPreVertex *out)
{
    if (work->arc) {
        *out = *v;
        at_halfway(&work->halfway[16 * (p->flags & 0xff)], v->word, out->word);
    } else {
        between_still(back_of(work, p), v, t, out);
    }
}

/* The squared way of a polygon with this partner, in the world's units. */
static float went(const float *back, const KhrG3dPreVertex *from, const KhrG3dPreVertex *v)
{
    float a[4], b[4], at[4], eye;
    to_floats(v->word, b);
    to_floats(from->word, a);
    through(back, b, at);
    return way(at, a, &eye);
}

/* How each polygon of the newer list is placed (work->how): as the newer list has it, between its partner's place and its own, or as if it
 * had stood still; HELD: it stood where its partner is, so either does; FLAT: it lies on the
 * screen, and goes between the two places there whatever the camera does. */
enum { AS_IS, PARTNER, STOOD, HELD, FLAT };

/* Whether polygon `i` of the newer list stood where polygon `j` of the older one is (`was`: its first and third corners, taken back). */
static inline int stood_at(const KhrG3dList *older, int32_t j, const float was[2][4], const float room[2])
{
    const KhrG3dPreVertex *a = &older->pre_verts[older->pre[j].first];
    float at[4], eye;
    const float w = (float)a[0].word[3] * (1.0f / 4096.0f) - was[0][3];
    if (w * w > room[0])
        return 0;
    to_floats(a[0].word, at);
    if (way(at, was[0], &eye) > room[0])
        return 0;
    to_floats(a[2].word, at);
    return way(at, was[1], &eye) <= room[1];
}

static void taken_back(const float *back, const KhrG3dPreVertex *v, float was[2][4], float room[2]);

/* Whether the polygon beside `i` (of the same material) stood `off` places away too: one alone may lie so by chance (a hand where the other
 * was); a thing that stands is several. */
static int beside_too(const KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int32_t i, int32_t off)
{
    int side;
    for (side = -1; side <= 1; side += 2) {
        const int32_t k = i + side, j = k + off;
        float was[2][4], room[2];
        if (k < 0 || k >= newer->npre || j < 0 || j >= older->npre || newer->pre[k].count > 4 ||
            newer->pre_info[k].occurrence != newer->pre_info[i].occurrence || older->pre_info[j].occurrence != newer->pre_info[i].occurrence)
            continue;
        taken_back(back_of(work, &newer->pre[k]), &newer->pre_verts[newer->pre[k].first], was, room);
        if (stood_at(older, j, was, room))
            return 1;
    }
    return 0;
}

/* Whether a polygon's third corner stood where its partner's was, as its first did: things that turn about a corner, or meet there, share only that. */
static inline int third_too(const float *back, const KhrG3dPreVertex *v, const KhrG3dPreVertex *a)
{
    float b[4], at[4], was[4], eye;
    to_floats(v[2].word, b);
    through(back, b, was);
    to_floats(a[2].word, at);
    eye = was[0] * was[0] + was[1] * was[1] + was[3] * was[3];
    return way(at, was, b) <= STILL * STILL * eye + 1e-5f;
}

static void taken_back(const float *back, const KhrG3dPreVertex *v, float was[2][4], float room[2])
{
    int k;
    for (k = 0; k < 2; ++k) {
        float b[4], eye;
        to_floats(v[2 * k].word, b);
        through(back, b, was[k]);
        way(was[k], was[k], &eye);
        room[k] = STILL * STILL * eye + 1e-5f;
    }
}

#define SOLID 4
#define CHAINS 256
#define STRIDE 4 /* of a run of moving polygons only every so many is looked for among those that stood still, */
#define STRIDE_MOST 32 /* and twice as many after each that was not found: a body of 600 polygons takes some twenty looks */

/* The first corner of a polygon of the older list that did not stand with its own partner: small and side by side, as one look goes over all of its
 * material's (with the polygons themselves a high-poly Sora took the Vita 30 ms a picture, a cache miss or two for each of 60,000). */
typedef struct Spot {
    float x, y, w;
    int32_t j, next; /* the polygon; the next spot of its chain, + 1 */
} Spot;

/* Which polygons stood still, though the older list has another for their partner. Three looks: those that stand with their own partner; of
 * the rest, those that stand where some other polygon of their material was (their partner is shifted: a thing before them came or went);
 * and those whose partner was taken so (they came into the view). What is left moves with its partner. */
static int sort_out(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer)
{
    int32_t heads[CHAINS];
    int32_t i, k, left = 0, off = 0, miss = 0, stride = STRIDE, nspots = 0;
    Spot *const spots = (Spot *)work->spots;
    uint32_t missed_key = 0;
    int32_t held_in = -1, held = 0, solid = -1; /* a model with SOLID polygons in a row that stand is the room's: one corner of the next tells */
    uint8_t in_world[256] = {0}; /* whether a camera (by a polygon's flags) sees the world, in perspective */
    for (k = 0; k < newer->ncameras; ++k)
        in_world[k + 1] = newer->cameras[k].proj[11] != 0;
    ++work->round;
    memset(work->taken, 0, sizeof(int32_t) * (size_t)older->npre); /* -1: stood; else the next of its chain, + 1 */
    for (i = 0; i < newer->npre; ++i) {
        const KhrG3dPolygon *p = &newer->pre[i];
        const KhrG3dPreVertex *v = &newer->pre_verts[p->first];
        const int32_t j = work->match[i];
        float was[2][4], room[2];
        work->how[i] = PARTNER;
        if (p->count > 4) {
            work->how[i] = AS_IS;
        } else if (v[0].word[3] == v[1].word[3] && v[1].word[3] == v[2].word[3]) { /* flat on the screen, not in the world */
            work->how[i] = j >= 0 && !moved_far(&older->pre_verts[work->from[i]], v) ? PARTNER : AS_IS;
            if (j >= 0)
                work->taken[j] = -1;
            if (work->known && in_world[p->flags & 0xff]) {
                /* or in the world, facing the camera (a spark, a prize): it goes on in the world, unless it lies where it lay on the screen */
                const float d = j < 0 ? 1e9f : went(back_of(work, p), &older->pre_verts[work->from[i]], v);
                if (d > FAR_OFF * FAR_OFF && work->how[i] == PARTNER)
                    work->how[i] = FLAT;
                else
                    work->how[i] = d > FAR_OFF * FAR_OFF ? STOOD : PARTNER;
            }
        } else {
            if (j >= 0) {
                /* (its first corner tells: this is its own partner. Most polygons end here, so what comes is asked for early) */
                const KhrG3dPreVertex *a = &older->pre_verts[work->from[i]];
                float b[4], at[4], eye;
                __builtin_prefetch(v + 16);
                __builtin_prefetch(a + 16);
                to_floats(v->word, b);
                through(back_of(work, p), b, was[0]);
                to_floats(a->word, at);
                eye = was[0][0] * was[0][0] + was[0][1] * was[0][1] + was[0][3] * was[0][3];
                if (way(at, was[0], &room[0]) <= STILL * STILL * eye + 1e-5f && (!work->known || KHR_G3D_MODEL_OF(p) == solid || third_too(back_of(work, p), v, a))) {
                    work->taken[j] = -1;
                    work->how[i] = HELD;
                    if (KHR_G3D_MODEL_OF(p) != held_in) {
                        held_in = KHR_G3D_MODEL_OF(p);
                        held = 0;
                    }
                    if (++held == SOLID)
                        solid = held_in;
                    continue;
                }
                held = 0;
                solid = -1;
            }
            work->how[i] = STOOD; /* not known yet, or without a partner */
            ++left;
        }
    }
    if (left == 0)
        return 1;
    memset(heads, 0, sizeof heads);
    for (i = older->npre - 1; i >= 0; --i)
        if (work->taken[i] == 0) {
            const KhrG3dPreVertex *a = &older->pre_verts[older->pre[i].first];
            int32_t *head = &heads[older->pre_info[i].occurrence % CHAINS];
            Spot *spot = &spots[nspots++];
            float at[4];
            to_floats(a->word, at);
            spot->x = at[0];
            spot->y = at[1];
            spot->w = at[3];
            spot->j = i;
            spot->next = *head;
            *head = nspots;
        }
    for (i = 0; i < newer->npre; ++i) {
        const KhrG3dPreVertex *v = &newer->pre_verts[newer->pre[i].first];
        const uint32_t key = newer->pre_info[i].occurrence;
        float was[2][4], room[2];
        int32_t j, found = -1;
        if (work->how[i] != STOOD || work->match[i] < 0)
            continue;
        taken_back(back_of(work, &newer->pre[i]), v, was, room);
        j = i + off;
        if (off != 0 && j >= 0 && j < older->npre && older->pre_info[j].occurrence == key && work->stood_by[j] != work->round &&
            stood_at(older, j, was, room)) {
            found = j;
        } else {
            if (key == missed_key && miss > 0) {
                --miss;
                work->how[i] = PARTNER;
                continue;
            }
            if (key != missed_key)
                stride = STRIDE;
            for (k = heads[key % CHAINS]; k > 0; k = spots[k - 1].next) {
                const Spot *spot = &spots[k - 1];
                const float dw = spot->w - was[0][3], dx = spot->x - was[0][0], dy = spot->y - was[0][1];
                if (dx * dx + dy * dy + dw * dw > room[0])
                    continue;
                j = spot->j;
                if (older->pre_info[j].occurrence == key && work->stood_by[j] != work->round && stood_at(older, j, was, room) &&
                    beside_too(work, older, newer, i, j - i)) {
                    found = j;
                    break;
                }
            }
        }
        if (found < 0) {
            missed_key = key;
            miss = stride - 1;
            stride = stride * 2 < STRIDE_MOST ? stride * 2 : STRIDE_MOST;
            work->how[i] = PARTNER;
            continue;
        }
        off = found - i;
        miss = 0;
        stride = STRIDE;
        work->stood_by[found] = work->round;
        /* those just before it that were passed over */
        for (k = i - 1; k >= 0 && k > i - STRIDE_MOST && k + off >= 0; --k) {
            if (work->how[k] != PARTNER || newer->pre_info[k].occurrence != key || work->match[k] < 0 ||
                older->pre_info[k + off].occurrence != key)
                break;
            taken_back(back_of(work, &newer->pre[k]), &newer->pre_verts[newer->pre[k].first], was, room);
            if (work->stood_by[k + off] == work->round || !stood_at(older, k + off, was, room))
                break;
            work->how[k] = STOOD;
            work->stood_by[k + off] = work->round;
        }
    }
    /* A partner that stood still elsewhere is none; nor is one across the room. A part of a body (a run of one material) goes whole: with its
     * partners when the nearest of them is within reach. */
    for (i = 0; i < newer->npre;) {
        const uint32_t key = newer->pre_info[i].occurrence;
        float nearest = 1e9f;
        int32_t end = i;
        for (; end < newer->npre && newer->pre_info[end].occurrence == key; ++end) {
            const int32_t j = work->match[end];
            float d;
            if (work->how[end] != PARTNER || j < 0 || work->taken[j] == -1)
                continue;
            if (work->stood_by[j] == work->round) {
                work->how[end] = STOOD;
                continue;
            }
            d = went(back_of(work, &newer->pre[end]), &older->pre_verts[work->from[end]], &newer->pre_verts[newer->pre[end].first]);
            nearest = d < nearest ? d : nearest;
            if (d > 9.0f * FAR_OFF * FAR_OFF)
                work->how[end] = STOOD;
        }
        for (; i < end; ++i)
            if (nearest > FAR_OFF * FAR_OFF && work->how[i] == PARTNER && work->match[i] >= 0 && work->taken[work->match[i]] != -1)
                work->how[i] = STOOD;
    }
    return 1;
}

/* Polygons without a partner that touch a moving thing (a shade or a gleam on a body that comes for a frame) go with it: their corners that
 * meet the corners of polygons with partners are placed with those, their other corners by the mean of the same ways. */
#define LONE 96 /* so many at most */

typedef struct Lone {
    int32_t i;
    int met;
    int32_t way[4]; /* the sum of the ways of the corners met */
    int32_t mid[4][4];
    uint8_t has[4];
} Lone;

static Lone *lone_of(const KhrG3dInterp *work, int32_t i)
{
    Lone *l = (Lone *)work->lone;
    int n;
    for (n = 0; n < work->lones; ++n)
        if (l[n].i == i)
            return l[n].met ? &l[n] : NULL;
    return NULL;
}

static void find_lone(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, double t)
{
    enum { TABLE = 1024 };
    int16_t table[TABLE]; /* lone * 4 + corner, + 1 */
    Lone *l;
    int32_t i, k, c, nearest = INT32_MAX, farthest = INT32_MIN;
    int n = 0;
    work->lones = 0;
    if (work->lone == NULL && (work->lone = malloc(LONE * sizeof(Lone))) == NULL)
        return;
    l = (Lone *)work->lone;
    for (i = 0; i < newer->npre && n < LONE; ++i)
        if (work->how[i] == STOOD && work->match[i] < 0) {
            memset(&l[n], 0, sizeof l[n]);
            l[n++].i = i;
        }
    if (n == 0)
        return;
    /* (a corner met has the same place, w too: most vertices are told by that) */
    for (k = 0; k < n; ++k)
        for (c = 0; c < newer->pre[l[k].i].count; ++c) {
            const int32_t w = newer->pre_verts[newer->pre[l[k].i].first + c].word[3];
            nearest = w < nearest ? w : nearest;
            farthest = w > farthest ? w : farthest;
        }
    memset(table, 0, sizeof table);
#define CORNER_AT(w) (((uint32_t)(w)[0] * 2654435761u ^ (uint32_t)(w)[1] * 0x85ebca6bu ^ (uint32_t)(w)[3] * 0xc2b2ae35u) >> 22)
    for (k = 0; k < n; ++k)
        for (c = 0; c < newer->pre[l[k].i].count; ++c) {
            uint32_t h = CORNER_AT(newer->pre_verts[newer->pre[l[k].i].first + c].word);
            while (table[h] != 0)
                h = (h + 1) % TABLE;
            table[h] = (int16_t)(k * 4 + c + 1);
        }
    for (i = 0; i < newer->npre; ++i) {
        const KhrG3dPreVertex *v, *from;
        KhrG3dPreVertex mid, still;
        if ((work->how[i] != PARTNER && work->how[i] != HELD) || work->match[i] < 0)
            continue;
        v = &newer->pre_verts[newer->pre[i].first];
        from = &older->pre_verts[work->from[i]];
        for (c = 0; c < newer->pre[i].count; ++c) {
            uint32_t h;
            if (v[c].word[3] < nearest || v[c].word[3] > farthest)
                continue;
            for (h = CORNER_AT(v[c].word); table[h] != 0; h = (h + 1) % TABLE) {
                Lone *to = &l[(table[h] - 1) / 4];
                const int at = (table[h] - 1) % 4;
                if (to->has[at] || memcmp(newer->pre_verts[newer->pre[to->i].first + at].word, v[c].word, 4 * sizeof(int32_t)) != 0)
                    continue;
                to->has[at] = 1;
                ++to->met;
                if (work->arc)
                    moving_halfway(work, &newer->pre[i], &from[c], &v[c], &mid);
                else
                    between_vertex(&from[c], &v[c], t, &mid);
                /* with the cameras known, its way beside theirs: a corner met by nothing goes that way from where it would stand */
                still = v[c];
                if (work->known)
                    standing(work, &newer->pre[i], &v[c], t, &still);
                for (k = 0; k < 4; ++k) {
                    to->mid[at][k] = mid.word[k];
                    to->way[k] += to->mid[at][k] - still.word[k];
                }
            }
        }
    }
    /* and those that touch only others of them: what one corner has, all that meet there have; the rest go the mean way of their run */
    for (k = 0; k < n; ++k)
        for (c = 0; c < newer->pre[l[k].i].count; ++c) {
            const int32_t *w = newer->pre_verts[newer->pre[l[k].i].first + c].word;
            uint32_t h = CORNER_AT(w);
            for (; table[h] != 0 && !l[k].has[c]; h = (h + 1) % TABLE) {
                const Lone *of = &l[(table[h] - 1) / 4];
                const int at = (table[h] - 1) % 4;
                if (of->has[at] == 1 && memcmp(newer->pre_verts[newer->pre[of->i].first + at].word, w, 4 * sizeof(int32_t)) == 0) {
                    memcpy(l[k].mid[c], of->mid[at], sizeof of->mid[at]);
                    l[k].has[c] = 2;
                }
            }
        }
    for (k = 0; k < n;) {
        int32_t sum[4] = {0, 0, 0, 0}, end = k, met = 0;
        for (; end < n && l[end].i - l[k].i == end - k &&
               (!work->known || KHR_G3D_MODEL_OF(&newer->pre[l[end].i]) == KHR_G3D_MODEL_OF(&newer->pre[l[k].i]));
             ++end) {
            for (c = 0; c < 4; ++c)
                sum[c] += l[end].way[c];
            met += l[end].met;
        }
        for (; k < end; ++k) {
            memcpy(l[k].way, sum, sizeof sum);
            l[k].met = met;
        }
    }
    work->lones = n;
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

/* KHR_TRACE_BETWEEN=1 (checking): corners that meet in the newer list have to meet in the picture between. Counts those in the view that
 * lie more than a pixel of 960 apart there: cracks. */
static int trace_between = -1;
static clock_t trace_from;
static struct Corner {
    int32_t b[4];
    float x, y;
    int used;
} *corners;
static int cracks, cracks_wide;
#define CORNERS 32768

static void corner(const KhrG3dPreVertex *b, const KhrG3dPreVertex *mid)
{
    uint32_t h = (uint32_t)b->word[0] * 2654435761u ^ (uint32_t)b->word[1] * 0x85ebca6bu ^ (uint32_t)b->word[2] * 0xc2b2ae35u ^ (uint32_t)b->word[3];
    float x, y, d;
    int tries;
    if (b->word[3] <= 0 || mid->word[3] <= 0 || abs(b->word[0]) > b->word[3] || abs(b->word[1]) > b->word[3])
        return;
    x = (float)mid->word[0] / (float)mid->word[3] * 480.0f;
    y = (float)mid->word[1] / (float)mid->word[3] * 272.0f;
    h ^= h >> 15;
    for (tries = 0; tries < 64; ++tries, ++h) {
        struct Corner *c = &corners[h % CORNERS];
        if (!c->used) {
            memcpy(c->b, b->word, sizeof c->b);
            c->x = x;
            c->y = y;
            c->used = 1;
            return;
        }
        if (memcmp(c->b, b->word, sizeof c->b) == 0) {
            d = fabsf(c->x - x) + fabsf(c->y - y);
            cracks += d > 1.0f;
            cracks_wide += d > 5.0f;
            return;
        }
    }
}

static int room_for(KhrG3dInterp *work, int32_t older, int32_t newer)
{
    if (work->match_capacity < newer) {
        const int32_t n = newer + newer / 2;
        int32_t *match = (int32_t *)realloc(work->match, sizeof(int32_t) * (size_t)n);
        int32_t *from = (int32_t *)realloc(work->from, sizeof(int32_t) * (size_t)n);
        uint8_t *how = (uint8_t *)realloc(work->how, (size_t)n);
        work->match = match != NULL ? match : work->match;
        work->from = from != NULL ? from : work->from;
        work->how = how != NULL ? how : work->how;
        if (match == NULL || from == NULL || how == NULL)
            return 0;
        work->match_capacity = n;
    }
    if (work->taken_capacity < older) {
        const int32_t n = older + older / 2;
        int32_t *taken = (int32_t *)realloc(work->taken, sizeof(int32_t) * (size_t)n);
        uint32_t *by = (uint32_t *)realloc(work->stood_by, sizeof(uint32_t) * (size_t)n);
        void *spots = realloc(work->spots, sizeof(Spot) * (size_t)n);
        work->taken = taken != NULL ? taken : work->taken;
        work->stood_by = by != NULL ? by : work->stood_by;
        work->spots = spots != NULL ? spots : work->spots;
        if (taken == NULL || by == NULL || spots == NULL)
            return 0;
        work->taken_capacity = n;
        memset(work->stood_by, 0, sizeof(uint32_t) * (size_t)n);
    }
    return 1;
}

int khr_g3d_interp_cameras = -1;

/* What of the newer list goes how (work->match, ->how, ->back, ->lone); 0: no memory. */
static int plan(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, double t)
{
    int32_t size = 0, next = 0;
    int32_t votes[KHR_G3D_CAMERAS + 1][KHR_G3D_CAMERAS + 1];
    work->matched = 0;
    work->jumped = 0;
    work->polygons = newer->npre;
    if (!room_for(work, older->npre, newer->npre))
        return 0;
    if (trace_between < 0)
        trace_between = getenv("KHR_TRACE_BETWEEN") != NULL && (corners = malloc(CORNERS * sizeof *corners)) != NULL;
    if (trace_between) {
        trace_from = clock();
        memset(corners, 0, CORNERS * sizeof *corners);
        cracks = cracks_wide = 0;
    }
    work->stood = 0;
    memset(votes, 0, sizeof votes);
    for (int32_t i = 0; i < newer->npre; ++i) {
        const KhrG3dPolygon *p = &newer->pre[i];
        const int32_t j = find_older_near(work, &size, &next, older, &newer->pre_info[i], p);
        const KhrG3dPolygon *q = &older->pre[j < 0 ? 0 : j];
        __builtin_prefetch(p + 4);
        __builtin_prefetch(&newer->pre_info[i + 8]);
        if (j < 0 || q->count != p->count || p->count > 4) {
            work->match[i] = -1;
            continue;
        }
        __builtin_prefetch(q + 4);
        __builtin_prefetch(&older->pre_info[j + 8]);
        work->match[i] = j;
        work->from[i] = q->first;
        ++votes[p->flags & 0xff][q->flags & 0xff];
    }
    if (khr_g3d_interp_cameras < 0)
        khr_g3d_interp_cameras = getenv("KHR_INTERP_CAMERA") == NULL || atoi(getenv("KHR_INTERP_CAMERA")) != 0;
    work->known = work->arc = 0;
    if (!khr_g3d_interp_cameras || !know_cameras(work, older, newer, votes))
        find_camera(work, older, newer);
    if (t != 0.5)
        work->arc = 0; /* (it knows the way to the middle) */
    if (work->camera > 0 && !sort_out(work, older, newer))
        work->camera = 0;
    work->lones = 0;
    if (work->camera > 0)
        find_lone(work, older, newer, t);
    return size >= 0;
}

/* The vertices of the newer list's polygon `i` between the two lists; how it was placed (AS_IS: `mid` is not written). */
static inline int place_polygon(const KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, double t, int32_t i, KhrG3dPreVertex *mid)
{
    const KhrG3dPolygon *p = &newer->pre[i];
    const KhrG3dPreVertex *v = &newer->pre_verts[p->first], *from;
    const int32_t j = work->match[i];
    int how = work->camera > 0 ? work->how[i] : AS_IS;
    int32_t k;
    from = j < 0 ? NULL : &older->pre_verts[work->from[i]];
    if (work->camera == 0 && p->count <= 4 && from != NULL && !moved_far(from, v))
        how = PARTNER;
    if (how == STOOD || (how == HELD && work->arc)) {
        const Lone *with = j < 0 && work->lones ? lone_of(work, i) : NULL;
        for (k = 0; k < p->count; ++k) {
            int c;
            standing(work, p, &v[k], t, &mid[k]);
            for (c = 0; with != NULL && c < 4; ++c)
                mid[k].word[c] = with->has[k] ? with->mid[k][c] : (work->known ? mid[k].word[c] : v[k].word[c]) + with->way[c] / with->met;
        }
    } else if (how == PARTNER || how == HELD || how == FLAT) {
        const int arc = work->arc && work->camera > 0 && how != FLAT;
        for (k = 0; k < 4; ++k) { /* the next polygons' */
            __builtin_prefetch((const char *)(v + 8) + 32 * k);
            __builtin_prefetch((const char *)(from + 8) + 32 * k);
        }
        for (k = 0; k < p->count; ++k)
            if (arc)
                moving_halfway(work, p, &from[k], &v[k], &mid[k]);
            else
                between_vertex(&from[k], &v[k], t, &mid[k]);
    }
    return how;
}

int khr_g3d_between_vertices(const KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int32_t i, KhrG3dPreVertex *mid)
{
    const KhrG3dPolygon *p = &newer->pre[i];
    const int how = place_polygon(work, older, newer, 0.5, i, mid);
    if (how == AS_IS)
        memcpy(mid, &newer->pre_verts[p->first], sizeof *mid * (size_t)(p->count < 4 ? p->count : 4));
    return how;
}

/* The newer list's polygons from `first` to before `end` placed and finished into `f`; with `to` the opaque ones given on at once and only the
 * translucent ones kept. Two threads may each do a part of one plan. */
static inline void place(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, double t, int32_t first, int32_t end,
                         KhrG3dFinish *f, const Each *to)
{
    int32_t kept = 0, kept_verts = 0, matched = 0, stood = 0, jumped = 0;
    for (int32_t i = first; i < end; ++i) {
        const KhrG3dPolygon *p = &newer->pre[i];
        const KhrG3dPreInfo *info = &newer->pre_info[i];
        const KhrG3dPreVertex *v = &newer->pre_verts[p->first];
        KhrG3dPreVertex mid[4];
        int32_t k;
        const int how = place_polygon(work, older, newer, t, i, mid);
        if (how == AS_IS) {
            jumped += work->match[i] >= 0;
            for (k = 0; trace_between && k < p->count; ++k)
                corner(&v[k], &v[k]);
            khr_g3d_finish_polygon(f, v, p, info);
            if (to)
                give(f->out, &kept, &kept_verts, to);
            continue;
        }
        stood += how == STOOD;
        matched += how == PARTNER || how == HELD || how == FLAT;
        for (k = 0; trace_between && k < p->count; ++k)
            corner(&v[k], &mid[k]);
        khr_g3d_finish_polygon(f, mid, p, info);
        if (to)
            give(f->out, &kept, &kept_verts, to);
    }
    __sync_fetch_and_add(&work->matched, matched);
    __sync_fetch_and_add(&work->stood, stood);
    __sync_fetch_and_add(&work->jumped, jumped);
}

static inline int interpolate(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, float alpha,
                              KhrG3dList *out, const Each *to)
{
    const double t = alpha < 0.0f ? 0.0 : alpha > 1.0f ? 1.0 : (double)alpha;
    KhrG3dFinish f;
    if (!to && (older == NULL || t >= 1.0 || older->npre == 0)) {
        work->matched = work->jumped = 0;
        work->polygons = newer->npre;
        return khr_g3d_finish(newer, NULL, out);
    }
    if (!plan(work, older, newer, t))
        return khr_g3d_finish(newer, NULL, out) && 0;
    khr_g3d_finish_begin(&f, newer, out);
    place(work, older, newer, t, 0, newer->npre, &f, to);
    if (trace_between)
        fprintf(stderr, "between ms %.3f\n", (double)(clock() - trace_from) * 1000.0 / CLOCKS_PER_SEC);
    if (trace_between)
        fprintf(stderr, "between: list %u camera %d polygons %d partners %d stood %d jumped %d cracks %d wide %d\n", (unsigned)newer->serial,
                (int)work->camera, (int)work->polygons, (int)work->matched, (int)work->stood, (int)work->jumped, cracks, cracks_wide);
    if (!khr_g3d_finish_end(&f))
        return 0;
    for (int32_t i = 0; to && i < out->npolys; ++i)
        to->each(&out->polys[i], &out->verts[out->polys[i].first], to->arg);
    return 1;
}

int khr_g3d_between_plan(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer)
{
    return plan(work, older, newer, 0.5);
}

void khr_g3d_between_part(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int second, KhrG3dList *spare,
                          void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg), void *arg)
{
    const Each to = {each, arg};
    const int32_t middle = newer->npre / 2;
    KhrG3dFinish f;
    khr_g3d_finish_begin(&f, newer, spare);
    place(work, older, newer, 0.5, second ? middle : 0, second ? newer->npre : middle, &f, &to);
}

int khr_g3d_between_end(KhrG3dList *first, const KhrG3dList *second, void (*each)(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg),
                        void *arg)
{
    KhrG3dFinish f = {first, {0, 0}};
    int32_t i;
    if (second->npolys > 0) {
        if (!khr_g3d_list_reserve(first, first->npolys + second->npolys, first->nverts + second->nverts))
            return 0;
        memcpy(&first->verts[first->nverts], second->verts, sizeof(KhrG3dVertex) * (size_t)second->nverts);
        for (i = 0; i < second->npolys; ++i) {
            first->polys[first->npolys + i] = second->polys[i];
            first->polys[first->npolys + i].first += first->nverts;
        }
        first->npolys += second->npolys;
        first->nverts += second->nverts;
    }
    if (!khr_g3d_finish_end(&f))
        return 0;
    for (i = 0; i < first->npolys; ++i)
        each(&first->polys[i], &first->verts[first->polys[i].first], arg);
    return 1;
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
    free(work->match);
    free(work->from);
    free(work->how);
    free(work->lone);
    free(work->taken);
    free(work->stood_by);
    free(work->spots);
    memset(work, 0, sizeof(*work));
}
