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

/* Not 0 when a component of the vertex q (x y z w) is beyond w, or w is negative: |x|, |y| and |z| (as
 * unsigned, -2^31 too) against w, which an unsigned comparison takes as larger than any when negative. */
static inline uint32x2_t outside_neon(int32x4_t q)
{
    const int32x4_t w = vdupq_lane_s32(vget_high_s32(q), 1);
    const uint32x4_t out = vorrq_u32(vcgtq_u32(vreinterpretq_u32_s32(vabsq_s32(q)), vreinterpretq_u32_s32(w)),
                                     vreinterpretq_u32_s32(vshrq_n_s32(w, 31)));
    return vorr_u32(vget_low_u32(out), vget_high_u32(out));
}

/* outside_neon with the x planes at `widen` (above 1/4096) times w. */
static inline uint32x2_t outside_wide_neon(int32x4_t q, int32_t widen)
{
    const int32x2_t w = vdup_lane_s32(vget_high_s32(q), 1), wx = vqshrn_n_s64(vmull_n_s32(w, widen), 12);
    const int32x4_t to = vcombine_s32(vtrn_s32(wx, w).val[0], w);
    const uint32x4_t out = vorrq_u32(vcgtq_u32(vreinterpretq_u32_s32(vabsq_s32(q)), vreinterpretq_u32_s32(to)),
                                     vreinterpretq_u32_s32(vshrq_n_s32(to, 31)));
    return vorr_u32(vget_low_u32(out), vget_high_u32(out));
}

/* (x, y, z, 1) * m, the clip matrix's form (the translation row with 12 fractional bits). */
static inline int32x4_t transform_neon(const Mtx *m, int32_t x, int32_t y, int32_t z, int32_t *out)
{
    int64x2_t lo = vshll_n_s32(vld1_s32(&m->m[12]), 12), hi = vshll_n_s32(vld1_s32(&m->m[14]), 12);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[0]), x);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[2]), x);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[4]), y);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[6]), y);
    lo = vmlal_n_s32(lo, vld1_s32(&m->m[8]), z);
    hi = vmlal_n_s32(hi, vld1_s32(&m->m[10]), z);
    {
        const int32x4_t q = vcombine_s32(vshrn_n_s64(lo, 12), vshrn_n_s64(hi, 12));
        vst1q_s32(out, q);
        return q;
    }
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

/* A vertex in clip space as the clipping takes it; in the lists and the strip it is a KhrG3dPreVertex. */
typedef KhrG3dPreVertex PreVertex;
typedef struct Clip {
    int32_t x, y, z, w;
    int r, g, b;    /* 6 bits */
    int32_t s, t;   /* 12.4 */
    int32_t unused;
} Clip;

/* The matrices and their stacks: all that the game reads back of the geometry engine depends on (with the tests'
 * results below). There are two: the engine's own (g.m), and the shadow the game's thread keeps when the engine runs on
 * another core ("The shadow" below). */
typedef struct MtxState {
    int mode;
    Mtx proj, pos, vec, tex;
    Mtx proj_stack[1], pos_stack[32], vec_stack[32], tex_stack[1];
    int proj_sp, pos_sp, tex_sp;
    int stack_error;
    Mtx clip;
    int clip_dirty;
} MtxState;

/* The box, position and vector tests' results, and GXSTAT's IRQ mode. */
typedef struct Results {
    int box_result;
    int32_t pos_result[4];
    int16_t vec_result[3];
    uint32_t irq_mode; /* GXSTAT bits 30-31 */
} Results;

/* (a recording holds this struct as it lies: its layout is the format's) */
static struct {
    MtxState m;

    uint32_t attr_pending, attr; /* POLYGON_ATTR: set / latched at BEGIN_VTXS */
    uint32_t teximage, pltt;
    int color[3]; /* 5 bits each */
    int32_t raw_s, raw_t, s, t;
    int32_t vx, vy, vz; /* the last vertex (for the partial VTX forms) */
    int prim;           /* BEGIN_VTXS type, -1 outside a list */
    Clip strip_as_recorded[4]; /* not used any more (`strip`, below) */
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

    Results r;
} g;

/* What each vertex takes and changes, side by side: 7,500 to 15,000 vertices come a list. The strip's vertices stay where they lie (strip[at[i]] is
 * its i-th), so that it moves on without copying them; `out`: whether each is outside the DS's clip volume (0: inside). Kept
 * ready, as they change less often than vertices come: the clip matrix (NULL: ask clip_matrix), the colour (g.color) and the texture coordinates (g.s, g.t) as a
 * PreVertex holds them. */
static struct {
    const Mtx *clip;
    uint32_t color, st;
    int32_t x, y, z; /* the last vertex (for the partial VTX forms) */
    int prim;        /* BEGIN_VTXS type, -1 outside a list */
    int count, polygons;
    uint8_t at[4];
    uint32_t out[4];
    PreVertex strip[4];
} now;

/* to and from `g`, which the recordings hold */
static void now_to_state(void)
{
    g.vx = now.x;
    g.vy = now.y;
    g.vz = now.z;
    g.prim = now.prim;
    g.strip_count = now.count;
    g.poly_index = now.polygons;
}

static inline void color_changed(void)
{
    now.color = (uint32_t)expand5(g.color[0]) | (uint32_t)expand5(g.color[1]) << 8 | (uint32_t)expand5(g.color[2]) << 16;
}

static inline void st_changed(void)
{
    now.st = (uint32_t)(uint16_t)g.s | (uint32_t)g.t << 16;
}

static void now_from_state(void)
{
    now.x = g.vx;
    now.y = g.vy;
    now.z = g.vz;
    now.prim = g.prim;
    now.count = g.strip_count;
    now.polygons = g.poly_index;
    now.clip = NULL;
    color_changed();
    st_changed();
}

