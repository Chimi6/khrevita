/* Adapted from khdays-port port/gfx/g3d_geometry.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; the mod models, character shadows, HUD/marker flags, fades, texture banks, model-draw
 * keys and camera hooks left out; the list shown before the current one kept. The arithmetic
 * (GBATEK's, the choice marked where it leaves the rounding open) is unchanged. */
/* The geometry engine (g3d.h). */
#include "g3d.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON) && !defined(KHR_G3D_NO_NEON)
#include <arm_neon.h>
#define HAVE_NEON 1
int khr_g3d_neon = 1;
#else
#define HAVE_NEON 0
int khr_g3d_neon = 0;
#endif

/* --- Not modelled: said once ------------------------------------------------ */

enum {
    MISSING_TEXGEN_NORMAL = 1u << 0,
    MISSING_TEXGEN_VERTEX = 1u << 1,
    MISSING_BEYOND_DS = 1u << 2,
    MISSING_THIRD_LIST = 1u << 3,
    MISSING_MEMORY = 1u << 4,
};

static void missing(unsigned what, const char *text)
{
    static unsigned said;
    if (!(said & what)) {
        said |= what;
        fprintf(stderr, "g3d: %s\n", text);
    }
}

/* --- Fixed point ------------------------------------------------------------ */

typedef struct Mtx {
    int32_t m[16]; /* row-major, 20.12; vectors are rows: v' = v * M */
} Mtx;

static const Mtx identity = {{0x1000, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0, 0x1000}};

#if HAVE_NEON
/* The fixed-point arithmetic with NEON: the same 64-bit products and sums (wrapping alike), shifted and
 * narrowed as the C casts do (vshrn keeps the low 32 bits of the shifted sum), so the results are the same
 * bits. */
static Mtx mul_neon(const Mtx *a, const Mtx *b)
{
    Mtx r;
    int i;
    const int32x2_t b0l = vld1_s32(&b->m[0]), b0h = vld1_s32(&b->m[2]), b1l = vld1_s32(&b->m[4]),
                    b1h = vld1_s32(&b->m[6]), b2l = vld1_s32(&b->m[8]), b2h = vld1_s32(&b->m[10]),
                    b3l = vld1_s32(&b->m[12]), b3h = vld1_s32(&b->m[14]);
    for (i = 0; i < 4; ++i) {
        const int32_t *ar = &a->m[i * 4];
        int64x2_t lo = vmull_n_s32(b0l, ar[0]), hi = vmull_n_s32(b0h, ar[0]);
        lo = vmlal_n_s32(lo, b1l, ar[1]);
        hi = vmlal_n_s32(hi, b1h, ar[1]);
        lo = vmlal_n_s32(lo, b2l, ar[2]);
        hi = vmlal_n_s32(hi, b2h, ar[2]);
        lo = vmlal_n_s32(lo, b3l, ar[3]);
        hi = vmlal_n_s32(hi, b3h, ar[3]);
        vst1_s32(&r.m[i * 4], vshrn_n_s64(lo, 12));
        vst1_s32(&r.m[i * 4 + 2], vshrn_n_s64(hi, 12));
    }
    return r;
}

/* (x, y, z, 1) * m, the clip matrix's form (the translation row with 12 fractional bits). */
static void transform_neon(const Mtx *m, int32_t x, int32_t y, int32_t z, int32_t *out)
{
    int64x2_t lo = vshll_n_s32(vld1_s32(&m->m[12]), 12), hi = vshll_n_s32(vld1_s32(&m->m[14]), 12);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[0]), x);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[2]), x);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[4]), y);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[6]), y);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[8]), z);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[10]), z);
    vst1_s32(out, vshrn_n_s64(lo, 12));
    vst1_s32(out + 2, vshrn_n_s64(hi, 12));
}
#endif

/* (x, y, z, 1) * m into out[0..3], each >> 12 with the translation row << 12 (the vertex, box and position
 * tests' form). */
static void transform(const Mtx *m, int32_t x, int32_t y, int32_t z, int32_t *out)
{
    int j;
#if HAVE_NEON
    if (khr_g3d_neon) {
        transform_neon(m, x, y, z, out);
        return;
    }
#endif
    for (j = 0; j < 4; ++j)
        out[j] = (int32_t)(((int64_t)x * m->m[j] + (int64_t)y * m->m[4 + j] + (int64_t)z * m->m[8 + j] +
                            ((int64_t)m->m[12 + j] << 12)) >>
                           12);
}

/* a * b */
static Mtx mul(const Mtx *a, const Mtx *b)
{
    Mtx r;
    int i, j, k;
#if HAVE_NEON
    if (khr_g3d_neon)
        return mul_neon(a, b);
#endif
    for (i = 0; i < 4; ++i) {
        for (j = 0; j < 4; ++j) {
            int64_t sum = 0;
            for (k = 0; k < 4; ++k)
                sum += (int64_t)a->m[i * 4 + k] * b->m[k * 4 + j];
            r.m[i * 4 + j] = (int32_t)(sum >> 12);
        }
    }
    return r;
}

static int32_t sext(uint32_t v, int bits)
{
    return (int32_t)(v << (32 - bits)) >> (32 - bits);
}

/* 5-bit to 6-bit, as GBATEK gives it: X*2+1, zero stays zero. */
static int expand5(int c)
{
    return c ? c * 2 + 1 : 0;
}

/* --- State -------------------------------------------------------------------- */

typedef KhrG3dVertex Vertex;
typedef KhrG3dPolygon Polygon;
typedef KhrG3dList List;

/* The horizontal clip factor, in 1/4096 (khr_g3d_set_widen). */
#define WIDEN_ONE 4096

/* The lists: the one being built, those a SwapBuffers closed that no VBlank has shown yet (the DS
 * would hold a second one behind the first), the one shown, and a copy of the one shown before. */
static List lists[4];
static List *building = &lists[0];
static List *closed[2];
static int nclosed;
static List *shown = &lists[1];
static List previous;

/* A vertex in clip space, before clipping. */
typedef struct Clip {
    int32_t x, y, z, w;
    int r, g, b;    /* 6 bits */
    int32_t s, t;   /* 12.4 */
    int32_t unused;
} Clip;
typedef char clip_is_ten_words[sizeof(Clip) == sizeof(KhrG3dPreVertex) ? 1 : -1];

static struct {
    int mode;
    Mtx proj, pos, vec, tex;
    Mtx proj_stack[1], pos_stack[32], vec_stack[32], tex_stack[1];
    int proj_sp, pos_sp, tex_sp;
    int stack_error;
    Mtx clip;
    int clip_dirty;

    uint32_t attr_pending, attr; /* POLYGON_ATTR: set / latched at BEGIN_VTXS */
    uint32_t teximage, pltt;
    int color[3]; /* 5 bits each */
    int32_t raw_s, raw_t, s, t;
    int32_t vx, vy, vz; /* the last vertex (for the partial VTX forms) */
    int prim;           /* BEGIN_VTXS type, -1 outside a list */
    Clip strip[4];
    int strip_count, poly_index;

    int32_t light_vec[4][3], half_vec[4][3];
    int light_color[4][3];
    int diffuse[3], ambient[3], specular[3], emission[3];
    int shininess_on;
    uint8_t shininess[128];

    uint8_t viewport[4];       /* x1, y1, x2, y2 */
    int32_t widen, widen_next; /* the list being built's horizontal clip, the next list's */
    /* the polygons numbered per material (stream_key): open addressing, keys + 1 (0 free), cleared
     * with each list */
    uint32_t *stream_keys, *stream_counts;
    int32_t stream_capacity, stream_used;
    uint32_t swap_params; /* of the last SwapBuffers: the list being built uses them */

