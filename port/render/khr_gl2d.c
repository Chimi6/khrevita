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
#include "khr_glcache.h"
#include "../runtime/khr_prof.h"

#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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
static uint8_t row_dirty[MEM_ROWS];

static int state; /* 0 not set up, 1 ready, -1 failed */
static GLuint mem_tex, lines_tex, quad_vbo;
static GLuint obj_prog;
/* one target for the OBJ and BG layers of both engines (fewer target switches: each costs the Vita's
 * GPU a scene): engine e's layer b at (b * 256, e * 192), its OBJ at (4 * 256, e * 192) */
#define ATLAS_W (5 * W)
#define ATLAS_H (2 * H)
static GLuint atlas_fbo, atlas_tex;
static GLuint scr_fbo[2], scr_tex[2], soft_tex[2];
static int scr_scale[2], scr_cols[2];
static int showing_soft[2];
static uint8_t lines[2][W][4];

static void mark(uint32_t offset, uint32_t length)
{
    uint32_t r;
    for (r = offset / ROW_BYTES; r < (offset + length + ROW_BYTES - 1) / ROW_BYTES && r < MEM_ROWS; r++)
        row_dirty[r] = 1;
}

/* Whether n bytes (a multiple of 32, both 4-aligned) differ: words, eight at a time (newlib's memcmp on the
 * Vita goes byte by byte; this runs over ~1 MiB a frame). */
static int differs(const uint8_t *a, const uint8_t *b, uint32_t n)
{
    const uint32_t *x = (const uint32_t *)(const void *)a, *y = (const uint32_t *)(const void *)b;
    uint32_t i;
    for (i = 0; i < n / 4; i += 8)
        if ((x[i] ^ y[i]) | (x[i + 1] ^ y[i + 1]) | (x[i + 2] ^ y[i + 2]) | (x[i + 3] ^ y[i + 3]) |
            (x[i + 4] ^ y[i + 4]) | (x[i + 5] ^ y[i + 5]) | (x[i + 6] ^ y[i + 6]) | (x[i + 7] ^ y[i + 7]))
            return 1;
    return 0;
}

static void sync_area(const KhrVramPages *vram, int area)
{
    const uint32_t size = khr_vram_area_size[area];
    uint32_t off;
    for (off = 0; off < size; off += KHR_VRAM_PAGE) {
        const uint32_t n = size - off < KHR_VRAM_PAGE ? size - off : KHR_VRAM_PAGE;
        const uint8_t *src = vram->page[area][off / KHR_VRAM_PAGE];
        uint8_t *dst = mem + area_offset[area] + off;
        if (!src)
            src = zero_page;
        if (differs(dst, src, n)) {
            memcpy(dst, src, n);
            mark(area_offset[area] + off, n);
        }
    }
}

static void upload_rows(void)
{
    int r = 0;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    while (r < (int)MEM_ROWS) {
        int end;
        if (!row_dirty[r]) {
            r++;
            continue;
        }
        for (end = r; end < (int)MEM_ROWS && row_dirty[end]; end++)
            row_dirty[end] = 0;
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, r, MEM_W, end - r, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
                        mem + (size_t)r * ROW_BYTES);
        r = end;
    }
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
    "attribute vec4 a_mem;\n"   /* base, stride, kind (0 16 colours, 1 256, 2 bitmap), palette address */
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