/* Parameter words per command; 0 for one that takes none. */
static const uint8_t param_count[256] = {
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

/* The material of the last polygon recorded (record_pre): its key and where the table counts it. */
#define NO_SLOT 0xffffffffu
static struct {
    int known;
    uint32_t attr, tex, pltt, key, slot;
} last_material;

/* The camera the game draws with, for the pictures between two lists (gfx/g3d_interp.c). Before each model it loads the projection, then the view:
 * as the position matrix, or multiplied into the projection. What it loads as the position matrix later is a place in the model. Beside `g`, whose
 * layout is the recordings'. */
static struct {
    KhrG3dCamera now, aside;
    int aside_known;
    int loading; /* the projection was loaded, and no view nor vertex came since */
    int known;   /* `now` holds what the next vertices are drawn with */
    int fresh;   /* `flags` are not yet its (in the list being built) */
    int32_t model, flags;
} camera;

static void camera_command(unsigned cmd, const uint32_t *p)
{
    static const int32_t eye[12] = {0x1000, 0, 0, 0, 0x1000, 0, 0, 0, 0x1000, 0, 0, 0};
    const int mode = g.m.mode;
    if (mode == 0 && cmd == 0x16) {
        memcpy(camera.now.proj, p, sizeof camera.now.proj);
        memcpy(camera.now.view, eye, sizeof eye);
        camera.loading = camera.known = camera.fresh = 1;
        ++camera.model;
    } else if (camera.loading && ((mode == 0 && cmd == 0x19) || ((mode == 1 || mode == 2) && cmd == 0x17))) {
        memcpy(camera.now.view, p, sizeof camera.now.view);
        camera.loading = 0;
    } else if (mode == 0 && (cmd == 0x11 || cmd == 0x13)) { /* set aside to read the position matrix back (a body's joints), and back again */
        camera.aside = camera.now;
        camera.aside_known = camera.known;
    } else if (mode == 0 && (cmd == 0x12 || cmd == 0x14)) {
        camera.now = camera.aside;
        camera.known = camera.aside_known;
        camera.fresh = 1;
    } else if (mode == 0) {
        camera.known = 0; /* some other projection */
        camera.fresh = 1;
    }
}

/* Its place among the cameras of the list being built, as the next polygons' flags. */
static void camera_settle(void)
{
    List *l = building;
    int i = 0;
    camera.loading = camera.fresh = 0;
    if (camera.known) {
        while (i < l->ncameras && memcmp(&l->cameras[i], &camera.now, sizeof camera.now) != 0)
            ++i;
        if (i == l->ncameras && i < KHR_G3D_CAMERAS)
            l->cameras[l->ncameras++] = camera.now;
    } else {
        i = KHR_G3D_CAMERAS;
    }
    camera.flags = camera.model << 8 | (i < KHR_G3D_CAMERAS ? i + 1 : 0);
}

/* Memory about to be written or read, asked for early (the lists are larger than the Vita's caches). */
#define AHEAD(p) __builtin_prefetch((const void *)(p))

/* The words' decoding: a command being gathered from the ports or from packed words, and GXFIFO's unpacking. */
typedef struct Decode {
    unsigned cur_cmd;
    int cur_have;
    uint32_t cur_params[32];
    uint8_t fifo_cmds[4];
    int fifo_ncmds, fifo_index, fifo_left;
} Decode;
static Decode dec;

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
        to->npolys = to->nverts = to->beyond_ds = to->ncameras = 0;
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
    to->ncameras = from->ncameras;
    memcpy(to->cameras, from->cameras, sizeof(KhrG3dCamera) * (size_t)from->ncameras);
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
static int32_t ds_held[2];

static void clear_list(List *l)
{
    l->npolys = l->nverts = 0;
    l->npre = l->npre_verts = 0;
    l->beyond_ds = 0;
    l->swap_params = 0;
    l->widen = 1.0f;
    l->serial = 0;
    l->ncameras = 0;
}

/* What saves copies and products, beside each MtxState (whose layout is the recordings'): a game's models restore a place of
 * the stack for every few vertices (up to 1,500 times a list), mostly one of a handful. The position and vector matrices
 * then stay where they lie in the stack, and the clip matrix of each place is kept until the place or the projection
 * changes. */
typedef struct Places {
    int at;       /* the stack's place the position and vector matrices are; -1: s->pos and s->vec */
    uint32_t has; /* bit n: clip[n] is place n's */
    Mtx clip[32];
} Places;
static Places places_g, places_shadow;

void khr_g3d_reset(void)
{
    uint32_t *keys = g.stream_keys, *counts = g.stream_counts;
    int32_t capacity = g.stream_capacity;
    int i;
    if (rec)
        rec_put(REC_RESET, 0, NULL);
    memset(&g, 0, sizeof(g));
    g.stream_keys = keys;
    g.stream_counts = counts;
    g.stream_capacity = capacity;
    if (capacity > 0)
        memset(keys, 0, sizeof(uint32_t) * (size_t)capacity);
    g.m.proj = g.m.pos = g.m.vec = g.m.tex = identity;
    g.m.clip = identity;
    places_g.at = -1;
    places_g.has = 0;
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
    ds_held[0] = ds_held[1] = 0;
    memset(&dec, 0, sizeof dec);
    last_material.known = 0;
    memset(&camera, 0, sizeof camera);
    camera.fresh = 1;
    now_from_state();
}

/* --- Matrices --------------------------------------------------------------- */

static inline Places *places_of(const MtxState *s)
{
    return s == &g.m ? &places_g : &places_shadow;
}

static inline const Mtx *pos_matrix(const MtxState *s)
{
    const int at = places_of(s)->at;
    return at >= 0 ? &s->pos_stack[at] : &s->pos;
}

static inline const Mtx *vec_matrix(const MtxState *s)
{
    const int at = places_of(s)->at;
    return at >= 0 ? &s->vec_stack[at] : &s->vec;
}

/* The state as its struct says it, with nothing left in the stack (to be copied or written). */
static void places_settle(MtxState *s)
{
    Places *const l = places_of(s);
    if (l->at >= 0) {
        s->pos = s->pos_stack[l->at];
        s->vec = s->vec_stack[l->at];
    }
    s->clip_dirty |= l->at >= 0;
    l->at = -1;
    l->has = 0;
}

/* The current matrix, and with a vector matrix `vec` that one too, set anew. */
static void set_current(MtxState *s, const Mtx *m, const Mtx *vec)
{
    if (s->mode == 0) {
        s->proj = *m;
        places_of(s)->has = 0;
    } else if (s->mode == 3) {
        s->tex = *m;
        return; /* not in the clip matrix */
    } else {
        if (vec)
            s->vec = *vec;
        else if (places_of(s)->at >= 0)
            s->vec = *vec_matrix(s);
        s->pos = *m;
        places_of(s)->at = -1;
    }
    s->clip_dirty = 1;
}

/* C = M * C, on the current matrix (and in mode 2 the vector matrix too, except for MTX_SCALE). */
static void multiply(MtxState *s, const Mtx *m, int is_scale)
{
    const Mtx r = mul(m, s->mode == 0 ? &s->proj : s->mode == 3 ? &s->tex : pos_matrix(s));
    if (s->mode == 2 && !is_scale) {
        const Mtx v = mul(m, vec_matrix(s));
        set_current(s, &r, &v);
    } else {
        set_current(s, &r, NULL);
    }
}

static void load(MtxState *s, const Mtx *m)
{
    set_current(s, m, s->mode == 2 ? m : NULL);
}

static const Mtx *clip_matrix(MtxState *s)
{
    Places *const l = places_of(s);
    if (l->at >= 0) {
        if (!(l->has >> l->at & 1)) {
            l->clip[l->at] = mul(&s->pos_stack[l->at], &s->proj);
            l->has |= 1u << l->at;
        }
        return &l->clip[l->at];
    }
    if (s->clip_dirty) {
        s->clip = mul(&s->pos, &s->proj);
        s->clip_dirty = 0;
    }
    return &s->clip;
}

/* The position and vector matrices into the stack's place `n`; from there. */
static void place_store(MtxState *s, int n)
{
    Places *const l = places_of(s);
    if (l->at == n)
        return;
    s->pos_stack[n] = *pos_matrix(s);
    s->vec_stack[n] = *vec_matrix(s);
    l->has &= ~(1u << n);
}

static void place_restore(MtxState *s, int n)
{
    places_of(s)->at = n;
    s->clip_dirty = 1;
}

static void stack_push(MtxState *s)
{
    if (s->mode == 0) {
        if (s->proj_sp > 0)
            s->stack_error = 1;
        s->proj_stack[0] = s->proj;
        s->proj_sp = (s->proj_sp + 1) & 1;
    } else if (s->mode == 3) {
        s->tex_stack[0] = s->tex;
        s->tex_sp = (s->tex_sp + 1) & 1;
    } else {
        if (s->pos_sp >= 31)
            s->stack_error = 1;
        place_store(s, s->pos_sp & 31);
        s->pos_sp = (s->pos_sp + 1) & 63;
    }
}

static void stack_pop(MtxState *s, uint32_t param)
{
    if (s->mode == 0) {
        s->proj_sp = (s->proj_sp - 1) & 1;
        s->proj = s->proj_stack[0];
        places_of(s)->has = 0;
        s->clip_dirty = 1;
    } else if (s->mode == 3) {
        s->tex_sp = (s->tex_sp - 1) & 1;
        s->tex = s->tex_stack[0];
    } else {
        s->pos_sp = (s->pos_sp - sext(param, 6)) & 63;
        if (s->pos_sp >= 31)
            s->stack_error = 1;
        place_restore(s, s->pos_sp & 31);
    }
}

static void stack_store(MtxState *s, uint32_t param)
{
    const int n = param & 31;
    if (s->mode == 0) {
        s->proj_stack[0] = s->proj;
    } else if (s->mode == 3) {
        s->tex_stack[0] = s->tex;
    } else {
        if (n == 31)
            s->stack_error = 1;
        place_store(s, n);
    }
}

static void stack_restore(MtxState *s, uint32_t param)
{
    const int n = param & 31;
    if (s->mode == 0) {
        s->proj = s->proj_stack[0];
        places_of(s)->has = 0;
        s->clip_dirty = 1;
    } else if (s->mode == 3) {
        s->tex = s->tex_stack[0];
    } else {
        if (n == 31)
            s->stack_error = 1;
        place_restore(s, n);
    }
}

/* MTX_MODE to MTX_TRANS (0x10-0x1c). */
static void matrix_command(MtxState *s, unsigned cmd, const uint32_t *p)
{
    Mtx m;
    int i, r, c;
    switch (cmd) {
    case 0x10: s->mode = p[0] & 3; break;
    case 0x11: stack_push(s); break;
    case 0x12: stack_pop(s, p[0]); break;
    case 0x13: stack_store(s, p[0]); break;
    case 0x14: stack_restore(s, p[0]); break;
    case 0x15: load(s, &identity); break;
    case 0x16:
        for (i = 0; i < 16; ++i)
            m.m[i] = (int32_t)p[i];
        load(s, &m);
        break;
    case 0x17:
    case 0x19:
    case 0x1a:
        m = identity;
        for (r = 0; r < (cmd == 0x1a ? 3 : 4); ++r)
            for (c = 0; c < 3; ++c)
                m.m[r * 4 + c] = (int32_t)p[r * 3 + c];
        if (cmd == 0x17)
            load(s, &m);
        else
            multiply(s, &m, 0);
        break;
    case 0x18:
        for (i = 0; i < 16; ++i)
            m.m[i] = (int32_t)p[i];
        multiply(s, &m, 0);
        break;
    case 0x1b:
        m = identity;
        m.m[0] = (int32_t)p[0];
        m.m[5] = (int32_t)p[1];
        m.m[10] = (int32_t)p[2];
        multiply(s, &m, 1);
        break;
    case 0x1c:
        m = identity;
        m.m[12] = (int32_t)p[0];
        m.m[13] = (int32_t)p[1];
        m.m[14] = (int32_t)p[2];
        multiply(s, &m, 0);
        break;
    default: break;
    }
}

/* --- Lighting --------------------------------------------------------------- */

/* A 10-bit vector (1 sign + 9 fractional bits each) as 12 fractional bits, times the vector matrix's
 * upper-left 3x3. */
static void direction(const Mtx *vec, uint32_t packed, int32_t out[3])
{
    const int64_t v[3] = {(int64_t)sext(packed, 10) << 3, (int64_t)sext(packed >> 10, 10) << 3,
                          (int64_t)sext(packed >> 20, 10) << 3};
    int j;
    for (j = 0; j < 3; ++j)
        out[j] = (int32_t)((v[0] * vec->m[0 * 4 + j] + v[1] * vec->m[1 * 4 + j] + v[2] * vec->m[2 * 4 + j]) >> 12);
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
    direction(vec_matrix(&g.m), packed, n);
    if ((g.teximage >> 30) == 2) {
        missing(MISSING_TEXGEN_NORMAL, "texture coordinates from normals (GBATEK's shift; not verified)");
        g.s = (int32_t)((((int64_t)sext(packed, 10) * g.m.tex.m[0] + (int64_t)sext(packed >> 10, 10) * g.m.tex.m[4] +
                          (int64_t)sext(packed >> 20, 10) * g.m.tex.m[8]) >>
                         17) +
                        g.raw_s);
        g.t = (int32_t)((((int64_t)sext(packed, 10) * g.m.tex.m[1] + (int64_t)sext(packed >> 10, 10) * g.m.tex.m[5] +
                          (int64_t)sext(packed >> 20, 10) * g.m.tex.m[9]) >>
                         17) +
                        g.raw_t);
        st_changed();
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
    color_changed();
}

/* --- Polygons --------------------------------------------------------------- */

/* a + (int32_t)llround((b - a) * f), 0 <= f <= 1, without the library's call and without comparing floating-point
 * numbers: the whole part, and one more away from zero where the rest is a half or more. */
static inline int32_t between_at(int32_t a, int32_t b, double f)
{
    int32_t d;
    if (__builtin_sub_overflow(b, a, &d))
        return (int32_t)((uint32_t)a + (uint32_t)(int32_t)llround(((double)b - (double)a) * f));
    {
        const double at = (double)d * f;
        const int32_t whole = (int32_t)at;
        return (int32_t)((uint32_t)a + (uint32_t)whole + (uint32_t)(int32_t)((at - (double)whole) * 2.0));
    }
}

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
            c.x = between_at(a->x, b->x, f);
            c.y = between_at(a->y, b->y, f);
            c.z = between_at(a->z, b->z, f);
            c.w = between_at(a->w, b->w, f);
            c.r = between_at(a->r, b->r, f);
            c.g = between_at(a->g, b->g, f);
            c.b = between_at(a->b, b->b, f);
            c.s = between_at(a->s, b->s, f);
            c.t = between_at(a->t, b->t, f);
            c.unused = 0;
            out[m++] = c;
        }
    }
    return m;
}