    int box_result;
    int32_t pos_result[4];
    int16_t vec_result[3];
    uint32_t irq_mode; /* GXSTAT bits 30-31 */
} g;

/* Parameter words per command; 0 for one that takes none. */
static const int8_t param_count[0x80] = {
    [0x10] = 1,  [0x11] = 0,  [0x12] = 1, [0x13] = 1, [0x14] = 1, [0x15] = 0,  [0x16] = 16, [0x17] = 12,
    [0x18] = 16, [0x19] = 12, [0x1a] = 9, [0x1b] = 3, [0x1c] = 3, [0x20] = 1,  [0x21] = 1,  [0x22] = 1,
    [0x23] = 2,  [0x24] = 1,  [0x25] = 1, [0x26] = 1, [0x27] = 1, [0x28] = 1,  [0x29] = 1,  [0x2a] = 1,
    [0x2b] = 1,  [0x30] = 1,  [0x31] = 1, [0x32] = 1, [0x33] = 1, [0x34] = 32, [0x40] = 1,  [0x41] = 0,
    [0x50] = 1,  [0x60] = 1,  [0x70] = 3, [0x71] = 2, [0x72] = 1,
};

static int valid_command(unsigned c)
{
    return (c >= 0x10 && c <= 0x1c) || (c >= 0x20 && c <= 0x2b) || (c >= 0x30 && c <= 0x34) || c == 0x40 ||
           c == 0x41 || c == 0x50 || c == 0x60 || (c >= 0x70 && c <= 0x72);
}

int khr_g3d_param_count(unsigned command)
{
    return command < 0x80 && valid_command(command) ? param_count[command] : -1;
}

/* A command being gathered from the ports or from packed words. */
static unsigned cur_cmd;
static int cur_have;
static uint32_t cur_params[32];

/* GXFIFO's packed-command unpacking. */
static uint8_t fifo_cmds[4];
static int fifo_ncmds, fifo_index, fifo_left;

/* Recording (khr_g3d_record): the file, the VBlanks left, and whether it starts at the next SwapBuffers. */
static FILE *rec;
static uint32_t rec_left;
static int rec_waiting;
/* the lists shown while recording, hashed (to check that the replay builds the same) */
static uint32_t rec_all = 2166136261u, rec_count, rec_first_serial;
enum { REC_VBLANK = 0x80, REC_STATUS = 0x81, REC_WIDEN = 0x82, REC_RESET = 0x83, REC_SNAPSHOT = 0x84 };
static void rec_put(unsigned kind, int n, const uint32_t *p);

/* --- Lists: memory of their own ------------------------------------------------ */

int khr_g3d_list_reserve(KhrG3dList *l, int32_t polys, int32_t verts)
{
    if (polys > l->poly_capacity) {
        int32_t n = l->poly_capacity > 0 ? l->poly_capacity : KHR_G3D_DS_POLYS;
        Polygon *grown;
        while (n < polys)
            n *= 2;
        grown = (Polygon *)realloc(l->polys, sizeof(Polygon) * (size_t)n);
        if (grown == NULL)
            return 0;
        l->polys = grown;
        l->poly_capacity = n;
    }
    if (verts > l->vert_capacity) {
        int32_t n = l->vert_capacity > 0 ? l->vert_capacity : KHR_G3D_DS_VERTS;
        Vertex *grown;
        while (n < verts)
            n *= 2;
        grown = (Vertex *)realloc(l->verts, sizeof(Vertex) * (size_t)n);
        if (grown == NULL)
            return 0;
        l->verts = grown;
        l->vert_capacity = n;
    }
    return 1;
}

/* Room in `l` for `polys` polygons and `verts` vertices before clipping. */
static int pre_reserve(KhrG3dList *l, int32_t polys, int32_t verts)
{
    if (polys > l->pre_capacity) {
        int32_t n = l->pre_capacity > 0 ? l->pre_capacity : KHR_G3D_DS_POLYS;
        Polygon *grown;
        KhrG3dPreInfo *grown_info;
        while (n < polys)
            n *= 2;
        grown = (Polygon *)realloc(l->pre, sizeof(Polygon) * (size_t)n);
        if (grown == NULL)
            return 0;
        l->pre = grown;
        grown_info = (KhrG3dPreInfo *)realloc(l->pre_info, sizeof(KhrG3dPreInfo) * (size_t)n);
        if (grown_info == NULL)
            return 0;
        l->pre_info = grown_info;
        l->pre_capacity = n;
    }
    if (verts > l->pre_vert_capacity) {
        int32_t n = l->pre_vert_capacity > 0 ? l->pre_vert_capacity : KHR_G3D_DS_VERTS;
        KhrG3dPreVertex *grown;
        while (n < verts)
            n *= 2;
        grown = (KhrG3dPreVertex *)realloc(l->pre_verts, sizeof(KhrG3dPreVertex) * (size_t)n);
        if (grown == NULL)
            return 0;
        l->pre_verts = grown;
        l->pre_vert_capacity = n;
    }
    return 1;
}

int khr_g3d_list_copy(KhrG3dList *to, const KhrG3dList *from)
{
    if (!khr_g3d_list_reserve(to, from->npolys, from->nverts) || !pre_reserve(to, from->npre, from->npre_verts)) {
        to->npolys = to->nverts = to->beyond_ds = 0;
        to->npre = to->npre_verts = 0;
        return 0;
    }
    to->npre = from->npre;
    to->npre_verts = from->npre_verts;
    if (from->npre > 0) {
        memcpy(to->pre, from->pre, sizeof(Polygon) * (size_t)from->npre);
        memcpy(to->pre_info, from->pre_info, sizeof(KhrG3dPreInfo) * (size_t)from->npre);
    }
    if (from->npre_verts > 0)
        memcpy(to->pre_verts, from->pre_verts, sizeof(KhrG3dPreVertex) * (size_t)from->npre_verts);
    to->npolys = from->npolys;
    to->nverts = from->nverts;
    to->swap_params = from->swap_params;
    to->widen = from->widen;
    to->beyond_ds = from->beyond_ds;
    to->serial = from->serial;
    if (from->npolys > 0)
        memcpy(to->polys, from->polys, sizeof(Polygon) * (size_t)from->npolys);
    if (from->nverts > 0)
        memcpy(to->verts, from->verts, sizeof(Vertex) * (size_t)from->nverts);
    return 1;
}

void khr_g3d_list_free(KhrG3dList *l)
{
    free(l->polys);
    free(l->verts);
    free(l->pre);
    free(l->pre_info);
    free(l->pre_verts);
    memset(l, 0, sizeof(*l));
}

/* What the DS's polygon and vertex RAM would hold of the list being built. */
static int32_t ds_polys, ds_verts;

static void clear_list(List *l)
{
    l->npolys = l->nverts = 0;
    l->npre = l->npre_verts = 0;
    l->beyond_ds = 0;
    l->swap_params = 0;
    l->widen = 1.0f;
    l->serial = 0;
}

