/* Tests of the 3D pipeline with small hand-written command streams: the geometry engine's lists
 * (gfx/g3d.h), the GX register hook (render/khr_gx.c), the software reference rasteriser
 * (gpu/gpu3d.c), and the GL ES 2 renderer (render/khr_gl3d.c) against the reference when an
 * offscreen GL ES context can be made (otherwise those checks are skipped, and said so).
 *
 * Run: build/linux/g3d_test (or ctest in build/linux). Exit status 0 when every check passes. */
#include <math.h>
#include <stdint.h>
#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <semaphore.h>
#include <time.h>

#include "../gfx/g3d.h"
#include "../gfx/g3d_interp.h"
#include "../gfx/g3d_queue.h"
#include "../gpu/gpu3d.h"
#include "../render/khr_gl3d.h"
#include "../render/khr_hud.h"
#include "../render/khr_photo.h"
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

/* the geometry engine's thread (gfx/g3d_queue.c), as a host gives it */
int khr_host_geometry_thread(void (*fn)(void));
void *khr_host_sem(int initial);
void khr_host_sem_post(void *sem);
int khr_host_sem_wait(void *sem, unsigned int timeout_us);
static void *thread_entry(void *fn)
{
    ((void (*)(void))fn)();
    return NULL;
}
int khr_host_geometry_thread(void (*fn)(void))
{
    pthread_t t;
    return pthread_create(&t, NULL, thread_entry, (void *)fn) == 0;
}
void *khr_host_sem(int initial)
{
    sem_t *s = (sem_t *)malloc(sizeof *s);
    sem_init(s, 0, (unsigned)initial);
    return s;
}
void khr_host_sem_post(void *sem)
{
    sem_post((sem_t *)sem);
}
int khr_host_sem_wait(void *sem, unsigned int timeout_us)
{
    struct timespec t;
    if (!timeout_us)
        return sem_wait((sem_t *)sem);
    clock_gettime(CLOCK_REALTIME, &t);
    t.tv_nsec += (long)timeout_us * 1000;
    t.tv_sec += t.tv_nsec / 1000000000;
    t.tv_nsec %= 1000000000;
    return sem_timedwait((sem_t *)sem, &t);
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

/* The same list `n` times as large (the sharper 3D, its short programs): wherever the DS's picture is one colour around a
 * pixel, all the pixels that pixel became have that colour (no holes, seams or shifts), but for `allowed` of them. */
static void draw_sharper(const KhrG3dList *list, const char *what, int n, int allowed)
{
    static uint8_t big[1024 * 768 * 4];
    const int w = 256 * n, h = 192 * n;
    int x, y, i, j, c, tw, th, wrong = 0, looked = 0;
    GLuint fbo;
    khr_gl3d_set_size(w, h);
    i = khr_gl3d_draw(list, io, &vram, 1, NULL);
    khr_gl3d_set_size(0, 0);
    CHECK(i, "%s: %d times as large: could not draw", what, n);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, khr_gl3d_texture(&tw, &th), 0);
    CHECK(tw == w && th == h, "%s: the picture is %d x %d, not %d x %d", what, tw, th, w, h);
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, big);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    for (y = 1; y < 191; y++)
        for (x = 1; x < 255; x++) {
            const uint32_t here = px(out_soft, x, y);
            const int a = (int)(here >> 24);
            int plain = 1;
            for (j = -1; j <= 1; j++)
                for (i = -1; i <= 1; i++)
                    for (c = 0; c < 32; c += 8) {
                        const int d = (int)((px(out_soft, x + i, y + j) >> c) & 63) - (int)((here >> c) & 63);
                        plain &= d <= 2 && d >= -2;
                    }
            if (!plain)
                continue;
            for (j = 0; j < n; j++)
                for (i = 0; i < n; i++) {
                    const uint8_t *q = big + ((size_t)(h - 1 - (y * n + j)) * (size_t)w + (size_t)(x * n + i)) * 4;
                    int off = abs(q[3] * 31 / 255 - a) > 2;
                    for (c = 0; c < 3; c++)
                        off |= a && abs(q[c] * 63 / 255 - (int)((here >> (8 * c)) & 63) * a / 31) > 4;
                    wrong += off;
                    looked++;
                }
        }
    CHECK(looked > 0 && wrong <= allowed, "%s: %d times as large: %d of %d pixels are not the DS's (allowed %d)", what, n, wrong, looked,
          allowed);
}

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
    /* (the depth's bands in a twisted quad are as many at any size, so what they leave grows with the picture) */
    draw_sharper(list, what, 2, allowed >= 800 ? allowed * 4 : 0);
    draw_sharper(list, what, 3, allowed >= 800 ? allowed * 9 : 0);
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