/* Whether a polygon lies outside one plane by more than the clipping's rounding could bring back: nothing of it would be left. */
static int beyond_volume(const PreVertex *v, int n, int32_t widen)
{
    enum { ROUNDING = 8 };
    int i, axis;
    unsigned beyond = 63;
#if HAVE_NEON
    if (khr_g3d_neon) { /* the same test, all planes at once and one look at the end (most that come here end here) */
        uint32x4_t above = vdupq_n_u32(~0u), under = above;
        uint32x2_t any;
        for (i = 0; i < n; ++i) {
            const int32x4_t q = vld1q_s32(v[i].word);
            const int32x2_t w = vdup_lane_s32(vget_high_s32(q), 1), wx = vqshrn_n_s64(vmull_n_s32(w, widen), 12);
            const int32x4_t to = vqaddq_s32(vcombine_s32(vtrn_s32(wx, w).val[0], w), vdupq_n_s32(ROUNDING));
            above = vandq_u32(above, vcgtq_s32(q, to));
            under = vandq_u32(under, vcgtq_s32(vqnegq_s32(q), to));
        }
        above = vsetq_lane_u32(0, vorrq_u32(above, under), 3); /* (w itself is no plane) */
        any = vorr_u32(vget_low_u32(above), vget_high_u32(above));
        return vget_lane_u32(vpmax_u32(any, any), 0) != 0;
    }
#endif
    for (i = 0; i < n && beyond; ++i) {
        const int32_t *p = v[i].word;
        for (axis = 0; axis < 3; ++axis) {
            const int64_t w = (axis == 0 ? ((int64_t)p[3] * widen) >> 12 : p[3]) + ROUNDING;
            if (w - p[axis] >= 0)
                beyond &= ~(1u << (axis * 2));
            if (w + p[axis] >= 0)
                beyond &= ~(2u << (axis * 2));
        }
    }
    return beyond != 0;
}

/* The polygon `v` clipped against the whole volume into `out` (10 vertices): its vertex count (0: none of it is inside).
 * The planes every vertex is inside of are passed over (they would give the polygon back). */
