/* The DS's 2D engines composed on the GPU (khr_gl2d.h). Our own code; the rules are those of the
 * software reference (gpu/gpu2d.c), which this follows step by step:
 *
 * - Memory: every 2D VRAM area as the engines see it (through VRAMCNT's page tables), the extended
 *   palettes and the standard palettes, laid end to end in one LUMINANCE_ALPHA texture of 512 x 1122
 *   texels (two bytes a texel, 1 KiB a row). Each frame only the 16 KiB pages whose bytes changed are
 *   sent (glTexSubImage2D of their 16 rows).
 * - OBJ: each engine's sprites are drawn as quads into a 256x192 target, in reverse DS priority order
 *   (attribute 2's priority, then the OAM index) so that the one the DS shows is drawn last; a texel's
 *   colour (5 bits a channel) shares its byte with the priority and the mode, and the OBJ window's
 *   sprites mark the alpha channel in a second pass.
 * - Composition: one full-screen pass per engine. A program per set of BG kinds (text 16/256 colours,
 *   affine, extended affine, bitmaps, the 3D), made when first needed; each pixel fetches its BG dots,
 *   picks the first two layers by priority under the window mask, and applies the blending, the 3D's
 *   own alpha and the master brightness, all in the DS's integer steps (floats holding integers:
 *   exact below 2^24). Picks and effects are weights (step, mix), not branches: the Vita's shader
 *   compiler failed on branches on uniforms (docs/port/vita.md).
 * - The 3D layer is the 3D renderer's own colour texture (premultiplied alpha), turned into the
 *   layer's 6-bit colour and 5-bit alpha as the read-back does, at the finer grid when the 3D is drawn
 *   larger than 256x192: the 2D stays at the DS's dots.
 *
 * Not modelled, as in the reference: OBJ mosaic, a bitmap OBJ's alpha. The VRAM and main-memory
 * display modes go to the software engine (khr_gl2d_frame returns 0). */
#include "khr_gl2d.h"
#include "../gpu/parts.h"
#include "khr_glcache.h"
#include "../runtime/khr_prof.h"
#include "../runtime/khr_runtime.h"
#include "khr_hud.h"
#include "khr_hudsize.h"
#include "khr_hw.h"
#include "khr_layout.h"

unsigned long khr_frame_number(void); /* render/khr_display.c */

#include <GLES2/gl2.h>
#ifdef __vita__
void *vglGetTexDataPointer(GLenum target); /* vitaGL.h (which does not mix with GLES2/gl2.h) */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#define W KHR_SCREEN_W
#define H KHR_SCREEN_H

/* --- The memory texture ---------------------------------------------------------- */

#define MEM_W 512 /* texels a row: 1 KiB */
#define ROW_BYTES (MEM_W * 2)
#define PAL_OFFSET 0x118000u
#define MEM_BYTES (PAL_OFFSET + 0x800u)
#define MEM_ROWS 1122 /* MEM_BYTES / ROW_BYTES; the shaders hold the number too */

/* where each 2D area starts in the memory texture, in the order of vram_map.h's areas, each as large as
 * khr_vram_area_size gives (the OBJ extended palettes take a 16 KiB page; checked in setup) */
static const uint32_t area_offset[8] = {0x000000, 0x080000, 0x0c0000, 0x0e0000,
                                        0x100000, 0x108000, 0x10c000, 0x114000};

static uint8_t mem[MEM_BYTES] __attribute__((aligned(16))); /* what the texture holds */
static uint8_t zero_page[KHR_VRAM_PAGE] __attribute__((aligned(16)));
static uint32_t row_changed[MEM_ROWS]; /* the sync (sync_count) that last changed each row */
static uint32_t sync_count;

/* The memory texture is a ring of textures on the Vita, written in place (vglGetTexDataPointer): vitaGL
 * copies a whole texture the GPU may still read at every glTexSubImage2D (~7 ms a frame for 1.1 MiB), and
 * a ring member is written only when the GPU is done with it (RING frames later). Each member is brought
 * up to date with the rows changed since its own last frame. Elsewhere one texture and glTexSubImage2D. */
#ifdef __vita__
#define RING 4
#else
#define RING 1
#endif
static GLuint mem_ring[RING];
static uint8_t *ring_data[RING]; /* the texture's own storage (Vita), or NULL: glTexSubImage2D */
static uint32_t ring_synced[RING]; /* the sync each member is up to date with */
static int ring_at;

static int state; /* 0 not set up, 1 ready, -1 failed */
static GLuint mem_tex, lines_tex, quad_vbo;
static GLuint clear_tex; /* one transparent texel */
static GLuint obj_prog;
/* A target for each engine's four BG layers and its OBJ layer (layer 4), kept from frame to frame: a
 * layer is drawn again only when what it shows changed (its uniforms, or the memory it reads), and a
 * screen composed again only when a layer or its own uniforms changed (each target drawn costs the
 * Vita's GPU a scene, and the passes are its largest cost). */
static GLuint layer_fbo[2][5], layer_tex[2][5];
static GLuint scr_fbo[2], scr_tex[2], soft_tex[2];
static int scr_scale[2], scr_cols[2];
static int showing_soft[2];
static uint8_t lines[2][W][4];

/* Uniform values recorded before they are set, so that a pass can be compared with the last one. */
typedef struct Rec {
    int n;
    GLint loc[24];
    float v[24][4];
} Rec;
static Rec rec;

static void put4(GLint loc, float a, float b, float c, float d)
{
    if (rec.n < 24) {
        rec.loc[rec.n] = loc;
        rec.v[rec.n][0] = a;
        rec.v[rec.n][1] = b;
        rec.v[rec.n][2] = c;
        rec.v[rec.n][3] = d;
        rec.n++;
    }
}

static int rec_same(const Rec *old)
{
    return old->n == rec.n && memcmp(old->loc, rec.loc, sizeof(GLint) * (size_t)rec.n) == 0 &&
           memcmp(old->v, rec.v, sizeof(float) * 4 * (size_t)rec.n) == 0;
}

static void rec_apply(void)
{
    int i;
    for (i = 0; i < rec.n; i++)
        glUniform4fv(rec.loc[i], 1, rec.v[i]);
}

/* A rectangle of a screen's dots: x0, y0, and the first outside x1, y1; empty when x1 <= x0. */
typedef int Box[4];

static int box_empty(const int *b)
{
    return b[2] <= b[0] || b[3] <= b[1];
}

static void box_set(int *b, int x0, int y0, int x1, int y1)
{
    b[0] = x0 < 0 ? 0 : x0;
    b[1] = y0 < 0 ? 0 : y0;
    b[2] = x1 > W ? W : x1;
    b[3] = y1 > H ? H : y1;
    if (box_empty(b))
        b[0] = b[1] = b[2] = b[3] = 0;
}

static void box_add(int *b, const int *with)
{
    if (box_empty(with))
        return;
    if (box_empty(b)) {
        memcpy(b, with, sizeof(Box));
        return;
    }
    b[0] = with[0] < b[0] ? with[0] : b[0];
    b[1] = with[1] < b[1] ? with[1] : b[1];
    b[2] = with[2] > b[2] ? with[2] : b[2];
    b[3] = with[3] > b[3] ? with[3] : b[3];
}

static unsigned long box_dots(const int *b)
{
    return box_empty(b) ? 0 : (unsigned long)(b[2] - b[0]) * (unsigned long)(b[3] - b[1]);
}

static const Box whole_box = {0, 0, W, H};

/* A text BG's picture cell by cell (33 x 25 tiles reach into the screen), a hash each of the map entry, its tile and its palette: from
 * two of them, where the picture changed. */
enum { CELLS_X = 33, CELLS_Y = 25 };
typedef uint32_t Cells[CELLS_Y][CELLS_X][2];
static uint32_t empty_tile[2]; /* the hash of a tile with nothing in it (bg_content) */

typedef struct LayerCache {
    int valid, prog;
    int tex_there;           /* (BG) layer_tex holds it (not when it came from the grounds kept) */
    int ground;              /* (BG) 1 + its place in grounds; 0: none */
    Rec rec;
    uint32_t drawn;          /* sync_count when drawn */
    uint8_t oam[0x400];      /* (OBJ) */
    uint32_t obj_bits;       /* (OBJ) DISPCNT's OBJ bits, on */
    uint32_t content[2];     /* (BG) what it showed (bg_content), when `known` */
    Box shown;               /* (BG) no dot of it is outside */
    int known;
} LayerCache;
static LayerCache layer_cache[2][5];
static Cells layer_cells[2][4];
static struct {
    int valid, scale, cols, blank, soft;
    int alone; /* only the parts were drawn: the whole is an older one */
    int split, back; /* composed apart from the 3D; with what is behind it */
    const void *plan; /* the HUD's places (khr_hud_now), NULL: all in the middle */
    unsigned int version3d; /* the 3D picture composed in (khr_gl3d_version) */
    Rec rec;
    uint8_t lines[W][2];
} compose_cache[2];
static void view_scissor(int screen);
static void box_scissor(const int *box, int screen);

static void invalidate(int engine)
{
    int b;
    for (b = 0; b < 5; b++)
        layer_cache[engine][b].valid = layer_cache[engine][b].tex_there = layer_cache[engine][b].ground = 0;
    compose_cache[engine].valid = 0;
}
static int caching = -1; /* KHR_2D_CACHE=0: every pass every frame (to measure) */
static uint32_t pal_changed[4]; /* the sync that last changed each 512-byte quarter of the palettes */

static void mark(uint32_t offset, uint32_t length)
{
    uint32_t r;
    for (r = offset / ROW_BYTES; r < (offset + length + ROW_BYTES - 1) / ROW_BYTES && r < MEM_ROWS; r++)
        row_changed[r] = sync_count;
}

/* Whether n bytes (a multiple of 32, both 4-aligned) differ: words, eight at a time (newlib's memcmp on the
 * Vita goes byte by byte). */
static int differs(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    const uint32_t *x = (const uint32_t *)(const void *)a, *y = (const uint32_t *)(const void *)b;
    uint32_t i;
#if defined(__ARM_NEON)
    /* mostly the same, and in no cache: asked for ahead, and looked at once at the end */
    if (n % 32 == 0) {
        uint32x4_t any = vdupq_n_u32(0);
        uint32x2_t any2;
        for (i = 0; i < n / 4; i += 8) {
            __builtin_prefetch(x + i + 48);
            __builtin_prefetch(y + i + 48);
            any = vorrq_u32(any, vorrq_u32(veorq_u32(vld1q_u32(x + i), vld1q_u32(y + i)),
                                           veorq_u32(vld1q_u32(x + i + 4), vld1q_u32(y + i + 4))));
        }
        any2 = vorr_u32(vget_low_u32(any), vget_high_u32(any));
        return (vget_lane_u32(any2, 0) | vget_lane_u32(any2, 1)) != 0;
    }
#endif
    for (i = 0; i < n / 4; i += 8)
        if ((x[i] ^ y[i]) | (x[i + 1] ^ y[i + 1]) | (x[i + 2] ^ y[i + 2]) | (x[i + 3] ^ y[i + 3]) |
            (x[i + 4] ^ y[i + 4]) | (x[i + 5] ^ y[i + 5]) | (x[i + 6] ^ y[i + 6]) | (x[i + 7] ^ y[i + 7]))
            return 1;
    return 0;
}

/* Which VRAM is looked at each sync. The write paths mark the storage they write (khr_vram_written): a
 * page whose storage moved (VRAMCNT) is compared whole, a marked granule (1 KiB) is compared, and every
 * frame a slice of the rest (all of it in KHR_RENDER2D=check, or with KHR_DIRTY=0) catches the stores
 * the game's C makes through VRAM pointers of its own; what that finds is counted and its first cases
 * reported. */
#define GRAIN (1u << KHR_VRAM_GRAIN_SHIFT)
#define SCAN_SLICES 16
static const uint8_t *page_src[8][KHR_AREA_MAX_PAGES]; /* each page's storage at the last sync */
static uint32_t grain_seen[KHR_VRAM_GRAINS];          /* the write number each granule was synced at */
#define HOT_SYNCS 600
static uint16_t hot[KHR_VRAM_GRAINS];                 /* syncs left to look at a granule found written unseen */
static int scan_all = -1;
static unsigned scan_at;
static unsigned long unmarked, unmarked_reported;

static int grain_of(const uint8_t *p)
{
    const uintptr_t at = (uintptr_t)p - (uintptr_t)khr_hw_vram;
    return at < KHR_VRAM_SIZE && at % GRAIN == 0 ? (int)(at >> KHR_VRAM_GRAIN_SHIFT) : -1;
}

/* Granule-sized pieces of a page: copied in (and their rows marked) where they differ. */
static void sync_piece(int area, uint32_t off, const uint8_t *src, uint32_t n, int expected)
{
    uint8_t *dst = mem + area_offset[area] + off;
    const int g = grain_of(src);
    khr_prof_count(KHR_COUNT_COMPARED_KIB, n);
    uint32_t first = 0;
    if (!differs(dst, src, n))
        return;
    while (first < n && dst[first] == src[first])
        first++;
    memcpy(dst, src, n);
    mark(area_offset[area] + off, n);
    if (!expected) {
        if (g >= 0)
            hot[g] = HOT_SYNCS; /* written by a path not marked: looked at every frame for a while */
        unmarked++;
        khr_prof_count(KHR_COUNT_UNMARKED, 1);
        if (unmarked_reported < 8) {
            unmarked_reported++;
            fprintf(stderr, "khrevita: 2D memory: area %d offset 0x%05x changed with no write seen (frame %lu)\n", area,
                    (unsigned)(off + first), khr_frame_number());
        }
    }
}

static void sync_area(const KhrVramPages *vram, int area, unsigned slice)
{
    const uint32_t size = khr_vram_area_size[area];
    uint32_t off;
    for (off = 0; off < size; off += KHR_VRAM_PAGE) {
        const uint32_t n = size - off < KHR_VRAM_PAGE ? size - off : KHR_VRAM_PAGE;
        const unsigned p = off / KHR_VRAM_PAGE;
        const uint8_t *src = vram->page[area][p];
        const int g0 = src ? grain_of(src) : -1;
        uint32_t k;
        if (!src)
            src = zero_page;
        if (src == zero_page && page_src[area][p] == zero_page)
            continue; /* unmapped, and its zeroes are in already */
        if (src != page_src[area][p] || g0 < 0 || scan_all) {
            /* moved, unmapped or not in granules: the whole page */
            for (k = 0; k < n; k += GRAIN)
                sync_piece(area, off + k, src + k, n - k < GRAIN ? n - k : GRAIN,
                           src != page_src[area][p] || g0 < 0 || (g0 >= 0 && grain_seen[g0 + k / GRAIN] != khr_vram_grain_write[g0 + k / GRAIN]));
            page_src[area][p] = src;
            if (g0 >= 0)
                for (k = 0; k < n; k += GRAIN)
                    grain_seen[g0 + k / GRAIN] = khr_vram_grain_write[g0 + k / GRAIN];
            continue;
        }
        for (k = 0; k < n; k += GRAIN) {
            const int g = g0 + (int)(k / GRAIN);
            /* The sprites' extended palettes are looked at every time, as the standard ones are (8 KiB an engine): the game fades single
             * colours there with plain writes (the floor's code on an avatar's card), which would show up to 16 frames late. */
            const int written = grain_seen[g] != khr_vram_grain_write[g] || area == KHR_AREA_AOBJEXT || area == KHR_AREA_BOBJEXT;
            if (hot[g])
                hot[g]--;
            if (written || hot[g] || (unsigned)g % SCAN_SLICES == slice) {
                sync_piece(area, off + k, src + k, n - k < GRAIN ? n - k : GRAIN, written);
                grain_seen[g] = khr_vram_grain_write[g];
            }
        }
    }
}

/* The ring member for this frame, brought up to date. */
static void upload_rows(void)
{
    const int k = ring_at;
    int r = 0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_ring[k]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    while (r < (int)MEM_ROWS) {
        int end;
        if (row_changed[r] <= ring_synced[k]) {
            r++;
            continue;
        }
        for (end = r; end < (int)MEM_ROWS && row_changed[end] > ring_synced[k]; end++)
            ;
        if (ring_data[k])
            memcpy(ring_data[k] + (size_t)r * ROW_BYTES, mem + (size_t)r * ROW_BYTES, (size_t)(end - r) * ROW_BYTES);
        else
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, r, MEM_W, end - r, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
                            mem + (size_t)r * ROW_BYTES);
        khr_prof_count(KHR_COUNT_UPLOAD_KIB, (unsigned long)(end - r) * ROW_BYTES);
        r = end;
    }
    ring_synced[k] = sync_count;
    mem_tex = mem_ring[k];
}

/* --- Shaders ------------------------------------------------------------------- */

#define STR2(x) #x
#define STR(x) STR2(x)

static const char *common_source =
    "precision highp float;\n"
    "uniform sampler2D u_mem;\n"
    "vec4 mem(float a) {\n"
    "    float t = floor(a * 0.5);\n"
    "    float rw = floor(t / 512.0);\n"
    "    return floor(texture2D(u_mem, vec2((t - rw * 512.0 + 0.5) / 512.0, (rw + 0.5) / 1122.0)) * 255.0 + 0.5);\n"
    "}\n"
    "float rd8(float a) { vec4 v = mem(a); return mix(v.r, v.a, a - 2.0 * floor(a * 0.5)); }\n"
    "float rd16(float a) { vec4 v = mem(a); return v.r + v.a * 256.0; }\n"
    "vec3 c555(float c) { return vec3(mod(c, 32.0), mod(floor(c / 32.0), 32.0), mod(floor(c / 1024.0), 32.0)); }\n";

static const char *obj_vs =
    "attribute vec4 a_pos;\n"   /* DS x, y; the dot inside the sprite's box */
    "attribute vec4 a_shape;\n" /* w, h, box w, box h */
    "attribute vec4 a_aff;\n"   /* pa, pb, pc, pd */
    "attribute vec4 a_mem;\n"   /* base / 16, stride / 16, kind (0 16 colours, 1 256, 2 bitmap), palette (its number, 16 more: an extended one) */
    "attribute vec4 a_fl;\n"    /* h flip, v flip, affine, priority + 4 x mode */
    "varying vec2 v_loc;\n"
    "varying vec4 v_shape;\n"
    "varying vec4 v_aff;\n"
    "varying vec4 v_mem;\n"
    "varying vec4 v_fl;\n"
    "void main() {\n"
    "    v_loc = a_pos.zw; v_shape = a_shape; v_aff = a_aff; v_mem = a_mem; v_fl = a_fl;\n"
    "    gl_Position = vec4(a_pos.x / 128.0 - 1.0, a_pos.y / 96.0 - 1.0, 0.0, 1.0);\n"
    "}\n";

/* What passes from the corners to the dots, as it is; or, with KHR_GL_COARSE=1 (a check), a hair too small and cut to 16 bits, as the Vita's GPU
 * hands it on in some triangles, though all three corners say the same. */
static const char *obj_exact = "#define COARSE(v) (v)\n";
static const char *obj_coarse =
    "vec4 coarse(vec4 v) {\n"
    "    vec4 a = abs(v) * 0.9999999 + 1.0e-9;\n"
    "    vec4 u = exp2(floor(log2(a)) - 15.0);\n"
    "    return sign(v) * floor(a / u) * u;\n"
    "}\n"
    "#define COARSE(v) coarse(v)\n";

static const char *obj_fs =
    "uniform vec4 u_area;\n" /* the OBJ area's start and size in the memory texture, where the palettes and the extended ones are */
    "varying vec2 v_loc;\n"
    "varying vec4 v_shape;\n"
    "varying vec4 v_aff;\n"
    "varying vec4 v_mem;\n"
    "varying vec4 v_fl;\n"
    "void main() {\n"
    "    vec2 l = floor(v_loc);\n"
    "    vec4 sh = floor(COARSE(v_shape) + 0.5);\n"
    "    vec4 af = floor(COARSE(v_aff) + 0.5);\n"
    "    vec4 mm = floor(COARSE(v_mem) + 0.5);\n"
    "    vec4 fl = floor(COARSE(v_fl) + 0.5);\n"
    "    float base = mm.x * 16.0, stride = mm.y * 16.0;\n"
    "    float pal = mix(u_area.z + mm.w * 32.0, u_area.w + (mm.w - 16.0) * 512.0, step(15.5, mm.w));\n"
    "    vec2 r = l - sh.zw * 0.5;\n"
    "    float atx = floor((af.x * r.x + af.y * r.y) / 256.0) + sh.x * 0.5;\n"
    "    float aty = floor((af.z * r.x + af.w * r.y) / 256.0) + sh.y * 0.5;\n"
    "    float tx = mix(mix(l.x, sh.x - 1.0 - l.x, fl.x), atx, fl.z);\n"
    "    float ty = mix(mix(l.y, sh.y - 1.0 - l.y, fl.y), aty, fl.z);\n"
    "    float inside = step(0.0, tx) * step(tx, sh.x - 1.0) * step(0.0, ty) * step(ty, sh.y - 1.0);\n"
    "    float k8 = 1.0 - step(0.5, abs(mm.z - 1.0));\n"
    "    float kb = step(1.5, mm.z);\n"
    "    float tb = 32.0 + 32.0 * k8;\n"
    "    float ta = base + floor(ty / 8.0) * stride + floor(tx / 8.0) * tb + mod(ty, 8.0) * tb / 8.0\n"
    "             + mix(floor(mod(tx, 8.0) / 2.0), mod(tx, 8.0), k8);\n"
    "    float ba = base + ty * stride + tx * 2.0;\n"
    "    float addr = u_area.x + mod(mix(ta, ba, kb), u_area.y);\n"
    "    vec4 v = mem(addr);\n"
    "    float byte = mix(v.r, v.a, addr - 2.0 * floor(addr * 0.5));\n"
    "    float word = v.r + v.a * 256.0;\n"
    "    float idx = mix(mix(mod(byte, 16.0), floor(byte / 16.0), mod(tx, 2.0)), byte, k8);\n"
    "    float col = mix(rd16(pal + idx * 2.0), word, kb);\n"
    "    float op = mix(step(0.5, idx), floor(word / 32768.0), kb) * inside;\n"
    "    if (op < 0.5) discard;\n"
    "    vec3 c = c555(col);\n"
    "    gl_FragColor = vec4((c.r * 8.0 + mod(fl.w, 4.0)) / 255.0, (c.g * 8.0 + floor(fl.w / 4.0)) / 255.0,\n"
    "                        (c.b * 8.0 + 4.0) / 255.0, 1.0);\n"
    "}\n";