static const char *obj_fs =
    "uniform vec4 u_area;\n" /* the OBJ area's start and size in the memory texture */
    "varying vec2 v_loc;\n"
    "varying vec4 v_shape;\n"
    "varying vec4 v_aff;\n"
    "varying vec4 v_mem;\n"
    "varying vec4 v_fl;\n"
    "void main() {\n"
    "    vec2 l = floor(v_loc);\n"
    "    vec4 sh = floor(v_shape + 0.5);\n"
    "    vec4 af = floor(v_aff + 0.5);\n"
    "    vec4 mm = floor(v_mem + 0.5);\n"
    "    vec4 fl = floor(v_fl + 0.5);\n"
    "    vec2 r = l - sh.zw * 0.5;\n"
    "    float atx = floor((af.x * r.x + af.y * r.y) / 256.0) + sh.x * 0.5;\n"
    "    float aty = floor((af.z * r.x + af.w * r.y) / 256.0) + sh.y * 0.5;\n"
    "    float tx = mix(mix(l.x, sh.x - 1.0 - l.x, fl.x), atx, fl.z);\n"
    "    float ty = mix(mix(l.y, sh.y - 1.0 - l.y, fl.y), aty, fl.z);\n"
    "    float inside = step(0.0, tx) * step(tx, sh.x - 1.0) * step(0.0, ty) * step(ty, sh.y - 1.0);\n"
    "    float k8 = 1.0 - step(0.5, abs(mm.z - 1.0));\n"
    "    float kb = step(1.5, mm.z);\n"
    "    float tb = 32.0 + 32.0 * k8;\n"
    "    float ta = mm.x + floor(ty / 8.0) * mm.y + floor(tx / 8.0) * tb + mod(ty, 8.0) * tb / 8.0\n"
    "             + mix(floor(mod(tx, 8.0) / 2.0), mod(tx, 8.0), k8);\n"
    "    float ba = mm.x + ty * mm.y + tx * 2.0;\n"
    "    float addr = u_area.x + mod(mix(ta, ba, kb), u_area.y);\n"
    "    vec4 v = mem(addr);\n"
    "    float byte = mix(v.r, v.a, addr - 2.0 * floor(addr * 0.5));\n"
    "    float word = v.r + v.a * 256.0;\n"
    "    float idx = mix(mix(mod(byte, 16.0), floor(byte / 16.0), mod(tx, 2.0)), byte, k8);\n"
    "    float col = mix(rd16(mm.w + idx * 2.0), word, kb);\n"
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
    "uniform sampler2D u_atlas;\n" /* the OBJ and BG layers (atlas_tex) */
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
    "    float ly = (u_winf.z + lt.y) / 384.0;\n" /* this engine's row of the atlas */
    "    vec4 o = floor(texture2D(u_atlas, vec2((1024.0 + lt.x) / 1280.0, ly)) * 255.0 + 0.5);\n"
    "    float oop = step(4.0, mod(o.b, 8.0)) * in2d;\n"
    "    float m = u_winm.x;\n"
    "    m = mix(m, u_winm.y, u_winf.x * step(128.0, o.a) * in2d);\n"
    "    m = mix(m, u_winm.z, in1);\n"
    "    m = mix(m, u_winm.w, in0);\n"
    "    vec4 c0 = layer(texture2D(u_atlas, vec2(lt.x / 1280.0, ly)), u_on.x);\n"
    "    vec4 c1 = layer(texture2D(u_atlas, vec2((256.0 + lt.x) / 1280.0, ly)), u_on.y);\n"
    "    vec4 c2 = layer(texture2D(u_atlas, vec2((512.0 + lt.x) / 1280.0, ly)), u_on.z);\n"
    "    vec4 c3 = layer(texture2D(u_atlas, vec2((768.0 + lt.x) / 1280.0, ly)), u_on.w);\n"
    "    float a3t;\n"
    "    vec4 d3 = bg_3d(f, a3t);\n"
    "    c0 = mix(c0, d3, u_3d0.x);\n"
    "    float a3 = mix(31.0, a3t, u_3d0.x);\n"
    "    float k0 = mix(99.0, u_prio.x * 8.0 + 1.0, c0.a * bit(m, 1.0) * mix(in2d, 1.0, u_3d0.x));\n"
    "    float k1 = mix(99.0, u_prio.y * 8.0 + 2.0, c1.a * bit(m, 2.0) * in2d);\n"
    "    float k2 = mix(99.0, u_prio.z * 8.0 + 3.0, c2.a * bit(m, 4.0) * in2d);\n"
    "    float k3 = mix(99.0, u_prio.w * 8.0 + 4.0, c3.a * bit(m, 8.0) * in2d);\n";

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
static GLuint compose_prog;
static GLint cu[U_COUNT];
static GLuint layer_prog[L_COUNT];
static GLint lu[L_COUNT][6]; /* u_a, u_b, u_c, u_d, u_lmos, u_span */