static int clip_volume(const PreVertex *v, int n, int32_t widen, PreVertex *out_)
{
    Clip a[10], b[10];
    int count = n, i, axis, side;
    for (i = 0; i < n; ++i) {
        const uint32_t color = (uint32_t)v[i].word[4], st = (uint32_t)v[i].word[5];
        memcpy(&a[i], v[i].word, 16);
        a[i].r = color & 255;
        a[i].g = color >> 8 & 255;
        a[i].b = color >> 16 & 255;
        a[i].s = (int16_t)st;
        a[i].t = (int32_t)st >> 16;
        a[i].unused = 0;
    }
    for (axis = 0; axis < 3 && count > 0; ++axis) {
        for (side = 1; side >= -1 && count > 0; side -= 2) {
            int out = 0;
            for (i = 0; i < count && !out; ++i) {
                const int64_t w = axis == 0 ? ((int64_t)a[i].w * widen) >> 12 : a[i].w;
                out = w - (int64_t)side * (&a[i].x)[axis] < 0;
            }
            if (!out)
                continue;
            count = clip_plane(a, count, b, axis, side, widen);
            memcpy(a, b, sizeof(Clip) * (size_t)count);
        }
    }
    for (i = 0; i < count; ++i) { /* (what lies between two colours or coordinates fits where they do) */
        memcpy(out_[i].word, &a[i], 16);
        out_[i].word[4] = (int32_t)((uint32_t)a[i].r | (uint32_t)a[i].g << 8 | (uint32_t)a[i].b << 16);
        out_[i].word[5] = (int32_t)((uint32_t)(uint16_t)a[i].s | (uint32_t)a[i].t << 16);
    }
    return count;
}

static int translucent(uint32_t attr, uint32_t tex)
{
    const unsigned alpha = (attr >> 16) & 31;
    const unsigned format = (tex >> 26) & 7;
    return (alpha > 0 && alpha < 31) || format == 1 || format == 6;
}

/* A polygon's material: its texture, palette and attributes but its alpha (a fade); never 0. */
static uint32_t stream_key(uint32_t attr, uint32_t tex, uint32_t pltt)
{
    uint32_t h = tex * 2654435761u;
    h ^= (pltt + 0x9e3779b9u) * 0x85ebca6bu;
    h ^= (attr & ~(0x1fu << 16)) * 0xc2b2ae35u;
    h ^= h >> 15;
    return h != 0 ? h : 1u;
}

/* The next place among the polygons of material `key` in the list being built (`slot`: where its count is). */
static uint32_t stream_ordinal(uint32_t key, uint32_t *slot)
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
            *slot = NO_SLOT;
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
    *slot = at;
    return g.stream_counts[at]++;
}

/* Whether a polygon is inside the clip volume whole (most are): |x| <= widen * w, |y| <= w, |z| <= w. */
static int inside_volume(const PreVertex *v, int n, int32_t widen)
{
    int i;
#if HAVE_NEON
    if (khr_g3d_neon && widen == WIDEN_ONE) {
        uint32x2_t any = vdup_n_u32(0);
        for (i = 0; i < n; ++i)
            any = vorr_u32(any, outside_neon(vld1q_s32(v[i].word)));
        return vget_lane_u32(vpmax_u32(any, any), 0) == 0;
    }
    if (khr_g3d_neon) {
        uint32x2_t any = vdup_n_u32(0);
        for (i = 0; i < n; ++i)
            any = vorr_u32(any, outside_wide_neon(vld1q_s32(v[i].word), widen));
        return vget_lane_u32(vpmax_u32(any, any), 0) == 0;
    }
#endif
    for (i = 0; i < n; ++i) {
        const int32_t *p = v[i].word;
        const int64_t w = p[3], wx = (w * widen) >> 12;
        if (!(wx - p[0] >= 0 && wx + p[0] >= 0 && w - p[1] >= 0 && w + p[1] >= 0 && w - p[2] >= 0 && w + p[2] >= 0))
            return 0;
    }
    return 1;
}

/* A polygon `v` (n vertices, clip space) into `out`: culled, clipped and through the viewport, with
 * what `in` and `info` say it was drawn with; `ds` the DS's polygon and vertex RAM so far for the
 * list. `inside`: every vertex is known to be in the DS's clip volume (1) or not to be looked at yet (0).
 * `report`: the game's own list (said once) -- not a picture made from it. */
int khr_g3d_unlimited;