static const char *compose_vs = "attribute vec2 a_pos;\n"
                                "uniform vec4 u_span;\n" /* the first DS column, the columns (wider than 256: widescreen) */
                                "varying vec2 v_ds;\n"
                                "void main() {\n"
                                "    v_ds = vec2(u_span.x + a_pos.x * u_span.y, a_pos.y * 192.0);\n"
                                "    gl_Position = vec4(a_pos * 2.0 - 1.0, 0.0, 1.0);\n"
                                "}\n";

/* The BG kinds a program is made for. */
enum { K_NONE, K_TEXT4, K_TEXT8, K_AFFINE, K_AFFEXT, K_BMP256, K_DIRECT, K_LARGE, K_3D };

static const char *bg_functions =
    /* text: a = (screen, chars, hofs, vofs), b = (width, height, screen blocks a row of 256, ext slot address),
     * c = (area, area size, palette, ext on) */
    "vec4 bg_text(vec2 p, vec4 a, vec4 b, vec4 c, float bpp8) {\n"
    "    float sx = mod(p.x + a.z, b.x);\n"
    "    float yy = mod(p.y + a.w, b.y);\n"
    "    float scr = a.x + floor(yy / 256.0) * b.z * 2048.0 + floor(mod(yy, 256.0) / 8.0) * 64.0\n"
    "              + floor(sx / 256.0) * 2048.0 + floor(mod(sx, 256.0) / 8.0) * 2.0;\n"
    "    float e = rd16(c.x + mod(scr, c.y));\n"
    "    float tile = mod(e, 1024.0);\n"
    "    float px = mod(sx, 8.0); px = mix(px, 7.0 - px, mod(floor(e / 1024.0), 2.0));\n"
    "    float py = mod(yy, 8.0); py = mix(py, 7.0 - py, mod(floor(e / 2048.0), 2.0));\n"
    "    float pal = floor(e / 4096.0);\n"
    "    float a4 = c.x + mod(a.y + tile * 32.0 + py * 4.0 + floor(px / 2.0), c.y);\n"
    "    float a8 = c.x + mod(a.y + tile * 64.0 + py * 8.0 + px, c.y);\n"
    "    float byte = rd8(mix(a4, a8, bpp8));\n"
    "    float idx = mix(mix(mod(byte, 16.0), floor(byte / 16.0), mod(px, 2.0)), byte, bpp8);\n"
    "    float pa = mix(c.z + (pal * 16.0 + idx) * 2.0, mix(c.z + idx * 2.0, b.w + pal * 512.0 + idx * 2.0, c.w), bpp8);\n"
    "    return vec4(c555(rd16(pa)), step(0.5, idx));\n"
    "}\n"
    /* affine and bitmaps: a = (ref x, ref y, pa, pc), b = (pb, pd, w, h), c = (area, area size, palette,
     * wraps), d = (screen, chars, bitmap, ext slot address or -1) */
    "vec2 aff(vec2 p, vec4 a, vec4 b, float wrap, out float vis) {\n"
    "    float px = floor((a.x + b.x * p.y + a.z * p.x) / 256.0);\n"
    "    float py = floor((a.y + b.y * p.y + a.w * p.x) / 256.0);\n"
    "    float inside = step(0.0, px) * step(px, b.z - 1.0) * step(0.0, py) * step(py, b.w - 1.0);\n"
    "    vis = max(inside, wrap);\n"
    "    return vec2(mod(px, b.z), mod(py, b.w));\n"
    "}\n"
    "vec4 bg_affine(vec2 p, vec4 a, vec4 b, vec4 c, vec4 d) {\n"
    "    float vis; vec2 q = aff(p, a, b, c.w, vis);\n"
    "    float tile = rd8(c.x + mod(d.x + floor(q.y / 8.0) * (b.z / 8.0) + floor(q.x / 8.0), c.y));\n"
    "    float idx = rd8(c.x + mod(d.y + tile * 64.0 + mod(q.y, 8.0) * 8.0 + mod(q.x, 8.0), c.y));\n"
    "    return vec4(c555(rd16(c.z + idx * 2.0)), step(0.5, idx) * vis);\n"
    "}\n"
    "vec4 bg_affext(vec2 p, vec4 a, vec4 b, vec4 c, vec4 d) {\n"
    "    float vis; vec2 q = aff(p, a, b, c.w, vis);\n"
    "    float e = rd16(c.x + mod(d.x + (floor(q.y / 8.0) * (b.z / 8.0) + floor(q.x / 8.0)) * 2.0, c.y));\n"
    "    float tx = mod(q.x, 8.0); tx = mix(tx, 7.0 - tx, mod(floor(e / 1024.0), 2.0));\n"
    "    float ty = mod(q.y, 8.0); ty = mix(ty, 7.0 - ty, mod(floor(e / 2048.0), 2.0));\n"
    "    float idx = rd8(c.x + mod(d.y + mod(e, 1024.0) * 64.0 + ty * 8.0 + tx, c.y));\n"
    "    float pa = mix(c.z + idx * 2.0, d.w + floor(e / 4096.0) * 512.0 + idx * 2.0, step(0.0, d.w));\n"
    "    return vec4(c555(rd16(pa)), step(0.5, idx) * vis);\n"
    "}\n"
    "vec4 bg_bmp256(vec2 p, vec4 a, vec4 b, vec4 c, vec4 d) {\n"
    "    float vis; vec2 q = aff(p, a, b, c.w, vis);\n"
    "    float idx = rd8(c.x + mod(d.z + q.y * b.z + q.x, c.y));\n"
    "    return vec4(c555(rd16(c.z + idx * 2.0)), step(0.5, idx) * vis);\n"
    "}\n"
    "vec4 bg_direct(vec2 p, vec4 a, vec4 b, vec4 c, vec4 d) {\n"
    "    float vis; vec2 q = aff(p, a, b, c.w, vis);\n"
    "    float col = rd16(c.x + mod(d.z + (q.y * b.z + q.x) * 2.0, c.y));\n"
    "    return vec4(c555(col), floor(col / 32768.0) * vis);\n"
    "}\n";

static const char *compose_head =
    "uniform sampler2D u_bg0, u_bg1, u_bg2, u_bg3, u_obj;\n" /* the layers (layer_tex) */
    "uniform sampler2D u_lines;\n"
    "uniform sampler2D u_3d;\n"
    "uniform vec4 u_on;\n"   /* which BG layers are drawn */
    "uniform vec4 u_3d0;\n"  /* BG0 is the 3D (x) */
    "uniform vec4 u_win0, u_win1;\n" /* x1, x2, wraps, on */
    "uniform vec4 u_winm;\n"         /* masks: outside, OBJ window, WIN1, WIN0 */
    "uniform vec4 u_winf;\n"         /* OBJ window on, the lines texture's row */
    "uniform vec4 u_prio;\n"
    "uniform vec4 u_t1a, u_t1b, u_t2a, u_t2b;\n" /* BLDCNT's targets: BG0-3, then OBJ and backdrop */
    "uniform vec4 u_eff;\n"   /* EVA, EVB, EVY, effect */
    "uniform vec4 u_misc;\n"  /* 3D on BG0, BLDCNT bit 0, master factor, master mode */
    "uniform vec4 u_back;\n"  /* backdrop */
    "uniform vec4 u_3dp;\n"   /* BG0's horizontal scroll, the columns beyond the DS's on each side, the 3D's columns */
    "varying vec2 v_ds;\n"
    "float bit(float v, float d) { return mod(floor(v / d), 2.0); }\n"
    "float sel(float k, float t) { return 1.0 - step(0.5, abs(k - t)); }\n"
    "float winx(float x, vec4 w) {\n"
    "    float a = step(w.x, x), b = 1.0 - step(w.y, x);\n"
    "    return mix(a * b, max(a, b), w.z);\n"
    "}\n"
    /* the 3D: its colour texture, premultiplied, rows bottom up; to the layer's 6-bit colour (halved to
     * 5) and 5-bit alpha as khr_gl3d.c's read-back makes them (the 0.001: the GPU's division is not
     * exact, and a true quotient is never that close above an integer) */
    "vec4 bg_3d(vec2 f, out float a5) {\n"
    "    float sx = mod(f.x + u_3dp.x + u_3dp.y, 512.0);\n"
    "    vec4 t = floor(texture2D(u_3d, vec2(sx / u_3dp.z, 1.0 - f.y / 192.0)) * 255.0 + 0.5);\n"
    "    float a = floor((t.a * 31.0 + 127.0) / 255.0 + 0.001);\n"
    "    vec3 c6 = min(vec3(63.0), floor((t.rgb * 63.0 + floor(t.a / 2.0)) / max(t.a, 1.0) + 0.001));\n"
    "    float op = step(0.5, a) * (1.0 - step(u_3dp.z, sx));\n"
    "    a5 = mix(31.0, a, op);\n"
    "    return vec4(floor(c6 / 2.0), op);\n"
    "}\n";

static const char *compose_tail =
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, oop * bit(m, 16.0));\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    float kb = 98.0;\n"
    "    float f1 = min(min(min(k0, k1), min(k2, k3)), min(ko, kb));\n"
    "    float f2 = min(min(min(k0 + 1000.0 * step(k0, f1), k1 + 1000.0 * step(k1, f1)),\n"
    "                       min(k2 + 1000.0 * step(k2, f1), k3 + 1000.0 * step(k3, f1))),\n"
    "                   min(ko + 1000.0 * step(ko, f1), kb + 1000.0 * step(kb, f1)));\n"
    "    vec4 s1 = vec4(sel(k0, f1), sel(k1, f1), sel(k2, f1), sel(k3, f1));\n"
    "    vec2 r1 = vec2(sel(ko, f1), sel(kb, f1));\n"
    "    vec4 s2 = vec4(sel(k0, f2), sel(k1, f2), sel(k2, f2), sel(k3, f2));\n"
    "    vec2 r2 = vec2(sel(ko, f2), sel(kb, f2));\n"
    "    vec3 cf = c0.rgb * s1.x + c1.rgb * s1.y + c2.rgb * s1.z + c3.rgb * s1.w + co * r1.x + u_back.rgb * r1.y;\n"
    "    vec3 cs = c0.rgb * s2.x + c1.rgb * s2.y + c2.rgb * s2.z + c3.rgb * s2.w + co * r2.x + u_back.rgb * r2.y;\n"
    "    float t1 = dot(u_t1a, s1) + u_t1b.x * r1.x + u_t1b.y * r1.y;\n"
    "    float t2 = dot(u_t2a, s2) + u_t2b.x * r2.x + u_t2b.y * r2.y;\n"
    "    float semi = r1.x * mod(mod(o.g, 8.0), 2.0) * t2;\n" /* a semi-transparent or bitmap OBJ over a second target */
    "    float eon = floor(m / 32.0);\n"
    "    float e1 = sel(u_eff.w, 1.0), e2 = sel(u_eff.w, 2.0), e3 = sel(u_eff.w, 3.0);\n"
    "    float dblend = eon * max(semi, t1 * e1 * t2);\n"
    "    float dbright = eon * (1.0 - semi) * t1 * e2;\n"
    "    float ddark = eon * (1.0 - semi) * t1 * e3;\n"
    "    float under = 1.0 - step(30.5, a3);\n"
    "    float cond = u_misc.x * s1.x * t2 * max(under, e1 * u_misc.y);\n" /* the 3D over a second target */
    "    float usea = cond * under;\n"
    "    float eva = mix(u_eff.x, floor(a3 / 2.0), usea);\n"
    "    float evb = mix(u_eff.y, 16.0 - floor(a3 / 2.0), usea);\n"
    "    vec3 blended = min(vec3(31.0), floor((cf * eva + cs * evb) / 16.0));\n"
    "    vec3 bright = cf + floor((31.0 - cf) * u_eff.z / 16.0);\n"
    "    vec3 dark = cf - floor(cf * u_eff.z / 16.0);\n"
    "    vec3 res = mix(cf, blended, (1.0 - cond) * dblend + usea);\n"
    "    res = mix(res, bright, (1.0 - cond) * dbright);\n"
    "    res = mix(res, dark, (1.0 - cond) * ddark);\n"
    "    vec3 c6 = res * 2.0 + step(vec3(0.5), res);\n"
    "    c6 = mix(c6, c6 + floor((63.0 - c6) * u_misc.z / 16.0), sel(u_misc.w, 1.0));\n"
    "    c6 = mix(c6, c6 - floor(c6 * u_misc.z / 16.0), sel(u_misc.w, 2.0));\n"
    "    gl_FragColor = vec4((c6 * 4.0 + floor(c6 / 16.0)) / 255.0, 1.0);\n"
    "}\n";

/* The composition's end when nothing blends (BLDCNT has no effect and no second target) and the master
 * brightness does nothing: the front layer's colour as it is, which is what compose_tail gives then (every
 * blend, brightness and 3D-over-a-second-target weight is 0). Most fields and battles: about half the work. */
static const char *compose_tail_plain =
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, oop * bit(m, 16.0));\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    float f1 = min(min(min(k0, k1), min(k2, k3)), min(ko, 98.0));\n"
    "    vec4 s1 = vec4(sel(k0, f1), sel(k1, f1), sel(k2, f1), sel(k3, f1));\n"
    "    vec2 r1 = vec2(sel(ko, f1), sel(98.0, f1));\n"
    "    vec3 cf = c0.rgb * s1.x + c1.rgb * s1.y + c2.rgb * s1.z + c3.rgb * s1.w + co * r1.x + u_back.rgb * r1.y;\n"
    "    vec3 c6 = cf * 2.0 + step(vec3(0.5), cf);\n"
    "    gl_FragColor = vec4((c6 * 4.0 + floor(c6 / 16.0)) / 255.0, 1.0);\n"
    "}\n";

/* The composition's main: the layers' texels, the 3D, the OBJ and the windows, then compose_tail. */
static const char *compose_main =
    "vec4 layer(vec4 t, float on) { return vec4(floor(t.rgb * 255.0 / 8.0 + 0.5), step(0.5, t.a) * on); }\n"
    "void main() {\n"
    "    vec2 f = v_ds; vec2 p = floor(f);\n"
    "    vec4 wl = texture2D(u_lines, vec2((p.y + 0.5) / 256.0, u_winf.y));\n"
    "    float in2d = step(0.0, p.x) * (1.0 - step(256.0, p.x));\n" /* widescreen: no 2D, no windows beyond the DS's columns */
    "    float in0 = u_win0.w * step(0.5, wl.r) * winx(p.x, u_win0) * in2d;\n"
    "    float in1 = u_win1.w * step(0.5, wl.g) * winx(p.x, u_win1) * in2d;\n"
    "    vec2 lt = clamp(p, vec2(0.0), vec2(255.0, 191.0)) + 0.5;\n"
    "    vec2 lc = lt / vec2(256.0, 192.0);\n"
    "    vec4 o = floor(texture2D(u_obj, lc) * 255.0 + 0.5);\n"
    "    float oop = step(4.0, mod(o.b, 8.0)) * in2d;\n"
    "    float m = u_winm.x;\n"
    "    m = mix(m, u_winm.y, u_winf.x * step(128.0, o.a) * in2d);\n"
    "    m = mix(m, u_winm.z, in1);\n"
    "    m = mix(m, u_winm.w, in0);\n"
    "    vec4 c0 = layer(texture2D(u_bg0, lc), u_on.x);\n"
    "    vec4 c1 = layer(texture2D(u_bg1, lc), u_on.y);\n"
    "    vec4 c2 = layer(texture2D(u_bg2, lc), u_on.z);\n"
    "    vec4 c3 = layer(texture2D(u_bg3, lc), u_on.w);\n"
    "    float a3t;\n"
    "    vec4 d3 = bg_3d(f, a3t);\n"
    "    c0 = mix(c0, d3, u_3d0.x);\n"
    "    float a3 = mix(31.0, a3t, u_3d0.x);\n"
    "    float k0 = mix(99.0, u_prio.x * 8.0 + 1.0, c0.a * bit(m, 1.0) * mix(in2d, 1.0, u_3d0.x));\n"
    "    float k1 = mix(99.0, u_prio.y * 8.0 + 2.0, c1.a * bit(m, 2.0) * in2d);\n"
    "    float k2 = mix(99.0, u_prio.z * 8.0 + 3.0, c2.a * bit(m, 4.0) * in2d);\n"
    "    float k3 = mix(99.0, u_prio.w * 8.0 + 4.0, c3.a * bit(m, 8.0) * in2d);\n";

/* The composition as fields and battles have it: BG0 the 3D, unscrolled, no windows, and nothing that blends (as
 * compose_tail_plain), one screen dot a pixel. The same colours by a shorter way: each layer in turn takes the place
 * of what is behind it (its key smaller: compose_main's k0-k3, ko), and all textures are read at coordinates made
 * by the vertex shader, which the Vita's GPU fetches ahead. (It ran the general program ~8 ms a frame.) */
static const char *fast_vs = "attribute vec2 a_pos;\n"
                             "uniform vec4 u_span;\n"
                             "varying vec2 v_dot;\n" /* over the DS's 256x192 */
                             "varying vec2 v_3d;\n"
                             "void main() {\n"
                             "    v_dot = vec2((u_span.x + a_pos.x * u_span.y) / 256.0, a_pos.y);\n"
                             "    v_3d = vec2(a_pos.x, 1.0 - a_pos.y);\n"
                             "    gl_Position = vec4(a_pos * 2.0 - 1.0, 0.0, 1.0);\n"
                             "}\n";
static const char *fast_fs =
    "precision highp float;\n"
    "uniform sampler2D u_bg1, u_bg2, u_bg3, u_obj;\n"
    "uniform sampler2D u_3d;\n"
    "uniform vec4 u_key;\n"  /* the keys of BG0 (the 3D) to BG3; 99: not shown */
    "uniform vec4 u_back;\n" /* the backdrop; w: OBJ shown */
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "vec4 over(vec4 v, vec4 t, float key, float in2d) {\n"
    "    return mix(v, vec4(floor(t.rgb * 255.0 / 8.0 + 0.5), key), step(0.5, t.a) * in2d * step(key, v.w));\n"
    "}\n"
    "void main() {\n"
    "    float in2d = step(0.0, v_dot.x) * (1.0 - step(1.0, v_dot.x));\n"
    "    vec4 t = floor(texture2D(u_3d, v_3d) * 255.0 + 0.5);\n" /* bg_3d's */
    "    float a = floor((t.a * 31.0 + 127.0) / 255.0 + 0.001);\n"
    "    vec3 c6 = min(vec3(63.0), floor((t.rgb * 63.0 + floor(t.a / 2.0)) / max(t.a, 1.0) + 0.001));\n"
    "    vec4 v = mix(vec4(u_back.rgb, 98.0), vec4(floor(c6 / 2.0), u_key.x), step(0.5, a) * step(u_key.x, 98.0));\n"
    "    v = over(v, texture2D(u_bg1, v_dot), u_key.y, in2d);\n"
    "    v = over(v, texture2D(u_bg2, v_dot), u_key.z, in2d);\n"
    "    v = over(v, texture2D(u_bg3, v_dot), u_key.w, in2d);\n"
    "    vec4 o = floor(texture2D(u_obj, v_dot) * 255.0 + 0.5);\n"
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, step(4.0, mod(o.b, 8.0)) * in2d * u_back.w);\n"
    "    vec3 c = mix(v.rgb, floor(o.rgb / 8.0), step(ko, v.w));\n"
    "    c = c * 2.0 + step(vec3(0.5), c);\n"
    "    gl_FragColor = vec4((c * 4.0 + floor(c / 16.0)) / 255.0, 1.0);\n"
    "}\n";

/* ... and without the 3D: four BGs and OBJ, where nothing blends but semi-transparent sprites over a second target
 * (the minimap's screen in fields). `t2` follows whether the front BG or the backdrop is one. */
static const char *flat_fs =
    "precision highp float;\n"
    "uniform sampler2D u_bg0, u_bg1, u_bg2, u_bg3, u_obj;\n"
    "uniform vec4 u_key;\n"
    "uniform vec4 u_back;\n"
    "uniform vec4 u_t2;\n"  /* BLDCNT's second targets, BG0-3 */
    "uniform vec4 u_eva;\n" /* EVA, EVB, the backdrop a second target */
    "varying vec2 v_dot;\n"
    "void main() {\n"
    "    vec4 v = vec4(u_back.rgb, 98.0);\n"
    "    float t2 = u_eva.z;\n"
    "    vec4 t; float k;\n"
    "    t = texture2D(u_bg0, v_dot); k = t.a * step(u_key.x, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.x), k); t2 = mix(t2, u_t2.x, k);\n"
    "    t = texture2D(u_bg1, v_dot); k = t.a * step(u_key.y, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.y), k); t2 = mix(t2, u_t2.y, k);\n"
    "    t = texture2D(u_bg2, v_dot); k = t.a * step(u_key.z, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.z), k); t2 = mix(t2, u_t2.z, k);\n"
    "    t = texture2D(u_bg3, v_dot); k = t.a * step(u_key.w, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.w), k); t2 = mix(t2, u_t2.w, k);\n"
    "    vec4 o = floor(texture2D(u_obj, v_dot) * 255.0 + 0.5);\n"
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, step(4.0, mod(o.b, 8.0)) * u_back.w);\n"
    "    vec3 under = floor(v.rgb + 0.5);\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    vec3 blended = min(vec3(31.0), floor((co * u_eva.x + under * u_eva.y) / 16.0));\n"
    "    co = mix(co, blended, mod(mod(o.g, 8.0), 2.0) * t2);\n"
    "    vec3 c = mix(under, co, step(ko, v.w));\n"
    "    gl_FragColor = vec4((c * 8.0 + step(vec3(0.5), c) * (4.0 + floor(c / 8.0))) / 255.0, 1.0);\n"
    "}\n";