/* A quad there is no room for any more (16,384 lie before it, 4 vertices each) is left out, and nothing else changes: the triangle after it,
 * of the same material, is drawn as that material wants it, not as the triangle before the quad. (It lies in the
 * same place and is drawn where the depth is equal: it covers that one, which the other material would not.) */
static void test_no_room_for_quad(void)
{
    enum { QUADS = 16384 };
    const uint32_t less = ATTR(31, 0, CULL_NONE), equal = less | 1u << 14;
    static KhrG3dPolygon polys[QUADS + 3];
    static KhrG3dVertex verts[(QUADS + 1) * 4 + 6];
    static const float square[4][2] = {{2, 2}, {2, 6}, {6, 6}, {6, 2}}, across[3][2] = {{64, 32}, {64, 160}, {192, 96}};
    KhrG3dList list;
    int32_t i, k, n = 0;
    memset(&list, 0, sizeof list);
    memset(polys, 0, sizeof polys);
    memset(verts, 0, sizeof verts);
    for (i = 0; i < QUADS + 3; i++) {
        const int triangle = i == QUADS || i == QUADS + 2;
        KhrG3dPolygon *p = &polys[i];
        p->attr = i > QUADS ? equal : less;
        p->count = triangle ? 3 : 4;
        p->first = n;
        p->ymin = triangle ? 32.0f : 2.0f;
        p->ymax = triangle ? 160.0f : 6.0f;
        for (k = 0; k < p->count; k++) {
            KhrG3dVertex *v = &verts[n++];
            v->x = triangle ? across[k][0] : square[k][0];
            v->y = triangle ? across[k][1] : square[k][1];
            v->z = 0.5f;
            v->w = 4096.0f;
            v->r = i == QUADS + 2 || (!triangle && k == 2) ? 63 : 0; /* (a quad of one plane's colours would be drawn as two triangles) */
            v->g = i == QUADS ? 63 : 0;
        }
    }
    list.polys = polys;
    list.verts = verts;
    list.npolys = QUADS + 3;
    list.nverts = n;
    list.serial = 0x7100u;
    setup_render(0, 0);
    if (have_gl != 1)
        return;
    CHECK(khr_gl3d_draw(&list, io, &vram, 1, out_gl), "no room for a quad: could not draw");
    CHECK(px(out_gl, 100, 96) == (63u | 31u << 24), "no room for a quad: the triangle after it is drawn as the one before it: %08x", px(out_gl, 100, 96));
}

/* The engine on its own thread (gfx/g3d_queue.h) against the engine at once: the same made-up stream (packed words cut
 * anywhere, single words, ports, GXSTAT stores, every command, some numbers that are none) gives the same lists and
 * the same reads. */
static uint32_t seed;
static uint32_t rnd(uint32_t n)
{
    seed = seed * 1103515245u + 12345u;
    return (seed >> 8) % n;
}

typedef struct Seen {
    uint32_t lists, reads, nlists, nreads, npolys;
} Seen;