static inline void finish_polygon(List *out, int32_t ds[2], const PreVertex *v, int n, const Polygon *in,
                           const KhrG3dPreInfo *info, int inside, int report)
{
    PreVertex a[10];
    int count = n, i;
    Polygon *p;
    Vertex *o;
    const uint32_t attr = in->attr;
    if ((attr & 0xc0) != 0xc0) {
        /* facing: the winding of the first three vertices on screen (y up) */
        const int32_t *p0 = v[0].word, *p1 = v[1].word, *p2 = v[2].word;
        const double y0 = p0[1], y1 = p1[1], y2 = p2[1], w0 = p0[3], w1 = p1[3], w2 = p2[3];
        const double det = (double)p0[0] * (y1 * w2 - y2 * w1) - (double)p1[0] * (y0 * w2 - y2 * w0) +
                           (double)p2[0] * (y0 * w1 - y1 * w0);
        /* det's sign from its bits (the Vita's CPU waits long for a floating-point comparison) */
        union {
            double d;
            int64_t bits;
        } sign;
        sign.d = det;
        if ((sign.bits << 1) != 0 && ((sign.bits > 0 && !(attr & 0x80)) || (sign.bits < 0 && !(attr & 0x40))))
            return;
    }
    /* inside every plane, clipping would give the same vertices back (inside the DS's volume, inside a wider one too) */
    if (!(inside && info->widen >= WIDEN_ONE) && !inside_volume(v, n, info->widen)) {
        if (!(attr & 0x1000)) { /* far-plane intersecting polygons hidden */
            for (i = 0; i < n; ++i)
                if (v[i].word[2] > v[i].word[3])
                    return;
        }
        if (beyond_volume(v, n, info->widen))
            return;
        count = clip_volume(v, n, info->widen, a);
        v = a;
    }
    if (count == 0 || (count < 3 && n < 3))
        return;
    if ((out->npolys >= out->poly_capacity || out->nverts + count > out->vert_capacity) &&
        !khr_g3d_list_reserve(out, out->npolys + 1, out->nverts + count)) {
        if (report)
            missing(MISSING_MEMORY, "no memory for a list's polygons (the ones that do not fit are left out)");
        return;
    }
    p = &out->polys[out->npolys++];
    o = &out->verts[out->nverts];
    AHEAD(o + 8);
    AHEAD((const char *)(o + 8) + 32);
    AHEAD((const char *)(o + 8) + 64);
    AHEAD(p + 3);
    p->flags = 0;
    /* the DS keeps a polygon while its RAM has room for it, and drops the rest */
    if (khr_g3d_unlimited || (ds[0] < KHR_G3D_DS_POLYS && ds[1] + count <= KHR_G3D_DS_VERTS)) {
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
    {
        const float x1 = info->viewport[0], y1 = info->viewport[1];
        const float vw = (float)(info->viewport[2] - info->viewport[0] + 1);
        const float vh = (float)(info->viewport[3] - info->viewport[1] + 1);
#if HAVE_NEON
        const float32x2_t size = {vw, vh};
        float32x2_t ymin = vdup_n_f32(1e9f), ymax = vdup_n_f32(-1e9f);
#else
        float ymin = 1e9f, ymax = -1e9f;
#endif
        out->nverts += count;
        for (i = 0; i < count; ++i, ++o) {
#if HAVE_NEON
            /* the conversions, sums and products of integers' floats round alike in NEON (none is denormal);
             * the divisions are the VFP's */
            const float32x4_t place = vcvtq_f32_s32(vld1q_s32(v[i].word));
            const float w = v[i].word[3] != 0 ? vgetq_lane_f32(place, 3) : 1.0f;
            const float32x2_t at = vmul_f32(vadd_f32(vget_low_f32(place), vdup_n_f32(w)), size);
            const float w2 = 2 * w;
            const float y = 192.0f - (vget_lane_f32(at, 1) / w2 + y1);
            o->x = vget_lane_f32(at, 0) / w2 + x1;
            o->y = y;
            o->z = vgetq_lane_f32(place, 2) / w;
            o->w = w;
            vst1_s32((int32_t *)(void *)&o->r, vld1_s32(&v[i].word[4]));
            ymin = vmin_f32(ymin, vdup_n_f32(y));
            ymax = vmax_f32(ymax, vdup_n_f32(y));
#else
            const int32_t *c = v[i].word;
            const float w = c[3] != 0 ? (float)c[3] : 1.0f;
            const float y = 192.0f - (((float)c[1] + w) * vh / (2 * w) + y1);
            o->x = ((float)c[0] + w) * vw / (2 * w) + x1;
            o->y = y;
            o->z = (float)c[2] / w;
            o->w = w;
            memcpy(&o->r, &c[4], 8);
            if (y < ymin)
                ymin = y;
            if (y > ymax)
                ymax = y;
#endif
        }
#if HAVE_NEON
        vst1_lane_f32(&p->ymin, ymin, 0);
        vst1_lane_f32(&p->ymax, ymax, 0);
#else
        p->ymin = ymin;
        p->ymax = ymax;
#endif
    }
}

/* The polygon of the strip's vertices i0 i1 i2 (and i3): recorded before clipping in the list being built, with its key, and finished.
 * Where the list's memory is short it is not recorded, only finished. */
static void emit_polygon(int n, int i0, int i1, int i2, int i3)
{
    const int at[4] = {now.at[i0], now.at[i1], now.at[i2], now.at[i3]};
    const uint32_t out = now.out[at[0]] | now.out[at[1]] | now.out[at[2]] | (n > 3 ? now.out[at[3]] : 0);
    List *const l = building;
    PreVertex here[4], *to = here;
    KhrG3dPreInfo spare, *info = &spare;
    Polygon what, *p = &what;
    int i;
    if ((l->npre < l->pre_capacity && l->npre_verts + n <= l->pre_vert_capacity) || pre_reserve(l, l->npre + 1, l->npre_verts + n)) {
        p = &l->pre[l->npre];
        info = &l->pre_info[l->npre];
        to = &l->pre_verts[l->npre_verts];
        AHEAD(to + 8);
        AHEAD((const char *)(to + 8) + 32);
        AHEAD((const char *)(to + 8) + 64);
        AHEAD(p + 3);
        AHEAD(info + 4);
        /* a run of polygons shares its material: its key and place in the table are kept */
        if (!last_material.known || last_material.attr != g.attr || last_material.tex != g.teximage || last_material.pltt != g.pltt) {
            last_material.attr = g.attr;
            last_material.tex = g.teximage;
            last_material.pltt = g.pltt;
            last_material.key = stream_key(g.attr, g.teximage, g.pltt);
            info->ordinal = stream_ordinal(last_material.key, &last_material.slot);
            last_material.known = last_material.slot != NO_SLOT;
        } else {
            info->ordinal = g.stream_counts[last_material.slot]++;
        }
        info->occurrence = last_material.key;
    } else {
        missing(MISSING_MEMORY, "no memory for a list's polygons (the ones that do not fit are left out)");
    }
    p->attr = g.attr;
    p->tex = g.teximage;
    p->pltt = (uint16_t)g.pltt;
    p->count = (uint8_t)n;
    p->translucent = 0;
    p->first = l->npre_verts;
    p->ymin = p->ymax = 0.0f;
    p->flags = camera.flags;
    memcpy(info->viewport, g.viewport, 4);
    info->widen = g.widen;
    for (i = 0; i < n; ++i) {
#if HAVE_NEON
        const int32_t *from = now.strip[at[i]].word;
        vst1q_s32(to[i].word, vld1q_s32(from));
        vst1_s32(to[i].word + 4, vld1_s32(from + 4));
#else
        to[i] = now.strip[at[i]];
#endif
    }
    if (p != &what) {
        ++l->npre;
        l->npre_verts += n;
    }
    finish_polygon(l, ds_held, to, n, p, info, out == 0, 1);
}

static inline void vertex(int32_t x, int32_t y, int32_t z)
{
    PreVertex *c;
    int at;
    now.x = x;
    now.y = y;
    now.z = z;
    if (now.prim < 0)
        return; /* outside BEGIN_VTXS */
    if ((g.teximage >> 30) == 3) {
        missing(MISSING_TEXGEN_VERTEX, "texture coordinates from vertices (GBATEK's shift; not verified)");
        g.s = (int32_t)((((int64_t)x * g.m.tex.m[0] + (int64_t)y * g.m.tex.m[4] + (int64_t)z * g.m.tex.m[8]) >> 20) +
                        g.raw_s);
        g.t = (int32_t)((((int64_t)x * g.m.tex.m[1] + (int64_t)y * g.m.tex.m[5] + (int64_t)z * g.m.tex.m[9]) >> 20) +
                        g.raw_t);
        st_changed();
    }
    if (now.clip == NULL)
        now.clip = clip_matrix(&g.m);
    c = &now.strip[at = now.at[now.count++]];
#if HAVE_NEON
    if (khr_g3d_neon) {
        vst1_lane_u32(&now.out[at], vpmax_u32(outside_neon(transform_neon(now.clip, x, y, z, c->word)), vdup_n_u32(0)), 0);
    } else
#endif
    {
        transform(now.clip, x, y, z, c->word);
        now.out[at] = !inside_volume(c, 1, WIDEN_ONE);
    }
    c->word[4] = (int32_t)now.color;
    c->word[5] = (int32_t)now.st;

    switch (now.prim) {
    case 0: /* separate triangles */
        if (now.count == 3) {
            emit_polygon(3, 0, 1, 2, 2);
            now.count = 0;
        }
        break;
    case 1: /* separate quads */
        if (now.count == 4) {
            emit_polygon(4, 0, 1, 2, 3);
            now.count = 0;
        }
        break;
    case 2: /* triangle strip: every second triangle is wound the other way */
        if (now.count == 3) {
            const uint8_t first = now.at[0];
            if (now.polygons & 1)
                emit_polygon(3, 1, 0, 2, 2);
            else
                emit_polygon(3, 0, 1, 2, 2);
            ++now.polygons;
            now.at[0] = now.at[1];
            now.at[1] = now.at[2];
            now.at[2] = first;
            now.count = 2;
        }
        break;
    default: /* quad strip: v0 v1 v3 v2 */
        if (now.count == 4) {
            const uint8_t first = now.at[0], second = now.at[1];
            emit_polygon(4, 0, 1, 3, 2);
            now.at[0] = now.at[2];
            now.at[1] = now.at[3];
            now.at[2] = first;
            now.at[3] = second;
            now.count = 2;
        }
        break;
    }
}

/* --- Tests ------------------------------------------------------------------ */

static int box_test(MtxState *s, const uint32_t *p)
{
    const int32_t x = sext(p[0], 16), y = sext(p[0] >> 16, 16), z = sext(p[1], 16);
    const int32_t w = sext(p[1] >> 16, 16), h = sext(p[2], 16), d = sext(p[2] >> 16, 16);
    const Mtx *m = clip_matrix(s);
    Clip corner[8];
    static const int faces[6][4] = {{0, 1, 3, 2}, {4, 5, 7, 6}, {0, 1, 5, 4}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 3, 7, 5}};
    int i, f, seen = 0;
    for (i = 0; i < 8; ++i) {
        const int64_t cx = x + ((i & 1) ? w : 0), cy = y + ((i & 2) ? h : 0), cz = z + ((i & 4) ? d : 0);
        memset(&corner[i], 0, sizeof(Clip));
        transform(m, (int32_t)cx, (int32_t)cy, (int32_t)cz, &corner[i].x);
    }
    for (f = 0; f < 6 && !seen; ++f) {
        Clip a[10], b[10];
        int count = 4, axis;
        for (i = 0; i < 4; ++i)
            a[i] = corner[faces[f][i]];
        for (axis = 0; axis < 3 && count > 0; ++axis) {
            /* the DS's volume, widened or not: the game reads the result */
            count = clip_plane(a, count, b, axis, 1, WIDEN_ONE);
            count = clip_plane(b, count, a, axis, -1, WIDEN_ONE);
        }
        seen = count > 0;
    }
    return seen;
}

