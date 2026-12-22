/* Tests of the 3D pipeline with small hand-written command streams: the geometry engine's lists
 * (gfx/g3d.h), the GX register hook (render/khr_gx.c), the software reference rasteriser
 * (gpu/gpu3d.c), and the GL ES 2 renderer (render/khr_gl3d.c) against the reference when an
 * offscreen GL ES context can be made (otherwise those checks are skipped, and said so).
 *
 * Run: build/linux/g3d_test (or ctest in build/linux). Exit status 0 when every check passes. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gfx/g3d.h"
#include "../gpu/gpu3d.h"
#include "../render/khr_gl3d.h"
#include "../render/khr_render3d.h"
#include "khr_hw.h"

void khr_io_init(void);
void khr_gx_flush(void);
void khr_gx_vblank(void);
int khr_gx_check(void);

/* the frame counters (runtime/khr_prof.c) are linked but off (no KHR_PROF) */
unsigned long long khr_host_counter(void);
unsigned long long khr_host_counter_hz(void);
unsigned long long khr_host_counter(void)
{
    return 0;
}
unsigned long long khr_host_counter_hz(void)
{
    return 1;
}

static int failures, checks;

#define CHECK(cond, ...)                                                                                       \
    do {                                                                                                       \
        checks++;                                                                                              \
        if (!(cond)) {                                                                                         \
            failures++;                                                                                        \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__);                                               \
            fprintf(stderr, __VA_ARGS__);                                                                      \
            fputc('\n', stderr);                                                                               \
        }                                                                                                      \
    } while (0)

/* --- Command streams ------------------------------------------------------------------- */

#define ONE 0x1000
#define VTX16_XY(x, y) ((uint32_t)(uint16_t)(x) | (uint32_t)(uint16_t)(y) << 16)
#define RGB5(r, g, b) ((uint32_t)(r) | (uint32_t)(g) << 5 | (uint32_t)(b) << 10)
#define ATTR(alpha, id, cull) ((uint32_t)(alpha) << 16 | (uint32_t)(id) << 24 | (uint32_t)(cull) << 6)
#define CULL_NONE 3
#define CULL_BACK 2 /* bit 7: render front only */

/* One command through the ports (one store per parameter, as reg_G3_* stores do). */
static void cmd(unsigned c, int n, const uint32_t *p)
{
    int i;
    if (n == 0)
        khr_g3d_port(0x400 + 4 * c, 0);
    for (i = 0; i < n; i++)
        khr_g3d_port(0x400 + 4 * c, p[i]);
}

static void cmd1(unsigned c, uint32_t a)
{
    cmd(c, 1, &a);
}

static void identity_all(void)
{
    cmd1(0x10, 0); /* projection */
    cmd(0x15, 0, NULL);
    cmd1(0x10, 2); /* position and vector */
    cmd(0x15, 0, NULL);
    cmd1(0x60, 0xbfff0000u); /* viewport 0,0-255,191 */
}

static void vtx(int32_t x, int32_t y, int32_t z)
{
    uint32_t p[2] = {VTX16_XY(x, y), (uint32_t)(uint16_t)z};
    cmd(0x23, 2, p);
}

/* A triangle in clip space (identity matrices: x, y in -1..1 as 0x1000 = 1). */
static void triangle(uint32_t attr, uint32_t color, const int32_t v[9])
{
    cmd1(0x29, attr);
    cmd1(0x40, 0); /* separate triangles */
    cmd1(0x20, color);
    vtx(v[0], v[1], v[2]);
    vtx(v[3], v[4], v[5]);
    vtx(v[6], v[7], v[8]);
    cmd(0x41, 0, NULL);
}

static const KhrG3dList *swap_and_show(uint32_t params)
{
    cmd1(0x50, params);
    khr_g3d_vblank();
    return khr_g3d_shown();
}

/* --- Rendering registers and VRAM -------------------------------------------------- */

static uint8_t io[0x2000];
static uint8_t tex_slot[0x20000], pal_slot[0x4000];
static KhrVramPages vram;