static uint32_t parameter(unsigned c)
{
    switch (c) {
    case 0x10: return rnd(4);
    case 0x12: return rnd(3) == 0 ? 63 : 1;
    case 0x13: case 0x14: return rnd(32);
    case 0x40: return rnd(4);
    case 0x60: return 0xbfff0000u;
    case 0x29: return 0x001f00c0u | rnd(16);
    case 0x50: return rnd(4);
    default: return c <= 0x1c ? rnd(0x2000) - 0x1000 : rnd(0x10000) << 16 | rnd(0x10000);
    }
}

static void stream(Seen *out)
{
    static const uint8_t all[] = {0x10, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x15, 0x16, 0x17, 0x18, 0x19, 0x1a, 0x1b, 0x1c,
                                  0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28, 0x24, 0x24, 0x23, 0x25, 0x29,
                                  0x2a, 0x2b, 0x30, 0x31, 0x32, 0x33, 0x34, 0x40, 0x40, 0x41, 0x60, 0x70, 0x71, 0x72,
                                  0x00, 0x00, 0x05, 0x44, 0x90};
    static uint32_t words[40000];
    uint32_t v;
    memset(out, 0, sizeof *out);
    seed = 20261222;
    for (v = 0; v < 300; v++) {
        uint32_t n = 0, i, groups = v % 50 == 7 ? 5000 : rnd(400);
        if (v % 5 != 4) { /* a list now and then takes two VBlanks */
            words[n++] = 0x50;
            words[n++] = rnd(4);
        }
        while (groups-- > 0 && n < 39000) {
            uint8_t c[4];
            int k, j;
            for (k = 0; k < 4; k++)
                c[k] = all[rnd(sizeof all)];
            words[n++] = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | (uint32_t)c[3] << 24;
            for (k = 0; k < 4; k++)
                for (j = 0; j < khr_g3d_param_count(c[k]); j++)
                    words[n++] = parameter(c[k]);
        }
        for (i = 0; i < n;) {
            const uint32_t run = rnd(3) == 0 ? 1 : 1 + rnd(rnd(8) == 0 ? 3000 : 60), m = run < n - i ? run : n - i;
            khr_g3dq_words(words + i, m);
            i += m;
            if (rnd(6) == 0) { /* what the game reads back */
                static const uint16_t from[] = {0x600, 0x620, 0x624, 0x628, 0x62c, 0x630, 0x634, 0x640, 0x65c, 0x67c, 0x680, 0x6a0};
                const uint32_t off = rnd(200) == 0 ? 0x604 : from[rnd(sizeof from / sizeof from[0])];
                out->reads = (out->reads ^ khr_g3dq_read(off)) * 16777619u;
                out->nreads++;
            }
            if (rnd(200) == 0)
                khr_g3dq_status_written(rnd(2) << 15 | rnd(4) << 30);
        }
        /* (between packed commands: the words above end with one) */
        khr_g3dq_port(0x440, 2);
        khr_g3dq_port(0x454, 0);
        if (khr_g3dq_vblank()) {
            out->lists = (out->lists ^ khr_g3d_list_hash(khr_g3d_shown())) * 16777619u;
            out->npolys += (uint32_t)khr_g3d_shown()->npolys;
            out->nlists++;
        }
    }
}

static void test_thread(void)
{
    Seen at_once, threaded, again;
    khr_g3d_reset();
    stream(&at_once);
    CHECK(at_once.nlists > 200 && at_once.npolys > 1000 && at_once.nreads > 1000, "the stream is too thin: %u lists, %u polygons, %u reads",
          at_once.nlists, at_once.npolys, at_once.nreads);
    khr_g3d_reset();
    setenv("KHR_GEOMETRY_THREAD", "1", 1);
    CHECK(khr_g3dq_start(), "no geometry thread");
    stream(&threaded);
    CHECK(threaded.nlists == at_once.nlists && threaded.lists == at_once.lists, "the lists differ with the engine on its own thread");
    CHECK(threaded.nreads == at_once.nreads && threaded.reads == at_once.reads, "the reads differ with the engine on its own thread");
    khr_g3dq_finish();
    khr_g3d_reset();
    khr_g3d_shadow_start();
    stream(&again);
    CHECK(again.lists == at_once.lists && again.reads == at_once.reads, "a second run differs");
}