void khr_g3d_reset(void)
{
    if (rec)
        rec_put(REC_RESET, 0, NULL);
    {
    uint32_t *keys = g.stream_keys, *counts = g.stream_counts;
    int32_t capacity = g.stream_capacity;
    int i;
    memset(&g, 0, sizeof(g));
    g.stream_keys = keys;
    g.stream_counts = counts;
    g.stream_capacity = capacity;
    if (capacity > 0)
        memset(keys, 0, sizeof(uint32_t) * (size_t)capacity);
    g.proj = g.pos = g.vec = g.tex = identity;
    g.clip = identity;
    g.prim = -1;
    g.viewport[2] = 255;
    g.viewport[3] = 191;
    g.widen = g.widen_next = WIDEN_ONE;
    for (i = 0; i < 4; ++i)
        clear_list(&lists[i]);
    clear_list(&previous);
    building = &lists[0];
    shown = &lists[1];
    nclosed = 0;
    ds_polys = ds_verts = 0;
    cur_cmd = 0;
    cur_have = 0;
    fifo_ncmds = fifo_index = fifo_left = 0;
    }
}

/* --- Matrices --------------------------------------------------------------- */

static Mtx *current(void)
{
    switch (g.mode) {
    case 0: return &g.proj;
    case 3: return &g.tex;
    default: return &g.pos;
    }
}

static void set_current(const Mtx *m)
{
    if (g.mode == 0)
        g.proj = *m;
    else if (g.mode == 3)
        g.tex = *m;
    else
        g.pos = *m;
    g.clip_dirty = 1;
}

/* C = M * C, on the current matrix (and in mode 2 the vector matrix too, except for MTX_SCALE). */
static void multiply(const Mtx *m, int is_scale)
{
    Mtx r = mul(m, current());
    set_current(&r);
    if (g.mode == 2 && !is_scale)
        g.vec = mul(m, &g.vec);
}

static void load(const Mtx *m)
{
    set_current(m);
    if (g.mode == 2)
        g.vec = *m;
}

static const Mtx *clip_matrix(void)
{
    if (g.clip_dirty) {
        g.clip = mul(&g.pos, &g.proj);
        g.clip_dirty = 0;
    }
    return &g.clip;
}

static void stack_push(void)
{
    if (g.mode == 0) {
        if (g.proj_sp > 0)
            g.stack_error = 1;
        g.proj_stack[0] = g.proj;
        g.proj_sp = (g.proj_sp + 1) & 1;
    } else if (g.mode == 3) {
        g.tex_stack[0] = g.tex;
        g.tex_sp = (g.tex_sp + 1) & 1;
    } else {
        if (g.pos_sp >= 31)
            g.stack_error = 1;
        g.pos_stack[g.pos_sp & 31] = g.pos;
        g.vec_stack[g.pos_sp & 31] = g.vec;
        g.pos_sp = (g.pos_sp + 1) & 63;
    }
}

static void stack_pop(uint32_t param)
{
    if (g.mode == 0) {
        g.proj_sp = (g.proj_sp - 1) & 1;
        g.proj = g.proj_stack[0];
    } else if (g.mode == 3) {
        g.tex_sp = (g.tex_sp - 1) & 1;
        g.tex = g.tex_stack[0];
    } else {
        g.pos_sp = (g.pos_sp - sext(param, 6)) & 63;
        if (g.pos_sp >= 31)
            g.stack_error = 1;
        g.pos = g.pos_stack[g.pos_sp & 31];
        g.vec = g.vec_stack[g.pos_sp & 31];
    }
    g.clip_dirty = 1;
}

static void stack_store(uint32_t param)
{
    const int n = param & 31;
    if (g.mode == 0) {
        g.proj_stack[0] = g.proj;
    } else if (g.mode == 3) {
        g.tex_stack[0] = g.tex;
    } else {
        if (n == 31)
            g.stack_error = 1;
        g.pos_stack[n] = g.pos;
        g.vec_stack[n] = g.vec;
    }
}

static void stack_restore(uint32_t param)
{
    const int n = param & 31;
    if (g.mode == 0) {
        g.proj = g.proj_stack[0];
    } else if (g.mode == 3) {
        g.tex = g.tex_stack[0];
    } else {
        if (n == 31)
            g.stack_error = 1;
        g.pos = g.pos_stack[n];
        g.vec = g.vec_stack[n];
    }
    g.clip_dirty = 1;
}

/* --- Lighting --------------------------------------------------------------- */

/* A 10-bit vector (1 sign + 9 fractional bits each) as 12 fractional bits, times the vector matrix's
 * upper-left 3x3. */
static void direction(uint32_t packed, int32_t out[3])
{
    const int64_t v[3] = {(int64_t)sext(packed, 10) << 3, (int64_t)sext(packed >> 10, 10) << 3,
                          (int64_t)sext(packed >> 20, 10) << 3};
    int j;
    for (j = 0; j < 3; ++j)
        out[j] = (int32_t)((v[0] * g.vec.m[0 * 4 + j] + v[1] * g.vec.m[1 * 4 + j] + v[2] * g.vec.m[2 * 4 + j]) >> 12);
}

static int32_t dot(const int32_t a[3], const int32_t b[3])
{
    return (int32_t)(((int64_t)a[0] * b[0] + (int64_t)a[1] * b[1] + (int64_t)a[2] * b[2]) >> 12);
}

/* GBATEK's "Internal Operation on Normal Command"; the rounding of each step is not documented and is
 * chosen here. */
static void normal(uint32_t packed)
{
    int32_t n[3];
    int color[3];
    int c, i;
    direction(packed, n);
    if ((g.teximage >> 30) == 2) {
        missing(MISSING_TEXGEN_NORMAL, "texture coordinates from normals (GBATEK's shift; not verified)");
        g.s = (int32_t)((((int64_t)sext(packed, 10) * g.tex.m[0] + (int64_t)sext(packed >> 10, 10) * g.tex.m[4] +
                          (int64_t)sext(packed >> 20, 10) * g.tex.m[8]) >>
                         17) +
                        g.raw_s);
        g.t = (int32_t)((((int64_t)sext(packed, 10) * g.tex.m[1] + (int64_t)sext(packed >> 10, 10) * g.tex.m[5] +
                          (int64_t)sext(packed >> 20, 10) * g.tex.m[9]) >>
                         17) +
                        g.raw_t);
    }
    for (c = 0; c < 3; ++c)
        color[c] = g.emission[c] << 12;
    for (i = 0; i < 4; ++i) {
        int32_t diffuse, shine;
        if (!(g.attr & (1u << i)))
            continue;
        diffuse = -dot(g.light_vec[i], n);
        if (diffuse < 0)
            diffuse = 0;
        shine = -dot(g.half_vec[i], n);
        if (shine < 0)
            shine = 0;
        shine = (int32_t)(((int64_t)shine * shine) >> 12);
        if (shine > 0x1000)
            shine = 0x1000;
        if (g.shininess_on)
            shine = g.shininess[shine >> 5 > 127 ? 127 : shine >> 5] << 4;
        for (c = 0; c < 3; ++c) {
            const int lc = g.light_color[i][c];
            color[c] += (g.specular[c] * lc * shine) >> 5;
            color[c] += (g.diffuse[c] * lc * diffuse) >> 5;
            color[c] += (g.ambient[c] * lc) << 7; /* (a * lc / 32) with 12 fractional bits */
        }
    }
    for (c = 0; c < 3; ++c) {
        int v = color[c] >> 12;
        g.color[c] = v > 31 ? 31 : v;
    }
}

/* --- Polygons --------------------------------------------------------------- */

/* The polygon `in` clipped against one plane of the clip volume: `axis` (0 x, 1 y, 2 z) against +w
 * (`sign` 1) or -w (-1), the x planes at `widen` times w (WIDEN_ONE: the DS's). */