static void setup_render(uint16_t disp3dcnt, uint32_t clear)
{
    int i;
    memset(io, 0, sizeof io);
    io[0x60] = (uint8_t)disp3dcnt;
    io[0x61] = (uint8_t)(disp3dcnt >> 8);
    memcpy(io + 0x350, &clear, 4);
    io[0x354] = 0xff; /* clear depth: farthest */
    io[0x355] = 0x7f;
    memset(&vram, 0, sizeof vram);
    for (i = 0; i < 8; i++) /* texture slot 0 */
        vram.page[KHR_AREA_TEX][i] = tex_slot + i * KHR_VRAM_PAGE;
    vram.page[KHR_AREA_TEXPAL][0] = pal_slot;
}

static uint32_t out_soft[256 * 192], out_gl[256 * 192];

static uint32_t px(const uint32_t *out, int x, int y)
{
    return out[y * 256 + x];
}

static int have_gl = -1;

/* The list drawn by the reference and (when there is GL) by the GL ES 2 renderer: the pixels
 * that differ by more than `tolerance` steps (6-bit colour, 5-bit alpha), at most `allowed`. */
static void draw_both(const KhrG3dList *list, const char *what, int tolerance, int allowed)
{
    int i, differ = 0;
    khr_gpu3d_draw(list, io, &vram, out_soft);
    if (have_gl < 0)
        have_gl = khr_gl_offscreen_current();
    if (!have_gl)
        return;
    CHECK(khr_gl3d_draw(list, io, &vram, 1, out_gl), "%s: GL renderer could not draw", what);
    for (i = 0; i < 256 * 192; i++) {
        int c, worst = 0;
        for (c = 0; c < 32; c += 8) {
            const int a = (int)((out_gl[i] >> c) & 63), b = (int)((out_soft[i] >> c) & 63);
            if ((a > b ? a - b : b - a) > worst)
                worst = a > b ? a - b : b - a;
        }
        if (worst > tolerance)
            differ++;
    }
    CHECK(differ <= allowed, "%s: %d pixels differ between GL and the reference (allowed %d)", what, differ,
          allowed);
}

/* --- Tests ------------------------------------------------------------------------------ */

static void test_triangle(void)
{
    /* a big triangle, red, opaque: covering the middle of the screen */
    static const int32_t v[9] = {-ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2, 0, 0, ONE / 2, 0};
    const KhrG3dList *l;
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(31, 0, CULL_NONE), RGB5(31, 0, 0), v);
    l = swap_and_show(0);
    CHECK(l->npolys == 1 && l->nverts == 3, "one triangle: %d polygons, %d vertices", l->npolys, l->nverts);
    if (l->npolys == 1) {
        CHECK(l->verts[0].x == 64.0f && l->verts[0].y == 144.0f, "first vertex at (64,144), is (%g,%g)",
              l->verts[0].x, l->verts[0].y);
        CHECK(l->verts[2].x == 128.0f && l->verts[2].y == 48.0f, "third vertex at (128,48), is (%g,%g)",
              l->verts[2].x, l->verts[2].y);
        CHECK(l->verts[0].r == 63.0f && l->verts[0].g == 0.0f, "red 31 becomes 6-bit 63");
    }
    setup_render(0, 0);
    draw_both(l, "triangle", 1, 8);
    CHECK(px(out_soft, 128, 120) == (63u | 31u << 24), "triangle middle red and opaque: %08x", px(out_soft, 128, 120));
    CHECK(px(out_soft, 10, 10) == 0, "outside the triangle transparent: %08x", px(out_soft, 10, 10));
    if (have_gl == 1) {
        CHECK(px(out_gl, 128, 120) == (63u | 31u << 24), "GL: triangle middle red: %08x", px(out_gl, 128, 120));
        CHECK(px(out_gl, 10, 10) == 0, "GL: outside transparent: %08x", px(out_gl, 10, 10));
    }
}