/* Some layers by themselves (khr_gl2d_set_parts) where there are no windows and nothing blends but semi-transparent sprites over a second
 * target: what flat_fs makes, with the 3D as fast_fs reads it, premultiplied and empty where only the backdrop is. */
static const char *part_plain_fs =
    "precision highp float;\n"
    "uniform sampler2D u_bg0, u_bg1, u_bg2, u_bg3, u_obj;\n"
    "uniform sampler2D u_3d;\n"
    "uniform vec4 u_key;\n"   /* as flat_fs's */
    "uniform vec4 u_key3d;\n" /* the 3D's; y: OBJ shown; z: how far BG0 is scrolled, in screens */
    "uniform vec4 u_back;\n"
    "uniform vec4 u_t2;\n"
    "uniform vec4 u_eva;\n"
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "void main() {\n"
    "    float x = v_3d.x + u_key3d.z;\n" /* (BG0 scrolled) */
    "    vec4 t = floor(texture2D(u_3d, vec2(x, v_3d.y)) * 255.0 + 0.5);\n"
    "    float a = floor((t.a * 31.0 + 127.0) / 255.0 + 0.001);\n"
    "    vec3 c6 = min(vec3(63.0), floor((t.rgb * 63.0 + floor(t.a / 2.0)) / max(t.a, 1.0) + 0.001));\n"
    "    float k = step(0.5, a) * step(u_key3d.x, 98.0) * step(0.0, x) * (1.0 - step(1.0, x));\n"
    "    vec4 v = mix(vec4(u_back.rgb, 98.0), vec4(floor(c6 / 2.0), u_key3d.x), k);\n"
    "    float t2 = mix(u_eva.z, u_t2.x, k);\n"
    "    t = texture2D(u_bg0, v_dot); k = t.a * step(u_key.x, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.x), k); t2 = mix(t2, u_t2.x, k);\n"
    "    t = texture2D(u_bg1, v_dot); k = t.a * step(u_key.y, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.y), k); t2 = mix(t2, u_t2.y, k);\n"
    "    t = texture2D(u_bg2, v_dot); k = t.a * step(u_key.z, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.z), k); t2 = mix(t2, u_t2.z, k);\n"
    "    t = texture2D(u_bg3, v_dot); k = t.a * step(u_key.w, v.w); v = mix(v, vec4(t.rgb * 31.875, u_key.w), k); t2 = mix(t2, u_t2.w, k);\n"
    "    vec4 o = floor(texture2D(u_obj, v_dot) * 255.0 + 0.5);\n"
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, step(4.0, mod(o.b, 8.0)) * u_key3d.y);\n"
    "    vec3 under = floor(v.rgb + 0.5);\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    vec3 blended = min(vec3(31.0), floor((co * u_eva.x + under * u_eva.y) / 16.0));\n"
    "    co = mix(co, blended, mod(mod(o.g, 8.0), 2.0) * t2);\n"
    "    float front = step(ko, v.w);\n"
    "    vec3 c = mix(under, co, front);\n"
    "    gl_FragColor = vec4((c * 8.0 + step(vec3(0.5), c) * (4.0 + floor(c / 8.0))) / 255.0, 1.0) * max(front, 1.0 - step(97.5, v.w));\n"
    "}\n";

/* One BG layer by itself, where neither a window nor an effect touches it */
static const char *part_ground_fs =
    "precision highp float;\n"
    "uniform sampler2D u_layer;\n"
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "void main() {\n"
    "    vec4 t = texture2D(u_layer, v_dot);\n"
    "    vec3 c = floor(t.rgb * 31.875 + 0.5);\n"
    "    gl_FragColor = vec4((c * 8.0 + step(vec3(0.5), c) * (4.0 + floor(c / 8.0))) / 255.0, 1.0) * step(0.5, t.a);\n"
    "}\n";

/* The same where, besides, the 3D is behind the three BGs, opaque everywhere (its rear plane is, and what blends is
 * blended over it) and there is no OBJ: a field's HUD over the 3D. u_l1-u_l3 are the BGs from the back to the front;
 * a dot of a layer is its 5-bit colour times 8/255 with alpha 1, or alpha 0. The 3D's 8 bits become 5 as in bg_3d with
 * the alpha 255 (every value checked). */
static const char *hud_fs =
    "precision highp float;\n"
    "uniform sampler2D u_l1, u_l2, u_l3;\n"
    "uniform sampler2D u_3d;\n"
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "void main() {\n"
    "    float in2d = step(0.0, v_dot.x) * (1.0 - step(1.0, v_dot.x));\n"
    "    vec4 t1 = texture2D(u_l1, v_dot);\n"
    "    vec4 t2 = texture2D(u_l2, v_dot);\n"
    "    vec4 t3 = texture2D(u_l3, v_dot);\n"
    "    vec3 c = floor(texture2D(u_3d, v_3d).rgb * 31.516 + 0.242);\n"
    "    c = mix(c, t1.rgb * 31.875, t1.a * in2d);\n"
    "    c = mix(c, t2.rgb * 31.875, t2.a * in2d);\n"
    "    c = mix(c, t3.rgb * 31.875, t3.a * in2d);\n"
    "    c = floor(c + 0.5);\n"
    "    gl_FragColor = vec4((c * 8.0 + step(vec3(0.5), c) * (4.0 + floor(c / 8.0))) / 255.0, 1.0);\n"
    "}\n";

/* --- The 2D apart from a sharper 3D (khr_gl2d_set_split) ---
 * Engine A's 2D at the DS's dots, to be laid over a 3D picture of any size by whoever shows the screen: what it adds
 * (rgb) and how much of the 3D it lets through (alpha), so a pixel is rgb + alpha * the 3D's. That holds for all the DS
 * does with the 3D (in front, behind, blended, brightened) but the 3D's own translucency: what lies behind the 3D goes
 * to a second picture (`back`), needed only where the rear plane is not opaque.
 *
 * The general form: compose_main with the 3D black and opaque, compose_tail's steps, and the 3D's share beside them. */
static const char *split_3d = "vec4 split_none(out float a5) { a5 = 31.0; return vec4(0.0, 0.0, 0.0, 1.0); }\n"
                              "#define bg_3d(f, a) split_none(a)\n";
static const char *split_tail =
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, oop * bit(m, 16.0));\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    float kb = 98.0;\n"
    "    float f1 = min(min(min(k0, k1), min(k2, k3)), min(ko, kb));\n"
    "    float f2 = min(min(min(k0 + 1000.0 * step(k0, f1), k1 + 1000.0 * step(k1, f1)),\n"
    "                       min(k2 + 1000.0 * step(k2, f1), k3 + 1000.0 * step(k3, f1))),\n"
    "                   min(ko + 1000.0 * step(ko, f1), kb + 1000.0 * step(kb, f1)));\n"
    "    vec4 s1 = vec4(sel(k0, f1), sel(k1, f1), sel(k2, f1), sel(k3, f1));\n"
    "    vec2 r1 = vec2(sel(ko, f1), sel(kb, f1));\n"
    "    vec4 s2 = vec4(sel(k0, f2), sel(k1, f2), sel(k2, f2), sel(k3, f2));\n"
    "    vec2 r2 = vec2(sel(ko, f2), sel(kb, f2));\n"
    "    vec3 cf = c1.rgb * s1.y + c2.rgb * s1.z + c3.rgb * s1.w + co * r1.x + u_back.rgb * r1.y;\n"
    "    vec3 cs = c1.rgb * s2.y + c2.rgb * s2.z + c3.rgb * s2.w + co * r2.x + u_back.rgb * r2.y;\n"
    "    float t1 = dot(u_t1a, s1) + u_t1b.x * r1.x + u_t1b.y * r1.y;\n"
    "    float t2 = dot(u_t2a, s2) + u_t2b.x * r2.x + u_t2b.y * r2.y;\n"
    "    float semi = r1.x * mod(mod(o.g, 8.0), 2.0) * t2;\n"
    "    float eon = floor(m / 32.0);\n"
    "    float e1 = sel(u_eff.w, 1.0), e2 = sel(u_eff.w, 2.0), e3 = sel(u_eff.w, 3.0);\n"
    "    float some = 1.0 - s1.x * t2 * e1 * u_misc.y;\n" /* compose_tail's 1 - cond */
    "    float dblend = some * eon * max(semi, t1 * e1 * t2);\n"
    "    float dbright = some * eon * (1.0 - semi) * t1 * e2;\n"
    "    float ddark = some * eon * (1.0 - semi) * t1 * e3;\n"
    "    vec3 res = mix(cf, min(vec3(31.0), floor((cf * u_eff.x + cs * u_eff.y) / 16.0)), dblend);\n"
    "    float through = mix(s1.x, (s1.x * u_eff.x + s2.x * u_eff.y) / 16.0, dblend);\n"
    "    res = mix(res, cf + floor((31.0 - cf) * u_eff.z / 16.0), dbright);\n"
    "    res = mix(res, cf - floor(cf * u_eff.z / 16.0), ddark);\n"
    "    through *= 1.0 - (dbright + ddark) * u_eff.z / 16.0;\n"
    "    vec3 c6 = res * 2.0 + step(vec3(0.5), res);\n"
    "    float m1 = sel(u_misc.w, 1.0), m2 = sel(u_misc.w, 2.0);\n"
    "    c6 = mix(c6, c6 + floor((63.0 - c6) * u_misc.z / 16.0), m1);\n"
    "    c6 = mix(c6, c6 - floor(c6 * u_misc.z / 16.0), m2);\n"
    "    through *= 1.0 - (m1 + m2) * u_misc.z / 16.0;\n"
    "    gl_FragColor = vec4((c6 * 4.0 + floor(c6 / 16.0)) / 255.0, through);\n"
    "}\n";
/* What lies behind the 3D, by itself (no effects: those are the front's). */
static const char *split_back_tail =
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, oop * bit(m, 16.0));\n"
    "    vec3 co = floor(o.rgb / 8.0);\n"
    "    k1 = mix(99.0, k1, step(k0, k1)); k2 = mix(99.0, k2, step(k0, k2));\n"
    "    k3 = mix(99.0, k3, step(k0, k3)); ko = mix(99.0, ko, step(k0, ko));\n"
    "    float f1 = min(min(k1, k2), min(k3, min(ko, 98.0)));\n"
    "    vec3 c = c1.rgb * sel(k1, f1) + c2.rgb * sel(k2, f1) + c3.rgb * sel(k3, f1) + co * sel(ko, f1) + u_back.rgb * sel(98.0, f1);\n"
    "    vec3 c6 = c * 2.0 + step(vec3(0.5), c);\n"
    "    gl_FragColor = vec4((c6 * 4.0 + floor(c6 / 16.0)) / 255.0, 1.0);\n"
    "}\n";
/* Fields and battles (fast_fs without the 3D), and those whose BGs are all in front, with no OBJ (hud_fs). */
static const char *split_fast_fs =
    "precision highp float;\n"
    "uniform sampler2D u_bg1, u_bg2, u_bg3, u_obj;\n"
    "uniform vec4 u_key;\n"
    "uniform vec4 u_back;\n"
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "vec4 over(vec4 v, vec4 t, float key, float in2d) {\n"
    "    return mix(v, vec4(t.rgb * 31.875, key), t.a * in2d * step(key, v.w));\n"
    "}\n"
    "void main() {\n"
    "    float in2d = step(0.0, v_dot.x) * (1.0 - step(1.0, v_dot.x));\n"
    "    vec4 v = vec4(0.0, 0.0, 0.0, u_key.x);\n"
    "    v = over(v, texture2D(u_bg1, v_dot), u_key.y, in2d);\n"
    "    v = over(v, texture2D(u_bg2, v_dot), u_key.z, in2d);\n"
    "    v = over(v, texture2D(u_bg3, v_dot), u_key.w, in2d);\n"
    "    vec4 o = floor(texture2D(u_obj, v_dot) * 255.0 + 0.5);\n"
    "    float ko = mix(99.0, mod(o.r, 8.0) * 8.0, step(4.0, mod(o.b, 8.0)) * in2d * u_back.w);\n"
    "    float obj = step(ko, v.w);\n"
    "    vec3 c = mix(floor(v.rgb + 0.5), floor(o.rgb / 8.0), obj);\n"
    "    gl_FragColor = vec4((c * 8.0 + step(vec3(0.5), c) * (4.0 + floor(c / 8.0))) / 255.0,\n"
    "                        (1.0 - obj) * (1.0 - step(0.5, abs(v.w - u_key.x))));\n"
    "}\n";
static const char *split_hud_fs =
    "precision highp float;\n"
    "uniform sampler2D u_l1, u_l2, u_l3;\n"
    "varying vec2 v_dot;\n"
    "varying vec2 v_3d;\n"
    "void main() {\n"
    "    float in2d = step(0.0, v_dot.x) * (1.0 - step(1.0, v_dot.x));\n"
    "    vec4 t1 = texture2D(u_l1, v_dot);\n"
    "    vec4 t2 = texture2D(u_l2, v_dot);\n"
    "    vec4 t3 = texture2D(u_l3, v_dot);\n"
    "    vec4 c = vec4(0.0, 0.0, 0.0, 1.0);\n"
    "    c = mix(c, vec4(t1.rgb * 31.875, 0.0), t1.a * in2d);\n"
    "    c = mix(c, vec4(t2.rgb * 31.875, 0.0), t2.a * in2d);\n"
    "    c = mix(c, vec4(t3.rgb * 31.875, 0.0), t3.a * in2d);\n"
    "    c.rgb = floor(c.rgb + 0.5);\n"
    "    gl_FragColor = vec4((c.rgb * 8.0 + step(vec3(0.5), c.rgb) * (4.0 + floor(c.rgb / 8.0))) / 255.0, c.a);\n"
    "}\n";
/* The picture put together: the 3D (premultiplied, rows bottom up) and the 2D's front; with `back` behind. */
static const char *lay_vs = "attribute vec4 a_pos;\n" /* clip x, y; the screen's u, v (v down) */
                            "uniform vec4 u_shift;\n" /* the 3D's horizontal scroll */
                            "varying vec2 v_uv;\n"
                            "varying vec2 v_3d;\n"
                            "void main() {\n"
                            "    v_uv = a_pos.zw;\n"
                            "    v_3d = vec2(a_pos.z + u_shift.x, 0.99999 - a_pos.w);\n" /* (a place between two rows goes as in the 2D) */
                            "    gl_Position = vec4(a_pos.xy, 0.0, 1.0);\n"
                            "}\n";
static const char *lay_fs[2] = {
    "precision mediump float;\n"
    "uniform sampler2D u_front, u_3d;\n"
    "varying highp vec2 v_uv;\n"
    "varying highp vec2 v_3d;\n"
    "void main() {\n"
    "    vec4 f = texture2D(u_front, v_uv);\n"
    "    gl_FragColor = vec4(f.rgb + texture2D(u_3d, v_3d).rgb * f.a, 1.0);\n"
    "}\n",
    "precision mediump float;\n"
    "uniform sampler2D u_front, u_3d, u_behind;\n"
    "varying highp vec2 v_uv;\n"
    "varying highp vec2 v_3d;\n"
    "void main() {\n"
    "    vec4 f = texture2D(u_front, v_uv);\n"
    "    vec4 d = texture2D(u_3d, v_3d);\n"
    "    vec4 b = texture2D(u_behind, v_uv);\n"
    "    gl_FragColor = vec4(f.rgb + (d.rgb + b.rgb * (1.0 - d.a)) * f.a, 1.0);\n"
    "}\n"};

/* The same with the 2D read from other places than the 3D (parts of it drawn larger, khr_hudsize.h). */
static const char *lay_parts_vs = "attribute vec4 a_pos;\n"
                                  "uniform vec4 u_shift;\n"
                                  "uniform vec4 u_place;\n" /* the screen's u, v from the clip x, y: times xy, plus zw */
                                  "varying vec2 v_uv;\n"
                                  "varying vec2 v_3d;\n"
                                  "varying vec2 v_behind;\n"
                                  "void main() {\n"
                                  "    v_uv = a_pos.zw;\n"
                                  "    v_behind = a_pos.xy * u_place.xy + u_place.zw;\n"
                                  "    v_3d = vec2(v_behind.x + u_shift.x, 0.99999 - v_behind.y);\n"
                                  "    gl_Position = vec4(a_pos.xy, 0.0, 1.0);\n"
                                  "}\n";
static const char *lay_parts_back_fs =
    "precision mediump float;\n"
    "uniform sampler2D u_front, u_3d, u_behind;\n"
    "varying highp vec2 v_uv;\n"
    "varying highp vec2 v_3d;\n"
    "varying highp vec2 v_behind;\n"
    "void main() {\n"
    "    vec4 f = texture2D(u_front, v_uv);\n"
    "    vec4 d = texture2D(u_3d, v_3d);\n"
    "    vec4 b = texture2D(u_behind, v_behind);\n"
    "    gl_FragColor = vec4(f.rgb + (d.rgb + b.rgb * (1.0 - d.a)) * f.a, 1.0);\n"
    "}\n";

/* A BG layer's program: its dots (5-bit colour times 8, and whether opaque) into a 256x192 target. */
static const char *layer_head = "uniform vec4 u_a, u_b, u_c, u_d;\n"
                                "uniform vec4 u_lmos;\n" /* mosaic w, h, on */
                                "varying vec2 v_ds;\n";
static const char *const layer_main[5] = {
    "void main() { vec2 p = floor(v_ds); p = mix(p, p - mod(p, u_lmos.xy), u_lmos.z);\n"
    "    vec4 c = bg_text(p, u_a, u_b, u_c, u_d.x); gl_FragColor = vec4(c.rgb * 8.0 / 255.0, c.a); }\n",
    "void main() { vec2 p = floor(v_ds); p = mix(p, p - mod(p, u_lmos.xy), u_lmos.z);\n"
    "    vec4 c = bg_affine(p, u_a, u_b, u_c, u_d); gl_FragColor = vec4(c.rgb * 8.0 / 255.0, c.a); }\n",
    "void main() { vec2 p = floor(v_ds); p = mix(p, p - mod(p, u_lmos.xy), u_lmos.z);\n"
    "    vec4 c = bg_affext(p, u_a, u_b, u_c, u_d); gl_FragColor = vec4(c.rgb * 8.0 / 255.0, c.a); }\n",
    "void main() { vec2 p = floor(v_ds); p = mix(p, p - mod(p, u_lmos.xy), u_lmos.z);\n"
    "    vec4 c = bg_bmp256(p, u_a, u_b, u_c, u_d); gl_FragColor = vec4(c.rgb * 8.0 / 255.0, c.a); }\n",
    "void main() { vec2 p = floor(v_ds); p = mix(p, p - mod(p, u_lmos.xy), u_lmos.z);\n"
    "    vec4 c = bg_direct(p, u_a, u_b, u_c, u_d); gl_FragColor = vec4(c.rgb * 8.0 / 255.0, c.a); }\n",
};
enum { L_TEXT, L_AFFINE, L_AFFEXT, L_BMP256, L_DIRECT, L_COUNT };

/* The composition's uniforms. */
enum {
    U_WIN0, U_WIN1, U_WINM, U_WINF, U_PRIO, U_T1A, U_T1B, U_T2A, U_T2B, U_EFF, U_MISC, U_BACK, U_3DP, U_SPAN, U_ON,
    U_3D0, U_COUNT
};
static const char *const uniform_names[U_COUNT] = {"u_win0", "u_win1", "u_winm", "u_winf", "u_prio", "u_t1a",
                                                   "u_t1b",  "u_t2a",  "u_t2b",  "u_eff",  "u_misc", "u_back",
                                                   "u_3dp",  "u_span", "u_on",   "u_3d0"};
/* KHR_2D_PLAIN=0: always the full composition (measuring) */
static int full_compose = -1;
static GLuint compose_progs[2]; /* the full composition, and the plain one (compose_tail_plain) */
static GLint cus[2][U_COUNT];
static GLuint layer_prog[L_COUNT];
static GLint lu[L_COUNT][6]; /* u_a, u_b, u_c, u_d, u_lmos, u_span */

static const char *const compose_attribs[] = {"a_pos", NULL};
static GLuint fast_prog; /* fast_fs */
static GLint fast_span, fast_key, fast_back;
static GLuint hud_prog; /* hud_fs */
static GLint hud_span;
static GLuint flat_prog; /* flat_fs */
static GLint flat_span, flat_key, flat_back, flat_t2, flat_eva;

static int want_split, split_state; /* split_state: 0 not made, 1 ready, -1 not to be had */
static GLuint split_progs[2];       /* the front in its general form, the back */
static GLint scus[2][U_COUNT];
static GLuint split_fast, split_hud, lay_prog[4]; /* lay_prog: `back` + 2 with parts of the 2D elsewhere */
static GLint split_fast_span, split_fast_key, split_fast_back, split_hud_span, lay_shift[4], lay_place[4];
static GLuint back_fbo, back_tex;
static int back_cols;
/* what the screen of engine A is made of, when it is split */
static struct {
    int on, back;       /* back: the picture behind the 3D is needed */
    GLuint tex3d;
    int w3d, h3d;
    float shift;
} split;