/* The divider and the square root (runtime/khr_hw.c) against plain arithmetic. */
void *khr_io_hook(unsigned int address);
static uint64_t rnd64(void)
{
    const uint64_t v = (uint64_t)rnd(1u << 22) << 42 ^ (uint64_t)rnd(1u << 22) << 21 ^ rnd(1u << 22);
    const uint32_t shift = rnd(64);
    return rnd(4) == 0 ? (uint64_t)0 - (v >> shift) : v >> shift;
}

static void test_arithmetic(void)
{
    int i, wrong_quotients = 0, wrong_roots = 0;
    seed = 7;
    for (i = 0; i < 400000; i++) {
        const int mode = (int)rnd(4);
        int64_t num = (int64_t)rnd64(), den = (int64_t)rnd64(), n, d, q, r;
        if (rnd(8) == 0)
            num = den * (int64_t)rnd(1u << 20) + (int64_t)rnd(3) - 1; /* at a whole quotient */
        if (rnd(100) == 0)
            den = (int64_t)rnd(3) - 1;
        if (rnd(100) == 0)
            num = INT64_MIN;
        *(volatile uint16_t *)khr_io_hook(0x04000280) = (uint16_t)mode;
        memcpy(khr_hw_io + 0x290, &num, 8);
        memcpy(khr_hw_io + 0x298, &den, 8);
        n = mode == 0 ? (int32_t)num : num;
        d = mode < 2 ? (int32_t)den : den;
        q = d == 0 ? (n < 0 ? 1 : -1) : n == INT64_MIN && d == -1 ? n : n / d;
        r = d == 0 ? n : n == INT64_MIN && d == -1 ? 0 : n % d;
        if (mode == 0)
            q = (int32_t)q, r = (int32_t)r;
        if (*(volatile int64_t *)khr_io_hook(0x040002a0) != q || *(volatile int64_t *)khr_io_hook(0x040002a8) != r ||
            (*(volatile uint16_t *)khr_io_hook(0x04000280) & 0xc000) != (den == 0 ? 0x4000 : 0))
            wrong_quotients++;
        {
            const uint16_t wide = (uint16_t)rnd(2);
            const uint64_t near = (uint64_t)rnd(1u << 16) << 16 | rnd(1u << 16);
            uint64_t x = rnd(2) ? (uint64_t)num : near * near + rnd(3) - 1, root;
            *(volatile uint16_t *)khr_io_hook(0x040002b0) = wide;
            memcpy(khr_hw_io + 0x2b8, &x, 8);
            if (!wide)
                x = (uint32_t)x;
            root = *(volatile uint32_t *)khr_io_hook(0x040002b4);
            if (root * root > x || (root < 0xffffffffu && (root + 1) * (root + 1) <= x))
                wrong_roots++;
        }
    }
    CHECK(wrong_quotients == 0, "%d wrong quotients", wrong_quotients);
    CHECK(wrong_roots == 0, "%d wrong roots", wrong_roots);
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

/* The picture between two lists built ahead into memory the host lends, too small for it at first: it must be drawn all
 * the same, and larger memory be lent, so that the next one is built (once it stayed too small for good, and every such
 * picture was made again by the thread that draws). */
static void *lend_memory(unsigned int size)
{
    unsigned int *p = (unsigned int *)malloc(size + 16);
    p[0] = size;
    return p + 4;
}
static void lent_used(unsigned int target, void *memory)
{
    glBufferData(target, (GLsizeiptr)((unsigned int *)memory)[-4], memory, GL_STREAM_DRAW);
}
static void lent_back(void *memory)
{
    free((unsigned int *)memory - 4);
}

static int on_screen; /* many_quads as the game's HUD has its plates: flat, w 1024 */

static void many_quads(int32_t shift)
{
    int k;
    khr_g3d_reset();
    identity_all();
    if (on_screen) {
        uint32_t m[16] = {0};
        m[0] = m[5] = m[10] = m[15] = 1024 * ONE;
        cmd1(0x10, 0);
        cmd(0x16, 16, m);
        cmd1(0x10, 2);
    }
    cmd1(0x2a, 0);
    for (k = 0; k < 1000; k++) {
        const int32_t x = -ONE + (k % 40) * 200 + shift, y = -ONE + (k / 40) * 300;
        cmd1(0x29, ATTR(31, 1, CULL_NONE));
        cmd1(0x40, 1);
        cmd1(0x20, RGB5(k & 31, (k >> 3) & 31, 31 - (k & 31)));
        vtx(x, y, 0);
        vtx(x + 150, y, 0);
        vtx(x + 150, y + 200, 0);
        vtx(x, y + 200, 0);
    }
}

static void test_lent_memory(void)
{
    static KhrG3dList older, newer, spare, between;
    static KhrG3dInterp work;
    static uint32_t want[256 * 192];
    KhrGl3dBuilt *b;
    int pass, k, differ;
    if (have_gl != 1)
        return;
    many_quads(0);
    khr_g3d_list_copy(&older, swap_and_show(0));
    many_quads(20);
    khr_g3d_list_copy(&newer, swap_and_show(0));
    setup_render(0, 0);
    CHECK(khr_g3d_interpolate(&work, &older, &newer, 0.5f, &between) && between.npolys == 1000, "lent memory: %d polygons",
          between.npolys);
    between.serial = 0x7000;
    khr_gl3d_draw(&between, io, &vram, 1, want);
    khr_gl3d_stream_alloc = lend_memory;
    khr_gl3d_stream_use = lent_used;
    khr_gl3d_stream_free = lent_back;
    b = khr_gl3d_built_new();
    for (pass = 0; pass < 4; pass++) {
        const int there = khr_gl3d_build_between(b, &work, &older, &newer, &spare, 0x7001u + (uint32_t)pass, 0, 0);
        const int built_so = there && khr_gl3d_built_fits(b, io, 1);
        CHECK(there, "lent memory: no picture in pass %d", pass);
        CHECK(built_so == (pass > 0), "lent memory: pass %d %s", pass, built_so ? "fitted" : "did not fit");
        CHECK(built_so ? spare.npolys == 0 : spare.npolys == 1000, "lent memory: pass %d leaves %d polygons", pass, spare.npolys);
        khr_gl3d_use_built(b);
        khr_gl3d_draw(&spare, io, &vram, 1, out_gl);
        for (k = differ = 0; k < 256 * 192; k++)
            differ += out_gl[k] != want[k];
        CHECK(differ == 0, "lent memory: %d pixels differ in pass %d", differ, pass);
    }
    khr_gl3d_build_between(b, &work, &older, &newer, &spare, 0x7010u, 0, 0);
    khr_gl3d_set_columns(41);
    CHECK(!khr_gl3d_built_fits(b, io, 1), "lent memory: built for other columns, yet it fits");
    khr_gl3d_set_columns(0);
    khr_gl3d_stream_alloc = NULL;
}

#define WIDE (256 + 2 * 41)
/* The last picture with the columns beside the DS's, which khr_gl3d_draw does not give back. */
static void read_wide(uint32_t *to)
{
    int w = 0, h = 0;
    unsigned int fbo;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, khr_gl3d_texture(&w, &h), 0);
    CHECK(w == WIDE && h == 192, "a picture of %d x %d", w, h);
    if (w == WIDE && h == 192)
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, to);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
}