static void test_packed_fifo(void)
{
    /* the same triangle as packed GXFIFO words: MTX_MODE+IDENTITY+MTX_MODE+IDENTITY, then
     * VIEWPORT, POLYGON_ATTR, BEGIN_VTXS, COLOR, three VTX_16, END_VTXS, SWAP_BUFFERS */
    static const int32_t v[9] = {-ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2, 0, 0, ONE / 2, 0};
    const uint32_t words[] = {
        0x15101510u, 0, 2,                                           /* MODE 0, IDENTITY, MODE 2, IDENTITY */
        0x20402960u, 0xbfff0000u, ATTR(31, 0, CULL_NONE), 0, RGB5(31, 0, 0), /* VIEWPORT ATTR BEGIN COLOR */
        0x23232323u, VTX16_XY(v[0], v[1]), (uint32_t)v[2], VTX16_XY(v[3], v[4]), (uint32_t)v[5], VTX16_XY(v[6], v[7]),
        (uint32_t)v[8], 0, 0, /* the fourth VTX_16 of the word: a second triangle's first vertex */
        0x00005041u, 0,       /* END_VTXS, SWAP_BUFFERS */
    };
    KhrG3dList a = {0};
    const KhrG3dList *l;
    int i;
    khr_g3d_reset();
    khr_g3d_words(words, sizeof words / sizeof words[0]);
    khr_g3d_vblank();
    l = khr_g3d_shown();
    CHECK(l->npolys == 1 && l->nverts == 3, "packed: %d polygons, %d vertices", l->npolys, l->nverts);
    khr_g3d_list_copy(&a, l);
    /* the same through the ports */
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(31, 0, CULL_NONE), RGB5(31, 0, 0), v);
    l = swap_and_show(0);
    CHECK(l->nverts == a.nverts, "ports and packed words give the same list");
    for (i = 0; i < a.nverts && i < l->nverts; i++)
        CHECK(memcmp(&a.verts[i], &l->verts[i], sizeof a.verts[i]) == 0, "vertex %d the same", i);
    khr_g3d_list_free(&a);
}

static void test_cull_and_clip(void)
{
    /* clockwise on screen (back-facing): culled when only front faces are drawn */
    static const int32_t back[9] = {-ONE / 2, -ONE / 2, 0, 0, ONE / 2, 0, ONE / 2, -ONE / 2, 0};
    static const int32_t wide[9] = {-2 * ONE, -ONE / 2, 0, 2 * ONE, -ONE / 2, 0, 0, ONE / 2, 0};
    const KhrG3dList *l;
    int i, inside = 1;
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(31, 0, CULL_BACK), RGB5(0, 31, 0), back);
    l = swap_and_show(0);
    CHECK(l->npolys == 0, "a back face is culled: %d polygons", l->npolys);
    CHECK(l->npre == 1, "but recorded before culling (for interpolation): %d", l->npre);

    identity_all();
    triangle(ATTR(31, 0, CULL_NONE), RGB5(0, 31, 0), wide);
    l = swap_and_show(0);
    CHECK(l->npolys == 1 && l->polys[0].count > 3, "clipped at x = +-w: %d vertices",
          l->npolys ? l->polys[0].count : 0);
    for (i = 0; i < l->nverts; i++)
        inside &= l->verts[i].x >= 0.0f && l->verts[i].x <= 256.0f;
    CHECK(inside, "clipped vertices on the screen");
    setup_render(0, 0);
    draw_both(l, "clipped", 1, 16);
    CHECK(px(out_soft, 0, 120) == (((uint32_t)63 << 8) | 31u << 24), "clipped triangle reaches the left edge: %08x",
          px(out_soft, 0, 120));
}

static void test_matrices(void)
{
    /* MTX_PUSH, a translation by +0.5 x, the triangle, MTX_POP, the same triangle: two triangles
     * 64 pixels apart */
    static const int32_t v[9] = {-ONE / 4, -ONE / 4, 0, ONE / 4, -ONE / 4, 0, 0, ONE / 4, 0};
    const uint32_t t[3] = {ONE / 2, 0, 0};
    const KhrG3dList *l;
    khr_g3d_reset();
    identity_all();
    cmd(0x11, 0, NULL);
    cmd(0x1c, 3, t);
    triangle(ATTR(31, 0, CULL_NONE), RGB5(0, 0, 31), v);
    cmd1(0x12, 1);
    triangle(ATTR(31, 0, CULL_NONE), RGB5(0, 0, 31), v);
    CHECK((khr_g3d_read(0x600) >> 8 & 31) == 0, "stack level back to 0 after push and pop");
    l = swap_and_show(0);
    CHECK(l->npolys == 2, "two triangles: %d", l->npolys);
    if (l->npolys == 2)
        CHECK(l->verts[0].x - l->verts[3].x == 64.0f, "translated by 64 pixels: %g",
              l->verts[0].x - l->verts[3].x);
}