/* The parts of the screens (khr_gl2d_set_parts): the full composition with the layers left out empty, and with where the backdrop
 * shows as its alpha. Its program is made when a layout first asks for it. */
static struct {
    int n, there; /* `there`: drawn with the screen that shows */
    int alone;    /* nobody looks at the whole screen (khr_gl2d_parts_alone) */
    unsigned char mask[KHR_GL2D_PARTS];
    int ground[KHR_GL2D_PARTS]; /* 1 + where among the grounds kept its picture is; 0: in its own texture */
    GLuint fbo[KHR_GL2D_PARTS], tex[KHR_GL2D_PARTS];
} parts[2];
/* What changed of each engine's screen [0] and its parts [1..] since somebody asked (khr_gl2d_take_changed) */
static Box pending[2][1 + KHR_GL2D_PARTS];
static int boxed;   /* a screen composed again only where it changed (khr_gl2d_set_boxed) */
static int unfaded; /* the master brightness left out (khr_gl2d_set_unfaded) */
static int busy[2]; /* khr_gl2d_busy */

/* The menus' grounds: a layer shown by itself (`only bg3`) is the same picture every time its menu opens, so the last ones are kept, known
 * by a hash of all that makes them (the map, the tiles and the palettes as the game loaded them: another language or a mod is another
 * picture). One that is there needs neither the layer's pass nor the part's. */
#define GROUNDS 12
static struct {
    uint32_t key[3];
    int ready;
    unsigned int used; /* ground_clock when wanted last */
    GLuint fbo, tex;
} grounds[GROUNDS];
static unsigned int ground_clock;
static int keep_grounds = -1; /* KHR_LAYOUT_GROUNDS=0: none is kept (to compare) */
static int part_state; /* 0 not made, 1 ready, -1 not to be had */
static GLuint part_prog;
static GLint part_us[U_COUNT];
static GLuint part_plain, part_ground;
static GLint part_plain_span, part_plain_key, part_plain_key3d, part_plain_t2, part_plain_eva, part_plain_back, part_ground_span;
/* the order in which frame_gl records the composition's uniforms */
static const unsigned char part_order[U_COUNT] = {U_WIN0, U_WIN1, U_WINM, U_WINF, U_PRIO, U_T1A, U_T1B, U_T2A,
                                                  U_T2B,  U_EFF,  U_MISC, U_BACK, U_3DP,  U_SPAN, U_ON,  U_3D0};

static int split_setup(void)
{
    const char *const vs[] = {compose_vs, NULL}, *const fvs[] = {fast_vs, NULL}, *const lvs[] = {lay_vs, NULL}, *const pvs[] = {lay_parts_vs, NULL};
    static const char *const names[2] = {"2D over a sharper 3D", "2D behind a sharper 3D"};
    int i, v;
    split_state = -1;
    for (v = 0; v < 2; v++) {
        const char *const fs[] = {common_source, compose_head, split_3d, compose_main, v ? split_back_tail : split_tail, NULL};
        const GLuint prog = split_progs[v] = khr_gl_program(names[v], vs, fs, compose_attribs);
        static const char *const samplers[7] = {"u_mem", "u_bg0", "u_bg1", "u_bg2", "u_bg3", "u_obj", "u_lines"};
        if (!prog)
            return 0;
        for (i = 0; i < U_COUNT; i++)
            scus[v][i] = glGetUniformLocation(prog, uniform_names[i]);
        glUseProgram(prog);
        for (i = 0; i < 7; i++)
            glUniform1i(glGetUniformLocation(prog, samplers[i]), i);
    }
    {
        const char *const fs[] = {split_fast_fs, NULL}, *const hs[] = {split_hud_fs, NULL};
        split_fast = khr_gl_program("2D HUD with sprites over a sharper 3D", fvs, fs, compose_attribs);
        split_hud = khr_gl_program("2D HUD over a sharper 3D", fvs, hs, compose_attribs);
        if (!split_fast || !split_hud)
            return 0;
        glUseProgram(split_fast);
        glUniform1i(glGetUniformLocation(split_fast, "u_bg1"), 2);
        glUniform1i(glGetUniformLocation(split_fast, "u_bg2"), 3);
        glUniform1i(glGetUniformLocation(split_fast, "u_bg3"), 4);
        glUniform1i(glGetUniformLocation(split_fast, "u_obj"), 5);
        split_fast_span = glGetUniformLocation(split_fast, "u_span");
        split_fast_key = glGetUniformLocation(split_fast, "u_key");
        split_fast_back = glGetUniformLocation(split_fast, "u_back");
        glUseProgram(split_hud);
        glUniform1i(glGetUniformLocation(split_hud, "u_l1"), 2);
        glUniform1i(glGetUniformLocation(split_hud, "u_l2"), 3);
        glUniform1i(glGetUniformLocation(split_hud, "u_l3"), 4);
        split_hud_span = glGetUniformLocation(split_hud, "u_span");
    }
    for (v = 0; v < 4; v++) {
        static const char *const what[4] = {"sharper 3D under the 2D", "sharper 3D between the 2D", "3D under a larger HUD", "3D between larger bubbles"};
        const char *const fs[] = {v == 3 ? lay_parts_back_fs : lay_fs[v & 1], NULL};
        lay_prog[v] = khr_gl_program(what[v], v < 2 ? lvs : pvs, fs, compose_attribs);
        if (!lay_prog[v])
            return 0;
        glUseProgram(lay_prog[v]);
        glUniform1i(glGetUniformLocation(lay_prog[v], "u_front"), 0);
        glUniform1i(glGetUniformLocation(lay_prog[v], "u_3d"), 1);
        if (v & 1)
            glUniform1i(glGetUniformLocation(lay_prog[v], "u_behind"), 2);
        lay_place[v] = v < 2 ? -1 : glGetUniformLocation(lay_prog[v], "u_place");
        lay_shift[v] = glGetUniformLocation(lay_prog[v], "u_shift");
    }
    split_state = 1;
    return 1;
}

void khr_gl2d_set_split(int on)
{
    want_split = on;
}

int khr_gl2d_split(int engine)
{
    return engine == 0 && split.on && !showing_soft[0];
}

static void filter(GLenum how)
{
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (GLint)how);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (GLint)how);
}

/* The rectangles of khr_hudsize_pieces as triangles, where the shape `v` shows the screen (all of it, or the DS's own columns).
 * Returns the vertices, four numbers each as in `v`; made again only when the plan or the shape changes. */
static int lay_parts(const float *v, const float **out, float place[4])
{
    static float verts[KHR_HUDSIZE_PIECES * 6 * 4], shape[16];
    static KhrHudSizes made;
    static int n;
    const KhrHudSizes *s = &khr_hud_now->size;
    const float span = (float)(W + 2 * s->cols), xk = (v[4] - v[0]) / (v[6] - v[2]), yk = (v[9] - v[1]) / (v[11] - v[3]);
    place[0] = 1.0f / xk;
    place[1] = 1.0f / yk;
    place[2] = v[2] - v[0] / xk;
    place[3] = v[3] - v[1] / yk;
    *out = verts;
    if (memcmp(&made, s, sizeof made) || memcmp(shape, v, sizeof shape)) {
        static KhrHudPiece piece[KHR_HUDSIZE_PIECES];
        const int pieces = khr_hudsize_pieces(khr_hud_now, piece, KHR_HUDSIZE_PIECES);
        float *o = verts;
        int i, k;
        for (i = 0; i < pieces; i++) {
            KhrRect a = piece[i].to, b = piece[i].from;
            const float u0 = v[2] * span, u1 = v[6] * span, wide = a.x1 - a.x0;
            if (a.x1 <= u0 || a.x0 >= u1)
                continue;
            if (a.x0 < u0) { /* (the DS's own columns alone are shown) */
                b.x0 += (b.x1 - b.x0) * (u0 - a.x0) / wide;
                a.x0 = u0;
            }
            if (a.x1 > u1) {
                b.x1 -= (piece[i].from.x1 - piece[i].from.x0) * (a.x1 - u1) / wide;
                a.x1 = u1;
            }
            for (k = 0; k < 6; k++) {
                static const uint8_t right[6] = {0, 1, 0, 0, 1, 1}, down[6] = {0, 0, 1, 1, 0, 1};
                *o++ = v[0] + ((right[k] ? a.x1 : a.x0) / span - v[2]) * xk;
                *o++ = v[1] + ((down[k] ? a.y1 : a.y0) / H - v[3]) * yk;
                *o++ = (right[k] ? b.x1 : b.x0) / span;
                *o++ = (down[k] ? b.y1 : b.y0) / H;
            }
        }
        n = (int)(o - verts) / 4;
        made = *s;
        memcpy(shape, v, sizeof shape);
    }
    return n;
}

static int reading; /* khr_gl2d_read: the DS's own screen, nothing larger */

void khr_gl2d_lay(const float *v, int smooth, int w, int h)
{
    const float *parts = v;
    float place[4];
    const int n = khr_hud_now->size.n && khr_hud_now->size.cols == scr_cols[0] && !reading ? lay_parts(v, &parts, place) : 0;
    const int prog = split.back + (n ? 2 : 0);
    /* the 3D between its pixels too, unless it has just the size shown, or the DS's own (the filter setting's) */
    const GLenum how3d = (split.w3d == w && split.h3d == h) || (split.h3d == H && !smooth) ? GL_NEAREST : GL_LINEAR, how2d = smooth ? GL_LINEAR : GL_NEAREST;
    glUseProgram(lay_prog[prog]);
    glUniform4f(lay_shift[prog], split.shift, 0, 0, 0);
    if (n)
        glUniform4f(lay_place[prog], place[0], place[1], place[2], place[3]);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, split.tex3d);
    filter(how3d);
    if (split.back) {
        glActiveTexture(GL_TEXTURE2);
        glBindTexture(GL_TEXTURE_2D, back_tex);
        filter(how2d);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, scr_tex[0]);
    filter(how2d);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, parts);
    glDrawArrays(n ? GL_TRIANGLES : GL_TRIANGLE_STRIP, 0, n ? n : 4);
    if (how2d != GL_NEAREST)
        filter(GL_NEAREST);
}

static int part_setup(void)
{
    static const char *const samplers[8] = {"u_mem", "u_bg0", "u_bg1", "u_bg2", "u_bg3", "u_obj", "u_lines", "u_3d"};
    static char tail[4096]; /* compose_tail with another last line */
    const char *const vs[] = {compose_vs, NULL}, *const fs[] = {common_source, compose_head, compose_main, tail, NULL};
    const char *end = strstr(compose_tail, "    gl_FragColor");
    int i;
    part_state = -1;
    if (!end || (size_t)(end - compose_tail) + 200 > sizeof tail)
        return 0;
    memcpy(tail, compose_tail, (size_t)(end - compose_tail));
    strcpy(tail + (end - compose_tail),
           "    gl_FragColor = vec4((c6 * 4.0 + floor(c6 / 16.0)) / 255.0, 1.0) * (1.0 - r1.y);\n}\n");
    if (!(part_prog = khr_gl_program("2D layers by themselves", vs, fs, compose_attribs)))
        return 0;
    for (i = 0; i < U_COUNT; i++)
        part_us[i] = glGetUniformLocation(part_prog, uniform_names[i]);
    glUseProgram(part_prog);
    for (i = 0; i < 8; i++)
        glUniform1i(glGetUniformLocation(part_prog, samplers[i]), i);
    {
        const char *const fvs[] = {fast_vs, NULL}, *ffs[] = {part_plain_fs, NULL};
        static const char *const plain_samplers[6] = {"u_bg0", "u_bg1", "u_bg2", "u_bg3", "u_obj", "u_3d"};
        static const int units[6] = {1, 2, 3, 4, 5, 7};
        if (!(part_plain = khr_gl_program("2D layers by themselves, nothing blended", fvs, ffs, compose_attribs)))
            return 0;
        glUseProgram(part_plain);
        for (i = 0; i < 6; i++)
            glUniform1i(glGetUniformLocation(part_plain, plain_samplers[i]), units[i]);
        part_plain_span = glGetUniformLocation(part_plain, "u_span");
        part_plain_key = glGetUniformLocation(part_plain, "u_key");
        part_plain_key3d = glGetUniformLocation(part_plain, "u_key3d");
        part_plain_t2 = glGetUniformLocation(part_plain, "u_t2");
        part_plain_eva = glGetUniformLocation(part_plain, "u_eva");
        part_plain_back = glGetUniformLocation(part_plain, "u_back");
        ffs[0] = part_ground_fs;
        if (!(part_ground = khr_gl_program("2D layer by itself", fvs, ffs, compose_attribs)))
            return 0;
        glUseProgram(part_ground);
        glUniform1i(glGetUniformLocation(part_ground, "u_layer"), 1);
        part_ground_span = glGetUniformLocation(part_ground, "u_span");
    }
    part_state = 1;
    return 1;
}

static int make_programs(void)
{
    const char *const vs[] = {compose_vs, NULL};
    const char *const cfs[2][5] = {{common_source, compose_head, compose_main, compose_tail, NULL},
                                   {common_source, compose_head, compose_main, compose_tail_plain, NULL}};
    static const char *const names[2] = {"2D composition", "2D plain composition"};
    int i, k, v;
    for (v = 0; v < 2; v++) {
        const GLuint prog = compose_progs[v] = khr_gl_program(names[v], vs, cfs[v], compose_attribs);
        if (!prog)
            return 0;
        for (i = 0; i < U_COUNT; i++)
            cus[v][i] = glGetUniformLocation(prog, uniform_names[i]);
        glUseProgram(prog);
        glUniform1i(glGetUniformLocation(prog, "u_mem"), 0);
        glUniform1i(glGetUniformLocation(prog, "u_bg0"), 1);
        glUniform1i(glGetUniformLocation(prog, "u_bg1"), 2);
        glUniform1i(glGetUniformLocation(prog, "u_bg2"), 3);
        glUniform1i(glGetUniformLocation(prog, "u_bg3"), 4);
        glUniform1i(glGetUniformLocation(prog, "u_obj"), 5);
        glUniform1i(glGetUniformLocation(prog, "u_lines"), 6);
        glUniform1i(glGetUniformLocation(prog, "u_3d"), 7);
    }
    {
        const char *const fvs[] = {fast_vs, NULL}, *ffs[] = {fast_fs, NULL};
        fast_prog = khr_gl_program("2D composition under a HUD", fvs, ffs, compose_attribs);
        if (!fast_prog)
            return 0;
        glUseProgram(fast_prog);
        glUniform1i(glGetUniformLocation(fast_prog, "u_bg1"), 2);
        glUniform1i(glGetUniformLocation(fast_prog, "u_bg2"), 3);
        glUniform1i(glGetUniformLocation(fast_prog, "u_bg3"), 4);
        glUniform1i(glGetUniformLocation(fast_prog, "u_obj"), 5);
        glUniform1i(glGetUniformLocation(fast_prog, "u_3d"), 7);
        fast_span = glGetUniformLocation(fast_prog, "u_span");
        fast_key = glGetUniformLocation(fast_prog, "u_key");
        fast_back = glGetUniformLocation(fast_prog, "u_back");
        ffs[0] = hud_fs;
        hud_prog = khr_gl_program("2D HUD over the 3D", fvs, ffs, compose_attribs);
        if (!hud_prog)
            return 0;
        glUseProgram(hud_prog);
        glUniform1i(glGetUniformLocation(hud_prog, "u_l1"), 2);
        glUniform1i(glGetUniformLocation(hud_prog, "u_l2"), 3);
        glUniform1i(glGetUniformLocation(hud_prog, "u_l3"), 4);
        glUniform1i(glGetUniformLocation(hud_prog, "u_3d"), 7);
        hud_span = glGetUniformLocation(hud_prog, "u_span");
        ffs[0] = flat_fs;
        flat_prog = khr_gl_program("2D flat composition", fvs, ffs, compose_attribs);
        if (!flat_prog)
            return 0;
        glUseProgram(flat_prog);
        glUniform1i(glGetUniformLocation(flat_prog, "u_bg0"), 1);
        glUniform1i(glGetUniformLocation(flat_prog, "u_bg1"), 2);
        glUniform1i(glGetUniformLocation(flat_prog, "u_bg2"), 3);
        glUniform1i(glGetUniformLocation(flat_prog, "u_bg3"), 4);
        glUniform1i(glGetUniformLocation(flat_prog, "u_obj"), 5);
        flat_span = glGetUniformLocation(flat_prog, "u_span");
        flat_key = glGetUniformLocation(flat_prog, "u_key");
        flat_back = glGetUniformLocation(flat_prog, "u_back");
        flat_t2 = glGetUniformLocation(flat_prog, "u_t2");
        flat_eva = glGetUniformLocation(flat_prog, "u_eva");
    }
    for (k = 0; k < L_COUNT; k++) {
        static const char *const names[6] = {"u_a", "u_b", "u_c", "u_d", "u_lmos", "u_span"};
        static const char *const what[L_COUNT] = {"2D text BG", "2D affine BG", "2D extended affine BG",
                                                  "2D 256-colour bitmap BG", "2D direct bitmap BG"};
        const char *const fs[] = {common_source, bg_functions, layer_head, layer_main[k], NULL};
        layer_prog[k] = khr_gl_program(what[k], vs, fs, compose_attribs);
        if (!layer_prog[k])
            return 0;
        glUseProgram(layer_prog[k]);
        glUniform1i(glGetUniformLocation(layer_prog[k], "u_mem"), 0);
        for (i = 0; i < 6; i++)
            lu[k][i] = glGetUniformLocation(layer_prog[k], names[i]);
    }
    return 1;
}

const char *khr_gl2d_sample_fragment(void)
{
    static char sample[32768];
    if (!sample[0])
        snprintf(sample, sizeof sample, "%s%s%s%s", common_source, compose_head, compose_main, compose_tail);
    return sample;
}

/* --- Set-up ---------------------------------------------------------------------- */

static GLuint target(GLuint *tex, int w, int h)
{
    GLuint fbo;
    glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "khrevita: 2D target %dx%d incomplete\n", w, h);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return fbo;
}

static void plain_texture(GLuint *tex)
{
    glGenTextures(1, tex);
    glBindTexture(GL_TEXTURE_2D, *tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

/* The memory texture's ring (above). On the Vita each member's storage is written directly, once it is
 * checked to hold the texels as GL_LUMINANCE_ALPHA rows of 1 KiB (else glTexSubImage2D, said in the log). */
static int make_ring(void)
{
    int k;
    for (k = 0; k < RING; k++) {
        plain_texture(&mem_ring[k]);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, MEM_W, MEM_ROWS, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
                     mem);
        ring_data[k] = NULL;
#ifdef __vita__
        {
            static uint8_t probe[2 * ROW_BYTES];
            uint8_t *data = vglGetTexDataPointer(GL_TEXTURE_2D);
            uint32_t i;
            for (i = 0; i < sizeof probe; i++)
                probe[i] = (uint8_t)(i * 7 + 3);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, MEM_ROWS - 2, MEM_W, 2, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE, probe);
            data = vglGetTexDataPointer(GL_TEXTURE_2D); /* (the sub-image may have moved it) */
            if (data && memcmp(data + (size_t)(MEM_ROWS - 2) * ROW_BYTES, probe, sizeof probe) == 0) {
                memset(data + (size_t)(MEM_ROWS - 2) * ROW_BYTES, 0, sizeof probe);
                ring_data[k] = data;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, MEM_ROWS - 2, MEM_W, 2, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
                                mem + (size_t)(MEM_ROWS - 2) * ROW_BYTES);
                if (k == 0)
                    fprintf(stderr, "khrevita: 2D memory texture not written in place (layout differs): glTexSubImage2D\n");
            }
        }
#endif
    }
    mem_tex = mem_ring[0];
    return 1;
}

static int setup(void);

void khr_gl2d_sync(const KhrGpuInput *in, int check)
{
    int a;
    unsigned slice;
    if (state == 0 && !setup())
        return;
    if (state != 1)
        return;
    if (scan_all < 0)
        scan_all = check || (getenv("KHR_DIRTY") && atoi(getenv("KHR_DIRTY")) == 0);
    khr_prof_begin(KHR_PROF_UPLOAD);
    khr_prof_begin(KHR_PROF_COMPARE);
    sync_count++;
    slice = scan_at++ % SCAN_SLICES;
    for (a = 0; a < 8; a++)
        sync_area(in->vram, a, slice);
    for (a = 0; a < 4; a++)
        if (differs(mem + PAL_OFFSET + 0x200 * a, in->palette + 0x200 * a, 0x200)) {
            memcpy(mem + PAL_OFFSET + 0x200 * a, in->palette + 0x200 * a, 0x200);
            mark(PAL_OFFSET + 0x200 * a, 0x200);
            pal_changed[a] = sync_count;
        }
    khr_prof_end(KHR_PROF_COMPARE);
    ring_at = (ring_at + 1) % RING;
    upload_rows();
    khr_prof_end(KHR_PROF_UPLOAD);
}

unsigned long khr_gl2d_unmarked(void)
{
    return unmarked;
}

static const char *const obj_attribs[] = {"a_pos", "a_shape", "a_aff", "a_mem", "a_fl", NULL};

