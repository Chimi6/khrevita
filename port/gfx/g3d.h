/* Adapted from khdays-port port/gfx/g3d.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed
 * khr_/KHR_; the mod models, character shadows, HUD/marker/sequence flags, texture banks and
 * model-draw keys left out; the list shown before the current one kept for interpolation. */
/* The DS's geometry engine in software: it takes the commands the game sends (GXFIFO words, command
 * port stores), keeps the engine's state in the DS's fixed point, and builds a polygon list per
 * SwapBuffers that a renderer draws: the GL ES 2 renderer (render/khr_gl3d.c) or the reference
 * rasteriser (gpu/gpu3d.c). Commands run at once: no FIFO, never busy; SwapBuffers closes the list.
 * Plain C, no host dependencies (docs/port/render.md). */
#ifndef KHR_GFX_G3D_H
#define KHR_GFX_G3D_H

#include <stdint.h>

/* The DS's polygon and vertex RAM: what the DS draws of a list, in the order the polygons come (the
 * rest it drops). The lists have no such limit: the polygons beyond are kept, marked
 * KHR_G3D_BEYOND_DS, and the renderers leave them out as the DS does. */
#define KHR_G3D_DS_POLYS 2048
#define KHR_G3D_DS_VERTS 6144

/* A vertex of a list: clipped, through the viewport. Its colour and texture coordinates are as small as they can be: a high-poly
 * scene's lists are larger than the Vita's caches, and reading and writing them is a good part of the work. */
typedef struct KhrG3dVertex {
    float x, y;         /* screen, pixels (y down) */
    float z;            /* z / w, -1..1 */
    float w;            /* clip w, 12 fractional bits as a float */
    uint8_t r, g, b;    /* 6 bits each */
    uint8_t unused;     /* 0 */
    int16_t s, t;       /* texels, 4 fractional bits */
} KhrG3dVertex;

typedef struct KhrG3dPolygon {
    uint32_t attr, tex;  /* POLYGON_ATTR, TEXIMAGE_PARAM */
    uint16_t pltt;       /* PLTT_BASE */
    uint8_t count;       /* its vertices, */
    uint8_t translucent;
    int32_t first;       /* and where they begin in the vertex list */
    float ymin, ymax;
    int32_t flags; /* KHR_G3D_BEYOND_DS; in a list's `pre`: KHR_G3D_CAMERA_OF and KHR_G3D_MODEL_OF */
} KhrG3dPolygon;

/* 1: every polygon is drawn, however many (played: the wide picture sees more of a room than the game made sure would fit, and a mod's models have
 * more of them; what came last, the people, was missing). 0, the DS's limit: headless runs, which are compared with it. */
extern int khr_g3d_unlimited;
#define KHR_G3D_BEYOND_DS 0x2 /* the DS's polygon or vertex RAM would not have held it */

/* Whether a list's polygon shows its back (its vertices run clockwise on the screen). */
static inline int khr_g3d_back_facing(const KhrG3dPolygon *p, const KhrG3dVertex *v)
{
    union {
        float f;
        int32_t bits; /* the sign from the bits: the Vita's CPU waits long for a floating-point comparison */
    } area = {0.0f};
    int k;
    if (!(p->attr & 0x40))
        return 0; /* backs are not drawn */
    if (!(p->attr & 0x80))
        return 1;
    for (k = 1; k + 1 < p->count && (area.bits << 1) == 0; k++)
        area.f = (v[k].x - v[0].x) * (v[k + 1].y - v[0].y) - (v[k + 1].x - v[0].x) * (v[k].y - v[0].y);
    return area.bits > 0; /* y runs down */
}

/* A polygon as the game sent it, before clipping (a list's `pre` arrays): its vertices in clip space
 * in the DS's fixed point (x y z w; the colour, 6 bits in a byte
 * each, red lowest; s and t, 16 bits each, s low), and the key that finds the same polygon in the next list
 * (its material and its place among that material's polygons), for interpolation. */
typedef struct KhrG3dPreVertex {
    int32_t word[6];
} KhrG3dPreVertex;

typedef struct KhrG3dPreInfo {
    uint32_t occurrence; /* the material's key */
    uint32_t ordinal;    /* the polygon's place among that material's */
    uint8_t viewport[4]; /* x1, y1, x2, y2 */
    int32_t widen;       /* the clip factor, in 1/4096 */
} KhrG3dPreInfo;