static void test_translucent(void)
{
    /* a translucent white triangle (alpha 15) drawn first, an opaque red one behind it after: the
     * list puts the opaque one first, and the middle shows red blended with white */
    static const int32_t front[9] = {-ONE / 2, -ONE / 2, -ONE / 2, ONE / 2, -ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2};
    static const int32_t back[9] = {-ONE, -ONE, 0, ONE, -ONE, 0, 0, ONE, 0};
    const KhrG3dList *l;
    uint32_t p;
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(15, 1, CULL_NONE), RGB5(31, 31, 31), front);
    triangle(ATTR(31, 0, CULL_NONE), RGB5(31, 0, 0), back);
    l = swap_and_show(0);
    CHECK(l->npolys == 2 && !l->polys[0].translucent && l->polys[1].translucent, "opaque first, translucent after");
    setup_render(8, 0); /* blending on */
    draw_both(l, "translucent", 2, 64);
    p = px(out_soft, 128, 120);
    CHECK((p & 63) == 63 && ((p >> 8) & 63) > 20 && ((p >> 8) & 63) < 40 && (p >> 24) == 31,
          "red under half-white: %08x", p);
    /* a translucent polygon over the transparent rear plane keeps its colour and alpha */
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(15, 1, CULL_NONE), RGB5(31, 31, 31), front);
    l = swap_and_show(0);
    setup_render(8, 0);
    draw_both(l, "translucent over nothing", 2, 64);
    p = px(out_soft, 128, 120);
    CHECK(p == (63u | 63u << 8 | 63u << 16 | 15u << 24), "white at alpha 15 over nothing: %08x", p);
}

static void test_textures(void)
{
    /* an 8x8 direct-colour texture (format 7) at texture address 0: left half blue, right half
     * green, one transparent texel; and a 16-colour palette texture (format 3) at 0x100 */
    static const int32_t quad_v[12] = {-ONE, -ONE, 0, ONE, -ONE, 0, ONE, ONE, 0, -ONE, ONE, 0};
    static const int16_t st[8] = {0, 8, 8, 8, 8, 0, 0, 0};
    const KhrG3dList *l;
    int x, y, k;
    uint16_t c;
    for (y = 0; y < 8; y++)
        for (x = 0; x < 8; x++) {
            c = (uint16_t)(0x8000 | (x < 4 ? RGB5(0, 0, 31) : RGB5(0, 31, 0)));
            if (x == 7 && y == 0)
                c = 0; /* alpha bit clear */
            memcpy(tex_slot + (y * 8 + x) * 2, &c, 2);
        }
    for (k = 0; k < 2; k++) {
        const uint32_t teximage = k == 0 ? (7u << 26 | 0) : (3u << 26 | 0x100 / 8 | 1u << 29);
        if (k == 1) { /* format 3: index 1 everywhere but index 0 (transparent) in the first row */
            memset(tex_slot + 0x100, 0x11, 32);
            memset(tex_slot + 0x100, 0x00, 4);
            c = RGB5(31, 31, 0);
            memcpy(pal_slot + 0x20 * 16 + 2, &c, 2); /* palette base 0x20 (x16 bytes), colour 1 yellow */
        }
        khr_g3d_reset();
        identity_all();
        cmd1(0x2a, teximage);
        cmd1(0x2b, k == 0 ? 0 : 0x20);
        cmd1(0x29, ATTR(31, 0, CULL_NONE));
        cmd1(0x40, 1); /* quads */
        cmd1(0x20, RGB5(31, 31, 31));
        for (x = 0; x < 4; x++) {
            cmd1(0x22, (uint32_t)(uint16_t)(st[x * 2] * 16) | (uint32_t)(uint16_t)(st[x * 2 + 1] * 16) << 16);
            vtx(quad_v[x * 3], quad_v[x * 3 + 1], quad_v[x * 3 + 2]);
        }
        l = swap_and_show(0);
        CHECK(l->npolys == 1 && l->polys[0].count == 4, "textured quad");
        setup_render(1, 0); /* textures on */
        draw_both(l, k == 0 ? "direct-colour texture" : "palette texture", 1, 64);
        if (k == 0) {
            CHECK((px(out_soft, 40, 100) >> 16 & 63) == 63 && (px(out_soft, 40, 100) & 0xffff) == 0,
                  "left half blue: %08x", px(out_soft, 40, 100));
            CHECK((px(out_soft, 200, 100) >> 8 & 63) == 63, "right half green: %08x", px(out_soft, 200, 100));
            CHECK(px(out_soft, 250, 2) == 0, "transparent texel not drawn: %08x", px(out_soft, 250, 2));
        } else {
            CHECK((px(out_soft, 100, 100) & 0xffff) == (63u | 63u << 8), "palette colour 1 yellow: %08x",
                  px(out_soft, 100, 100));
            CHECK(px(out_soft, 100, 5) == 0, "palette index 0 transparent: %08x", px(out_soft, 100, 5));
        }
    }
    if (have_gl == 1)
        CHECK(khr_gl3d_uploads() >= 2, "textures uploaded: %lu", khr_gl3d_uploads());
}