static int setup(void)
{
    static const float quad[8] = {0, 0, 1, 0, 0, 1, 1, 1};
    int e, a;
    state = -1;
    for (a = 0; a < 8; a++)
        if (area_offset[a] + khr_vram_area_size[a] > (a < 7 ? area_offset[a + 1] : PAL_OFFSET)) {
            fprintf(stderr, "khrevita: 2D memory layout: area %d overlaps the next\n", a);
            return 0;
        }
    if (MEM_BYTES != MEM_ROWS * ROW_BYTES) {
        fprintf(stderr, "khrevita: 2D memory layout: %u bytes are not %u rows\n", MEM_BYTES, MEM_ROWS);
        return 0;
    }
    {
        const char *const vs[] = {obj_vs, NULL};
        const char *const fs[] = {common_source, getenv("KHR_GL_COARSE") && atoi(getenv("KHR_GL_COARSE")) ? obj_coarse : obj_exact, obj_fs, NULL};
        obj_prog = khr_gl_program("2D OBJ", vs, fs, obj_attribs);
    }
    if (!obj_prog || !make_programs())
        return 0;
    split_setup(); /* (without it a sharper 3D is composed as the DS's own is) */
    glUseProgram(obj_prog);
    glUniform1i(glGetUniformLocation(obj_prog, "u_mem"), 0);
    if (!make_ring())
        return 0;
    plain_texture(&clear_tex);
    {
        static const uint8_t clear[4];
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, clear);
    }
    plain_texture(&lines_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    for (e = 0; e < 2; e++) {
        int l;
        for (l = 0; l < 5; l++)
            if (!(layer_fbo[e][l] = target(&layer_tex[e][l], W, H)))
                return 0;
    }
    for (e = 0; e < 2; e++) {
        plain_texture(&soft_tex[e]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    glGenBuffers(1, &quad_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    part_setup(); /* now, with the other programs, and not as the first menu opens (without it the menus are side by side) */
    state = 1;
    return 1;
}

static int screen_target(int engine, int scale, int cols)
{
    if (scr_fbo[engine] && scr_scale[engine] == scale && scr_cols[engine] == cols)
        return 1;
    if (scr_fbo[engine]) {
        glDeleteFramebuffers(1, &scr_fbo[engine]);
        glDeleteTextures(1, &scr_tex[engine]);
    }
    scr_fbo[engine] = target(&scr_tex[engine], (W + 2 * cols) * scale, H * scale);
    scr_scale[engine] = scale;
    scr_cols[engine] = cols;
    return scr_fbo[engine] != 0;
}

/* --- Per frame --------------------------------------------------------------------- */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | p[1] << 8);
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned coefficient(unsigned v)
{
    v &= 31;
    return v > 16 ? 16 : v;
}

static void plain_state(void)
{
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glDepthMask(GL_FALSE);
}

/* One sprite's six vertices (two triangles) of 20 floats. */
#define OBJ_FLOATS 20
#define OBJ_MAX_VERTS (128 * 2 * 6)
static float obj_verts[OBJ_MAX_VERTS * OBJ_FLOATS];

static const uint8_t obj_w[3][4] = {{8, 16, 32, 64}, {16, 32, 32, 64}, {8, 8, 16, 32}};
static const uint8_t obj_h[3][4] = {{8, 16, 32, 64}, {8, 8, 16, 32}, {16, 32, 32, 64}};

static int add_sprite(int n, const float *attr16, float x, float y, float bw, float bh)
{
    static const float corner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 0}, {1, 1}, {0, 1}};
    int i;
    for (i = 0; i < 6 && n < OBJ_MAX_VERTS; i++, n++) {
        float *v = obj_verts + (size_t)n * OBJ_FLOATS;
        v[0] = x + corner[i][0] * bw;
        v[1] = y + corner[i][1] * bh;
        v[2] = corner[i][0] * bw;
        v[3] = corner[i][1] * bh;
        memcpy(v + 4, attr16, 16 * sizeof(float));
    }
    return n;
}

/* The engine's sprites as vertices, the normal ones first (in reverse priority order) and the OBJ
 * window's after them (`*nwin` of the vertices). */
/* What a sprite's dots have to know goes with its corners, and all of it has to be small: the Vita's GPU hands a corner's number on with some 16
 * bits only. An address of the palettes (21 bits) came out a whole palette too low in some triangles (white marks in the menus' TIME). */
static int build_sprites(const uint8_t *oam, uint32_t dispcnt, int engine, int *nwin)
{
    int order[128], count = 0, i, j, n = 0, pass;
    for (i = 0; i < 128; i++)
        order[count++] = i;
    /* by key (priority, index), largest first */
    for (i = 1; i < count; i++) {
        const int v = order[i];
        const int kv = ((rd16(oam + 8 * v + 4) >> 10) & 3) * 128 + v;
        for (j = i; j > 0; j--) {
            const int u = order[j - 1];
            if (((rd16(oam + 8 * u + 4) >> 10) & 3) * 128 + u >= kv)
                break;
            order[j] = u;
        }
        order[j] = v;
    }
    *nwin = 0;
    for (pass = 0; pass < 2; pass++) {
        const int start = n;
        for (i = 0; i < count; i++) {
            const uint8_t *entry = oam + 8 * order[i];
            const uint16_t a0 = rd16(entry), a1 = rd16(entry + 2), a2 = rd16(entry + 4);
            const int affine = (a0 & 0x100) != 0;
            const unsigned mode = (a0 >> 10) & 3;
            const unsigned shape = a0 >> 14, size = a1 >> 14;
            const uint32_t tile = a2 & 0x3ff;
            float attr[16];
            int w, h, bw, bh, x, y;
            if ((!affine && (a0 & 0x200)) || shape == 3)
                continue;
            if ((mode == 2) != (pass == 1))
                continue;
            w = obj_w[shape][size];
            h = obj_h[shape][size];
            bw = w;
            bh = h;
            if (affine && (a0 & 0x200)) {
                bw *= 2;
                bh *= 2;
            }
            x = a1 & 0x1ff;
            if (x >= 256)
                x -= 512;
            y = a0 & 0xff;
            attr[0] = (float)w;
            attr[1] = (float)h;
            attr[2] = (float)bw;
            attr[3] = (float)bh;
            if (affine) {
                const uint8_t *group = oam + 32 * ((a1 >> 9) & 31);
                attr[4] = (float)(int16_t)rd16(group + 6);
                attr[5] = (float)(int16_t)rd16(group + 14);
                attr[6] = (float)(int16_t)rd16(group + 22);
                attr[7] = (float)(int16_t)rd16(group + 30);
            } else {
                attr[4] = 256;
                attr[5] = 0;
                attr[6] = 0;
                attr[7] = 256;
            }
            if (mode == 3) { /* bitmap */
                if (dispcnt & 0x40) {
                    const uint32_t boundary = (engine == 0 && (dispcnt & (1u << 22))) ? 256 : 128;
                    attr[8] = (float)(tile * boundary);
                    attr[9] = (float)(w * 2);
                } else {
                    const uint32_t mask = (dispcnt & 0x20) ? 0x1f : 0x0f;
                    const uint32_t width = (dispcnt & 0x20) ? 256 : 128;
                    attr[8] = (float)((tile & mask) * 0x10u + (tile & ~mask) * 0x80u);
                    attr[9] = (float)(width * 2);
                }
                attr[10] = 2;
                attr[11] = 0;
            } else {
                const int c256 = (a0 & 0x2000) != 0;
                const uint32_t tb = c256 ? 64 : 32;
                if (dispcnt & 0x10) {
                    attr[8] = (float)(tile * (32u << ((dispcnt >> 20) & 3)));
                    attr[9] = (float)((uint32_t)(w >> 3) * tb);
                } else {
                    attr[8] = (float)((c256 ? (tile & ~1u) : tile) * 32u);
                    attr[9] = 1024;
                }
                attr[10] = c256 ? 1.0f : 0.0f;
                attr[11] = !c256 ? (float)(a2 >> 12) : (dispcnt & (1u << 31)) ? (float)(16 + (a2 >> 12)) : 0.0f;
            }
            attr[8] /= 16;
            attr[9] /= 16;
            attr[12] = (!affine && (a1 & 0x1000)) ? 1.0f : 0.0f;
            attr[13] = (!affine && (a1 & 0x2000)) ? 1.0f : 0.0f;
            attr[14] = affine ? 1.0f : 0.0f;
            attr[15] = (float)(((a2 >> 10) & 3) + 4 * mode);
            n = add_sprite(n, attr, (float)x, (float)y, (float)bw, (float)bh);
            if (y + bh > 256)
                n = add_sprite(n, attr, (float)x, (float)(y - 256), (float)bw, (float)bh);
        }
        if (pass == 1)
            *nwin = n - start;
    }
    return n;
}

/* Where the sprites of `now` differ from those of `then` (their memory, palettes and mapping the same) */
static void sprites_box(const uint8_t *then, const uint8_t *now, int *box)
{
    int i, k;
    box_set(box, 0, 0, 0, 0);
    for (i = 0; i < 128; i++) {
        int differs = memcmp(then + 8 * i, now + 8 * i, 6) != 0;
        for (k = 0; k < 2; k++) { /* one that turns: its matrix, which lies between four entries */
            const uint8_t *oam = k ? now : then, *e = oam + 8 * i;
            if (rd16(e) & 0x100) {
                const uint32_t group = 32u * ((rd16(e + 2) >> 9) & 31);
                differs |= rd16(then + group + 6) != rd16(now + group + 6) || rd16(then + group + 14) != rd16(now + group + 14) ||
                           rd16(then + group + 22) != rd16(now + group + 22) || rd16(then + group + 30) != rd16(now + group + 30);
            }
        }
        for (k = 0; k < 2 && differs; k++) {
            const uint8_t *e = (k ? now : then) + 8 * i;
            const uint16_t a0 = rd16(e), a1 = rd16(e + 2);
            const int twice = (a0 & 0x300) == 0x300;
            int x = a1 & 0x1ff, y = a0 & 0xff, w, h;
            Box b;
            if ((a0 & 0x300) == 0x200 || a0 >> 14 == 3)
                continue;
            w = obj_w[a0 >> 14][a1 >> 14] << twice;
            h = obj_h[a0 >> 14][a1 >> 14] << twice;
            x = x >= 256 ? x - 512 : x;
            box_set(b, x, y, x + w, y + h);
            box_add(box, b);
            if (y + h > 256) {
                box_set(b, x, y - 256, x + w, y - 256 + h);
                box_add(box, b);
            }
        }
    }
}

static void draw_sprites(int engine, int n, int nwin, uint32_t area, uint32_t area_size, uint32_t pal, uint32_t ext, int on, const int *box)
{
    int i;
    glBindFramebuffer(GL_FRAMEBUFFER, layer_fbo[engine][4]);
    glViewport(0, 0, W, H);
    box_scissor(box, 0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!on || n == 0)
        return;
    glUseProgram(obj_prog);
    glUniform4f(glGetUniformLocation(obj_prog, "u_area"), (float)area, (float)area_size, (float)pal, (float)ext);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (i = 0; i < 5; i++) {
        glEnableVertexAttribArray((GLuint)i);
        glVertexAttribPointer((GLuint)i, 4, GL_FLOAT, GL_FALSE, OBJ_FLOATS * sizeof(float),
                              obj_verts + 4 * i);
    }
    if (n - nwin > 0) {
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
        glDrawArrays(GL_TRIANGLES, 0, n - nwin);
    }
    if (nwin > 0) {
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
        glDrawArrays(GL_TRIANGLES, n - nwin, nwin);
    }
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    for (i = 0; i < 5; i++)
        glDisableVertexAttribArray((GLuint)i);
}

/* Which kind each BG is drawn as (gpu2d.c bg_kind), K_NONE when off. */
static unsigned bg_kind(const uint8_t *io, int engine, int bg, int has3d)
{
    static const int8_t table[8][4] = {
        {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 1, 1}, {0, 0, 0, 2}, {0, 0, 1, 2}, {0, 0, 2, 2}, {0, -1, 3, -1},
        {-1, -1, -1, -1},
    };
    const uint32_t dispcnt = rd32(io);
    const unsigned mode = dispcnt & 7;
    const uint16_t cnt = rd16(io + 0x08 + 2 * bg);
    int kind = table[mode][bg];
    if (!(dispcnt & (0x100u << bg)) || kind < 0 || (engine == 1 && mode >= 6))
        return K_NONE;
    if (bg == 0 && engine == 0 && (dispcnt & 8))
        return has3d ? K_3D : K_NONE;
    if (kind == 0)
        return (cnt & 0x80) ? K_TEXT8 : K_TEXT4;
    if (kind == 1)
        return bg >= 2 ? K_AFFINE : K_NONE;
    if (kind == 2) {
        if (bg < 2)
            return K_NONE;
        if (!(cnt & 0x80))
            return K_AFFEXT;
        return (cnt & 0x04) ? K_DIRECT : K_BMP256;
    }
    return bg == 2 ? K_LARGE : K_NONE;
}

/* The extended palette slot a BG's 256-colour tiles use, or -1 (gpu2d.c ext_slot). */
static int ext_slot(uint32_t dispcnt, int bg, uint16_t cnt)
{
    if (!(dispcnt & (1u << 30)))
        return -1;
    if (bg < 2 && (cnt & 0x2000))
        return bg + 2;
    return bg;
}

static int32_t reference(const uint8_t *p)
{
    return (int32_t)(rd32(p) << 4) >> 4;
}

static void bg_uniforms(const GLint *u, const uint8_t *io, int engine, int bg, unsigned kind) /* (recorded: put4) */
{
    const uint32_t dispcnt = rd32(io);
    const uint16_t cnt = rd16(io + 0x08 + 2 * bg);
    const int area = engine ? KHR_AREA_BBG : KHR_AREA_ABG;
    const uint32_t abase = area_offset[area], asize = khr_vram_area_size[area];
    const uint32_t ext = area_offset[engine ? KHR_AREA_BBGEXT : KHR_AREA_ABGEXT];
    const uint32_t pal = PAL_OFFSET + (engine ? 0x400u : 0u);
    const uint32_t char_base = engine == 0 ? ((dispcnt >> 24) & 7) * 0x10000u : 0;
    const uint32_t screen_base = engine == 0 ? ((dispcnt >> 27) & 7) * 0x10000u : 0;
    const uint32_t chars = char_base + ((cnt >> 2) & 15) * 0x4000u;
    const uint32_t screen = screen_base + ((cnt >> 8) & 31) * 0x800u;
    const unsigned size = cnt >> 14;
    if (kind == K_TEXT4 || kind == K_TEXT8) {
        const int slot = kind == K_TEXT8 ? ext_slot(dispcnt, bg, cnt) : -1;
        put4(u[0], (float)screen, (float)chars, (float)(rd16(io + 0x10 + 4 * bg) & 0x1ff),
                    (float)(rd16(io + 0x12 + 4 * bg) & 0x1ff));
        put4(u[1], (size & 1) ? 512.0f : 256.0f, (size & 2) ? 512.0f : 256.0f, (size & 1) ? 2.0f : 1.0f,
                    slot >= 0 ? (float)(ext + (uint32_t)slot * 0x2000u) : 0.0f);
        put4(u[2], (float)abase, (float)asize, (float)pal, slot >= 0 ? 1.0f : 0.0f);
        put4(u[3], kind == K_TEXT8 ? 1.0f : 0.0f, 0, 0, 0);
    } else {
        static const uint16_t bitmap_w[4] = {128, 256, 512, 512};
        static const uint16_t bitmap_h[4] = {128, 256, 256, 512};
        const int n = bg - 2;
        const uint8_t *regs = io + 0x20 + 0x10 * n;
        const int slot = kind == K_AFFEXT ? ext_slot(dispcnt, bg, cnt) : -1;
        float w, h;
        if (kind == K_AFFINE || kind == K_AFFEXT) {
            w = h = (float)(128 << size);
        } else if (kind == K_LARGE) {
            w = (size & 1) ? 1024.0f : 512.0f;
            h = (size & 1) ? 512.0f : 1024.0f;
        } else {
            w = bitmap_w[size];
            h = bitmap_h[size];
        }
        put4(u[0], (float)reference(io + 0x28 + 0x10 * n), (float)reference(io + 0x2c + 0x10 * n),
                    (float)(int16_t)rd16(regs + 0), (float)(int16_t)rd16(regs + 4));
        put4(u[1], (float)(int16_t)rd16(regs + 2), (float)(int16_t)rd16(regs + 6), w, h);
        put4(u[2], (float)abase, (float)asize, (float)pal, (cnt & 0x2000) ? 1.0f : 0.0f);
        put4(u[3], (float)screen, (float)chars,
                    kind == K_LARGE ? 0.0f : (float)(((cnt >> 8) & 31) * 0x4000u),
                    slot >= 0 ? (float)(ext + (uint32_t)slot * 0x2000u) : -1.0f);
    }
}

static void window_uniform(GLint loc, uint16_t winh, int on)
{
    const int x1 = winh >> 8;
    int x2 = winh & 0xff;
    if (x1 == 0 && x2 == 0)
        on = 0;
    if (x2 == 0)
        x2 = 256;
    put4(loc, (float)x1, (float)x2, x1 > x2 ? 1.0f : 0.0f, on ? 1.0f : 0.0f);
}

/* Whether mem rows from `off` (`len` bytes, wrapping at `size` inside the region at `base`) changed after
 * sync `since`; the palettes by their quarters. */
static int region_changed(uint32_t base, uint32_t size, uint32_t off, uint32_t len, uint32_t since)
{
    uint32_t r, done = 0;
    if (base >= PAL_OFFSET) {
        uint32_t q;
        for (q = (base + off - PAL_OFFSET) / 0x200; q <= (base + off + len - 1 - PAL_OFFSET) / 0x200 && q < 4; q++)
            if (pal_changed[q] > since)
                return 1;
        return 0;
    }
    if (len > size)
        len = size;
    off %= size;
    while (done < len) {
        const uint32_t n = len - done < size - off ? len - done : size - off;
        for (r = (base + off) / ROW_BYTES; r <= (base + off + n - 1) / ROW_BYTES; r++)
            if (row_changed[r] > since)
                return 1;
        done += n;
        off = 0;
    }
    return 0;
}

/* Whether the memory a BG layer pass reads (its uniforms in `r`, program `l`) changed after sync `since`. */
static int layer_memory_changed(const Rec *r, int l, uint32_t since)
{
    const float *a = r->v[0], *b = r->v[1], *c = r->v[2], *d = r->v[3];
    const uint32_t area = (uint32_t)c[0], size = (uint32_t)c[1], pal = (uint32_t)c[2];
    const uint32_t w = (uint32_t)b[2], h = (uint32_t)b[3];
    if (l == L_TEXT) {
        const int bpp8 = d[0] > 0.5f;
        if (region_changed(area, size, (uint32_t)a[0], (uint32_t)(b[0] / 256.0f * b[1] / 256.0f) * 2048u, since) ||
            region_changed(area, size, (uint32_t)a[1], 1024u * (bpp8 ? 64u : 32u), since))
            return 1;
        if (bpp8 && c[3] > 0.5f)
            return region_changed((uint32_t)b[3], 0x2000, 0, 0x2000, since);
        return region_changed(pal, 0x200, 0, 0x200, since);
    }
    if (l == L_AFFINE)
        return region_changed(area, size, (uint32_t)d[0], (w / 8) * (h / 8), since) ||
               region_changed(area, size, (uint32_t)d[1], 256u * 64u, since) || region_changed(pal, 0x200, 0, 0x200, since);
    if (l == L_AFFEXT)
        return region_changed(area, size, (uint32_t)d[0], (w / 8) * (h / 8) * 2, since) ||
               region_changed(area, size, (uint32_t)d[1], 1024u * 64u, since) ||
               (d[3] >= 0.0f ? region_changed((uint32_t)d[3], 0x2000, 0, 0x2000, since)
                             : region_changed(pal, 0x200, 0, 0x200, since));
    if (l == L_BMP256)
        return region_changed(area, size, (uint32_t)d[2], w * h, since) || region_changed(pal, 0x200, 0, 0x200, since);
    return region_changed(area, size, (uint32_t)d[2], w * h * 2, since); /* direct */
}

/* A hash of what a BG layer pass (`l`, its uniforms in `r`) can show, from the CPU's copy of the memory: the map
 * entries in view, the tiles they name and the palettes these use. The memory a layer reads from is shared (a map's
 * tiles animated elsewhere, a palette's other colours), so most of its changes leave the layer's picture as it was;
 * finding that out costs a tenth of a millisecond, the pass ~2.8 of the Vita's GPU. For a 16-colour text layer `cells` gets the same
 * cell by cell. `shown`: no dot of the layer is outside. 0: not worked out for this kind. */
static inline void content_add(uint32_t h[2], const uint8_t *p, uint32_t bytes)
{
    const uint32_t *w = (const uint32_t *)(const void *)p;
    uint32_t i, a = h[0], b = h[1];
    for (i = 0; i < bytes / 4; i++) {
        a = (a ^ w[i]) * 0x01000193u;
        b = (b << 5 | b >> 27) + w[i] * 0x9e3779b1u;
    }
    h[0] = a;
    h[1] = b;
}