/* The HUD goes to the picture's edges between the two threads' halves of a picture: what they made is not put together. */
static void test_halves_apart(void)
{
    static KhrG3dList older, newer, spare, spare2, between;
    static KhrG3dInterp work;
    static uint32_t want[WIDE * 192], got[WIDE * 192];
    static uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS];
    KhrGl3dBuilt *b[2];
    KhrGl3dHalf half[2];
    int pass, k, differ, shown;
    if (have_gl != 1)
        return;
    on_screen = 1;
    many_quads(0);
    khr_g3d_list_copy(&older, swap_and_show(0));
    many_quads(20);
    khr_g3d_list_copy(&newer, swap_and_show(0));
    on_screen = 0;
    setup_render(0, 0);
    khr_gl3d_set_columns(41);
    cells[20][0] = KHR_HUD_SHOWS;
    khr_hud_set(cells, NULL, NULL, NULL);
    CHECK(khr_g3d_interpolate(&work, &older, &newer, 0.5f, &between) && between.npolys == 1000, "halves: %d polygons", between.npolys);
    between.serial = 0x7100;
    khr_gl3d_draw(&between, io, &vram, 1, NULL);
    read_wide(want);
    b[0] = khr_gl3d_built_new();
    b[1] = khr_gl3d_built_new();
    for (pass = 0; pass < 2; pass++) { /* the HUD as it was for both, then changed after the first */
        khr_hud_set(pass ? NULL : cells, NULL, NULL, NULL);
        CHECK(khr_g3d_between_plan(&work, &older, &newer), "halves: no plan");
        khr_gl3d_between_half(b[0], &work, &older, &newer, 0, &spare, 0, 41, &half[0]);
        khr_hud_set(cells, NULL, NULL, NULL);
        khr_gl3d_between_half(b[1], &work, &older, &newer, 1, &spare2, 0, 41, &half[1]);
        CHECK(khr_gl3d_between_end(&work, &older, &newer, &spare, &spare2, &half[0], &half[1], 0x7101u + (uint32_t)pass), "halves: no picture");
        CHECK(khr_gl3d_built_fits(b[1], io, 1) == !pass, "halves: pass %d %s", pass, pass ? "fits" : "does not fit");
        khr_gl3d_use_built(b[1]);
        khr_gl3d_draw(&spare, io, &vram, 1, NULL);
        read_wide(got);
        for (k = differ = shown = 0; k < WIDE * 192; k++) {
            differ += got[k] != want[k];
            shown += got[k] != 0;
        }
        CHECK(differ == 0 && shown > 10000, "halves: %d pixels differ in pass %d", differ, pass);
    }
    khr_hud_set(NULL, NULL, NULL, NULL);
    khr_gl3d_set_columns(0);
}