static void test_depth(void)
{
    /* a far red triangle drawn after a near green one: the green one stays in front */
    static const int32_t near_v[9] = {-ONE / 2, -ONE / 2, -ONE / 2, ONE / 2, -ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2};
    static const int32_t far_v[9] = {-ONE, -ONE, ONE / 2, ONE, -ONE, ONE / 2, 0, ONE, ONE / 2};
    const KhrG3dList *l;
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(31, 0, CULL_NONE), RGB5(0, 31, 0), near_v);
    triangle(ATTR(31, 0, CULL_NONE), RGB5(31, 0, 0), far_v);
    l = swap_and_show(0);
    setup_render(0, 0);
    draw_both(l, "depth", 1, 16);
    CHECK(px(out_soft, 128, 110) == ((uint32_t)63 << 8 | 31u << 24), "near green in front: %08x",
          px(out_soft, 128, 110));
    CHECK(px(out_soft, 128, 10) == (63u | 31u << 24), "far red around it: %08x", px(out_soft, 128, 10));
}

/* The GX register hook: stores through KHR_HW's handed-out words reach the geometry engine, also
 * the SDK's base-plus-offset form (G3_Direct1) and pointers formed before the stores. */
static void test_hook(void)
{
    static const int32_t v[9] = {-ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2, 0, 0, ONE / 2, 0};
    volatile uint32_t *swap, *viewport;
    const KhrG3dList *l;
    int i;
    khr_io_init();
    khr_gx_flush(); /* sets the port words up */
    khr_g3d_reset();
    *(volatile uint32_t *)KHR_HW(0x04000440) = 0;
    *(volatile uint32_t *)KHR_HW(0x04000454) = 0;
    *(volatile uint32_t *)KHR_HW(0x04000440) = 2;
    *(volatile uint32_t *)KHR_HW(0x04000454) = 0;
    /* G3_Direct1(G3OP_POLYGON_ATTR, ...): MTX_MODE's address plus the command's offset */
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + (0x29 - 0x10) * 4) = ATTR(31, 0, CULL_NONE);
    /* pointers formed first, stored through later */
    swap = (volatile uint32_t *)KHR_HW(0x04000540);
    viewport = (volatile uint32_t *)KHR_HW(0x04000580);
    *viewport = 0xbfff0000u;
    *(volatile uint32_t *)KHR_HW(0x04000500) = 0;
    *(volatile uint32_t *)KHR_HW(0x04000480) = RGB5(31, 0, 0);
    for (i = 0; i < 3; i++) {
        *(volatile uint32_t *)KHR_HW(0x0400048c) = VTX16_XY(v[i * 3], v[i * 3 + 1]);
        *(volatile uint32_t *)KHR_HW(0x0400048c) = (uint32_t)(uint16_t)v[i * 3 + 2];
    }
    *(volatile uint32_t *)KHR_HW(0x04000504) = 0;
    *swap = 0;
    CHECK((*(volatile uint32_t *)KHR_HW(0x04000600) & (1u << 26)) != 0, "GXSTAT reads the FIFO empty");
    khr_gx_vblank();
    l = khr_g3d_shown();
    CHECK(l->npolys == 1 && l->polys[0].attr == ATTR(31, 0, CULL_NONE), "hooked stores make the triangle: %d",
          l->npolys);
    CHECK(khr_gx_check() == 0, "no store left undelivered");
    /* GXFIFO through the hook: a packed word then its parameters */
    *(volatile uint32_t *)KHR_HW(0x04000400) = 0x00001510u; /* MTX_MODE, IDENTITY */
    *(volatile uint32_t *)KHR_HW(0x04000400) = 1;
    khr_gx_flush();
    CHECK(khr_g3d_read(0x640) == ONE, "the clip matrix reads identity after the FIFO's IDENTITY");
    /* A struct of registers named at each use (NNSi_G3dFuncSbcNODEMIX): every store goes beside
     * MTX_MODE's word, handed out again each time; they must arrive in order. MODE 0, STORE 1,
     * IDENTITY, MODE 2: the projection becomes identity, so the clip matrix is the position's
     * (scaled by 2 here). */
    *(volatile uint32_t *)KHR_HW(0x04000440) = 0;
    *(volatile uint32_t *)KHR_HW(0x0400046c) = 2 * ONE; /* MTX_SCALE on the projection: 2, 2, 2 */
    *(volatile uint32_t *)KHR_HW(0x0400046c) = 2 * ONE;
    *(volatile uint32_t *)KHR_HW(0x0400046c) = 2 * ONE;
    *(volatile uint32_t *)KHR_HW(0x04000440) = 2;
    *(volatile uint32_t *)KHR_HW(0x04000454) = 0;
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + 0x00) = 0;
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + 0x0c) = 1;
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + 0x14) = 0;
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + 0x00) = 2;
    *(volatile uint32_t *)((volatile uint8_t *)KHR_HW(0x04000440) + 0x2c) = 3 * ONE; /* MTX_SCALE */
    *(volatile uint32_t *)KHR_HW(0x0400046c) = 3 * ONE;
    *(volatile uint32_t *)KHR_HW(0x0400046c) = 3 * ONE;
    khr_gx_flush();
    CHECK(khr_g3d_read(0x640) == 3 * ONE, "IDENTITY beside a re-handed MTX_MODE word runs before MODE 2: %d",
          (int)khr_g3d_read(0x640));
}