static int bg_content(const Rec *r, int l, uint32_t h[2], Cells cells, int *shown)
{
    const float *a = r->v[0], *b = r->v[1], *c = r->v[2], *d = r->v[3];
    const uint32_t area = (uint32_t)c[0], size = (uint32_t)c[1], pal = (uint32_t)c[2];
    uint32_t used[32], pals = 0, i, k;
    memcpy(shown, whole_box, sizeof(Box));
    h[0] = 0x811c9dc5u;
    h[1] = 1;
    memset(used, 0, sizeof used);
    if ((size & (size - 1)) != 0)
        return 0;
    if (l == L_TEXT && d[0] < 0.5f) { /* 16 colours */
        static uint32_t tile[1024][2];
        uint32_t colours[16][2];
        const uint32_t screen = (uint32_t)a[0], chars = (uint32_t)a[1], hofs = (uint32_t)a[2], vofs = (uint32_t)a[3];
        const uint32_t w = (uint32_t)b[0], ht = (uint32_t)b[1], row = (uint32_t)b[2];
        uint32_t x, y;
        if (!empty_tile[1]) {
            static const uint32_t none[8];
            empty_tile[0] = 0x811c9dc5u;
            empty_tile[1] = 1;
            content_add(empty_tile, (const uint8_t *)none, 32);
        }
        box_set(shown, 0, 0, 0, 0);
        for (y = 0; y < CELLS_Y; y++)
            for (x = 0; x < CELLS_X; x++) {
                const uint32_t sx = (x * 8 + hofs) & (w - 1), sy = (y * 8 + vofs) & (ht - 1);
                const uint32_t at = screen + (sy >> 8) * row * 2048u + ((sy & 255) >> 3) * 64u + (sx >> 8) * 2048u +
                                    ((sx & 255) >> 3) * 2u;
                const uint32_t e = rd16(mem + area + (at & (size - 1))), n = e & 1023, p = e >> 12;
                uint32_t *cell = cells[y][x];
                if (!(used[n >> 5] >> (n & 31) & 1)) {
                    used[n >> 5] |= 1u << (n & 31);
                    tile[n][0] = 0x811c9dc5u;
                    tile[n][1] = 1;
                    content_add(tile[n], mem + area + ((chars + n * 32u) & (size - 1)), 32);
                }
                if (!(pals >> p & 1)) {
                    pals |= 1u << p;
                    colours[p][0] = 0x811c9dc5u;
                    colours[p][1] = 1;
                    content_add(colours[p], mem + pal + p * 32, 32);
                }
                if (tile[n][0] != empty_tile[0] || tile[n][1] != empty_tile[1]) {
                    Box at_cell;
                    box_set(at_cell, (int)(x * 8) - (int)(hofs & 7), (int)(y * 8) - (int)(vofs & 7), (int)(x * 8) + 8 - (int)(hofs & 7),
                            (int)(y * 8) + 8 - (int)(vofs & 7));
                    box_add(shown, at_cell);
                }
                /* (not the number of the tile or palette, only how it lies: the same picture from elsewhere in memory is the same) */
                cell[0] = ((tile[n][0] ^ (e & 0xc00)) * 0x01000193u ^ colours[p][0]) * 0x01000193u;
                cell[1] = ((tile[n][1] << 7 | tile[n][1] >> 25) + (e & 0xc00) + colours[p][1]) * 0x9e3779b1u;
                h[0] = (h[0] ^ cell[0]) * 0x01000193u;
                h[1] = (h[1] << 5 | h[1] >> 27) + cell[1];
            }
        return 1;
    }
    if (l == L_AFFINE) {
        const uint32_t n = (uint32_t)b[2] / 8 * ((uint32_t)b[3] / 8);
        for (i = 0; i < n; i++) {
            const uint8_t e = mem[area + (((uint32_t)d[0] + i) & (size - 1))];
            used[e >> 5] |= 1u << (e & 31);
        }
        for (i = 0; i + 4 <= n; i += 4)
            content_add(h, mem + area + (((uint32_t)d[0] + i) & (size - 1)), 4);
        for (i = 0; i < 8; i++)
            for (k = 0; k < 32 && used[i] >> k; k++)
                if (used[i] >> k & 1)
                    content_add(h, mem + area + (((uint32_t)d[1] + (i * 32 + k) * 64u) & (size - 1)), 64);
        content_add(h, mem + pal, 0x200);
        return 1;
    }
    return 0;
}

static int drew[2]; /* whether the last khr_gl2d_frame of each engine drew anything */
static int view[2][4] = {{0, 0, 256, 192}, {0, 0, 256, 192}}; /* the part of each screen that is shown */
static int view_engine, view_scale, view_cols;


int khr_gl2d_set_view(int engine, int x, int y, int w, int h)
{
    int *v = view[engine & 1];
    if (v[0] == x && v[1] == y && v[2] == w && v[3] == h)
        return 0;
    v[0] = x;
    v[1] = y;
    v[2] = w;
    v[3] = h;
    invalidate(engine & 1); /* what was drawn of it before may be partial */
    return 1;
}

/* the passes of a screen only partly shown are cut to that part (the target bound: a layer's or the screen's) */
static void view_scissor(int screen)
{
    const int *v = view[view_engine];
    if (v[0] == 0 && v[1] == 0 && v[2] == 256 && v[3] == 192) {
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    glEnable(GL_SCISSOR_TEST);
    if (screen)
        glScissor((v[0] + view_cols) * view_scale, v[1] * view_scale, v[2] * view_scale, v[3] * view_scale);
    else
        glScissor(v[0], v[1], v[2], v[3]);
}

/* ... and to where it changed */
static void box_scissor(const int *box, int screen)
{
    const int *v = view[view_engine];
    int x0 = box[0] > v[0] ? box[0] : v[0], y0 = box[1] > v[1] ? box[1] : v[1];
    int x1 = box[2] < v[0] + v[2] ? box[2] : v[0] + v[2], y1 = box[3] < v[1] + v[3] ? box[3] : v[1] + v[3];
    if (!memcmp(box, whole_box, sizeof whole_box)) {
        view_scissor(screen);
        return;
    }
    x1 = x1 < x0 ? x0 : x1;
    y1 = y1 < y0 ? y0 : y1;
    glEnable(GL_SCISSOR_TEST);
    glScissor(x0, y0, x1 - x0, y1 - y0);
}

int khr_gl2d_drew(int engine)
{
    return drew[engine & 1];
}

/* KHR_PROF_GPU: the GPU waited for, so that its work counts in the part that sent it */
static void part_done(void)
{
    static int wait = -1;
    if (wait < 0)
        wait = getenv("KHR_PROF_GPU") && atoi(getenv("KHR_PROF_GPU"));
    if (wait)
        glFinish();
}

static unsigned int version3d;
static Box box3d = {0, 0, W, H}; /* where it differs from the one before */

void khr_gl2d_set_3d_version(unsigned int version)
{
    version3d = version;
}

void khr_gl2d_set_3d_box(int x0, int y0, int x1, int y1)
{
    box_set(box3d, x0, y0, x1, y1);
}

void khr_gl2d_set_boxed(int on)
{
    if (on && !boxed) /* what the 3D changed was not followed until now */
        compose_cache[0].valid = compose_cache[1].valid = 0;
    boxed = on;
}

void khr_gl2d_set_unfaded(int on)
{
    unfaded = on;
}

int khr_gl2d_busy(int engine)
{
    return busy[engine & 1];
}

int khr_gl2d_take_changed(int engine, unsigned int mask, int box[4])
{
    int i = 0;
    engine &= 1;
    if (mask) {
        for (i = 0; i < parts[engine].n && parts[engine].mask[i] != mask; i++)
            ;
        if (i++ == parts[engine].n)
            return 0;
    }
    memcpy(box, pending[engine][i], sizeof(Box));
    memset(pending[engine][i], 0, sizeof(Box));
    return !box_empty(box);
}

static int frame_gl(const KhrGpuInput *in, KhrGpu2dState *st, int engine, unsigned int tex3d, int w3d, int h3d,
                    int scale, int cols);

int khr_gl2d_frame(const KhrGpuInput *in, KhrGpu2dState *st, int engine, unsigned int tex3d, int w3d, int h3d,
                   int scale, int cols)
{
    int ok;
    drew[engine & 1] = 1;
    view_engine = engine & 1;
    view_scale = scale < 1 ? 1 : scale;
    view_cols = cols < 0 ? 0 : cols;
    ok = frame_gl(in, st, engine, tex3d, w3d, h3d, scale, cols);
    glDisable(GL_SCISSOR_TEST);
    return ok;
}

int khr_gl2d_set_parts(int engine, int n, const unsigned char *masks)
{
    int i;
    engine &= 1;
    if (parts[engine].n == n && (n == 0 || memcmp(parts[engine].mask, masks, (size_t)n) == 0))
        return 0;
    parts[engine].n = n;
    parts[engine].there = 0;
    if (n)
        memcpy(parts[engine].mask, masks, (size_t)n);
    if (state == 0)
        setup();
    for (i = 0; i < n && state == 1 && part_state == 1; i++) /* (so that the first picture needs no whole either) */
        if (!parts[engine].fbo[i])
            parts[engine].fbo[i] = target(&parts[engine].tex[i], W, H);
    return 1;
}

void khr_gl2d_parts_alone(int engine, int on)
{
    parts[engine & 1].alone = on;
}

/* The whole is left out only where the parts are sure to be there: their targets and program made, by the first picture with them. */
static int alone(int engine)
{
    int i;
    if (!parts[engine].alone || !parts[engine].n || part_state != 1)
        return 0;
    for (i = 0; i < parts[engine].n; i++)
        if (!parts[engine].fbo[i])
            return 0;
    return 1;
}

unsigned int khr_gl2d_part(int engine, unsigned int mask)
{
    int i;
    engine &= 1;
    if (state != 1 || !parts[engine].there || showing_soft[engine])
        return 0;
    for (i = 0; i < parts[engine].n; i++)
        if (parts[engine].mask[i] == mask)
            return parts[engine].ground[i] ? grounds[parts[engine].ground[i] - 1].tex : parts[engine].tex[i];
    return 0;
}

/* How the parts are drawn (draw_parts) */
typedef struct Parts {
    const Rec *r;     /* the composition's uniforms as just recorded; NULL: the screen is blank, white, which only the ground, a layer alone, takes on */
    int dark;         /* khr_part_dark */
    int plain;        /* part_plain will do (then the next four) */
    const float *key; /* the layers' keys (fast_keys) */
    const float *back; /* the backdrop */
    int is3d, sprites;
    float shift; /* the 3D's, of the screen's width */
    uint16_t bldcnt, bldalpha;
    const Box *box;   /* what each layer changed (4: OBJ, 5: BG0 as the 3D); NULL: all of it is drawn */
} Parts;

/* The parts wanted of a screen, with the layers' textures and the quad */
static void draw_parts(int engine, const Parts *how, GLuint tex3d)
{
    const Rec *r = how->r;
    const Box *box = parts[engine].there ? how->box : NULL;
    int i, b, k;
    parts[engine].there = 0;
    if (!parts[engine].n || part_state != 1)
        return;
    glActiveTexture(GL_TEXTURE0);
    for (i = 0; i < parts[engine].n; i++) /* (making one binds it: not in the 3D's place) */
        if (!parts[engine].fbo[i] && !(parts[engine].fbo[i] = target(&parts[engine].tex[i], W, H)))
            return;
    if (r) {
        glActiveTexture(GL_TEXTURE7);
        glBindTexture(GL_TEXTURE_2D, tex3d);
    }
    glViewport(0, 0, W, H);
    for (i = 0; i < parts[engine].n; i++) {
        const unsigned mask = parts[engine].mask[i];
        const int kept = parts[engine].ground[i] - 1;
        Box to;
        if (box) {
            box_set(to, 0, 0, 0, 0);
            for (b = 0; b < 6; b++)
                if ((b == 5 ? mask : mask >> b) & 1)
                    box_add(to, box[b]);
            if (box_empty(to))
                continue;
        } else {
            memcpy(to, whole_box, sizeof to);
        }
        box_add(pending[engine][1 + i], to);
        if (kept >= 0) {
            if (!grounds[kept].ready) {
                grounds[kept].ready = 1;
                for (b = 0; !(mask >> b & 1); b++)
                    ;
                glBindFramebuffer(GL_FRAMEBUFFER, grounds[kept].fbo);
                glDisable(GL_SCISSOR_TEST);
                glUseProgram(part_ground);
                glUniform4f(part_ground_span, 0, (float)W, 0, 0);
                glActiveTexture(GL_TEXTURE1);
                glBindTexture(GL_TEXTURE_2D, layer_tex[engine][b]);
                glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
                khr_prof_count(KHR_COUNT_GROUND_KPX, W * H);
            }
            continue;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, parts[engine].fbo[i]);
        glDisable(GL_SCISSOR_TEST);
        if (!r || (how->dark && (mask & (mask - 1)))) {
            const float white = (mask & (mask - 1)) ? 0.0f : 1.0f;
            glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            glClearColor(white, white, white, white);
            glClear(GL_COLOR_BUFFER_BIT);
            continue;
        }
        if (box) {
            glEnable(GL_SCISSOR_TEST);
            glScissor(to[0], to[1], to[2] - to[0], to[3] - to[1]);
        }
        if (how->plain) {
            glUseProgram(part_plain);
            glUniform4f(part_plain_span, 0, (float)W, 0, 0);
            glUniform4f(part_plain_key, how->is3d ? 99.0f : how->key[0], how->key[1], how->key[2], how->key[3]);
            glUniform4f(part_plain_key3d, how->is3d && (mask & 1) ? how->key[0] : 99.0f, how->sprites ? 1.0f : 0.0f, how->shift, 0);
            glUniform4f(part_plain_back, how->back[0], how->back[1], how->back[2], 0);
            glUniform4f(part_plain_t2, (float)(how->bldcnt >> 8 & 1), (float)(how->bldcnt >> 9 & 1), (float)(how->bldcnt >> 10 & 1),
                        (float)(how->bldcnt >> 11 & 1));
            glUniform4f(part_plain_eva, (float)coefficient(how->bldalpha), (float)coefficient(how->bldalpha >> 8), (float)(how->bldcnt >> 13 & 1), 0);
        } else {
            glUseProgram(part_prog);
            for (k = 0; k < r->n && k < U_COUNT; k++)
                glUniform4fv(part_us[part_order[k]], 1, r->v[k]);
            if (!(mask & 1)) /* (BG0 may be the 3D) */
                glUniform4f(part_us[U_3D0], 0, 0, 0, 0);
        }
        khr_prof_count(how->plain ? KHR_COUNT_FLAT_KPX : KHR_COUNT_COMPOSE_KPX, box_dots(to));
        for (b = 0; b < 5; b++) {
            glActiveTexture(GL_TEXTURE1 + (GLenum)b);
            glBindTexture(GL_TEXTURE_2D, (mask >> b) & 1 && !(how->plain && b < 4 && how->key[b] > 98.0f) ? layer_tex[engine][b] : clear_tex);
        }
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glDisable(GL_SCISSOR_TEST);
    glActiveTexture(GL_TEXTURE0);
    parts[engine].there = 1;
}

/* A place among the grounds kept for the picture `key` names (1 + its number; its `ready` says whether it is there), in place of `was`
 * where the layer changes from frame to frame; 0: none. */
static int ground_place(const uint32_t key[3], int was)
{
    int i, e, b, best = -1;
    ground_clock++;
    for (i = 0; i < GROUNDS; i++)
        if (grounds[i].tex && !memcmp(grounds[i].key, key, sizeof grounds[i].key)) {
            grounds[i].used = ground_clock;
            return 1 + i;
        }
    for (i = 0; i < GROUNDS; i++) {
        int shown = 0;
        for (e = 0; e < 2; e++)
            for (b = 0; b < 4; b++)
                shown |= layer_cache[e][b].ground == 1 + i; /* (not the asking layer's own: it has let go of it) */
        if (shown)
            continue;
        if (i + 1 == was && ground_clock - grounds[i].used < 4) { /* one that moves: not one after the other of its pictures */
            best = i;
            break;
        }
        if (best < 0 || grounds[i].used < grounds[best].used)
            best = i;
    }
    if (best < 0 || (!grounds[best].fbo && !(grounds[best].fbo = target(&grounds[best].tex, W, H))))
        return 0;
    memcpy(grounds[best].key, key, sizeof grounds[best].key);
    grounds[best].ready = 0;
    grounds[best].used = ground_clock;
    return 1 + best;
}

/* What is behind the 3D into back_tex (the layers' textures, the quad and the uniforms are the front's, just drawn).
 * `keys`: by the flat program with them (no windows), else in the general form. 0: no target for it. */
static int behind_3d(const uint8_t *io, int cols, const float *keys, const float *backs, int engine)
{
    int i;
    (void)io;
    if (!back_fbo || back_cols != cols) {
        if (back_fbo) {
            glDeleteFramebuffers(1, &back_fbo);
            glDeleteTextures(1, &back_tex);
        }
        glActiveTexture(GL_TEXTURE0);
        back_fbo = target(&back_tex, W + 2 * cols, H);
        back_cols = cols;
        if (!back_fbo)
            return 0;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, back_fbo);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
    if (keys && cols == 0) {
        float k[4];
        for (i = 0; i < 4; i++)
            k[i] = i > 0 && keys[i] > keys[0] ? keys[i] : 99.0f;
        glUseProgram(flat_prog);
        glUniform4f(flat_span, 0, (float)W, 0, 0);
        glUniform4f(flat_key, k[0], k[1], k[2], k[3]);
        glUniform4f(flat_back, backs[0], backs[1], backs[2], backs[3]);
        glUniform4f(flat_t2, 0, 0, 0, 0);
        glUniform4f(flat_eva, 0, 0, 0, 0);
    } else {
        glUseProgram(split_progs[1]);
        for (i = 0; i < rec.n; i++) { /* the same values, at this program's places */
            int u;
            for (u = 0; u < U_COUNT; u++)
                if (scus[0][u] == rec.loc[i] && scus[1][u] >= 0 && rec.loc[i] >= 0)
                    glUniform4fv(scus[1][u], 1, rec.v[i]);
        }
        for (i = 0; i < 4; i++) { /* (hud_fs had its own order) */
            glActiveTexture(GL_TEXTURE1 + (GLenum)i);
            glBindTexture(GL_TEXTURE_2D, layer_tex[engine][i]);
        }
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    return 1;
}

/* What a text BG shows, for the HUD's plan: the cells of the DS's screen its tiles with any dot in them lie on. */
static void bg_cells(const uint8_t *io, int bg, int bpp8, int what, uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS])
{
    const uint32_t dispcnt = rd32(io), size = khr_vram_area_size[KHR_AREA_ABG];
    const uint16_t cnt = rd16(io + 0x08 + 2 * bg);
    const uint8_t *vram = mem + area_offset[KHR_AREA_ABG];
    const uint32_t chars = ((dispcnt >> 24) & 7) * 0x10000u + ((cnt >> 2) & 15) * 0x4000u;
    const uint32_t screen = ((dispcnt >> 27) & 7) * 0x10000u + ((cnt >> 8) & 31) * 0x800u;
    const uint32_t w = cnt & 0x4000 ? 512 : 256, h = cnt & 0x8000 ? 512 : 256, bytes = bpp8 ? 64 : 32;
    const uint32_t hofs = rd16(io + 0x10 + 4 * bg) & 0x1ff, vofs = rd16(io + 0x12 + 4 * bg) & 0x1ff;
    const int dx = (int)(hofs & 7), dy = (int)(vofs & 7);
    int x, y, known = -1, shows = 0;
    for (y = 0; y <= KHR_HUD_ROWS; y++)
        for (x = 0; x <= KHR_HUD_COLS; x++) {
            const uint32_t sx = ((uint32_t)x * 8 + hofs) & (w - 1), sy = ((uint32_t)y * 8 + vofs) & (h - 1);
            const uint32_t at = screen + (sy >> 8) * (w >> 8) * 2048u + ((sy & 255) >> 3) * 64u + (sx >> 8) * 2048u +
                                ((sx & 255) >> 3) * 2u;
            const int entry = rd16(vram + (at & (size - 1))), tile = entry & 1023;
            const int holds = what | (what == KHR_HUD_SHOWS && !bpp8 && entry >> 12 == 15 ? KHR_HUD_NAME : 0);
            if (tile != known) {
                const uint8_t *t = vram + ((chars + (uint32_t)tile * bytes) & (size - 1));
                uint32_t i, any = 0;
                for (i = 0; i < bytes; i += 4)
                    any |= rd32(t + i);
                known = tile;
                shows = any != 0;
            }
            if (!shows)
                continue;
            /* (scrolled by part of a tile it lies on two cells each way) */
            if (x < KHR_HUD_COLS && y < KHR_HUD_ROWS)
                cells[y][x] |= (uint8_t)holds;
            if (dx && x > 0 && y < KHR_HUD_ROWS)
                cells[y][x - 1] |= (uint8_t)holds;
            if (dy && y > 0 && x < KHR_HUD_COLS)
                cells[y - 1][x] |= (uint8_t)holds;
            if (dx && dy && x > 0 && y > 0)
                cells[y - 1][x - 1] |= (uint8_t)holds;
        }
}

/* The dots a text BG shows on a line of the DS's screen, from x0 to x1: how many, and the sum of their places. */
static int bg_dots(const uint8_t *io, int bg, int bpp8, int y, int x0, int x1, int *sum)
{
    const uint32_t dispcnt = rd32(io), size = khr_vram_area_size[KHR_AREA_ABG];
    const uint16_t cnt = rd16(io + 0x08 + 2 * bg);
    const uint8_t *vram = mem + area_offset[KHR_AREA_ABG];
    const uint32_t chars = ((dispcnt >> 24) & 7) * 0x10000u + ((cnt >> 2) & 15) * 0x4000u;
    const uint32_t screen = ((dispcnt >> 27) & 7) * 0x10000u + ((cnt >> 8) & 31) * 0x800u;
    const uint32_t w = cnt & 0x4000 ? 512 : 256, h = cnt & 0x8000 ? 512 : 256;
    const uint32_t hofs = rd16(io + 0x10 + 4 * bg) & 0x1ff, sy = ((uint32_t)y + rd16(io + 0x12 + 4 * bg)) & (h - 1);
    int x, n = 0;
    *sum = 0;
    for (x = x0; x < x1; x++) {
        const uint32_t sx = ((uint32_t)x + hofs) & (w - 1);
        const uint32_t at = screen + (sy >> 8) * (w >> 8) * 2048u + ((sy & 255) >> 3) * 64u + (sx >> 8) * 2048u + ((sx & 255) >> 3) * 2u;
        const uint16_t entry = rd16(vram + (at & (size - 1)));
        const uint32_t px = entry & 0x400 ? 7 - (sx & 7) : sx & 7, py = entry & 0x800 ? 7 - (sy & 7) : sy & 7;
        const uint32_t dot = chars + (entry & 1023u) * (bpp8 ? 64u : 32u) + (bpp8 ? py * 8 + px : py * 4 + px / 2);
        const uint8_t v = vram[dot & (size - 1)];
        if (bpp8 ? v != 0 : ((v >> (px & 1 ? 4 : 0)) & 15) != 0) {
            n++;
            *sum += x;
        }
    }
    return n;
}

/* The end of a bubble's tail (KhrHudTip): the narrow rows beyond its body, above or below. */
typedef struct {
    const uint8_t *io;
    int bg, bpp8;
} BubbleBg;
static int bubble_tip(void *ctx, int x0, int y0, int x1, int y1, float *tx, float *ty)
{
    const BubbleBg *b = (const BubbleBg *)ctx;
    static int n[H], sum[H], box[5], first, last; /* (as they were: the body is not counted again for each letter written in it) */
    const int same = box[0] == x0 && box[1] == y0 && box[2] == x1 && box[3] == y1 && box[4] == b->bg;
    int y, most = 0, up, down;
    for (y = y0; y < y1; y++) {
        if (!same || y <= first || y >= last)
            n[y] = bg_dots(b->io, b->bg, b->bpp8, y, x0, x1, &sum[y]);
        most = n[y] > most ? n[y] : most;
    }
    box[0] = x0;
    box[1] = y0;
    box[2] = x1;
    box[3] = y1;
    box[4] = b->bg;
    first = last = -1;
    if (!most)
        return 0;
    for (y = y0; y < y1; y++)
        if (n[y] * 2 > most) {
            first = first < 0 ? y : first;
            last = y;
        }
    for (up = first; up > y0 && n[up - 1]; up--)
        ;
    for (down = last; down + 1 < y1 && n[down + 1]; down++)
        ;
    if (first - up < 4 && down - last < 4)
        return 0; /* (rounded corners) */
    y = down - last >= first - up ? down : up;
    *tx = (float)sum[y] / (float)n[y] + 0.5f;
    *ty = (float)y + 0.5f;
    return 1;
}

/* A talk scene (2D, its people laid over it as flat 3D): the balloon is the one text BG before the 3D. 0: it is none. */
static int plan_talk(const uint8_t *io, const unsigned *kinds, const KhrHudRoom *room)
{
    static uint32_t then, regs_then[4];
    static KhrHudRoom room_then;
    const uint32_t dispcnt = rd32(io), size = khr_vram_area_size[KHR_AREA_ABG], base = area_offset[KHR_AREA_ABG];
    uint32_t regs[4];
    BubbleBg from;
    int b, bg = 0;
    if (state != 1 || ((dispcnt >> 16) & 3) != 1 || (dispcnt & 0x80) || kinds[0] != K_3D || ((rd32(io + 0x350) >> 16) & 31) == 31)
        return 0;
    for (b = 1; b < 4; b++)
        if ((kinds[b] == K_TEXT4 || kinds[b] == K_TEXT8) && (rd16(io + 0x08 + 2 * b) & 3) < (rd16(io + 0x08) & 3)) {
            if (bg)
                return 0;
            bg = b;
        }
    if (!bg)
        return 0;
    regs[0] = dispcnt;
    regs[1] = (uint32_t)bg;
    regs[2] = rd16(io + 0x08 + 2 * bg);
    regs[3] = rd32(io + 0x10 + 4 * bg);
    if (!khr_hud_now->size.scene || memcmp(regs, regs_then, sizeof regs) || memcmp(room, &room_then, sizeof *room) ||
        region_changed(base, size, ((dispcnt >> 27) & 7) * 0x10000u + ((regs[2] >> 8) & 31) * 0x800u, 2048u << ((regs[2] >> 14 & 1) + (regs[2] >> 15)), then) ||
        region_changed(base, size, ((dispcnt >> 24) & 7) * 0x10000u + ((regs[2] >> 2) & 15) * 0x4000u, 1024u * (kinds[bg] == K_TEXT8 ? 64u : 32u), then)) {
        uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS];
        memset(cells, 0, sizeof cells);
        bg_cells(io, bg, kinds[bg] == K_TEXT8, KHR_HUD_TEXT, cells);
        from.io = io;
        from.bg = bg;
        from.bpp8 = kinds[bg] == K_TEXT8;
        khr_hud_set(cells, room, bubble_tip, &from);
        memcpy(regs_then, regs, sizeof regs);
        room_then = *room;
    }
    then = sync_count;
    return 1;
}

void khr_gl2d_plan_hud(const uint8_t *io, int cols)
{
    static KhrHudRoom room_then;
    KhrHudRoom room;
    int larger; /* the HUD or the bubbles, or both */
    static int planned;
    static uint32_t then, regs_then[5];
    const uint32_t dispcnt = rd32(io), size = khr_vram_area_size[KHR_AREA_ABG], base = area_offset[KHR_AREA_ABG];
    const uint32_t regs[5] = {dispcnt, rd32(io + 0x08), rd32(io + 0x0c), rd32(io + 0x14), rd32(io + 0x18) ^ rd32(io + 0x1c) * 31u};
    unsigned kinds[4];
    int b, changed;
    for (b = 0; b < 4; b++)
        kinds[b] = bg_kind(io, 0, b, 1);
    memset(&room, 0, sizeof room);
    room.cols = cols;
    room.edges = khr_hud_edges && cols > 0;
    larger = split_state == 1 && ((khr_hudsize_hud && room.edges) || khr_hudsize_talk) && khr_layout_hud_room(&room);
    /* fields and battles: the 3D, opaque behind, text BGs, no sprites. The HUD comes with a wipe, a window that hides only the 2D
     * and goes with it; one that hides the 3D too (a scene's end) is the whole screen's, and all stays */
    changed = (dispcnt & 0x8000) || ((dispcnt & 0x2000) && !(rd16(io + 0x48) & 1)) || ((dispcnt & 0x4000) && !(rd16(io + 0x48) & 0x100)) ||
              ((dispcnt & 0xe000) && !(rd16(io + 0x4a) & 1));
    for (b = 1; b < 4; b++)
        changed |= kinds[b] != K_NONE && kinds[b] != K_TEXT4 && kinds[b] != K_TEXT8;
    if (changed || state != 1 || ((dispcnt >> 16) & 3) != 1 || (dispcnt & 0x1080) || kinds[0] != K_3D || ((rd32(io + 0x350) >> 16) & 31) != 31) {
        planned = 0;
        khr_hud_message = 0;
        khr_hud_find_notice(NULL);
        if (larger && khr_hudsize_talk) {
            room.scene = 1;
            room.edges = 0;
            if (plan_talk(io, kinds, &room))
                return;
        }
        khr_hud_set(NULL, NULL, NULL, NULL);
        return;
    }
    if (planned != 1 + (khr_hud_edges && cols > 0) || memcmp(&room, &room_then, sizeof room))
        planned = 0;
    changed = !planned || memcmp(regs, regs_then, sizeof regs) != 0;
    for (b = 1; b < 4 && !changed; b++) {
        const uint16_t cnt = rd16(io + 0x08 + 2 * b);
        if (kinds[b] != K_NONE)
            changed = region_changed(base, size, ((dispcnt >> 27) & 7) * 0x10000u + ((cnt >> 8) & 31) * 0x800u, 2048u << ((cnt >> 14 & 1) + (cnt >> 15)), then) ||
                      region_changed(base, size, ((dispcnt >> 24) & 7) * 0x10000u + ((cnt >> 2) & 15) * 0x4000u, 1024u * (kinds[b] == K_TEXT8 ? 64u : 32u), then);
    }
    if (changed) {
        uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS];
        memset(cells, 0, sizeof cells);
        for (b = 1; b < 4; b++)
            if (kinds[b] != K_NONE)
                bg_cells(io, b, kinds[b] == K_TEXT8, b == 3 ? KHR_HUD_SHOWS : KHR_HUD_TEXT, cells);
        khr_hud_message = 0;
        for (b = 0; b < KHR_HUD_ROWS * KHR_HUD_COLS; b++)
            khr_hud_message |= (cells[b / KHR_HUD_COLS][b % KHR_HUD_COLS] & KHR_HUD_TEXT) != 0;
        planned = 1 + (khr_hud_edges && cols > 0);
        khr_hud_find_notice(cells);
        {
            BubbleBg from = {io, 3, kinds[3] == K_TEXT8};
            khr_hud_set(planned == 2 || larger ? cells : NULL, larger ? &room : NULL, kinds[3] != K_NONE ? bubble_tip : NULL, &from);
        }
        room_then = room;
        memcpy(regs_then, regs, sizeof regs);
    }
    then = sync_count;
}