static int clip_plane(const Clip *in, int n, Clip *out, int axis, int sign, int32_t widen)
{
    int m = 0, i;
    for (i = 0; i < n; ++i) {
        const Clip *a = &in[i], *b = &in[(i + 1) % n];
        const int32_t *pa = &a->x, *pb = &b->x;
        const int64_t wa = axis == 0 ? ((int64_t)a->w * widen) >> 12 : a->w;
        const int64_t wb = axis == 0 ? ((int64_t)b->w * widen) >> 12 : b->w;
        const int64_t da = wa - (int64_t)sign * pa[axis]; /* >= 0 inside */
        const int64_t db = wb - (int64_t)sign * pb[axis];
        if (da >= 0)
            out[m++] = *a;
        if ((da >= 0) != (db >= 0)) {
            const double f = (double)da / (double)(da - db);
            Clip c;
            c.x = a->x + (int32_t)llround((b->x - (double)a->x) * f);
            c.y = a->y + (int32_t)llround((b->y - (double)a->y) * f);
            c.z = a->z + (int32_t)llround((b->z - (double)a->z) * f);
            c.w = a->w + (int32_t)llround((b->w - (double)a->w) * f);
            c.r = a->r + (int)lround((b->r - a->r) * f);
            c.g = a->g + (int)lround((b->g - a->g) * f);
            c.b = a->b + (int)lround((b->b - a->b) * f);
            c.s = a->s + (int32_t)llround((b->s - (double)a->s) * f);
            c.t = a->t + (int32_t)llround((b->t - (double)a->t) * f);
            c.unused = 0;
            out[m++] = c;
        }
    }
    return m;
}

static int translucent(uint32_t attr, uint32_t tex)
{
    const unsigned alpha = (attr >> 16) & 31;
    const unsigned format = (tex >> 26) & 7;
    return (alpha > 0 && alpha < 31) || format == 1 || format == 6;
}

/* A polygon's material: its texture, palette and attributes but its alpha (a fade); never 0. */
static uint32_t stream_key(const Polygon *what)
{
    uint32_t h = what->tex * 2654435761u;
    h ^= (what->pltt + 0x9e3779b9u) * 0x85ebca6bu;
    h ^= (what->attr & ~(0x1fu << 16)) * 0xc2b2ae35u;
    h ^= h >> 15;
    return h != 0 ? h : 1u;
}

/* The next place among the polygons of material `key` in the list being built. */
static uint32_t stream_ordinal(uint32_t key)
{
    uint32_t at;
    if (g.stream_used * 2 >= g.stream_capacity) {
        const int32_t n = g.stream_capacity ? g.stream_capacity * 2 : 64;
        uint32_t *keys = (uint32_t *)calloc((size_t)n, sizeof(uint32_t));
        uint32_t *counts = (uint32_t *)calloc((size_t)n, sizeof(uint32_t));
        int32_t i;
        if (keys == NULL || counts == NULL) {
            free(keys);
            free(counts);
            return 0;
        }
        for (i = 0; i < g.stream_capacity; ++i) {
            uint32_t to;
            if (g.stream_keys[i] == 0)
                continue;
            to = g.stream_keys[i] & (uint32_t)(n - 1);
            while (keys[to] != 0)
                to = (to + 1) & (uint32_t)(n - 1);
            keys[to] = g.stream_keys[i];
            counts[to] = g.stream_counts[i];
        }
        free(g.stream_keys);
        free(g.stream_counts);
        g.stream_keys = keys;
        g.stream_counts = counts;
        g.stream_capacity = n;
    }
    at = key & (uint32_t)(g.stream_capacity - 1);
    while (g.stream_keys[at] != 0 && g.stream_keys[at] != key)
        at = (at + 1) & (uint32_t)(g.stream_capacity - 1);
    if (g.stream_keys[at] == 0) {
        g.stream_keys[at] = key;
        g.stream_counts[at] = 0;
        ++g.stream_used;
    }
    return g.stream_counts[at]++;
}

/* The polygon recorded before clipping in the list being built, with its key; what it was drawn with
 * returned (in `spare` when the list's memory is short and it is not recorded). */
static const KhrG3dPreInfo *record_pre(const void *vertices, int n, const Polygon *what, KhrG3dPreInfo *spare)
{
    Polygon *p;
    KhrG3dPreInfo *info;
    if (!pre_reserve(building, building->npre + 1, building->npre_verts + n)) {
        missing(MISSING_MEMORY, "no memory for a list's polygons (the ones that do not fit are left out)");
        memset(spare, 0, sizeof(*spare));
        memcpy(spare->viewport, g.viewport, 4);
        spare->widen = g.widen;
        return spare;
    }
    p = &building->pre[building->npre];
    info = &building->pre_info[building->npre];
    ++building->npre;
    *p = *what;
    p->first = building->npre_verts;
    p->count = n;
    info->occurrence = stream_key(what);
    info->ordinal = stream_ordinal(info->occurrence);
    memcpy(info->viewport, g.viewport, 4);
    info->widen = g.widen;
    memcpy(&building->pre_verts[building->npre_verts], vertices, sizeof(KhrG3dPreVertex) * (size_t)n);
    building->npre_verts += n;
    return info;
}

/* A polygon `v` (n vertices, clip space) into `out`: culled, clipped and through the viewport, with
 * what `in` and `info` say it was drawn with; `ds` the DS's polygon and vertex RAM so far for the
 * list. `report`: the game's own list (said once) -- not a picture made from it. */
static void finish_polygon(List *out, int32_t ds[2], const Clip *v, int n, const Polygon *in,
                           const KhrG3dPreInfo *info, int report)
{
    Clip a[10], b[10];
    int count = n, i, axis;
    Polygon *p;
    double det;
    int front;
    const uint32_t attr = in->attr;
    /* facing: the winding of the first three vertices on screen (y up) */
    det = (double)v[0].x * ((double)v[1].y * v[2].w - (double)v[2].y * v[1].w) -
          (double)v[1].x * ((double)v[0].y * v[2].w - (double)v[2].y * v[0].w) +
          (double)v[2].x * ((double)v[0].y * v[1].w - (double)v[1].y * v[0].w);
    front = det > 0;
    if (det != 0 && ((front && !(attr & 0x80)) || (!front && !(attr & 0x40))))
        return;
    if (!(attr & 0x1000)) { /* far-plane intersecting polygons hidden */
        for (i = 0; i < n; ++i)
            if (v[i].z > v[i].w)
                return;
    }
    memcpy(a, v, sizeof(Clip) * n);
    {
        /* inside every plane (most polygons): clipping would give the same vertices back */
        int inside = 1;
        for (i = 0; i < n && inside; ++i) {
            const int64_t wx = ((int64_t)v[i].w * info->widen) >> 12;
            inside = wx - v[i].x >= 0 && wx + v[i].x >= 0 && (int64_t)v[i].w - v[i].y >= 0 &&
                     (int64_t)v[i].w + v[i].y >= 0 && (int64_t)v[i].w - v[i].z >= 0 && (int64_t)v[i].w + v[i].z >= 0;
        }
        for (axis = 0; axis < 3 && count > 0 && !inside; ++axis) {
            count = clip_plane(a, count, b, axis, 1, info->widen);
            count = clip_plane(b, count, a, axis, -1, info->widen);
        }
    }
    if (count == 0 || (count < 3 && n < 3))
        return;
    if (!khr_g3d_list_reserve(out, out->npolys + 1, out->nverts + count)) {
        if (report)
            missing(MISSING_MEMORY, "no memory for a list's polygons (the ones that do not fit are left out)");
        return;
    }
    p = &out->polys[out->npolys++];
    p->flags = 0;
    /* the DS keeps a polygon while its RAM has room for it, and drops the rest */
    if (ds[0] < KHR_G3D_DS_POLYS && ds[1] + count <= KHR_G3D_DS_VERTS) {
        ++ds[0];
        ds[1] += count;
    } else {
        p->flags |= KHR_G3D_BEYOND_DS;
        ++out->beyond_ds;
        if (report)
            missing(MISSING_BEYOND_DS, "a list holds more than the DS's polygon and vertex RAM: the rest are "
                                       "left out as the DS does");
    }
    p->attr = attr;
    p->tex = in->tex;
    p->pltt = in->pltt;
    p->first = out->nverts;
    p->count = count;
    p->translucent = translucent(attr, in->tex);
    p->ymin = 1e9f;
    p->ymax = -1e9f;
    {
        const float x1 = info->viewport[0], y1 = info->viewport[1];
        const float vw = (float)(info->viewport[2] - info->viewport[0] + 1);
        const float vh = (float)(info->viewport[3] - info->viewport[1] + 1);
        for (i = 0; i < count; ++i) {
            Vertex *o = &out->verts[out->nverts++];
            const float w = a[i].w != 0 ? (float)a[i].w : 1.0f;
            o->x = ((float)a[i].x + w) * vw / (2 * w) + x1;
            o->y = 192.0f - (((float)a[i].y + w) * vh / (2 * w) + y1);
            o->z = (float)a[i].z / w;
            o->w = w;
            o->r = (float)a[i].r;
            o->g = (float)a[i].g;
            o->b = (float)a[i].b;
            o->s = (float)a[i].s;
            o->t = (float)a[i].t;
            o->a = 1.0f;
            if (o->y < p->ymin)
                p->ymin = o->y;
            if (o->y > p->ymax)
                p->ymax = o->y;
        }
    }
}