/* The camera before a model, as the game loads it: the projection, then the view as the position matrix (or multiplied into the projection). It swings
 * round the origin, 4 away from it, by `degrees`. */
static void swinging_camera(double degrees, int into_projection)
{
    const double a = degrees * 3.14159265358979 / 180.0;
    const uint32_t proj[16] = {5328, 0, 0, 0, 0, 7103, 0, 0, 0, 0, (uint32_t)-4096, (uint32_t)-4096, 0, 0, (uint32_t)-820, 0};
    uint32_t view[12] = {0};
    view[0] = view[8] = (uint32_t)(int32_t)lround(cos(a) * ONE);
    view[2] = (uint32_t)(int32_t)lround(sin(a) * ONE);
    view[6] = (uint32_t)-(int32_t)view[2];
    view[4] = ONE;
    view[11] = (uint32_t)(-4 * ONE);
    cmd1(0x10, 0);
    cmd(0x16, 16, proj);
    if (into_projection)
        cmd(0x19, 12, view);
    cmd1(0x10, 2);
    if (into_projection)
        cmd(0x15, 0, NULL);
    else
        cmd(0x17, 12, view);
}

/* A row of blox alike from number `first` on, each a model of its own, and one thing that moves, seen by the camera at `degrees`. */
static void blox_row(double degrees, int first, int32_t moved)
{
    int k;
    khr_g3d_reset();
    cmd1(0x60, 0xbfff0000u);
    for (k = first; k <= 12; k++) {
        const uint32_t place[3] = {(uint32_t)(k == 12 ? moved : (k - 6) * ONE), 0, (uint32_t)(k == 12 ? ONE : 0)};
        swinging_camera(degrees, k == 5);
        cmd(0x1c, 3, place);
        if (k == 3) { /* the game sets the projection aside to read a matrix back */
            cmd1(0x10, 0);
            cmd(0x11, 0, NULL);
            cmd(0x15, 0, NULL);
            cmd1(0x12, 1);
            cmd1(0x10, 2);
        }
        cmd1(0x29, ATTR(31, k == 12 ? 2 : 1, CULL_NONE));
        cmd1(0x40, 1);
        vtx(-ONE / 2, -ONE / 2, 0);
        vtx(ONE / 2, -ONE / 2, 0);
        vtx(ONE / 2, ONE / 2, ONE / 4);
        vtx(-ONE / 2, ONE / 2, ONE / 4);
    }
}