/* Engine A's BGs of `shown` (a bit each) in the composition's texture units from 1 on, by `layer` (-1: none); nothing for the others. */
static void bind_layers(const int layer[4], unsigned shown)
{
    int i;
    for (i = 0; i < 4; i++) {
        glActiveTexture(GL_TEXTURE1 + (GLenum)i);
        glBindTexture(GL_TEXTURE_2D, layer[i] >= 0 && (shown >> layer[i] & 1) ? layer_tex[0][layer[i]] : clear_tex);
    }
    glActiveTexture(GL_TEXTURE0);
}

/* The composition with the HUD at the edges: the same program over the whole picture in pieces, each reading the 2D
 * from another place (`span`: its u_span; `p3d`, if any, its u_3dp, which keeps the 3D where it is). What was moved out
 * leaves its old place empty. A part that passes under a message (`under`) is drawn without the message BGs, and what
 * the message has at its old place without the HUD's; `layer`: see bind_layers. */
static void draw_pieces(const KhrHudPlan *plan, const int layer[4], int cols, GLint span, GLint p3d, float hofs)
{
    static float v[6][KHR_HUD_ROWS * 2 * 12];
    const int total = W + 2 * cols;
    /* in place, to the left, to the right, empty; in place without the HUD, to the left without messages */
    const float from[6] = {(float)-cols, 0, (float)(-2 * cols), 16384.0f, (float)-cols, 0};
    int n[6] = {0, 0, 0, 0, 0, 0}, r, r2, k, i;
    for (r = 0; r < KHR_HUD_ROWS; r = r2) {
        const int l = plan->left[r], rt = plan->right[r], under = plan->under[r];
        const int l2 = l ? l + cols : 0, rt2 = rt < W ? rt + cols : total;
        const struct { int x0, x1, kind; } piece[5] = {{0, l, under ? 5 : 1}, {l, l2, under ? 4 : 3}, {l2, rt2, 0}, {rt2, rt < W ? rt + 2 * cols : total, 3},
                                                        {rt < W ? rt + 2 * cols : total, total, 2}};
        for (r2 = r + 1; r2 < KHR_HUD_ROWS && plan->left[r2] == l && plan->right[r2] == rt && plan->under[r2] == under; r2++)
            ;
        for (i = 0; i < 5; i++) {
            const float x0 = (float)piece[i].x0 / (float)total, x1 = (float)piece[i].x1 / (float)total;
            const float y0 = (float)r / KHR_HUD_ROWS, y1 = (float)r2 / KHR_HUD_ROWS;
            const float corner[12] = {x0, y0, x1, y0, x0, y1, x0, y1, x1, y0, x1, y1};
            if (piece[i].x0 >= piece[i].x1)
                continue;
            memcpy(v[piece[i].kind] + n[piece[i].kind], corner, sizeof corner);
            n[piece[i].kind] += 12;
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    for (k = 0; k < 6; k++) {
        if (!n[k])
            continue;
        if (k >= 4)
            bind_layers(layer, k == 4 ? ~(1u << 3) : 1u << 3);
        glUniform4f(span, from[k], (float)total, 0, 0);
        if (p3d >= 0)
            glUniform4f(p3d, hofs, -from[k], (float)total, 0);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, v[k]);
        glDrawArrays(GL_TRIANGLES, 0, n[k] / 2);
    }
    if (n[4] || n[5])
        bind_layers(layer, ~0u);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);
}

/* Whether the composition's uniforms (just recorded) differ from `old` only in the blending's weights (a cursor's row that glows), and only
 * layers that are first targets take part in that: these then changed wherever they have dots. */
static int effect_box(int engine, const Rec *old, const uint8_t *io, unsigned kinds, const uint8_t *oam, Box *changed)
{
    enum { EFFECT = 9 }; /* U_EFF's place in part_order */
    const uint16_t bldcnt = rd16(io + 0x50);
    int i, b;
    if (old->n != rec.n || memcmp(old->loc, rec.loc, sizeof(GLint) * (size_t)rec.n) || old->v[EFFECT][3] != rec.v[EFFECT][3])
        return 0;
    for (i = 0; i < rec.n; i++)
        if (i != EFFECT && memcmp(old->v[i], rec.v[i], sizeof rec.v[i]))
            return 0;
    if ((bldcnt & 0x30) || ((bldcnt & 1) && (kinds & 15) == K_3D)) /* sprites, the backdrop, the 3D */
        return 0;
    for (i = 0; i < 128; i++) { /* a see-through sprite is one without being named */
        const uint16_t a0 = rd16(oam + 8 * i);
        if ((a0 & 0x300) != 0x200 && (a0 & 0x400) && (rd32(io) & 0x1000))
            return 0;
    }
    for (b = 0; b < 4; b++)
        if ((bldcnt >> b & 1) && ((kinds >> (4 * b)) & 15) != K_NONE)
            box_add(changed[b], layer_cache[engine][b].known ? layer_cache[engine][b].shown : whole_box);
    return 1;
}