static void emit_polygon(const Clip *v, int n)
{
    Polygon what;
    KhrG3dPreInfo spare;
    int32_t ds[2] = {ds_polys, ds_verts};
    memset(&what, 0, sizeof(what));
    what.attr = g.attr;
    what.tex = g.teximage;
    what.pltt = g.pltt;
    finish_polygon(building, ds, v, n, &what, record_pre(v, n, &what, &spare), 1);
    ds_polys = ds[0];
    ds_verts = ds[1];
}

static void vertex(int32_t x, int32_t y, int32_t z)
{
    const Mtx *m = clip_matrix();
    Clip c;
    g.vx = x;
    g.vy = y;
    g.vz = z;
    if (g.prim < 0)
        return; /* outside BEGIN_VTXS */
    if ((g.teximage >> 30) == 3) {
        missing(MISSING_TEXGEN_VERTEX, "texture coordinates from vertices (GBATEK's shift; not verified)");
        g.s = (int32_t)((((int64_t)x * g.tex.m[0] + (int64_t)y * g.tex.m[4] + (int64_t)z * g.tex.m[8]) >> 20) +
                        g.raw_s);
        g.t = (int32_t)((((int64_t)x * g.tex.m[1] + (int64_t)y * g.tex.m[5] + (int64_t)z * g.tex.m[9]) >> 20) +
                        g.raw_t);
    }
    transform(m, x, y, z, &c.x);
    c.r = expand5(g.color[0]);
    c.g = expand5(g.color[1]);
    c.b = expand5(g.color[2]);
    c.s = (int16_t)g.s;
    c.t = (int16_t)g.t;
    c.unused = 0;

    g.strip[g.strip_count++] = c;
    switch (g.prim) {
    case 0: /* separate triangles */
        if (g.strip_count == 3) {
            emit_polygon(g.strip, 3);
            g.strip_count = 0;
        }
        break;
    case 1: /* separate quads */
        if (g.strip_count == 4) {
            emit_polygon(g.strip, 4);
            g.strip_count = 0;
        }
        break;
    case 2: /* triangle strip: every second triangle is wound the other way */
        if (g.strip_count == 3) {
            Clip t[3];
            if (g.poly_index & 1) {
                t[0] = g.strip[1];
                t[1] = g.strip[0];
            } else {
                t[0] = g.strip[0];
                t[1] = g.strip[1];
            }
            t[2] = g.strip[2];
            emit_polygon(t, 3);
            ++g.poly_index;
            g.strip[0] = g.strip[1];
            g.strip[1] = g.strip[2];
            g.strip_count = 2;
        }
        break;
    default: /* quad strip: v0 v1 v3 v2 */
        if (g.strip_count == 4) {
            Clip q[4];
            q[0] = g.strip[0];
            q[1] = g.strip[1];
            q[2] = g.strip[3];
            q[3] = g.strip[2];
            emit_polygon(q, 4);
            g.strip[0] = g.strip[2];
            g.strip[1] = g.strip[3];
            g.strip_count = 2;
        }
        break;
    }
}

/* --- Tests ------------------------------------------------------------------ */

static void box_test(const uint32_t *p)
{
    const int32_t x = sext(p[0], 16), y = sext(p[0] >> 16, 16), z = sext(p[1], 16);
    const int32_t w = sext(p[1] >> 16, 16), h = sext(p[2], 16), d = sext(p[2] >> 16, 16);
    const Mtx *m = clip_matrix();
    Clip corner[8];
    static const int faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    int i, f;
    for (i = 0; i < 8; ++i) {
        const int64_t cx = x + ((i & 1) ? w : 0), cy = y + ((i & 2) ? h : 0), cz = z + ((i & 4) ? d : 0);
        memset(&corner[i], 0, sizeof(Clip));
        transform(m, (int32_t)cx, (int32_t)cy, (int32_t)cz, &corner[i].x);
    }
    g.box_result = 0;
    for (f = 0; f < 6 && !g.box_result; ++f) {
        Clip a[10], b[10];
        int count = 4, axis;
        for (i = 0; i < 4; ++i)
            a[i] = corner[faces[f][i]];
        for (axis = 0; axis < 3 && count > 0; ++axis) {
            /* the DS's volume, widened or not: the game reads the result */
            count = clip_plane(a, count, b, axis, 1, WIDEN_ONE);
            count = clip_plane(b, count, a, axis, -1, WIDEN_ONE);
        }
        g.box_result = count > 0;
    }
}

/* --- The lists ------------------------------------------------------------------ */

static int compare_translucent(const void *a, const void *b)
{
    const Polygon *pa = (const Polygon *)a, *pb = (const Polygon *)b;
    if (pa->ymin != pb->ymin)
        return pa->ymin < pb->ymin ? -1 : 1;
    if (pa->ymax != pb->ymax)
        return pa->ymax < pb->ymax ? -1 : 1;
    return pa->first < pb->first ? -1 : pa->first > pb->first; /* as submitted */
}

/* Opaque, then translucent (Y-sorted unless manual). Vertices stay where they are. */
static void into_drawing_order_with(List *l, Polygon **order_, int32_t *order_capacity, int report)
{
    Polygon *order;
    int n = 0, first_translucent, i;
    if (l->npolys == 0)
        return;
    if (l->npolys > *order_capacity) {
        Polygon *grown = (Polygon *)realloc(*order_, sizeof(Polygon) * (size_t)l->npolys);
        if (grown == NULL) {
            if (report)
                missing(MISSING_MEMORY, "no memory for a list's polygons (the ones that do not fit are left out)");
            return; /* left in the order they came */
        }
        *order_ = grown;
        *order_capacity = l->npolys;
    }
    order = *order_;
    for (i = 0; i < l->npolys; ++i)
        if (!l->polys[i].translucent)
            order[n++] = l->polys[i];
    first_translucent = n;
    for (i = 0; i < l->npolys; ++i)
        if (l->polys[i].translucent)
            order[n++] = l->polys[i];
    if (!(l->swap_params & 1)) /* auto-sort by Y */
        qsort(order + first_translucent, (size_t)(n - first_translucent), sizeof(order[0]), compare_translucent);
    memcpy(l->polys, order, sizeof(Polygon) * (size_t)n);
}