/* BOX_TEST, POS_TEST and VEC_TEST: their results, from the matrices. */
static void test_command(MtxState *s, Results *out, unsigned cmd, const uint32_t *p)
{
    int j;
    if (cmd == 0x70) {
        out->box_result = box_test(s, p);
    } else if (cmd == 0x71) {
        const Mtx *cm = clip_matrix(s);
        const int64_t x = sext(p[0], 16), y = sext(p[0] >> 16, 16), z = sext(p[1], 16);
        for (j = 0; j < 4; ++j)
            out->pos_result[j] =
                (int32_t)((x * cm->m[j] + y * cm->m[4 + j] + z * cm->m[8 + j] + ((int64_t)cm->m[12 + j] << 12)) >> 12);
    } else {
        int32_t v[3];
        direction(vec_matrix(s), p[0], v);
        for (j = 0; j < 3; ++j)
            out->vec_result[j] = (int16_t)sext((uint32_t)v[j], 13); /* 4-bit sign, 12 fractional */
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

/* Opaque, then translucent (Y-sorted unless manual). Vertices stay where they are. The opaque ones close up
 * in place; the translucent ones go by way of `order_`. */
static void into_drawing_order_with(List *l, Polygon **order_, int32_t *order_capacity, int report)
{
    Polygon *order;
    int n = 0, m = 0, i;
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
    for (i = 0; i < l->npolys; ++i) {
        AHEAD(&l->polys[i + 6]);
        if (l->polys[i].translucent)
            order[m++] = l->polys[i];
        else if (n++ != i)
            l->polys[n - 1] = l->polys[i];
    }
    if (m > 1 && !(l->swap_params & 1)) /* auto-sort by Y */
        qsort(order, (size_t)m, sizeof(order[0]), compare_translucent);
    memcpy(l->polys + n, order, sizeof(Polygon) * (size_t)m);
}

static void into_drawing_order(List *l)
{
    static Polygon *order;
    static int32_t order_capacity;
    into_drawing_order_with(l, &order, &order_capacity, 1);
}

void khr_g3d_finish_begin(KhrG3dFinish *f, const KhrG3dList *from, KhrG3dList *out)
{
    f->out = out;
    f->ds[0] = f->ds[1] = 0;
    out->npolys = out->nverts = out->beyond_ds = 0;
    out->npre = out->npre_verts = 0;
    out->swap_params = from->swap_params;
    out->widen = from->widen;
    out->serial = from->serial;
    out->ncameras = 0;
}

void khr_g3d_finish_polygon(KhrG3dFinish *f, const KhrG3dPreVertex *v, const KhrG3dPolygon *in,
                            const KhrG3dPreInfo *info)
{
    finish_polygon(f->out, f->ds, v, in->count, in, info, 0, 0);
}

int khr_g3d_finish_end(KhrG3dFinish *f)
{
    Polygon *order = NULL;
    int32_t order_capacity = 0;
    into_drawing_order_with(f->out, &order, &order_capacity, 0);
    free(order);
    return f->out->npolys == 0 || f->out->polys != NULL;
}

int khr_g3d_finish(const KhrG3dList *from, const KhrG3dPreVertex *vertices, KhrG3dList *out)
{
    const KhrG3dPreVertex *source = vertices != NULL ? vertices : from->pre_verts;
    KhrG3dFinish f;
    int32_t i;
    khr_g3d_finish_begin(&f, from, out);
    for (i = 0; i < from->npre; ++i)
        khr_g3d_finish_polygon(&f, &source[from->pre[i].first], &from->pre[i], &from->pre_info[i]);
    return khr_g3d_finish_end(&f);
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
void (*khr_g3d_before_swap)(void);
void (*khr_g3d_after_swap)(const KhrG3dList *list);

static void swap_buffers(uint32_t params)
{
    List *l = building;
    if (khr_g3d_before_swap)
        khr_g3d_before_swap();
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
    ds_held[0] = ds_held[1] = 0;
    if (g.stream_capacity > 0) {
        memset(g.stream_keys, 0, sizeof(uint32_t) * (size_t)g.stream_capacity);
        g.stream_used = 0;
    }
    last_material.known = 0;
    camera.fresh = 1; /* (the next list has none yet) */
    camera.model = camera.flags = 0;
    /* the DS takes SwapBuffers' bits for the next list: the one this command starts */
    g.swap_params = params & 3;
    g.widen = g.widen_next;
    if (rec && rec_waiting)
        rec_snapshot();
    if (khr_g3d_after_swap)
        khr_g3d_after_swap(l);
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

/* The commands that come by the thousand: a vertex, its colour and texture coordinates, a matrix restored. 0: `cmd` is none of them
 * (or a rarer form of one), nothing done. */
static inline __attribute__((always_inline)) int frequent_command(unsigned cmd, const uint32_t *p)
{
    int32_t x = now.x, y = now.y, z = now.z;
    uint32_t a;
    if (param_count[cmd] == 0)
        return 0;
    a = p[0];
    switch (cmd) {
    case 0x14:
        if ((g.m.mode != 1 && g.m.mode != 2) || camera.loading || (a & 31) == 31)
            return 0;
        place_restore(&g.m, a & 31);
        now.clip = NULL;
        return 1;
    case 0x20:
        g.color[0] = a & 31;
        g.color[1] = (a >> 5) & 31;
        g.color[2] = (a >> 10) & 31;
        color_changed();
        return 1;
    case 0x22:
        g.raw_s = sext(a, 16);
        g.raw_t = (int32_t)a >> 16;
        if ((g.teximage >> 30) == 1) {
            g.s = (int32_t)(((int64_t)g.raw_s * g.m.tex.m[0] + (int64_t)g.raw_t * g.m.tex.m[4] + g.m.tex.m[8] +
                             g.m.tex.m[12]) >>
                            12);
            g.t = (int32_t)(((int64_t)g.raw_s * g.m.tex.m[1] + (int64_t)g.raw_t * g.m.tex.m[5] + g.m.tex.m[9] +
                             g.m.tex.m[13]) >>
                            12);
            st_changed();
        } else {
            g.s = g.raw_s;
            g.t = g.raw_t;
            now.st = a;
        }
        return 1;
    case 0x23:
        x = sext(a, 16);
        y = (int32_t)a >> 16;
        z = sext(p[1], 16);
        break;
    case 0x24:
        x = sext(a, 10) << 6;
        y = sext(a >> 10, 10) << 6;
        z = sext(a >> 20, 10) << 6;
        break;
    case 0x25:
        x = sext(a, 16);
        y = (int32_t)a >> 16;
        break;
    case 0x26:
        x = sext(a, 16);
        z = (int32_t)a >> 16;
        break;
    case 0x27:
        y = sext(a, 16);
        z = (int32_t)a >> 16;
        break;
    case 0x28:
        x = (int16_t)(x + sext(a, 10));
        y = (int16_t)(y + sext(a >> 10, 10));
        z = (int16_t)(z + sext(a >> 20, 10));
        break;
    default: return 0;
    }
    vertex(x, y, z);
    return 1;
}

/* Any command, but for the tracing and the recording. */
static void run_command(unsigned cmd, const uint32_t *p)
{
    int i, c;
    switch (cmd) {
    case 0x10: case 0x11: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16:
    case 0x17: case 0x18: case 0x19: case 0x1a: case 0x1b: case 0x1c:
        if (cmd != 0x10 && (g.m.mode == 0 || camera.loading))
            camera_command(cmd, p);
        matrix_command(&g.m, cmd, p);
        now.clip = NULL;
        break;
    case 0x21: normal(p[0]); break;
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
            memcpy(g.color, g.diffuse, sizeof(g.color)), color_changed();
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
        direction(vec_matrix(&g.m), p[0], g.light_vec[l]);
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
        now.prim = p[0] & 3;
        for (i = 0; i < 4; ++i)
            now.at[i] = (uint8_t)i;
        now.count = 0;
        now.polygons = 0;
        if (camera.fresh)
            camera_settle();
        break;
    case 0x41: break; /* END_VTXS does nothing on the hardware */
    case 0x50: swap_buffers(p[0]); break;
    case 0x60:
        g.viewport[0] = (uint8_t)p[0];
        g.viewport[1] = (uint8_t)(p[0] >> 8);
        g.viewport[2] = (uint8_t)(p[0] >> 16);
        g.viewport[3] = (uint8_t)(p[0] >> 24);
        break;
    case 0x71: /* (the vertex the short forms go on from, too) */
        now.x = sext(p[0], 16);
        now.y = sext(p[0] >> 16, 16);
        now.z = sext(p[1], 16);
        /* fall through */
    case 0x70:
    case 0x72: test_command(&g.m, &g.r, cmd, p); break;
    default: break;
    }
}

void khr_g3d_command(unsigned cmd, const uint32_t *p)
{
    if (khr_g3d_trace)
        khr_g3d_trace(cmd, p, valid_command(cmd) ? param_count[cmd] : 0, swaps);
    if (rec && !rec_waiting)
        rec_put(cmd, valid_command(cmd) ? param_count[cmd] : 0, p);
    if (cmd < 0x14 || cmd > 0x28 || !frequent_command(cmd, p))
        run_command(cmd, p);
}

typedef void (*Run)(unsigned cmd, const uint32_t *p); /* what a whole command is given to */
#define DECODE static inline __attribute__((always_inline))

/* One parameter word for the command `cmd` (or the command itself, for one that takes none). */
DECODE void entry(Decode *d, Run run, unsigned cmd, uint32_t param)
{
    if (!valid_command(cmd))
        return; /* invalid commands fetch no parameters (GBATEK) */
    if (param_count[cmd] == 0) {
        run(cmd, NULL);
        return;
    }
    if (d->cur_have == 0)
        d->cur_cmd = cmd;
    d->cur_params[d->cur_have++] = param;
    if (d->cur_have == param_count[d->cur_cmd]) {
        d->cur_have = 0;
        run(d->cur_cmd, d->cur_params);
    }
}

/* Moves the packed-command state past commands that take no parameters. */
DECODE void fifo_advance(Decode *d, Run run)
{
    while (d->fifo_index < d->fifo_ncmds) {
        const unsigned cmd = d->fifo_cmds[d->fifo_index];
        const int n = valid_command(cmd) ? param_count[cmd] : 0;
        if (n > 0) {
            d->fifo_left = n;
            return;
        }
        if (cmd != 0)
            entry(d, run, cmd, 0);
        ++d->fifo_index;
    }
    d->fifo_ncmds = 0;
}

DECODE void fifo_word(Decode *d, Run run, uint32_t value)
{
    if (d->fifo_ncmds == 0) {
        int i;
        for (i = 0; i < 4; ++i)
            d->fifo_cmds[i] = (uint8_t)(value >> (8 * i));
        d->fifo_ncmds = 4;
        while (d->fifo_ncmds > 1 && d->fifo_cmds[d->fifo_ncmds - 1] == 0)
            --d->fifo_ncmds;
        d->fifo_index = 0;
        fifo_advance(d, run);
        return;
    }
    entry(d, run, d->fifo_cmds[d->fifo_index], value);
    if (--d->fifo_left == 0) {
        ++d->fifo_index;
        fifo_advance(d, run);
    }
}

/* One command whose parameters are all at `words` run from them as they lie, or one word taken; the words used. */
DECODE uint32_t decode_step(Decode *d, Run run, const uint32_t *words, uint32_t count)
{
    if (d->fifo_ncmds != 0 && d->cur_have == 0 && (uint32_t)d->fifo_left <= count &&
        d->fifo_left == param_count[d->fifo_cmds[d->fifo_index]]) {
        const uint32_t n = (uint32_t)d->fifo_left;
        run(d->fifo_cmds[d->fifo_index], words);
        ++d->fifo_index;
        fifo_advance(d, run);
        return n;
    }
    fifo_word(d, run, words[0]);
    return 1;
}

/* The words that a word of four packed commands takes, with itself (an invalid command takes none). */
static inline uint32_t packed_words(uint32_t h)
{
    return 1u + param_count[h & 255] + param_count[h >> 8 & 255] + param_count[h >> 16 & 255] + param_count[h >> 24];
}

void khr_g3d_words(const uint32_t *words, uint32_t count)
{
    uint32_t i = 0;
    while (i < count) {
        if (dec.fifo_ncmds == 0 && dec.cur_have == 0 && !khr_g3d_trace && !rec) {
            /* four commands with all their parameters, as display lists come: run from where they lie */
            uint32_t h = words[i];
            const uint32_t n = packed_words(h);
            if (n <= count - i) {
                const uint32_t *p = &words[i + 1];
                AHEAD(p + 24);
                for (; h != 0; h >>= 8) {
                    const unsigned cmd = h & 255;
                    if (!frequent_command(cmd, p))
                        run_command(cmd, p);
                    p += param_count[cmd];
                }
                i += n;
                continue;
            }
        }
        i += decode_step(&dec, khr_g3d_command, words + i, count - i);
    }
}

void khr_g3d_port(uint32_t offset, uint32_t value)
{
    entry(&dec, khr_g3d_command, (offset - 0x400) / 4, value);
}

/* --- What the game reads back ----------------------------------------------------- */

static void status_written(MtxState *s, Results *r, uint32_t value)
{
    if (value & 0x8000) {
        s->stack_error = 0;
        s->proj_sp = 0;
        s->tex_sp = 0;
    }
    r->irq_mode = value & 0xc0000000u;
}

/* the registers but RAM_COUNT */
static uint32_t read_back(MtxState *s, const Results *r, uint32_t offset)
{
    if (offset == 0x600) {
        /* GXSTAT: no test or matrix stack busy (bits 0, 14), the box test's result (1), the stack
         * levels (8-12, 13) and error (15), the FIFO empty (16-24 its level, 25 less than half full,
         * 26 empty), the geometry not busy (27), the IRQ mode (30-31) */
        return (uint32_t)r->box_result << 1 | (uint32_t)(s->pos_sp & 31) << 8 | (uint32_t)(s->proj_sp & 1) << 13 |
               (uint32_t)s->stack_error << 15 | 1u << 25 | 1u << 26 | r->irq_mode;
    }
    if (offset >= 0x620 && offset < 0x630)
        return (uint32_t)r->pos_result[(offset - 0x620) / 4];
    if (offset >= 0x630 && offset < 0x636) {
        const int i = (offset - 0x630) / 2;
        return (uint16_t)r->vec_result[i] | (i < 2 ? (uint32_t)(uint16_t)r->vec_result[i + 1] << 16 : 0);
    }
    if (offset >= 0x640 && offset < 0x680)
        return (uint32_t)clip_matrix(s)->m[(offset - 0x640) / 4];
    if (offset >= 0x680 && offset < 0x6a4) {
        const int i = (offset - 0x680) / 4; /* 3x3: rows of the 4x4 */
        return (uint32_t)vec_matrix(s)->m[(i / 3) * 4 + i % 3];
    }
    return 0;
}

void khr_g3d_status_written(uint32_t value)
{
    if (rec && !rec_waiting)
        rec_put(REC_STATUS, 1, &value);
    status_written(&g.m, &g.r, value);
}

uint32_t khr_g3d_read(uint32_t offset)
{
    if (offset == 0x604)
        return (uint32_t)ds_held[0] | (uint32_t)ds_held[1] << 16;
    return read_back(&g.m, &g.r, offset);
}

/* --- The shadow ------------------------------------------------------------------------
 * With the engine on another core (gfx/g3d_queue.h) the game's thread follows the same words with a decoding and
 * matrices of its own: the matrix commands and the tests are run, everything else is stepped over. So what the game
 * reads back is there at once, the same bits, without waiting for the engine. */

static struct {
    Decode dec;
    MtxState m;
    Results r;
    uint32_t swaps;
} shadow;

/* for each command number: whether the shadow runs it */
static uint8_t shadow_runs[256];

void khr_g3d_shadow_start(void)
{
    unsigned c;
    for (c = 0; c < 256; ++c) {
        shadow_runs[c] = (c >= 0x10 && c <= 0x1c) || c == 0x50 || (c >= 0x70 && c <= 0x72);
    }
    shadow.dec = dec;
    places_settle(&g.m);
    now.clip = NULL;
    shadow.m = g.m;
    places_shadow.at = -1;
    places_shadow.has = 0;
    shadow.r = g.r;
    shadow.swaps = swaps;
}

static void shadow_command(unsigned cmd, const uint32_t *p)
{
    if (cmd < 0x10)
        return;
    if (cmd <= 0x1c)
        matrix_command(&shadow.m, cmd, p);
    else if (cmd == 0x50)
        ++shadow.swaps;
    else if (cmd >= 0x70)
        test_command(&shadow.m, &shadow.r, cmd, p);
}

int khr_g3d_shadow_words(const uint32_t *words, uint32_t count)
{
    const uint32_t swaps_before = shadow.swaps;
    Decode *d = &shadow.dec;
    uint32_t i = 0;
    while (i < count) {
        if (d->fifo_ncmds == 0 && d->cur_have == 0) {
            /* four commands with all their parameters: those of no interest here (mostly all four) are stepped over */
            uint32_t h = words[i];
            const uint32_t n = packed_words(h);
            if (n <= count - i) {
                if (shadow_runs[h & 255] | shadow_runs[h >> 8 & 255] | shadow_runs[h >> 16 & 255] | shadow_runs[h >> 24]) {
                    const uint32_t *p = &words[i + 1];
                    for (; h != 0; h >>= 8) {
                        const unsigned cmd = h & 255;
                        if (shadow_runs[cmd])
                            shadow_command(cmd, p);
                        p += param_count[cmd];
                    }
                }
                i += n;
                continue;
            }
        }
        i += decode_step(d, shadow_command, words + i, count - i);
    }
    return shadow.swaps != swaps_before;
}

int khr_g3d_shadow_port(uint32_t offset, uint32_t value)
{
    const uint32_t swaps_before = shadow.swaps;
    entry(&shadow.dec, shadow_command, (offset - 0x400) / 4, value);
    return shadow.swaps != swaps_before;
}

void khr_g3d_shadow_status_written(uint32_t value)
{
    status_written(&shadow.m, &shadow.r, value);
}

uint32_t khr_g3d_shadow_read(uint32_t offset)
{
    return read_back(&shadow.m, &shadow.r, offset);
}

uint32_t khr_g3d_shadow_swaps(void)
{
    return shadow.swaps;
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
    places_settle(&g.m);
    now.clip = NULL;
    now_to_state();
    memset(&s, 0, sizeof s);
    s.swaps = swaps;
    rec_first_serial = swaps;
    s.cur_cmd = dec.cur_cmd;
    s.cur_have = (uint32_t)dec.cur_have;
    memcpy(s.cur_params, dec.cur_params, sizeof dec.cur_params);
    s.fifo_ncmds = (uint32_t)dec.fifo_ncmds;
    s.fifo_index = (uint32_t)dec.fifo_index;
    s.fifo_left = (uint32_t)dec.fifo_left;
    memcpy(s.fifo_cmds, dec.fifo_cmds, 4);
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

int khr_g3d_recording(void)
{
    return rec != NULL;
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
            places_g.at = -1;
            places_g.has = 0;
            memcpy(&s, (const uint8_t *)(p + 2) + sizeof g, sizeof s);
            g.stream_keys = keys;
            g.stream_counts = counts;
            g.stream_capacity = capacity;
            g.stream_used = 0;
            last_material.known = 0;
            memset(&camera, 0, sizeof camera);
            camera.fresh = 1;
            if (capacity > 0)
                memset(keys, 0, sizeof(uint32_t) * (size_t)capacity);
            swaps = s.swaps;
            now_from_state();
            dec.cur_cmd = s.cur_cmd;
            dec.cur_have = (int)s.cur_have;
            memcpy(dec.cur_params, s.cur_params, sizeof dec.cur_params);
            dec.fifo_ncmds = (int)s.fifo_ncmds;
            dec.fifo_index = (int)s.fifo_index;
            dec.fifo_left = (int)s.fifo_left;
            memcpy(dec.fifo_cmds, s.fifo_cmds, 4);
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

/* (as the lists lay in memory when the first recordings were made, whose hashes are known: every field of a polygon, ten words a vertex) */
static uint32_t hash_polygons(uint32_t h, const Polygon *p, int32_t n)
{
    for (; n > 0; --n, ++p) {
        const int32_t w[9] = {(int32_t)p->attr, (int32_t)p->tex, p->pltt, p->first, p->count, 0, 0, p->translucent, p->flags};
        h = hash_bytes(h, w, 5 * 4);
        h = hash_bytes(h, &p->ymin, 2 * 4);
        h = hash_bytes(h, &w[7], 2 * 4);
    }
    return h;
}

uint32_t khr_g3d_list_hash(const KhrG3dList *l)
{
    uint32_t h = 2166136261u;
    int32_t i;
    h = hash_bytes(h, &l->npolys, sizeof l->npolys);
    h = hash_bytes(h, &l->nverts, sizeof l->nverts);
    h = hash_bytes(h, &l->swap_params, sizeof l->swap_params);
    h = hash_bytes(h, &l->beyond_ds, sizeof l->beyond_ds);
    h = hash_polygons(h, l->polys, l->npolys);
    for (i = 0; i < l->nverts; ++i) {
        const Vertex *v = &l->verts[i];
        const float w[10] = {v->x, v->y, v->z, v->w, v->r, v->g, v->b, v->s, v->t, 1.0f};
        h = hash_bytes(h, w, sizeof w);
    }
    h = hash_bytes(h, &l->npre, sizeof l->npre);
    h = hash_polygons(h, l->pre, l->npre);
    if (l->npre > 0)
        h = hash_bytes(h, l->pre_info, sizeof(KhrG3dPreInfo) * (size_t)l->npre);
    for (i = 0; i < l->npre_verts; ++i) {
        const int32_t *v = l->pre_verts[i].word;
        const int32_t w[10] = {v[0], v[1], v[2], v[3], v[4] & 255, v[4] >> 8 & 255, v[4] >> 16 & 255, (int16_t)v[5], v[5] >> 16, 0};
        h = hash_bytes(h, w, sizeof w);
    }
    return h;
}