static void test_nonplanar_quad(void)
{
    /* a quad whose vertex colours are not one plane (red at one corner only): the DS interpolates
     * along the left and right edges, then across each row; a fan of two triangles would put a
     * crease along its diagonal (the system sectors' walls, texture coordinates on a trapezoid) */
    static const int32_t quad_v[12] = {-ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2, 0, ONE / 2, ONE / 2, 0,
                                       -ONE / 2, ONE / 2, 0};
    const KhrG3dList *l;
    int k;
    khr_g3d_reset();
    identity_all();
    cmd1(0x29, ATTR(31, 0, CULL_NONE));
    cmd1(0x40, 1); /* quads */
    for (k = 0; k < 4; k++) {
        cmd1(0x20, k == 2 ? RGB5(31, 0, 0) : RGB5(0, 0, 0));
        vtx(quad_v[k * 3], quad_v[k * 3 + 1], quad_v[k * 3 + 2]);
    }
    l = swap_and_show(0);
    CHECK(l->npolys == 1 && l->polys[0].count == 4, "colour quad");
    setup_render(0, 0);
    draw_both(l, "quad with non-planar colours", 0, 0);
    CHECK((px(out_soft, 70, 140) & 63) < 4 && (px(out_soft, 186, 52) & 63) > 50,
          "red only towards the red corner: %08x %08x", px(out_soft, 70, 140), px(out_soft, 186, 52));
}