static void into_drawing_order(List *l)
{
    static Polygon *order;
    static int32_t order_capacity;
    into_drawing_order_with(l, &order, &order_capacity, 1);
}

int khr_g3d_finish(const KhrG3dList *from, const KhrG3dPreVertex *vertices, KhrG3dList *out)
{
    const KhrG3dPreVertex *source = vertices != NULL ? vertices : from->pre_verts;
    int32_t ds[2] = {0, 0}, i;
    Polygon *order = NULL;
    int32_t order_capacity = 0;
    out->npolys = out->nverts = out->beyond_ds = 0;
    out->npre = out->npre_verts = 0;
    out->swap_params = from->swap_params;
    out->widen = from->widen;
    out->serial = from->serial;
    for (i = 0; i < from->npre; ++i) {
        const Polygon *in = &from->pre[i];
        Clip v[4];
        memcpy(v, &source[in->first], sizeof(KhrG3dPreVertex) * (size_t)in->count);
        finish_polygon(out, ds, v, in->count, in, &from->pre_info[i], 0);
    }
    into_drawing_order_with(out, &order, &order_capacity, 0);
    free(order);
    return out->npolys == 0 || out->polys != NULL;
}

static List *free_list(void)
{
    int i;
    for (i = 0; i < 4; ++i) {
        List *l = &lists[i];
        if (l != building && l != shown && (nclosed < 1 || l != closed[0]) && (nclosed < 2 || l != closed[1]))
            return l;
    }
    return NULL; /* cannot happen: four lists, at most three in use besides */
}

/* SwapBuffers: the list being built is closed, with the parameters of the SwapBuffers before (they
 * apply to the list after them), and the next one starts. The DS holds whatever follows a SwapBuffers
 * until the VBlank; here it goes into the next list at once, which comes to the same picture. */
static uint32_t swaps;
static void rec_snapshot(void);

static void swap_buffers(uint32_t params)
{
    List *l = building;
    l->serial = ++swaps;
    l->swap_params = g.swap_params;
    l->widen = (float)g.widen / WIDEN_ONE;
    into_drawing_order(l);
    if (nclosed == 2) {
        missing(MISSING_THIRD_LIST, "a third SwapBuffers before a VBlank showed the first: the oldest is dropped");
        closed[0] = closed[1];
        nclosed = 1;
    }
    closed[nclosed++] = l;
    building = free_list();
    clear_list(building);
    ds_polys = ds_verts = 0;
    if (g.stream_capacity > 0) {
        memset(g.stream_keys, 0, sizeof(uint32_t) * (size_t)g.stream_capacity);
        g.stream_used = 0;
    }
    /* the DS takes SwapBuffers' bits for the next list: the one this command starts */
    g.swap_params = params & 3;
    g.widen = g.widen_next;
    if (rec && rec_waiting)
        rec_snapshot();
}

uint32_t khr_g3d_swap_count(void)
{
    return swaps;
}

static void rec_vblank(void);

int khr_g3d_vblank(void)
{
    const int recording = rec != NULL && !rec_waiting;
    if (rec)
        rec_vblank();
    if (recording && nclosed > 0 && closed[0]->serial > rec_first_serial) {
        /* the lists the recording replays into, hashed as the replay hashes them (g3d_bench.c) */
        rec_all = (rec_all ^ khr_g3d_list_hash(closed[0])) * 16777619u;
        rec_count++;
    }
    if (recording && !rec)
        fprintf(stderr, "g3d: recorded %u lists, all lists' hash %08x\n", rec_count, rec_all);
    if (nclosed == 0)
        return 0;
    if (shown->serial != 0) {
        /* the list shown becomes the previous one: its memory is handed over, not copied (the old
         * shown list is free from here on, and gets the previous one's memory to build in) */
        List was = previous;
        previous = *shown;
        *shown = was;
    }
    shown = closed[0];
    closed[0] = closed[1];
    --nclosed;
    return 1;
}

const KhrG3dList *khr_g3d_shown(void)
{
    return shown;
}

void khr_g3d_take_shown(KhrG3dList *mine)
{
    List was = *mine;
    *mine = *shown;
    *shown = was; /* what the caller had: from here on stale, and free at the next list's VBlank */
}

const KhrG3dList *khr_g3d_previous(void)
{
    return &previous;
}

void khr_g3d_set_widen(float k)
{
    g.widen_next = (int32_t)lroundf(k * WIDEN_ONE);
    if (rec) {
        const uint32_t w = (uint32_t)g.widen_next;
        rec_put(REC_WIDEN, 1, &w);
    }
}

/* --- Commands ----------------------------------------------------------------- */

void (*khr_g3d_trace)(unsigned command, const uint32_t *params, int count, uint32_t swaps);