static void test_known_camera(void)
{
    static KhrG3dList older, newer, middle;
    static KhrG3dInterp work;
    static const double turns[3] = {1.0, 30.0, 52.0}; /* the mean of two places, the cameras' own way, and what looks like a cut and is none */
    const int was = khr_g3d_interp_cameras;
    int n, i, k;
    for (n = 0; n < 3; n++) {
        double worst = 0.0;
        blox_row(0.0, 0, 0);
        khr_g3d_list_copy(&older, swap_and_show(0));
        blox_row(turns[n], 1, ONE / 2); /* the first is out of the view: each has its neighbour for a partner */
        khr_g3d_list_copy(&newer, swap_and_show(0));
        blox_row(turns[n] / 2, 1, ONE / 4);
        khr_g3d_list_copy(&middle, swap_and_show(0));
        CHECK(newer.ncameras == 1, "known camera: %d cameras in the list", newer.ncameras);
        CHECK(newer.npre == 12 && KHR_G3D_CAMERA_OF(&newer.pre[2]) == 0 && KHR_G3D_CAMERA_OF(&newer.pre[4]) == 0 &&
                  KHR_G3D_MODEL_OF(&newer.pre[4]) == KHR_G3D_MODEL_OF(&newer.pre[3]) + 1, "known camera: the polygons do not say which is theirs");
        khr_g3d_interp_cameras = 1;
        CHECK(khr_g3d_between_plan(&work, &older, &newer) && work.known && work.camera == 1, "known camera: %.0f degrees taken for a cut", turns[n]);
        for (i = 0; i < newer.npre; i++) {
            KhrG3dPreVertex mid[4];
            khr_g3d_between_vertices(&work, &older, &newer, i, mid);
            for (k = 0; k < 4; k++) {
                const int32_t *a = mid[k].word, *b = middle.pre_verts[middle.pre[i].first + k].word;
                if (b[3] > ONE / 2)
                    worst = fmax(worst, 128.0 * hypot((double)a[0] / a[3] - (double)b[0] / b[3], (double)a[1] / a[3] - (double)b[1] / b[3]));
            }
        }
        CHECK(worst < 0.25, "known camera: %.2f pixels off at %.0f degrees", worst, turns[n]);
    }
    blox_row(120.0, 1, 0); /* another camera: the newer list as it is */
    khr_g3d_list_copy(&newer, swap_and_show(0));
    CHECK(khr_g3d_between_plan(&work, &older, &newer) && work.camera == -1, "known camera: a cut not seen");
    khr_g3d_interp_cameras = 0;
    CHECK(khr_g3d_between_plan(&work, &older, &newer) && !work.known, "known camera: used though switched off");
    newer.ncameras = 0;
    khr_g3d_interp_cameras = 1;
    CHECK(khr_g3d_between_plan(&work, &older, &newer) && !work.known, "known camera: used though the list has none");
    khr_g3d_interp_cameras = was;
    khr_g3d_interp_free(&work);
    khr_g3d_list_free(&older);
    khr_g3d_list_free(&newer);
    khr_g3d_list_free(&middle);
}