/* A camera the game drew with: what it loaded as the projection and as the view (world to eye), as matrix commands give them. A list may hold
 * several: what is drawn before the game moves its camera has the one of the frame before, and what lies on the screen has one of its own. */
#define KHR_G3D_CAMERAS 8
typedef struct KhrG3dCamera {
    int32_t proj[16]; /* 20.12, rows; vectors are rows: v' = v * M */
    int32_t view[12]; /* the same, its last column (0 0 0 1) left out */
} KhrG3dCamera;

/* Which of the list's cameras a polygon before clipping was drawn with (-1: not known), and which of the list's models it is part of: the game
 * loads the camera again before each model it draws. */
#define KHR_G3D_CAMERA_OF(p) (((p)->flags & 0xff) - 1)
#define KHR_G3D_MODEL_OF(p) ((p)->flags >> 8)

/* A list in drawing order: opaque, then translucent (Y-sorted unless manual). It holds its polygons
 * and vertices in memory of its own. */
typedef struct KhrG3dList {
    int32_t npolys, nverts;
    uint32_t swap_params; /* the SwapBuffers bits it is drawn with (bit 0 manual sort, bit 1 w-buffer) */
    float widen;          /* its horizontal clip factor (1 at 4:3) */
    int32_t beyond_ds;    /* how many of its polygons the DS would have dropped */
    KhrG3dPolygon *polys;
    KhrG3dVertex *verts;
    int32_t poly_capacity, vert_capacity;
    /* The same polygons before clipping, in the order sent, the culled ones too. */
    int32_t npre, npre_verts;
    KhrG3dPolygon *pre;
    KhrG3dPreInfo *pre_info;
    KhrG3dPreVertex *pre_verts;
    int32_t pre_capacity, pre_vert_capacity;
    uint32_t serial; /* the SwapBuffers that closed it, counted from 1 (0: none) */
    int32_t ncameras; /* the cameras its polygons were drawn with, in the order they came */
    KhrG3dCamera cameras[KHR_G3D_CAMERAS];
} KhrG3dList;

/* `to` becomes a copy of `from`, its memory grown as needed; 0 when there is no memory for it (`to` is
 * then left empty). */
int khr_g3d_list_copy(KhrG3dList *to, const KhrG3dList *from);

/* Room in `list` for `polys` polygons and `verts` vertices; 0 if there is no memory. */
int khr_g3d_list_reserve(KhrG3dList *list, int32_t polys, int32_t verts);

void khr_g3d_list_free(KhrG3dList *list);

/* `out` becomes the list built from `from`'s polygons before clipping -- culled, clipped and put
 * through the viewport as the game's lists are -- with `vertices` in place of `from`'s pre_verts when
 * not NULL (for interpolation). Touches nothing shared. 0 when out of memory. */
int khr_g3d_finish(const KhrG3dList *from, const KhrG3dPreVertex *vertices, KhrG3dList *out);

/* The same a polygon at a time (what khr_g3d_finish does with `from`'s): begin, each polygon in the order sent
 * with its vertices before clipping, end (0 when out of memory). */
typedef struct KhrG3dFinish {
    KhrG3dList *out;
    int32_t ds[2]; /* the DS's polygon and vertex RAM so far */
} KhrG3dFinish;
void khr_g3d_finish_begin(KhrG3dFinish *f, const KhrG3dList *from, KhrG3dList *out);
void khr_g3d_finish_polygon(KhrG3dFinish *f, const KhrG3dPreVertex *v, const KhrG3dPolygon *in,
                            const KhrG3dPreInfo *info);
int khr_g3d_finish_end(KhrG3dFinish *f);

void khr_g3d_reset(void);

/* --- What the game sends ---------------------------------------------------------- */

/* How many parameter words `command` takes; -1 for a number that is no command. */
int khr_g3d_param_count(unsigned command);

/* One command with its parameters, run at once. */
void khr_g3d_command(unsigned command, const uint32_t *params);

/* When set, called with every command before it runs (debugging: KHR_TRACE_GX). `swaps` is the
 * number of SwapBuffers before it. */
extern void (*khr_g3d_trace)(unsigned command, const uint32_t *params, int count, uint32_t swaps);

/* Words as GXFIFO takes them: a word of up to four packed command numbers, then their parameters in
 * order. A packed command's parameters may come in later calls (the decoding carries over). */
void khr_g3d_words(const uint32_t *words, uint32_t count);