void khr_g3d_command(unsigned cmd, const uint32_t *p)
{
    Mtx m;
    int i, r, c;
    if (khr_g3d_trace)
        khr_g3d_trace(cmd, p, valid_command(cmd) ? param_count[cmd] : 0, swaps);
    if (rec && !rec_waiting)
        rec_put(cmd, valid_command(cmd) ? param_count[cmd] : 0, p);
    switch (cmd) {
    case 0x10: g.mode = p[0] & 3; break;
    case 0x11: stack_push(); break;
    case 0x12: stack_pop(p[0]); break;
    case 0x13: stack_store(p[0]); break;
    case 0x14: stack_restore(p[0]); break;
    case 0x15: load(&identity); break;
    case 0x16:
        for (i = 0; i < 16; ++i)
            m.m[i] = (int32_t)p[i];
        load(&m);
        break;
    case 0x17:
    case 0x19:
    case 0x1a:
        m = identity;
        for (r = 0; r < (cmd == 0x1a ? 3 : 4); ++r)
            for (c = 0; c < 3; ++c)
                m.m[r * 4 + c] = (int32_t)p[r * 3 + c];
        if (cmd == 0x17)
            load(&m);
        else
            multiply(&m, 0);
        break;
    case 0x18:
        for (i = 0; i < 16; ++i)
            m.m[i] = (int32_t)p[i];
        multiply(&m, 0);
        break;
    case 0x1b:
        m = identity;
        m.m[0] = (int32_t)p[0];
        m.m[5] = (int32_t)p[1];
        m.m[10] = (int32_t)p[2];
        multiply(&m, 1);
        break;
    case 0x1c:
        m = identity;
        m.m[12] = (int32_t)p[0];
        m.m[13] = (int32_t)p[1];
        m.m[14] = (int32_t)p[2];
        multiply(&m, 0);
        break;
    case 0x20:
        g.color[0] = p[0] & 31;
        g.color[1] = (p[0] >> 5) & 31;
        g.color[2] = (p[0] >> 10) & 31;
        break;
    case 0x21: normal(p[0]); break;
    case 0x22:
        g.raw_s = sext(p[0], 16);
        g.raw_t = sext(p[0] >> 16, 16);
        if ((g.teximage >> 30) == 1) {
            g.s = (int32_t)(((int64_t)g.raw_s * g.tex.m[0] + (int64_t)g.raw_t * g.tex.m[4] + g.tex.m[8] +
                             g.tex.m[12]) >>
                            12);
            g.t = (int32_t)(((int64_t)g.raw_s * g.tex.m[1] + (int64_t)g.raw_t * g.tex.m[5] + g.tex.m[9] +
                             g.tex.m[13]) >>
                            12);
        } else {
            g.s = g.raw_s;
            g.t = g.raw_t;
        }
        break;
    case 0x23: vertex(sext(p[0], 16), sext(p[0] >> 16, 16), sext(p[1], 16)); break;
    case 0x24: vertex(sext(p[0], 10) << 6, sext(p[0] >> 10, 10) << 6, sext(p[0] >> 20, 10) << 6); break;
    case 0x25: vertex(sext(p[0], 16), sext(p[0] >> 16, 16), g.vz); break;
    case 0x26: vertex(sext(p[0], 16), g.vy, sext(p[0] >> 16, 16)); break;
    case 0x27: vertex(g.vx, sext(p[0], 16), sext(p[0] >> 16, 16)); break;
    case 0x28:
        vertex((int16_t)(g.vx + sext(p[0], 10)), (int16_t)(g.vy + sext(p[0] >> 10, 10)),
               (int16_t)(g.vz + sext(p[0] >> 20, 10)));
        break;
    case 0x29: g.attr_pending = p[0]; break;
    case 0x2a: g.teximage = p[0]; break;
    case 0x2b: g.pltt = p[0] & 0x1fff; break;
    case 0x30:
        g.diffuse[0] = p[0] & 31;
        g.diffuse[1] = (p[0] >> 5) & 31;
        g.diffuse[2] = (p[0] >> 10) & 31;
        g.ambient[0] = (p[0] >> 16) & 31;
        g.ambient[1] = (p[0] >> 21) & 31;
        g.ambient[2] = (p[0] >> 26) & 31;
        if (p[0] & 0x8000)
            memcpy(g.color, g.diffuse, sizeof(g.color));
        break;
    case 0x31:
        g.specular[0] = p[0] & 31;
        g.specular[1] = (p[0] >> 5) & 31;
        g.specular[2] = (p[0] >> 10) & 31;
        g.shininess_on = (p[0] >> 15) & 1;
        g.emission[0] = (p[0] >> 16) & 31;
        g.emission[1] = (p[0] >> 21) & 31;
        g.emission[2] = (p[0] >> 26) & 31;
        break;
    case 0x32: {
        const int l = p[0] >> 30;
        direction(p[0], g.light_vec[l]);
        g.half_vec[l][0] = g.light_vec[l][0] / 2;
        g.half_vec[l][1] = g.light_vec[l][1] / 2;
        g.half_vec[l][2] = (g.light_vec[l][2] - 0x1000) / 2;
        break;
    }
    case 0x33: {
        const int l = p[0] >> 30;
        g.light_color[l][0] = p[0] & 31;
        g.light_color[l][1] = (p[0] >> 5) & 31;
        g.light_color[l][2] = (p[0] >> 10) & 31;
        break;
    }
    case 0x34:
        for (i = 0; i < 32; ++i)
            for (c = 0; c < 4; ++c)
                g.shininess[i * 4 + c] = (uint8_t)(p[i] >> (8 * c));
        break;
    case 0x40:
        g.attr = g.attr_pending;
        g.prim = p[0] & 3;
        g.strip_count = 0;
        g.poly_index = 0;
        break;
    case 0x41: break; /* END_VTXS does nothing on the hardware */
    case 0x50: swap_buffers(p[0]); break;
    case 0x60:
        g.viewport[0] = (uint8_t)p[0];
        g.viewport[1] = (uint8_t)(p[0] >> 8);
        g.viewport[2] = (uint8_t)(p[0] >> 16);
        g.viewport[3] = (uint8_t)(p[0] >> 24);
        break;
    case 0x70: box_test(p); break;
    case 0x71: {
        const Mtx *cm = clip_matrix();
        const int64_t x = sext(p[0], 16), y = sext(p[0] >> 16, 16), z = sext(p[1], 16);
        int j;
        g.vx = (int32_t)x;
        g.vy = (int32_t)y;
        g.vz = (int32_t)z;
        for (j = 0; j < 4; ++j)
            g.pos_result[j] =
                (int32_t)((x * cm->m[j] + y * cm->m[4 + j] + z * cm->m[8 + j] + ((int64_t)cm->m[12 + j] << 12)) >> 12);
        break;
    }
    case 0x72: {
        int32_t v[3];
        int j;
        direction(p[0], v);
        for (j = 0; j < 3; ++j)
            g.vec_result[j] = (int16_t)sext((uint32_t)v[j], 13); /* 4-bit sign, 12 fractional */
        break;
    }
    default: break;
    }
}

/* One parameter word for the command `cmd` (or the command itself, for one that takes none). */
static void entry(unsigned cmd, uint32_t param)
{
    if (!valid_command(cmd))
        return; /* invalid commands fetch no parameters (GBATEK) */
    if (param_count[cmd] == 0) {
        khr_g3d_command(cmd, NULL);
        return;
    }
    if (cur_have == 0)
        cur_cmd = cmd;
    cur_params[cur_have++] = param;
    if (cur_have == param_count[cur_cmd]) {
        cur_have = 0;
        khr_g3d_command(cur_cmd, cur_params);
    }
}

/* Moves the packed-command state past commands that take no parameters. */
static void fifo_advance(void)
{
    while (fifo_index < fifo_ncmds) {
        const unsigned cmd = fifo_cmds[fifo_index];
        const int n = valid_command(cmd) ? param_count[cmd] : 0;
        if (n > 0) {
            fifo_left = n;
            return;
        }
        if (cmd != 0)
            entry(cmd, 0);
        ++fifo_index;
    }
    fifo_ncmds = 0;
}

static void fifo_word(uint32_t value)
{
    if (fifo_ncmds == 0) {
        int i;
        for (i = 0; i < 4; ++i)
            fifo_cmds[i] = (uint8_t)(value >> (8 * i));
        fifo_ncmds = 4;
        while (fifo_ncmds > 1 && fifo_cmds[fifo_ncmds - 1] == 0)
            --fifo_ncmds;
        fifo_index = 0;
        fifo_advance();
        return;
    }
    entry(fifo_cmds[fifo_index], value);
    if (--fifo_left == 0) {
        ++fifo_index;
        fifo_advance();
    }
}

void khr_g3d_words(const uint32_t *words, uint32_t count)
{
    uint32_t i;
    for (i = 0; i < count; ++i)
        fifo_word(words[i]);
}

void khr_g3d_port(uint32_t offset, uint32_t value)
{
    entry((offset - 0x400) / 4, value);
}

/* --- What the game reads back ----------------------------------------------------- */

void khr_g3d_status_written(uint32_t value)
{
    if (rec && !rec_waiting)
        rec_put(REC_STATUS, 1, &value);
    if (value & 0x8000) {
        g.stack_error = 0;
        g.proj_sp = 0;
        g.tex_sp = 0;
    }
    g.irq_mode = value & 0xc0000000u;
}