/* Photo mode (render/khr_photo.c): the list held, seen by a camera elsewhere, is the list the game would have drawn from there. */
static void test_photo(void)
{
    static KhrG3dList held, there;
    static const int32_t plate[9] = {-ONE / 2, -ONE / 2, 0, ONE / 2, -ONE / 2, 0, 0, ONE / 2, 0};
    KhrPhotoView v;
    const KhrG3dList *l;
    double worst = 0.0;
    int i, k, n = 0;
    blox_row(0.0, 0, 0);
    khr_g3d_list_copy(&held, swap_and_show(0));
    CHECK(khr_photo_begin(&held, 4.0), "photo: no camera found");
    v = *khr_photo_view();
    CHECK(!v.moved && fabs(v.eye[2] - 4.0) < 0.01 && fabs(v.eye[0]) + fabs(v.eye[1]) + fabs(v.yaw) + fabs(v.pitch) < 0.01,
          "photo: begins at %.2f %.2f %.2f, %.2f %.2f", v.eye[0], v.eye[1], v.eye[2], v.yaw, v.pitch);
    l = khr_photo_list(&held, &v);
    CHECK(l && l->npolys == held.npolys && l->nverts == held.nverts && !memcmp(l->verts, held.verts, sizeof *l->verts * (size_t)held.nverts),
          "photo: not the game's picture before the camera moves");
    /* swung round by 30 degrees */
    blox_row(30.0, 0, 0);
    khr_g3d_list_copy(&there, swap_and_show(0));
    v.moved = 1;
    v.yaw = 30.0 * 3.14159265358979 / 180.0;
    v.eye[0] = 4.0 * sin(v.yaw);
    v.eye[2] = 4.0 * cos(v.yaw);
    l = khr_photo_list(&held, &v);
    CHECK(l && l->npolys == there.npolys && l->nverts == there.nverts, "photo: %d polygons from there, %d of the game's", l ? l->npolys : -1,
          there.npolys);
    for (i = 0; l && i < l->nverts && i < there.nverts; i++)
        if (there.verts[i].w > ONE / 2) {
            worst = fmax(worst, hypot(l->verts[i].x - there.verts[i].x, l->verts[i].y - there.verts[i].y));
            n++;
        }
    CHECK(n > 20 && worst < 0.25, "photo: %.2f pixels off (%d corners)", worst, n);
    /* it stays near, and not under the ground */
    CHECK(khr_photo_begin(&held, 4.0), "photo: no camera found");
    for (k = 0; k < 600; k++)
        khr_photo_move(1.0 / 60, 0.3, 1, -1, 0.1, 1);
    v = *khr_photo_view();
    CHECK(v.moved && sqrt(v.eye[0] * v.eye[0] + v.eye[1] * v.eye[1] + v.eye[2] * v.eye[2]) < 12.1 && v.eye[1] > -1.01 && v.pitch > -1.51,
          "photo: went to %.2f %.2f %.2f", v.eye[0], v.eye[1], v.eye[2]);
    khr_photo_reset();
    CHECK(!khr_photo_view()->moved, "photo: not back where it began");
    /* a screen's plate alone has no camera to move, and beside a world it is left out */
    khr_g3d_reset();
    identity_all();
    triangle(ATTR(31, 0, CULL_NONE), RGB5(31, 0, 0), plate);
    khr_g3d_list_copy(&there, swap_and_show(0));
    CHECK(!khr_photo_begin(&there, 4.0), "photo: a flat picture taken for a world");
    khr_g3d_list_free(&held);
    khr_g3d_list_free(&there);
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
    test_no_room_for_quad();
    test_opaque_texels();
    test_front_over_back();
    test_thin();
    test_own_shadow();
    test_twisted_quad();
    test_lent_memory();
    test_halves_apart();
    test_known_camera();
    test_photo();
    test_hook();
    test_arithmetic();
    test_thread(); /* last: the engine stays on its thread */
    if (have_gl == 0)
        fprintf(stderr, "g3d_test: no offscreen GL ES context: the GL renderer checks were skipped\n");
    printf("g3d_test: %d of %d checks passed%s\n", checks - failures, checks,
           have_gl == 1 ? " (GL renderer included)" : "");
    return failures ? 1 : 0;
}