static int frame_gl(const KhrGpuInput *in, KhrGpu2dState *st, int engine, unsigned int tex3d, int w3d, int h3d,
                    int scale, int cols)
{
    int edges;     /* the HUD at the edges */
    int plain = 0; /* the plain composition will do (compose_tail_plain) */
    int fast = 0;  /* fast_fs will */
    int flat = 0;  /* flat_fs will */
    float fast_keys[4], fast_backs[4];
    int hud = 0, order[3] = {1, 2, 3}; /* hud_fs will, with the BGs in this order */
    int apart, back = 0; /* the 2D apart from the 3D (split); with a picture of what is behind it */
    const uint8_t *io = in->io + (engine ? 0x1000 : 0);
    const uint32_t dispcnt = rd32(io);
    unsigned display = (dispcnt >> 16) & 3, kinds = 0;
    uint8_t flags[H][2];
    int b, n, nwin, y, redrawn, only = 0;
    Box changed[6]; /* where each layer's picture did (4: OBJ, 5: the 3D) */
    Box changed_all; /* and the screen's */
    Parts how;
    unsigned grounded = 0; /* BGs that show only as a part by themselves, untouched by windows and effects */
    if (engine == 0)
        split.on = 0;
    if (engine == 1)
        display &= 1;
    if (display >= 2)
        return 0; /* the VRAM and main-memory display modes: the software engine */
    if (state == 0 && !setup())
        return 0;
    if (state != 1)
        return 0;
    if (scale < 1)
        scale = 1;
    /* (the 3D is sampled by normalised coordinates: any size works) */
    for (b = 0; b < 4; b++)
        kinds |= bg_kind(io, engine, b, tex3d != 0) << (4 * b);
    apart = want_split && engine == 0 && (kinds & 15) == K_3D && display == 1 && !(dispcnt & 0x80);
    apart = apart && split_state == 1;
    if (apart) {
        const int hofs = rd16(io + 0x10) & 0x1ff;
        scale = view_scale = 1;
        back = ((rd32(io + 0x350) >> 16) & 31) != 31 || !(rd16(io + 0x60) & 8);
        split.on = 1;
        split.back = back;
        split.tex3d = tex3d;
        split.w3d = w3d;
        split.h3d = h3d;
        split.shift = (float)(hofs > 255 ? hofs - 512 : hofs) / (float)(W + 2 * (cols < 0 ? 0 : cols));
    }
    if (cols < 0)
        cols = 0;
    if (!screen_target(engine, scale, cols))
        return 0;

    /* memory: synced for the frame by khr_gl2d_sync */
    plain_state();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);

    memset(changed, 0, sizeof changed);
    busy[engine] = 0;
    if (caching < 0)
        caching = !getenv("KHR_2D_CACHE") || atoi(getenv("KHR_2D_CACHE")) != 0;
    khr_gpu2d_window_lines(in, st, engine, flags);
    if (display == 0 || (dispcnt & 0x80)) { /* display off, or forced blank: white */
        if (caching && compose_cache[engine].valid && compose_cache[engine].blank && !showing_soft[engine] &&
            compose_cache[engine].scale == scale && compose_cache[engine].cols == cols && compose_cache[engine].alone <= alone(engine) &&
            (parts[engine].there || !parts[engine].n || part_state < 0)) {
            drew[engine] = 0;
            return 1;
        }
        showing_soft[engine] = 0;
        compose_cache[engine].valid = 1;
        compose_cache[engine].blank = 1;
        compose_cache[engine].alone = 0;
        compose_cache[engine].scale = scale;
        compose_cache[engine].cols = cols;
        glBindFramebuffer(GL_FRAMEBUFFER, scr_fbo[engine]);
        glViewport(0, 0, (W + 2 * cols) * scale, H * scale);
        view_scissor(1);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        busy[engine] = 1;
        memcpy(pending[engine][0], whole_box, sizeof(Box));
        memset(parts[engine].ground, 0, sizeof parts[engine].ground);
        {
            Parts how;
            memset(&how, 0, sizeof how);
            draw_parts(engine, &how, 0);
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 1;
    }
    redrawn = 0;

    /* the sprites (again only when OAM, the OBJ bits of DISPCNT or the OBJ memory changed) */
    {
        const uint32_t obj_pal = PAL_OFFSET + (engine ? 0x600u : 0x200u);
        const uint32_t obj_ext = area_offset[engine ? KHR_AREA_BOBJEXT : KHR_AREA_AOBJEXT];
        const int area = engine ? KHR_AREA_BOBJ : KHR_AREA_AOBJ;
        const uint8_t *oam = in->oam + (engine ? 0x400 : 0);
        const uint32_t bits = (dispcnt & 0x80f01070u) | ((dispcnt & 0x1000) ? 1u : 0u);
        LayerCache *lc = &layer_cache[engine][4];
        khr_prof_begin(KHR_PROF_SPRITES);
        if (!caching || !lc->valid || lc->obj_bits != bits ||
            region_changed(area_offset[area], khr_vram_area_size[area], 0, khr_vram_area_size[area], lc->drawn) ||
            region_changed(obj_pal, 0x200, 0, 0x200, lc->drawn) || region_changed(obj_ext, 0x2000, 0, 0x2000, lc->drawn))
            memcpy(changed[4], whole_box, sizeof(Box));
        else if (memcmp(lc->oam, oam, 0x400) != 0) {
            if (dispcnt & 0x1000)
                sprites_box(lc->oam, oam, changed[4]);
            memcpy(lc->oam, oam, 0x400);
        }
        if (!box_empty(changed[4])) {
            n = build_sprites(oam, dispcnt, engine, &nwin);
            draw_sprites(engine, n, nwin, area_offset[area], khr_vram_area_size[area], obj_pal, obj_ext, (dispcnt & 0x1000) != 0, changed[4]);
            khr_prof_count(KHR_COUNT_LAYER_KPX, (dispcnt & 0x1000) ? box_dots(changed[4]) : 0);
            lc->valid = 1;
            lc->obj_bits = bits;
            memcpy(lc->oam, oam, 0x400);
            lc->drawn = sync_count;
            redrawn = 1;
            khr_prof_count(KHR_COUNT_PASSES, 1);
        }
        khr_prof_end(KHR_PROF_SPRITES);
    }

    /* the BG layers, each by its kind's program into a target of its own */
    khr_prof_begin(KHR_PROF_2D_LAYERS);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
    if (keep_grounds < 0)
        keep_grounds = !getenv("KHR_LAYOUT_GROUNDS") || atoi(getenv("KHR_LAYOUT_GROUNDS")) != 0;
    if (keep_grounds && boxed && alone(engine) && !(dispcnt >> 13 & 7) && (unfaded || !coefficient(rd16(io + 0x6c)))) {
        const uint16_t bldcnt = rd16(io + 0x50);
        for (b = 0; b < 4; b++) {
            int by = 0, i;
            for (i = 0; i < parts[engine].n; i++)
                by += (parts[engine].mask[i] >> b & 1) * (parts[engine].mask[i] == 1u << b ? 1 : 2);
            if (by == 1 && !((bldcnt & 0x80) && (bldcnt >> b & 1)))
                grounded |= 1u << b;
        }
    }
    {
        const uint16_t mosaic = rd16(io + 0x4c);
        for (b = 0; b < 4; b++) {
            const unsigned k = (kinds >> (4 * b)) & 15;
            const int l = k == K_TEXT4 || k == K_TEXT8 ? L_TEXT
                          : k == K_AFFINE              ? L_AFFINE
                          : k == K_AFFEXT              ? L_AFFEXT
                          : k == K_BMP256 || k == K_LARGE ? L_BMP256
                          : k == K_DIRECT              ? L_DIRECT
                                                       : -1;
            LayerCache *lc = &layer_cache[engine][b];
            if (l < 0)
                continue;
            rec.n = 0;
            bg_uniforms(lu[l], io, engine, b, k);
            put4(lu[l][4], (float)((mosaic & 15) + 1), (float)(((mosaic >> 4) & 15) + 1),
                 (rd16(io + 0x08 + 2 * b) & 0x40) ? 1.0f : 0.0f, 0);
            put4(lu[l][5], 0, (float)W, 0, 0);
            if (lc->valid && !lc->tex_there && !(lc->ground && (grounded >> b & 1)))
                lc->valid = 0; /* it was only a ground kept, and is wanted as a layer now */
            if (caching && lc->valid && lc->prog == l && rec_same(&lc->rec) && !layer_memory_changed(&rec, l, lc->drawn))
                continue; /* its picture is the one drawn before */
            {
                static Cells cells;
                const int in_cells = l == L_TEXT && k == K_TEXT4;
                uint32_t content[2] = {0, 0};
                Box shown;
                const int known = bg_content(&rec, l, content, cells, shown);
                const int before = caching && lc->valid && lc->prog == l && rec_same(&lc->rec);
                const int same = before && known && lc->known && content[0] == lc->content[0] && content[1] == lc->content[1];
                int x, there;
                if (same) { /* the memory changed, not what it shows */
                    lc->drawn = sync_count;
                    continue;
                }
                memcpy(changed[b], whole_box, sizeof(Box));
                if (before && known && lc->known && in_cells && !(rd16(io + 0x08 + 2 * b) & 0x40)) {
                    int x0 = CELLS_X, y0 = CELLS_Y, x1 = 0, y1 = 0;
                    for (y = 0; y < CELLS_Y; y++)
                        for (x = 0; x < CELLS_X; x++)
                            if (cells[y][x][0] != layer_cells[engine][b][y][x][0] || cells[y][x][1] != layer_cells[engine][b][y][x][1]) {
                                x0 = x < x0 ? x : x0;
                                y0 = y < y0 ? y : y0;
                                x1 = x + 1 > x1 ? x + 1 : x1;
                                y1 = y + 1;
                            }
                    x = rd16(io + 0x10 + 4 * b) & 7;
                    y = rd16(io + 0x12 + 4 * b) & 7;
                    box_set(changed[b], x0 * 8 - x, y0 * 8 - y, x1 * 8 - x, y1 * 8 - y);
                }
                if (in_cells)
                    memcpy(layer_cells[engine][b], cells, sizeof cells);
                lc->known = known;
                memcpy(lc->shown, (rd16(io + 0x08 + 2 * b) & 0x40) ? whole_box : shown, sizeof(Box));
                lc->content[0] = content[0];
                lc->content[1] = content[1];
                redrawn = busy[engine] = 1;
                there = lc->ground;
                lc->ground = 0;
                if ((grounded >> b & 1) && known && in_cells) {
                    const uint32_t key[3] = {content[0], content[1], (rd16(io + 0x10 + 4 * b) & 7u) | (rd16(io + 0x12 + 4 * b) & 7u) << 3 |
                                                                         ((rd16(io + 0x08 + 2 * b) & 0x40) ? 0x100u + ((uint32_t)(mosaic & 0xff) << 16) : 0)};
                    lc->ground = ground_place(key, there);
                    glBindTexture(GL_TEXTURE_2D, mem_tex); /* (making a place binds its own) */
                    if (lc->ground && grounds[lc->ground - 1].ready) {
                        lc->valid = 1;
                        lc->tex_there = 0;
                        lc->prog = l;
                        lc->rec = rec;
                        lc->drawn = sync_count;
                        khr_prof_count(KHR_COUNT_GROUNDS, 1);
                        continue;
                    }
                }
            }
            glBindFramebuffer(GL_FRAMEBUFFER, layer_fbo[engine][b]);
            glViewport(0, 0, W, H);
            box_scissor(lc->tex_there ? changed[b] : whole_box, 0);
            khr_prof_count(KHR_COUNT_LAYER_KPX, lc->tex_there ? box_dots(changed[b]) : W * H);
            lc->tex_there = 1;
            glUseProgram(layer_prog[l]);
            rec_apply();
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
            lc->valid = 1;
            lc->prog = l;
            lc->rec = rec;
            lc->drawn = sync_count;
            redrawn = 1;
            khr_prof_count(KHR_COUNT_PASSES, 1);
        }
    }
    for (b = 0; b < parts[engine].n; b++) { /* which parts are grounds kept */
        int i, was = parts[engine].ground[b];
        parts[engine].ground[b] = 0;
        for (i = 0; i < 4; i++)
            if (parts[engine].mask[b] == 1u << i && (grounded >> i & 1) && layer_cache[engine][i].valid && ((kinds >> (4 * i)) & 15) != K_NONE)
                parts[engine].ground[b] = layer_cache[engine][i].ground;
        if (!was != !parts[engine].ground[b])
            parts[engine].there = 0; /* from its own texture to one of them, or back: drawn anew */
    }

    part_done();
    edges = engine == 0 && cols > 0 && khr_hud_now->on; /* (khr_gl2d_plan_hud, before the 3D was drawn) */
    khr_prof_end(KHR_PROF_2D_LAYERS);

    /* the composition: its uniforms first (recorded), then drawn unless nothing it uses changed */
    rec.n = 0;
    {
        const uint16_t winin = rd16(io + 0x48), winout = rd16(io + 0x4a);
        const int windows = (dispcnt >> 13) & 7;
        const uint16_t bldcnt = rd16(io + 0x50), bldalpha = rd16(io + 0x52);
        const uint16_t master = unfaded ? 0 : rd16(io + 0x6c);
        const GLint *cu;
        if (full_compose < 0)
            full_compose = getenv("KHR_2D_PLAIN") && atoi(getenv("KHR_2D_PLAIN")) == 0;
        plain = (bldcnt & 0x3fc0) == 0 && ((master >> 14) == 0 || (master >> 14) == 3 || coefficient(master) == 0) &&
                !full_compose;
        cu = apart ? scus[0] : cus[plain];
        const uint16_t backdrop = rd16(in->palette + (engine ? 0x400 : 0)) & 0x7fff;
        float t[2][6], on[4];
        int i;
        fast = plain && !windows && scale == 1 && (kinds & 15) == K_3D && (rd16(io + 0x10) & 0x1ff) == 0;
        /* no 3D, and no first target but what a sprite brings */
        flat = !windows && scale == 1 && cols == 0 && (kinds & 15) != K_3D && (bldcnt & 0x3f) == 0 &&
               ((master >> 14) == 0 || (master >> 14) == 3 || coefficient(master) == 0) && !full_compose;
        for (i = 0; i < 4; i++)
            fast_keys[i] = ((kinds >> (4 * i)) & 15) != K_NONE ? (float)((rd16(io + 0x08 + 2 * i) & 3) * 8 + 1 + i) : 99.0f;
        fast_backs[0] = (float)(backdrop & 31);
        fast_backs[1] = (float)((backdrop >> 5) & 31);
        fast_backs[2] = (float)((backdrop >> 10) & 31);
        fast_backs[3] = (dispcnt & 0x1000) ? 1.0f : 0.0f;
        window_uniform(cu[U_WIN0], rd16(io + 0x40), windows & 1);
        window_uniform(cu[U_WIN1], rd16(io + 0x42), windows & 2);
        if (windows)
            put4(cu[U_WINM], (float)(winout & 0x3f), (float)((winout >> 8) & 0x3f),
                        (float)((winin >> 8) & 0x3f), (float)(winin & 0x3f));
        else
            put4(cu[U_WINM], 63, 63, 63, 63);
        put4(cu[U_WINF], (windows & 4) ? 1.0f : 0.0f, engine ? 0.75f : 0.25f, (float)(engine * H), 0);
        put4(cu[U_PRIO], (float)(rd16(io + 0x08) & 3), (float)(rd16(io + 0x0a) & 3),
                    (float)(rd16(io + 0x0c) & 3), (float)(rd16(io + 0x0e) & 3));
        for (i = 0; i < 6; i++) {
            t[0][i] = (float)((bldcnt >> i) & 1);
            t[1][i] = (float)((bldcnt >> (8 + i)) & 1);
        }
        put4(cu[U_T1A], t[0][0], t[0][1], t[0][2], t[0][3]);
        put4(cu[U_T1B], t[0][4], t[0][5], 0, 0);
        put4(cu[U_T2A], t[1][0], t[1][1], t[1][2], t[1][3]);
        put4(cu[U_T2B], t[1][4], t[1][5], 0, 0);
        put4(cu[U_EFF], (float)coefficient(bldalpha), (float)coefficient(bldalpha >> 8),
                    (float)coefficient(rd16(io + 0x54)), (float)((bldcnt >> 6) & 3));
        put4(cu[U_MISC], (engine == 0 && (dispcnt & 8)) ? 1.0f : 0.0f, (float)(bldcnt & 1),
                    (float)coefficient(master), (float)(master >> 14));
        put4(cu[U_BACK], (float)(backdrop & 31), (float)((backdrop >> 5) & 31),
                    (float)((backdrop >> 10) & 31), 0);
        put4(cu[U_3DP], (float)(rd16(io + 0x10) & 0x1ff), (float)cols, (float)(W + 2 * cols), 0);
        put4(cu[U_SPAN], (float)-cols, (float)(W + 2 * cols), 0, 0);
        for (b = 0; b < 4; b++) {
            const unsigned k = (kinds >> (4 * b)) & 15;
            on[b] = k != K_NONE && k != K_3D ? 1.0f : 0.0f;
        }
        put4(cu[U_ON], on[0], on[1], on[2], on[3]);
        put4(cu[U_3D0], (kinds & 15) == K_3D ? 1.0f : 0.0f, 0, 0, 0);
    }
    for (y = 0; y < H; y++) {
        lines[engine][y][0] = flags[y][0] ? 255 : 0;
        lines[engine][y][1] = flags[y][1] ? 255 : 0;
    }
    {
        const int was = caching && compose_cache[engine].valid && !compose_cache[engine].blank;
        int same = was &&
                   !showing_soft[engine] && compose_cache[engine].scale == scale && compose_cache[engine].cols == cols &&
                   compose_cache[engine].alone <= alone(engine) && compose_cache[engine].split == apart && compose_cache[engine].back == back &&
                   compose_cache[engine].plan == (edges ? khr_hud_now : NULL) &&
                   (rec_same(&compose_cache[engine].rec) || (boxed && effect_box(engine, &compose_cache[engine].rec, io, kinds, in->oam + (engine ? 0x400 : 0), changed))) &&
                   (parts[engine].there || !parts[engine].n || part_state < 0);
        for (y = 0; y < H && same; y++)
            same = compose_cache[engine].lines[y][0] == lines[engine][y][0] &&
                   compose_cache[engine].lines[y][1] == lines[engine][y][1];
        busy[engine] |= !same;
        if (!apart && engine == 0 && (dispcnt & 8) && tex3d && compose_cache[engine].version3d != version3d)
            memcpy(changed[5], boxed ? box3d : whole_box, sizeof(Box));
        only = same && boxed && !edges && scale == 1 && !cols && !apart; /* the same but for some layers: drawn again only there */
        for (b = 0; b < 4; b++)
            redrawn |= !box_empty(changed[b]); /* (effect_box) */
        if (same && !redrawn && box_empty(changed[5])) {
            glDisableVertexAttribArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            drew[engine] = 0;
            return 1; /* the picture composed before */
        }
        compose_cache[engine].valid = 1;
        compose_cache[engine].blank = 0;
        compose_cache[engine].alone = alone(engine);
        compose_cache[engine].scale = scale;
        compose_cache[engine].cols = cols;
        compose_cache[engine].split = apart;
        compose_cache[engine].back = back;
        compose_cache[engine].plan = edges ? khr_hud_now : NULL;
        compose_cache[engine].rec = rec;
        compose_cache[engine].version3d = version3d;
        for (y = 0; y < H; y++) {
            compose_cache[engine].lines[y][0] = lines[engine][y][0];
            compose_cache[engine].lines[y][1] = lines[engine][y][1];
        }
    }
    showing_soft[engine] = 0;
    khr_prof_begin(engine ? KHR_PROF_2D_B : KHR_PROF_2D_A);
    khr_prof_count(KHR_COUNT_COMPOSED, 1);
    if ((!fast && !flat) || back || parts[engine].n) {
        glActiveTexture(GL_TEXTURE6);
        glBindTexture(GL_TEXTURE_2D, lines_tex);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, 2, GL_RGBA, GL_UNSIGNED_BYTE, lines);
    }
    {
        const uint16_t bldcnt = rd16(io + 0x50);
        const int is3d = (kinds & 15) == K_3D;
        how.r = &rec;
        how.dark = unfaded ? (bldcnt & 0xff) == 0xff && (rd16(io + 0x54) & 31) >= 16 : khr_part_dark(io);
        /* (as `flat`: no windows, no first target but what a sprite brings, and the 3D over no second one) */
        how.plain = !(dispcnt >> 13 & 7) && (!(bldcnt & 0x3f) || !(bldcnt & 0xc0)) && (unfaded || !coefficient(rd16(io + 0x6c)) || !(rd16(io + 0x6c) >> 14) || rd16(io + 0x6c) >> 14 == 3) &&
                    (!is3d || !(bldcnt & 0x3f00)) && !full_compose;
        how.key = fast_keys;
        how.back = fast_backs;
        how.is3d = is3d;
        how.shift = (float)((rd16(io + 0x10) & 0x1ff) > 255 ? (rd16(io + 0x10) & 0x1ff) - 512 : rd16(io + 0x10) & 0x1ff) / (float)W;
        how.sprites = (dispcnt & 0x1000) != 0;
        how.bldcnt = bldcnt;
        how.bldalpha = rd16(io + 0x52);
        how.box = only ? (const Box *)changed : NULL;
    }
    if (compose_cache[engine].alone) {
        draw_parts(engine, &how, tex3d);
        goto drawn;
    }
    if (only) { /* where it changed */
        Box to;
        box_set(to, 0, 0, 0, 0);
        for (b = 0; b < 6; b++)
            box_add(to, changed[b]);
        box_add(pending[engine][0], to);
        khr_prof_count(KHR_COUNT_COMPOSE_KPX, box_dots(to));
        memcpy(changed_all, to, sizeof(Box));
    } else {
        memcpy(changed_all, whole_box, sizeof(Box));
        memcpy(pending[engine][0], whole_box, sizeof(Box));
        khr_prof_count(KHR_COUNT_COMPOSE_KPX, (unsigned long)((W + 2 * cols) * scale * H * scale));
    }
    glBindFramebuffer(GL_FRAMEBUFFER, scr_fbo[engine]);
    glViewport(0, 0, (W + 2 * cols) * scale, H * scale);
    box_scissor(changed_all, 1);
    if (fast) {
        /* the BGs from the back: their place after the 3D's, if it is behind them all */
        const uint32_t clear = rd32(io + 0x350);
        int behind = 1, m = 0, k;
        for (b = 1; b < 4; b++) {
            behind &= fast_keys[b] < fast_keys[0] || fast_keys[b] > 98.0f;
            for (k = m++; k > 0 && fast_keys[order[k - 1]] < fast_keys[b]; k--)
                order[k] = order[k - 1];
            order[k] = b;
        }
        hud = behind && fast_keys[0] < 98.0f && !(dispcnt & 0x1000) &&
              (apart || (((clear >> 16) & 31) == 31 && (rd16(io + 0x60) & 8)));
    }
    if (apart) {
        if (hud) {
            glUseProgram(split_hud);
            glUniform4f(split_hud_span, (float)-cols, (float)(W + 2 * cols), 0, 0);
        } else if (fast) {
            glUseProgram(split_fast);
            glUniform4f(split_fast_span, (float)-cols, (float)(W + 2 * cols), 0, 0);
            glUniform4f(split_fast_key, fast_keys[0], fast_keys[1], fast_keys[2], fast_keys[3]);
            glUniform4f(split_fast_back, 0, 0, 0, fast_backs[3]);
        } else {
            glUseProgram(split_progs[0]);
            rec_apply();
        }
    } else if (hud) {
        glUseProgram(hud_prog);
        glUniform4f(hud_span, (float)-cols, (float)(W + 2 * cols), 0, 0);
    } else if (flat) {
        glUseProgram(flat_prog);
        glUniform4f(flat_span, 0, (float)W, 0, 0);
        glUniform4f(flat_key, fast_keys[0], fast_keys[1], fast_keys[2], fast_keys[3]);
        glUniform4f(flat_back, fast_backs[0], fast_backs[1], fast_backs[2], fast_backs[3]);
        {
            const uint16_t bldcnt = rd16(io + 0x50), bldalpha = rd16(io + 0x52);
            glUniform4f(flat_t2, (float)(bldcnt >> 8 & 1), (float)(bldcnt >> 9 & 1), (float)(bldcnt >> 10 & 1),
                        (float)(bldcnt >> 11 & 1));
            glUniform4f(flat_eva, (float)coefficient(bldalpha), (float)coefficient(bldalpha >> 8), (float)(bldcnt >> 13 & 1), 0);
        }
    } else if (fast) {
        glUseProgram(fast_prog);
        glUniform4f(fast_span, (float)-cols, (float)(W + 2 * cols), 0, 0);
        glUniform4f(fast_key, fast_keys[0], fast_keys[1], fast_keys[2], fast_keys[3]);
        glUniform4f(fast_back, fast_backs[0], fast_backs[1], fast_backs[2], fast_backs[3]);
    } else {
        glUseProgram(compose_progs[plain]);
        rec_apply();
    }
    for (b = 0; b < 5; b++) {
        glActiveTexture(GL_TEXTURE1 + (GLenum)b);
        if (!hud)
            glBindTexture(GL_TEXTURE_2D, layer_tex[engine][b]);
        else if (b >= 1 && b <= 3) /* a BG not shown: nothing in the way */
            glBindTexture(GL_TEXTURE_2D, fast_keys[order[b - 1]] > 98.0f ? clear_tex : layer_tex[engine][order[b - 1]]);
    }
    glActiveTexture(GL_TEXTURE7);
    glBindTexture(GL_TEXTURE_2D, apart ? clear_tex : tex3d);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
    if (edges) {
        const int general = !hud && !fast;
        const GLint *cu = apart ? scus[0] : cus[plain];
        int layer[4];
        for (b = 0; b < 4; b++)
            layer[b] = !hud ? b : b >= 1 && fast_keys[order[b - 1]] < 98.0f ? order[b - 1] : -1;
        draw_pieces(khr_hud_now, layer, cols, general ? cu[U_SPAN] : apart ? (hud ? split_hud_span : split_fast_span) : hud ? hud_span : fast_span,
                    general ? cu[U_3DP] : -1, (float)(rd16(io + 0x10) & 0x1ff));
    } else {
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    if (back && !behind_3d(io, cols, fast && !hud ? fast_keys : NULL, fast_backs, engine))
        split.back = 0;
    if (parts[engine].n)
        draw_parts(engine, &how, tex3d);
drawn:
    part_done();
    khr_prof_end(engine ? KHR_PROF_2D_B : KHR_PROF_2D_A);
    glDisableVertexAttribArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return 1;
}

void khr_gl2d_set_pixels(int engine, const uint32_t *pixels)
{
    static uint8_t rgba[W * H * 4];
    int i;
    memcpy(pending[engine & 1][0], whole_box, sizeof(Box));
    if (state == 0 && !setup())
        return;
    if (state != 1)
        return;
    for (i = 0; i < W * H; i++) {
        rgba[4 * i + 0] = (uint8_t)(pixels[i] >> 16);
        rgba[4 * i + 1] = (uint8_t)(pixels[i] >> 8);
        rgba[4 * i + 2] = (uint8_t)pixels[i];
        rgba[4 * i + 3] = 255;
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, soft_tex[engine]);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    showing_soft[engine] = 1;
}

int khr_gl2d_columns(int engine)
{
    return showing_soft[engine] ? 0 : scr_cols[engine];
}

unsigned int khr_gl2d_screen(int engine, int *w, int *h)
{
    if (state != 1)
        return 0;
    if (showing_soft[engine] || !scr_fbo[engine]) {
        if (w)
            *w = W;
        if (h)
            *h = H;
        return soft_tex[engine];
    }
    if (w)
        *w = (W + 2 * scr_cols[engine]) * scr_scale[engine];
    if (h)
        *h = H * scr_scale[engine];
    return scr_tex[engine];
}

void khr_gl2d_read(int engine, uint32_t *out)
{
    static uint8_t *buf;
    static size_t buf_size;
    GLuint fbo = scr_fbo[engine];
    const int s = showing_soft[engine] ? 1 : scr_scale[engine];
    const int c = showing_soft[engine] ? 0 : scr_cols[engine];
    const int rw = (W + 2 * c) * s, rh = H * s;
    int x, y;
    if (showing_soft[engine] || !fbo) {
        memset(out, 0, W * H * 4);
        return; /* the caller has the software picture */
    }
    if (khr_gl2d_split(engine)) { /* put together at the DS's dots */
        static GLuint whole_fbo, whole_tex;
        static int whole_cols;
        static const float v[16] = {-1, -1, 0, 0, 1, -1, 1, 0, -1, 1, 0, 1, 1, 1, 1, 1}; /* rows top down, as scr_fbo's */
        glActiveTexture(GL_TEXTURE0);
        if (whole_fbo && whole_cols != c) {
            glDeleteFramebuffers(1, &whole_fbo);
            glDeleteTextures(1, &whole_tex);
            whole_fbo = 0;
        }
        if (!whole_fbo && !(whole_fbo = target(&whole_tex, rw, rh)))
            return;
        whole_cols = c;
        plain_state();
        glBindFramebuffer(GL_FRAMEBUFFER, whole_fbo);
        glViewport(0, 0, rw, rh);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glEnableVertexAttribArray(0);
        reading = 1;
        khr_gl2d_lay(v, 0, split.w3d, split.h3d);
        reading = 0;
        glDisableVertexAttribArray(0);
        fbo = whole_fbo;
    }
    if (buf_size < (size_t)rw * rh * 4) {
        free(buf);
        buf = malloc((size_t)rw * rh * 4);
        buf_size = buf ? (size_t)rw * rh * 4 : 0;
        if (!buf)
            return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (y = 0; y < H; y++)
        for (x = 0; x < W; x++) {
            const uint8_t *px = buf + ((size_t)(y * s) * rw + (size_t)((x + c) * s)) * 4;
            out[y * W + x] = (uint32_t)px[0] << 16 | (uint32_t)px[1] << 8 | px[2];
        }
}