uint32_t khr_g3d_read(uint32_t offset)
{
    if (offset == 0x600) {
        /* GXSTAT: no test or matrix stack busy (bits 0, 14), the box test's result (1), the stack
         * levels (8-12, 13) and error (15), the FIFO empty (16-24 its level, 25 less than half full,
         * 26 empty), the geometry not busy (27), the IRQ mode (30-31) */
        return (uint32_t)g.box_result << 1 | (uint32_t)(g.pos_sp & 31) << 8 | (uint32_t)(g.proj_sp & 1) << 13 |
               (uint32_t)g.stack_error << 15 | 1u << 25 | 1u << 26 | g.irq_mode;
    }
    if (offset == 0x604)
        return (uint32_t)ds_polys | (uint32_t)ds_verts << 16;
    if (offset >= 0x620 && offset < 0x630)
        return (uint32_t)g.pos_result[(offset - 0x620) / 4];
    if (offset >= 0x630 && offset < 0x636) {
        const int i = (offset - 0x630) / 2;
        return (uint16_t)g.vec_result[i] | (i < 2 ? (uint32_t)(uint16_t)g.vec_result[i + 1] << 16 : 0);
    }
    if (offset >= 0x640 && offset < 0x680)
        return (uint32_t)clip_matrix()->m[(offset - 0x640) / 4];
    if (offset >= 0x680 && offset < 0x6a4) {
        const int i = (offset - 0x680) / 4; /* 3x3: rows of the 4x4 */
        return (uint32_t)g.vec.m[(i / 3) * 4 + i % 3];
    }
    return 0;
}

/* --- Recording and replay ------------------------------------------------------------ */

/* A recording: "KG3D", the format (1) and the snapshot's size, then records of a word (the kind: a command
 * number or REC_*, and its word count << 8) and that many words. The snapshot, right after a SwapBuffers,
 * holds the engine's state (`g`, its table pointers left as they are) and the command decoding's. */
typedef struct Snapshot {
    uint32_t swaps;
    uint32_t cur_cmd, cur_have, cur_params[32];
    uint32_t fifo_ncmds, fifo_index, fifo_left;
    uint8_t fifo_cmds[4];
} Snapshot;

#define REC_VERSION 1u

static void rec_put(unsigned kind, int n, const uint32_t *p)
{
    const uint32_t head = (uint32_t)kind | (uint32_t)n << 8;
    fwrite(&head, 4, 1, rec);
    if (n > 0)
        fwrite(p, 4, (size_t)n, rec);
}

static void rec_snapshot(void)
{
    Snapshot s;
    uint32_t head[2];
    memset(&s, 0, sizeof s);
    s.swaps = swaps;
    rec_first_serial = swaps;
    s.cur_cmd = cur_cmd;
    s.cur_have = (uint32_t)cur_have;
    memcpy(s.cur_params, cur_params, sizeof cur_params);
    s.fifo_ncmds = (uint32_t)fifo_ncmds;
    s.fifo_index = (uint32_t)fifo_index;
    s.fifo_left = (uint32_t)fifo_left;
    memcpy(s.fifo_cmds, fifo_cmds, 4);
    head[0] = (uint32_t)sizeof g;
    head[1] = (uint32_t)sizeof s;
    {
        const uint32_t kind = REC_SNAPSHOT | (uint32_t)(((sizeof g + sizeof s + 3) / 4) + 2) << 8;
        fwrite(&kind, 4, 1, rec);
    }
    fwrite(head, 4, 2, rec);
    fwrite(&g, sizeof g, 1, rec);
    fwrite(&s, sizeof s, 1, rec);
    {
        static const uint8_t pad[4];
        fwrite(pad, 1, (4 - (sizeof g + sizeof s) % 4) % 4, rec);
    }
    rec_waiting = 0;
}

static void rec_vblank(void)
{
    if (rec_waiting)
        return;
    rec_put(REC_VBLANK, 0, NULL);
    if (--rec_left == 0) {
        fclose(rec);
        rec = NULL;
        fprintf(stderr, "g3d: recording done\n");
    }
}

int khr_g3d_record(const char *path, uint32_t vblanks)
{
    static const uint32_t head[2] = {0x4433474bu /* "KG3D" */, REC_VERSION};
    if (rec || vblanks == 0)
        return 0;
    rec = fopen(path, "wb");
    if (rec == NULL)
        return 0;
    fwrite(head, 4, 2, rec);
    rec_left = vblanks;
    rec_waiting = 1;
    return 1;
}

int khr_g3d_replay(const void *data, uint32_t size, void (*each)(const KhrG3dList *shown, void *arg), void *arg)
{
    const uint32_t *w = (const uint32_t *)data, *end = w + size / 4;
    int vblanks = 0;
    if (size < 8 || w[0] != 0x4433474bu || w[1] != REC_VERSION)
        return -1;
    w += 2;
    khr_g3d_reset();
    while (w < end) {
        const unsigned kind = *w & 0xff;
        const uint32_t n = *w >> 8;
        const uint32_t *p = w + 1;
        if (p + n > end)
            return -1;
        w = p + n;
        if (kind < 0x80) {
            khr_g3d_command(kind, p);
            continue;
        }
        switch (kind) {
        case REC_VBLANK:
            ++vblanks;
            if (khr_g3d_vblank() && each)
                each(shown, arg);
            break;
        case REC_STATUS: khr_g3d_status_written(p[0]); break;
        case REC_WIDEN: g.widen_next = (int32_t)p[0]; break;
        case REC_RESET: khr_g3d_reset(); break;
        case REC_SNAPSHOT: {
            Snapshot s;
            uint32_t *keys = g.stream_keys, *counts = g.stream_counts;
            int32_t capacity = g.stream_capacity;
            if (n < 2 || p[0] != sizeof g || p[1] != sizeof s)
                return -1;
            memcpy(&g, p + 2, sizeof g);
            memcpy(&s, (const uint8_t *)(p + 2) + sizeof g, sizeof s);
            g.stream_keys = keys;
            g.stream_counts = counts;
            g.stream_capacity = capacity;
            g.stream_used = 0;
            if (capacity > 0)
                memset(keys, 0, sizeof(uint32_t) * (size_t)capacity);
            swaps = s.swaps;
            cur_cmd = s.cur_cmd;
            cur_have = (int)s.cur_have;
            memcpy(cur_params, s.cur_params, sizeof cur_params);
            fifo_ncmds = (int)s.fifo_ncmds;
            fifo_index = (int)s.fifo_index;
            fifo_left = (int)s.fifo_left;
            memcpy(fifo_cmds, s.fifo_cmds, 4);
            break;
        }
        default: return -1;
        }
    }
    return vblanks;
}

static uint32_t hash_bytes(uint32_t h, const void *data, size_t n)
{
    const uint8_t *b = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; ++i)
        h = (h ^ b[i]) * 16777619u;
    return h;
}

uint32_t khr_g3d_list_hash(const KhrG3dList *l)
{
    uint32_t h = 2166136261u;
    h = hash_bytes(h, &l->npolys, sizeof l->npolys);
    h = hash_bytes(h, &l->nverts, sizeof l->nverts);
    h = hash_bytes(h, &l->swap_params, sizeof l->swap_params);
    h = hash_bytes(h, &l->beyond_ds, sizeof l->beyond_ds);
    if (l->npolys > 0)
        h = hash_bytes(h, l->polys, sizeof(Polygon) * (size_t)l->npolys);
    if (l->nverts > 0)
        h = hash_bytes(h, l->verts, sizeof(Vertex) * (size_t)l->nverts);
    h = hash_bytes(h, &l->npre, sizeof l->npre);
    if (l->npre > 0) {
        h = hash_bytes(h, l->pre, sizeof(Polygon) * (size_t)l->npre);
        h = hash_bytes(h, l->pre_info, sizeof(KhrG3dPreInfo) * (size_t)l->npre);
    }
    if (l->npre_verts > 0)
        h = hash_bytes(h, l->pre_verts, sizeof(KhrG3dPreVertex) * (size_t)l->npre_verts);
    return h;
}