/* One store to a command port, 0x04000440-0x040005ff (`offset` from 0x04000000): one parameter of
 * its command, or the command itself for one that takes none. */
void khr_g3d_port(uint32_t offset, uint32_t value);

/* --- What the game reads back ----------------------------------------------------- */

/* A status or result register, 0x04000600-0x040006a3 (`offset` from 0x04000000): GXSTAT (never
 * busy, the FIFO always empty, the matrix stack levels and error, the box test), RAM_COUNT, the
 * position and vector test results, the clip and vector matrices. */
uint32_t khr_g3d_read(uint32_t offset);

/* GXSTAT written: bit 15 acknowledges a matrix stack error, bits 30-31 the FIFO's IRQ mode. */
void khr_g3d_status_written(uint32_t value);

/* The shadow: the same words followed on the game's thread while the engine runs them on another (gfx/g3d_queue.h). It
 * runs the matrix commands and the tests only and answers every register but RAM_COUNT (0x604) as khr_g3d_read
 * would once the engine had run all of them. Words and ports return whether a SwapBuffers came. Started from the engine's state (which must be at rest). */
void khr_g3d_shadow_start(void);
int khr_g3d_shadow_words(const uint32_t *words, uint32_t count);
int khr_g3d_shadow_port(uint32_t offset, uint32_t value);
void khr_g3d_shadow_status_written(uint32_t value);
uint32_t khr_g3d_shadow_read(uint32_t offset);
uint32_t khr_g3d_shadow_swaps(void); /* as khr_g3d_swap_count, of the words the shadow has seen */

/* --- The lists ---------------------------------------------------------------------- */

/* SwapBuffers so far. */
uint32_t khr_g3d_swap_count(void);

/* When set: `before` is called as a SwapBuffers comes, `after` once it closed `list`. A closed list's polygons and
 * vertices stay as they are (wherever the KhrG3dList that holds them is handed) at least until the second
 * SwapBuffers after it, so another thread may read them till then (`before` is the place to wait for it). */
extern void (*khr_g3d_before_swap)(void);
extern void (*khr_g3d_after_swap)(const KhrG3dList *list);

/* VBlank: the oldest closed list becomes the one shown (and the one shown before is kept as the
 * previous); returns whether one did. */
int khr_g3d_vblank(void);

/* The list shown, in drawing order (valid until the next VBlank). */
const KhrG3dList *khr_g3d_shown(void);

/* The list shown before it (empty until two have been shown): with khr_g3d_shown, the last two
 * frames' lists, for 60 fps interpolation. */
const KhrG3dList *khr_g3d_previous(void);

/* The list shown handed over into `mine` (no copy): `mine`'s memory goes to the geometry engine, which from
 * then on holds no list worth showing until the next one comes (khr_g3d_shown is then stale: the renderer
 * that takes lists this way draws its own). */
void khr_g3d_take_shown(KhrG3dList *mine);

/* A wider picture (widescreen): from the next list on, polygons are clipped at x = +-k*w instead of
 * +-w. 1 is the DS's. */
void khr_g3d_set_widen(float k);

/* --- Recording and replay (measuring; docs/port/render.md "Command streams") ----------------- */

/* From the next SwapBuffers on, every command, VBlank, GXSTAT store and widening goes to `path` as
 * well, after a snapshot of the engine's state, for `vblanks` VBlanks; then the file is closed. A
 * recording replays through khr_g3d_replay into the same lists. 0 if the file cannot be made. */
int khr_g3d_record(const char *path, uint32_t vblanks);
int khr_g3d_recording(void);

/* Replays a recording made by khr_g3d_record (the engine reset and its state restored first); `each`,
 * when not NULL, is called at every VBlank that showed a new list. Returns the VBlanks replayed, -1 if
 * the file is not a recording this build can replay. `data`/`size`: the whole file in memory. */
int khr_g3d_replay(const void *data, uint32_t size, void (*each)(const KhrG3dList *shown, void *arg), void *arg);

/* A hash of everything a list holds (polygons, vertices, the polygons before clipping and their keys). */
uint32_t khr_g3d_list_hash(const KhrG3dList *list);

/* The engine's fixed-point arithmetic with NEON (1, the default where the build has NEON) or in plain C (0);
 * both give the same results bit for bit (port/tests/g3d_replay.c checks it). */
extern int khr_g3d_neon;

#endif