/* A quad over the screen's middle at depth z, one texture coordinate a corner, in the current attributes. */
static void flat_quad(uint32_t attr, uint32_t color, int32_t size, int32_t z, int back)
{
    static const int8_t corner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    int k;
    cmd1(0x29, attr);
    cmd1(0x40, 1); /* quads */
    cmd1(0x20, color);
    for (k = 0; k < 4; k++) {
        const int8_t *c = corner[back ? 3 - k : k];
        cmd1(0x22, (uint32_t)(c[0] < 0 ? 0 : 8 * 16) | (uint32_t)(c[1] < 0 ? 0 : 8 * 16) << 16);
        vtx(c[0] * size, c[1] * size, z);
    }
    cmd1(0x41, 0);
}

static void test_opaque_texels(void)
{
    /* an A3I5 texture, left half opaque and right half half transparent, on a white polygon; then behind it a
     * translucent red polygon of the same ID and one of another: where the texture is opaque it wrote depth, so
     * neither shows; where it is not, it hides only the one of its own ID */
    const uint32_t a3i5 = 1u << 26 | 0x200 / 8;
    const uint16_t white = RGB5(31, 31, 31);
    const KhrG3dList *l;
    int k, first;
    for (k = 0; k < 64; k++)
        tex_slot[0x200 + k] = (k & 7) < 4 ? 7 << 5 : 3 << 5;
    memcpy(pal_slot + 0x40 * 16, &white, 2);
    for (first = 0; first < 2; first++) { /* red over it (first 0), and it over red of its own ID (first 1) */
        khr_g3d_reset();
        identity_all();
        cmd1(0x2b, 0x40);
        if (first) {
            cmd1(0x2a, 0);
            flat_quad(ATTR(15, 5, CULL_NONE), RGB5(31, 0, 0), ONE / 2, 0, 0);
        }
        cmd1(0x2a, a3i5);
        flat_quad(ATTR(31, 5, CULL_NONE), white, ONE / 2, -ONE / 2, 0);
        if (!first) {
            cmd1(0x2a, 0);
            flat_quad(ATTR(15, 6, CULL_NONE), RGB5(31, 0, 0), ONE / 2, 0, 0);
        }
        l = swap_and_show(1); /* in the order sent */
        setup_render(1 | 8, 31u << 16);
        draw_both(l, first ? "opaque texels over their own ID" : "opaque texels before a farther polygon", 2, 64);
        CHECK(px(out_soft, 100, 96) == (63u | 63u << 8 | 63u << 16 | 31u << 24), "opaque texels: %08x",
              px(out_soft, 100, 96));
        CHECK((px(out_soft, 160, 96) >> 8 & 63) < 40, "translucent texels: %08x", px(out_soft, 160, 96));
        if (have_gl == 1)
            CHECK(px(out_gl, 100, 96) == px(out_soft, 100, 96), "opaque texels in GL: %08x", px(out_gl, 100, 96));
    }
    /* textures switched off: nothing of this polygon is translucent */
    setup_render(8, 31u << 16);
    draw_both(l, "a translucent texture switched off", 2, 64);
}

static void test_front_over_back(void)
{
    /* two quads at the same depth: a front covers an opaque back; a back does not cover a front, nor a front a front */
    static const struct {
        int first_back, second_back, second_shows;
    } cases[4] = {{1, 0, 1}, {0, 1, 0}, {0, 0, 0}, {1, 1, 0}};
    int k;
    for (k = 0; k < 4; k++) {
        const KhrG3dList *l;
        khr_g3d_reset();
        identity_all();
        cmd1(0x2a, 0);
        flat_quad(ATTR(31, 1, CULL_NONE), RGB5(31, 0, 0), ONE / 2, 0, cases[k].first_back);
        flat_quad(ATTR(31, 2, CULL_NONE), RGB5(0, 31, 0), ONE / 4, 0, cases[k].second_back);
        l = swap_and_show(0);
        setup_render(0, 0);
        draw_both(l, "equal depth", 0, 0);
        CHECK((px(out_soft, 128, 96) & 63) == (cases[k].second_shows ? 0u : 63u), "equal depth, case %d: %08x", k,
              px(out_soft, 128, 96));
    }
}