static const char *const compose_attribs[] = {"a_pos", NULL};

static int make_programs(void)
{
    const char *const vs[] = {compose_vs, NULL};
    const char *const cfs[] = {common_source, compose_head, compose_main, compose_tail, NULL};
    int i, k;
    compose_prog = khr_gl_program("2D composition", vs, cfs, compose_attribs);
    if (!compose_prog)
        return 0;
    for (i = 0; i < U_COUNT; i++)
        cu[i] = glGetUniformLocation(compose_prog, uniform_names[i]);
    glUseProgram(compose_prog);
    glUniform1i(glGetUniformLocation(compose_prog, "u_mem"), 0);
    glUniform1i(glGetUniformLocation(compose_prog, "u_atlas"), 1);
    glUniform1i(glGetUniformLocation(compose_prog, "u_lines"), 2);
    glUniform1i(glGetUniformLocation(compose_prog, "u_3d"), 3);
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
        const char *const fs[] = {common_source, obj_fs, NULL};
        obj_prog = khr_gl_program("2D OBJ", vs, fs, obj_attribs);
    }
    if (!obj_prog || !make_programs())
        return 0;
    glUseProgram(obj_prog);
    glUniform1i(glGetUniformLocation(obj_prog, "u_mem"), 0);
    plain_texture(&mem_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE_ALPHA, MEM_W, MEM_ROWS, 0, GL_LUMINANCE_ALPHA, GL_UNSIGNED_BYTE,
                 mem);
    plain_texture(&lines_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    if (!(atlas_fbo = target(&atlas_tex, ATLAS_W, ATLAS_H)))
        return 0;
    for (e = 0; e < 2; e++) {
        plain_texture(&soft_tex[e]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    }
    glGenBuffers(1, &quad_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof quad, quad, GL_STATIC_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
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
static int build_sprites(const uint8_t *oam, uint32_t dispcnt, int engine, uint32_t obj_pal, uint32_t obj_ext,
                         int *nwin)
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
                attr[11] = (float)obj_pal;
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
                if (c256)
                    attr[11] = (float)((dispcnt & (1u << 31)) ? obj_ext + (a2 >> 12) * 512u : obj_pal);
                else
                    attr[11] = (float)(obj_pal + (a2 >> 12) * 32u);
            }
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

static void draw_sprites(int engine, int n, int nwin, uint32_t area, uint32_t area_size, int on)
{
    int i;
    glBindFramebuffer(GL_FRAMEBUFFER, atlas_fbo);
    glViewport(4 * W, engine * H, W, H);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_SCISSOR_TEST);
    glScissor(4 * W, engine * H, W, H);
    glClearColor(0, 0, 0, 0);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    if (!on || n == 0)
        return;
    glUseProgram(obj_prog);
    glUniform4f(glGetUniformLocation(obj_prog, "u_area"), (float)area, (float)area_size, 0, 0);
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

static void bg_uniforms(const GLint *u, const uint8_t *io, int engine, int bg, unsigned kind)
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
        glUniform4f(u[0], (float)screen, (float)chars, (float)(rd16(io + 0x10 + 4 * bg) & 0x1ff),
                    (float)(rd16(io + 0x12 + 4 * bg) & 0x1ff));
        glUniform4f(u[1], (size & 1) ? 512.0f : 256.0f, (size & 2) ? 512.0f : 256.0f, (size & 1) ? 2.0f : 1.0f,
                    slot >= 0 ? (float)(ext + (uint32_t)slot * 0x2000u) : 0.0f);
        glUniform4f(u[2], (float)abase, (float)asize, (float)pal, slot >= 0 ? 1.0f : 0.0f);
        glUniform4f(u[3], kind == K_TEXT8 ? 1.0f : 0.0f, 0, 0, 0);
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
        glUniform4f(u[0], (float)reference(io + 0x28 + 0x10 * n), (float)reference(io + 0x2c + 0x10 * n),
                    (float)(int16_t)rd16(regs + 0), (float)(int16_t)rd16(regs + 4));
        glUniform4f(u[1], (float)(int16_t)rd16(regs + 2), (float)(int16_t)rd16(regs + 6), w, h);
        glUniform4f(u[2], (float)abase, (float)asize, (float)pal, (cnt & 0x2000) ? 1.0f : 0.0f);
        glUniform4f(u[3], (float)screen, (float)chars,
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
    glUniform4f(loc, (float)x1, (float)x2, x1 > x2 ? 1.0f : 0.0f, on ? 1.0f : 0.0f);
}

int khr_gl2d_frame(const KhrGpuInput *in, KhrGpu2dState *st, int engine, unsigned int tex3d, int w3d, int h3d,
                   int scale, int cols)
{
    const uint8_t *io = in->io + (engine ? 0x1000 : 0);
    const uint32_t dispcnt = rd32(io);
    unsigned display = (dispcnt >> 16) & 3, kinds = 0;
    uint8_t flags[H][2];
    int b, n, nwin, y;
    (void)h3d;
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
    (void)w3d; /* the 3D is sampled by normalised coordinates: any size works */
    for (b = 0; b < 4; b++)
        kinds |= bg_kind(io, engine, b, tex3d != 0) << (4 * b);
    if (cols < 0)
        cols = 0;
    if (!screen_target(engine, scale, cols))
        return 0;

    /* memory: this engine's areas and the palettes */
    khr_prof_begin(KHR_PROF_UPLOAD);
    sync_area(in->vram, engine ? KHR_AREA_BBG : KHR_AREA_ABG);
    sync_area(in->vram, engine ? KHR_AREA_BOBJ : KHR_AREA_AOBJ);
    sync_area(in->vram, engine ? KHR_AREA_BBGEXT : KHR_AREA_ABGEXT);
    sync_area(in->vram, engine ? KHR_AREA_BOBJEXT : KHR_AREA_AOBJEXT);
    if (differs(mem + PAL_OFFSET, in->palette, 0x800)) {
        memcpy(mem + PAL_OFFSET, in->palette, 0x800);
        mark(PAL_OFFSET, 0x800);
    }
    plain_state();
    upload_rows();
    khr_prof_end(KHR_PROF_UPLOAD);

    khr_gpu2d_window_lines(in, st, engine, flags);
    showing_soft[engine] = 0;
    if (display == 0 || (dispcnt & 0x80)) { /* display off, or forced blank: white */
        glBindFramebuffer(GL_FRAMEBUFFER, scr_fbo[engine]);
        glViewport(0, 0, (W + 2 * cols) * scale, H * scale);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(1, 1, 1, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        return 1;
    }
    for (y = 0; y < H; y++) {
        lines[engine][y][0] = flags[y][0] ? 255 : 0;
        lines[engine][y][1] = flags[y][1] ? 255 : 0;
    }
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, lines_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, W, 2, GL_RGBA, GL_UNSIGNED_BYTE, lines);

    /* the sprites */
    {
        const uint32_t obj_pal = PAL_OFFSET + (engine ? 0x600u : 0x200u);
        const uint32_t obj_ext = area_offset[engine ? KHR_AREA_BOBJEXT : KHR_AREA_AOBJEXT];
        const int area = engine ? KHR_AREA_BOBJ : KHR_AREA_AOBJ;
        khr_prof_begin(KHR_PROF_SPRITES);
        n = build_sprites(in->oam + (engine ? 0x400 : 0), dispcnt, engine, obj_pal, obj_ext, &nwin);
        draw_sprites(engine, n, nwin, area_offset[area], khr_vram_area_size[area], (dispcnt & 0x1000) != 0);
        khr_prof_end(KHR_PROF_SPRITES);
    }

    /* the BG layers, each by its kind's program into a target of its own */
    glBindBuffer(GL_ARRAY_BUFFER, quad_vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (void *)0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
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
            if (l < 0)
                continue;
            glBindFramebuffer(GL_FRAMEBUFFER, atlas_fbo); /* (bound already: the sprites' target) */
            glViewport(b * W, engine * H, W, H);
            glUseProgram(layer_prog[l]);
            bg_uniforms(lu[l], io, engine, b, k);
            glUniform4f(lu[l][4], (float)((mosaic & 15) + 1), (float)(((mosaic >> 4) & 15) + 1),
                        (rd16(io + 0x08 + 2 * b) & 0x40) ? 1.0f : 0.0f, 0);
            glUniform4f(lu[l][5], 0, (float)W, 0, 0);
            glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        }
    }

    /* the composition */
    glBindFramebuffer(GL_FRAMEBUFFER, scr_fbo[engine]);
    glViewport(0, 0, (W + 2 * cols) * scale, H * scale);
    glUseProgram(compose_prog);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, atlas_tex);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, tex3d);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, mem_tex);
    {
        const uint16_t winin = rd16(io + 0x48), winout = rd16(io + 0x4a);
        const int windows = (dispcnt >> 13) & 7;
        const uint16_t bldcnt = rd16(io + 0x50), bldalpha = rd16(io + 0x52);
        const uint16_t master = rd16(io + 0x6c);
        const uint16_t backdrop = rd16(in->palette + (engine ? 0x400 : 0)) & 0x7fff;
        float t[2][6], on[4];
        int i;
        window_uniform(cu[U_WIN0], rd16(io + 0x40), windows & 1);
        window_uniform(cu[U_WIN1], rd16(io + 0x42), windows & 2);
        if (windows)
            glUniform4f(cu[U_WINM], (float)(winout & 0x3f), (float)((winout >> 8) & 0x3f),
                        (float)((winin >> 8) & 0x3f), (float)(winin & 0x3f));
        else
            glUniform4f(cu[U_WINM], 63, 63, 63, 63);
        glUniform4f(cu[U_WINF], (windows & 4) ? 1.0f : 0.0f, engine ? 0.75f : 0.25f, (float)(engine * H), 0);
        glUniform4f(cu[U_PRIO], (float)(rd16(io + 0x08) & 3), (float)(rd16(io + 0x0a) & 3),
                    (float)(rd16(io + 0x0c) & 3), (float)(rd16(io + 0x0e) & 3));
        for (i = 0; i < 6; i++) {
            t[0][i] = (float)((bldcnt >> i) & 1);
            t[1][i] = (float)((bldcnt >> (8 + i)) & 1);
        }
        glUniform4f(cu[U_T1A], t[0][0], t[0][1], t[0][2], t[0][3]);
        glUniform4f(cu[U_T1B], t[0][4], t[0][5], 0, 0);
        glUniform4f(cu[U_T2A], t[1][0], t[1][1], t[1][2], t[1][3]);
        glUniform4f(cu[U_T2B], t[1][4], t[1][5], 0, 0);
        glUniform4f(cu[U_EFF], (float)coefficient(bldalpha), (float)coefficient(bldalpha >> 8),
                    (float)coefficient(rd16(io + 0x54)), (float)((bldcnt >> 6) & 3));
        glUniform4f(cu[U_MISC], (engine == 0 && (dispcnt & 8)) ? 1.0f : 0.0f, (float)(bldcnt & 1),
                    (float)coefficient(master), (float)(master >> 14));
        glUniform4f(cu[U_BACK], (float)(backdrop & 31), (float)((backdrop >> 5) & 31),
                    (float)((backdrop >> 10) & 31), 0);
        glUniform4f(cu[U_3DP], (float)(rd16(io + 0x10) & 0x1ff), (float)cols, (float)(W + 2 * cols), 0);
        glUniform4f(cu[U_SPAN], (float)-cols, (float)(W + 2 * cols), 0, 0);
        for (b = 0; b < 4; b++) {
            const unsigned k = (kinds >> (4 * b)) & 15;
            on[b] = k != K_NONE && k != K_3D ? 1.0f : 0.0f;
        }
        glUniform4f(cu[U_ON], on[0], on[1], on[2], on[3]);
        glUniform4f(cu[U_3D0], (kinds & 15) == K_3D ? 1.0f : 0.0f, 0, 0, 0);
    }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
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