static void test_thin(void)
{
    /* stripes between two rows of pixel centres, and with the upper edge on one: a row each */
    static const int16_t row[3][2] = {{40, 90}, {-216, -150}, {128 + 256, 128 + 256 + 200}}; /* 1/256 of a pixel below row 96 */
    int k;
    for (k = 0; k < 3; k++) {
        const int32_t top = -row[k][0] * ONE / (96 * 256), low = -row[k][1] * ONE / (96 * 256);
        const KhrG3dList *l;
        khr_g3d_reset();
        identity_all();
        cmd1(0x2a, 0);
        cmd1(0x29, ATTR(31, 0, CULL_NONE));
        cmd1(0x40, 1);
        cmd1(0x20, RGB5(31, 31, 31));
        vtx(-ONE / 2, low, 0);
        vtx(ONE / 2, low, 0);
        vtx(ONE / 2, top, 0);
        vtx(-ONE / 2, top, 0);
        l = swap_and_show(0);
        setup_render(0, 0);
        draw_both(l, "a stripe thinner than a pixel", 0, 0);
    }
}

static void test_own_shadow(void)
{
    /* a shadow volume of ID 63 around two quads: it falls on the one of ID 1, not on the one of ID 63 */
    const KhrG3dList *l;
    khr_g3d_reset();
    identity_all();
    cmd1(0x2a, 0);
    cmd1(0x29, ATTR(31, 63, CULL_NONE));
    flat_quad(ATTR(31, 1, CULL_NONE), RGB5(31, 31, 31), ONE / 2, 0, 0);
    flat_quad(ATTR(31, 63, CULL_NONE), RGB5(31, 31, 31), ONE / 4, -ONE / 8, 0);
    flat_quad(ATTR(8, 0, CULL_NONE) | 3u << 4, 0, ONE / 2, ONE / 2, 0);   /* the volume's back: the mask */
    flat_quad(ATTR(8, 63, CULL_NONE) | 3u << 4, 0, ONE / 2, -ONE / 2, 0); /* its front: the shadow */
    l = swap_and_show(1);
    setup_render(8, 0);
    draw_both(l, "a shadow and its own polygon ID", 2, 0);
    CHECK((px(out_soft, 128, 96) & 63) == 63 && (px(out_soft, 80, 96) & 63) < 63, "shadow beside, not on, ID 63: %08x %08x",
          px(out_soft, 128, 96), px(out_soft, 80, 96));
}

static void test_twisted_quad(void)
{
    /* a quad whose corners are not on one plane, through a flat one: its depth goes by edge and row, not by triangle */
    static const int32_t quad_v[12] = {-ONE / 2, -ONE / 2, -ONE / 4, ONE / 2, -ONE / 2, ONE / 4,
                                       ONE / 2,  ONE / 2,  -ONE / 4, -ONE / 2, ONE / 2, ONE / 4};
    const KhrG3dList *l;
    int k;
    khr_g3d_reset();
    identity_all();
    cmd1(0x2a, 0);
    flat_quad(ATTR(31, 1, CULL_NONE), RGB5(0, 0, 31), ONE / 2, 0, 0);
    cmd1(0x29, ATTR(31, 2, CULL_NONE));
    cmd1(0x40, 1);
    for (k = 0; k < 4; k++) {
        cmd1(0x20, k & 1 ? RGB5(31, 0, 0) : RGB5(0, 31, 0)); /* (colours not on a plane either: the quad program) */
        vtx(quad_v[k * 3], quad_v[k * 3 + 1], quad_v[k * 3 + 2]);
    }
    l = swap_and_show(0);
    setup_render(0, 0);
    draw_both(l, "twisted quad", 1, 800); /* 3,072 without the bands (a twist far beyond any of the game's) */
}

int main(void)
{
    test_triangle();
    test_packed_fifo();
    test_cull_and_clip();
    test_matrices();
    test_translucent();
    test_textures();
    test_depth();
    test_nonplanar_quad();
    test_opaque_texels();
    test_front_over_back();
    test_thin();
    test_own_shadow();
    test_twisted_quad();
    test_hook();
    if (have_gl == 0)
        fprintf(stderr, "g3d_test: no offscreen GL ES context: the GL renderer checks were skipped\n");
    printf("g3d_test: %d of %d checks passed%s\n", checks - failures, checks,
           have_gl == 1 ? " (GL renderer included)" : "");
    return failures ? 1 : 0;
}
