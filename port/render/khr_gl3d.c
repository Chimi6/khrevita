/* The 3D drawn with GL ES 2 (khr_gl3d.h). Our own code; the DS's arithmetic it follows is the
 * reference rasteriser's (gpu/gpu3d.c, from khdays-port) and GBATEK's "DS 3D Video".
 *
 * How the DS's rendering maps onto GL ES 2 (docs/port/render.md has the list of approximations):
 * - Vertices come screen-space from the geometry engine (x, y in pixels, z/w, w); the vertex
 *   shader multiplies them back by w, so GL interpolates colours and texture coordinates
 *   perspective-correct as the DS does. Depth is z/w (the Z-buffer) or w (W-buffer, SwapBuffers
 *   bit 1; interpolated linearly in screen space here, not per pixel as the DS does).
 * - The picture is kept with premultiplied alpha and read back unpremultiplied: so a translucent
 *   polygon over the transparent rear plane keeps its own colour (as the DS's "no blending over
 *   alpha 0" rule gives), and over opaque pixels blends by its alpha as the DS does. The DS keeps
 *   the larger alpha where it blends; here the alphas combine as a + d(1-a).
 * - Texture blending (modulate, decal, toon, highlight, shadow) and the alpha test in the fragment
 *   shader with the DS's integer formulas on 6-bit values; fog per fragment from the DS's density
 *   table by depth (the DS fogs the finished picture by its frontmost depth).
 * - Stencil: bits 0-6 hold the translucent polygon ID + 1 of the last translucent pixel (a
 *   translucent polygon does not blend over its own ID; an opaque one clears it), bit 7 the shadow
 *   volume mask (mask polygons mark it where their depth test fails, shadow polygons draw there).
 * - Textures are decoded on the CPU (gpu/texdecode.h, all seven formats) into RGBA8 and cached by
 *   their parameters and a hash of the VRAM bytes they read, so a texture is uploaded again only
 *   when its texels or palette change. */
#include "khr_gl3d.h"
#include "khr_glcache.h"

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(__ARM_NEON)
#include <arm_neon.h>
#define HAVE_NEON 1
#else
#define HAVE_NEON 0
#endif

#include "../gpu/texdecode.h"
#include "../mods/khr_mods.h"
#include "../runtime/khr_prof.h"
#include "../runtime/khr_runtime.h"
#include "khr_hud.h"
#include "khr_hudsize.h"
#include "khr_hw.h"

#define W 256
#define H 192

/* --- Set-up ------------------------------------------------------------------------ */

static const char *vertex_source =
    "attribute vec4 a_pos;\n" /* x, y (pixels, y down), z/w, w (12 fractional bits) */
    "attribute vec4 a_col;\n" /* r, g, b (0-63), polygon alpha (0-31) */
    "attribute vec2 a_st;\n"  /* texels, 4 fractional bits */
    "uniform vec2 u_st_scale;\n"
    "uniform float u_wbuffer;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_st;\n"
    "varying float v_depth;\n"
    "void main() {\n"
    "    float w = max(a_pos.w, 1.0) / 4096.0;\n"
    "    float x = a_pos.x / 128.0 - 1.0;\n"
    "    float y = 1.0 - a_pos.y / 96.0;\n"
    "    float z = a_pos.z;\n"
    "    if (u_wbuffer > 0.5) {\n"
    "        z = clamp(a_pos.w / 16777215.0, 0.0, 1.0) * 2.0 - 1.0;\n"
    "        v_depth = a_pos.w;\n"
    "    } else {\n"
    "        v_depth = a_pos.z * 16384.0 + 16383.0;\n" /* the 15-bit depth the fog compares */
    "    }\n"
    "    v_col = a_col;\n"
    "    v_st = a_st * u_st_scale;\n"
    "    gl_Position = vec4(x * w, y * w, clamp(z, -1.0, 1.0) * w, w);\n"
    "}\n";

/* Without branches on the uniforms: every case is computed and the one wanted picked by sel1/sel3
 * (exact for 0/1 weights). SceShaccCg, the Vita's compiler behind vitaGL, stops with a "fatal
 * internal error" on this shader written with if/else on the texture's values (docs/port/vita.md). */
static const char *fragment_head =
#if defined(__vita__)
    "#ifdef GL_FRAGMENT_PRECISION_HIGH\n"
    "precision highp float;\n"
    "#else\n"
    "precision mediump float;\n"
    "#endif\n"
#else /* NVIDIA's GL ES has highp but not the macro: at 16 bits the quad program lost the system sectors' walls */
    "precision highp float;\n"
#endif
    "uniform sampler2D u_tex;\n"
    "uniform sampler2D u_toon;\n"
    "uniform sampler2D u_fogtab;\n"
    "uniform float u_textured;\n"
    "uniform float u_mode;\n" /* 0 modulate, 1 decal, 2 toon/highlight, 3 shadow */
    "uniform float u_highlight;\n"
    "uniform float u_alpharef;\n" /* a pixel of alpha <= this is not drawn */
    "uniform vec4 u_fog;\n" /* offset, step, on, alpha only */
    "uniform vec4 u_fogcolor;\n" /* 0-63 RGB, 0-31 alpha */
;
static const char *fragment_helpers =
    "float sel1(float a, float b, float k) { return a * (1.0 - k) + b * k; }\n"
    "vec3 sel3(vec3 a, vec3 b, float k) { return a * (1.0 - k) + b * k; }\n"
    "float six(float a5) { return (a5 * 2.0 + 1.0) * step(0.5, a5); }\n"
    "float density_at(float n) { return floor(texture2D(u_fogtab, vec2((n + 0.5) / 32.0, 0.5)).r * 255.0 + 0.5); }\n";

/* The inputs: the vertices' colour, texel and depth interpolated by GL (fans) ... */
static const char *fragment_plain =
    "varying vec4 v_col;\n"
    "varying vec2 v_st;\n"
    "varying float v_depth;\n"
    "void main() {\n"
    "    vec4 vcol = v_col;\n"
    "    vec2 vst = v_st;\n"
    "    float vdepth = v_depth;\n";

/* ... or, for a polygon whose attributes are not one plane on screen, the DS's own interpolation (quad
 * program): drawn section by section (between its vertices' rows, where its left and right edges are
 * single edges), each fragment gets the left and right edges' values at its row (exact: they are linear in
 * the row, and the section is drawn with w = 1, so GL interpolates them linearly on screen) and
 * interpolates between them by its x, as gpu3d.c does: over w, then divided by the interpolated 1/w. */
static const char *fragment_quad =
    "uniform vec2 u_st_scale;\n"
    "uniform float u_wbuffer;\n"
    "varying vec4 v_l0;\n" /* the left edge at this row: x, 1/w, s/w, t/w */
    "varying vec4 v_l1;\n" /* r/w, g/w, b/w, z */
    "varying vec4 v_r0;\n" /* the right edge's */
    "varying vec4 v_r1;\n"
    "varying vec2 v_xa;\n" /* x, alpha */
    "void main() {\n"
    "    float span = v_r0.x - v_l0.x;\n"
    "    float f = clamp((v_xa.x - v_l0.x) / max(span, 1e-6), 0.0, 1.0) * step(1e-6, span);\n"
    "    vec4 q0 = v_l0 + (v_r0 - v_l0) * f;\n"
    "    vec4 q1 = v_l1 + (v_r1 - v_l1) * f;\n"
    "    float w = 1.0 / q0.y;\n"
    "    vec4 vcol = vec4(q1.rgb * w, v_xa.y);\n"
    "    vec2 vst = q0.zw * w * u_st_scale;\n"
    "    float vdepth = sel1(q1.w * 16384.0 + 16383.0, w, step(0.5, u_wbuffer));\n";

static const char *fragment_body =
    "    vec3 v = clamp(floor(vcol.rgb + 0.5), 0.0, 63.0);\n"
    "    float av6 = six(floor(vcol.a + 0.5));\n"
    "    vec4 tx = texture2D(u_tex, vst);\n"
    "#if GENERAL\n"
    "    float k_tex = step(0.5, u_textured);\n"
    "#else\n" /* (an untextured polygon samples a white texel: the same as no texture) */
    "    float k_tex = 1.0;\n"
    "#endif\n"
    "    vec3 texel = sel3(vec3(63.0), floor(tx.rgb * 63.0 + 0.5), k_tex);\n"
    "    float at5 = sel1(31.0, floor(tx.a * 31.0 + 0.5), k_tex);\n"
    "    float at6 = six(at5);\n"
    "    vec3 c_mod = floor(((texel + 1.0) * (v + 1.0) - 1.0) / 64.0);\n"
    "#if GENERAL\n"
    "    float k_decal = step(0.5, u_mode) * step(u_mode, 1.5) * k_tex;\n"
    "    float k_toon = step(1.5, u_mode) * step(u_mode, 2.5);\n"
    "    vec3 c_decal = floor((texel * at5 + v * (63.0 - at5)) / 64.0);\n"
    "    c_decal = sel3(c_decal, v, 1.0 - step(0.5, at5));\n"
    "    c_decal = sel3(c_decal, texel, step(30.5, at5));\n"
    /* toon: the texel times the table colour; highlight: the texel times the vertex colour, plus
     * the table colour (as DeSmuME; the Stat Matrix's CPU went black under a dark table colour) */
    "    vec3 tone = floor(texture2D(u_toon, vec2((floor(v.r / 2.0) + 0.5) / 32.0, 0.5)).rgb * 63.0 + 0.5);\n"
    "    vec3 c_high = min(c_mod + tone, vec3(63.0));\n"
    "    vec3 c_toon = floor(((texel + 1.0) * (tone + 1.0) - 1.0) / 64.0);\n"
    "    vec3 c = sel3(c_mod, sel3(c_toon, c_high, step(0.5, u_highlight)), k_toon);\n"
    "    c = sel3(c, c_decal, k_decal);\n"
    "    float a6 = sel1(floor(((at6 + 1.0) * (av6 + 1.0) - 1.0) / 64.0), av6, k_decal);\n"
    "#else\n" /* modulate (and shadow): the program for the other modes is GENERAL */
    "    vec3 c = c_mod;\n"
    "    float a6 = floor(((at6 + 1.0) * (av6 + 1.0) - 1.0) / 64.0);\n"
    "#endif\n"
    "#if SOLID\n" /* texture and polygon opaque: the alpha is 31 and passes the test, and a program without discard lets
                   * the GPU drop hidden pixels before shading them */
    "    float a = 31.0;\n"
    "#else\n"
    "    float a = floor(a6 / 2.0);\n"
    "    if (a <= u_alpharef) discard;\n"
    "#endif\n"
    "#if FOG\n"
    "    float d = vdepth;\n"
    "    float fy = max(u_fog.y, 1.0);\n"
    "    float n = clamp(floor((d - u_fog.x) / fy) - 1.0, 0.0, 30.0);\n"
    "    float d0 = density_at(n);\n"
    "    float d1 = density_at(n + 1.0);\n"
    "    float density = d0 + (d1 - d0) * (d - (u_fog.x + fy * (n + 1.0))) / fy;\n"
    "    float k_low = max(step(u_fog.y, 0.0), step(d, u_fog.x + u_fog.y));\n"
    "    float k_high = (1.0 - k_low) * step(u_fog.x + u_fog.y * 32.0, d);\n"
    "    density = sel1(sel1(density, density_at(31.0), k_high), density_at(0.0), k_low);\n"
    "    density = sel1(density, 128.0, step(127.0, density));\n"
    "    float k_fog = step(0.5, u_fog.z);\n"
    "    c = sel3(c, floor((u_fogcolor.rgb * density + c * (128.0 - density)) / 128.0), k_fog * (1.0 - step(0.5, u_fog.w)));\n"
    "    a = sel1(a, floor((u_fogcolor.a * density + a * (128.0 - density)) / 128.0), k_fog);\n"
    "#endif\n"
    "    gl_FragColor = vec4(c / 63.0 * (a / 31.0), a / 31.0);\n"
    "}\n";

static const char *quad_vertex_source =
    "attribute vec4 a_pos;\n" /* x, y (pixels, y down), z/w, w */
    "attribute vec4 a_l0;\n"
    "attribute vec4 a_l1;\n"
    "attribute vec4 a_r0;\n"
    "attribute vec4 a_r1;\n"
    "attribute float a_alpha;\n"
    "uniform float u_wbuffer;\n"
    "varying vec4 v_l0;\n"
    "varying vec4 v_l1;\n"
    "varying vec4 v_r0;\n"
    "varying vec4 v_r1;\n"
    "varying vec2 v_xa;\n"
    "void main() {\n"
    "    float z = mix(a_pos.z, clamp(a_pos.w / 16777215.0, 0.0, 1.0) * 2.0 - 1.0, step(0.5, u_wbuffer));\n"
    "    v_l0 = a_l0; v_l1 = a_l1; v_r0 = a_r0; v_r1 = a_r1;\n"
    "    v_xa = vec2(a_pos.x, a_alpha);\n"
    "    gl_Position = vec4(a_pos.x / 128.0 - 1.0, 1.0 - a_pos.y / 96.0, clamp(z, -1.0, 1.0), 1.0);\n"
    "}\n";

/* The sharper 3D (khr_gl3d_set_size) has many times the pixels, so it has programs of its own for what most polygons
 * are (modulate and shadow): the same colours without the DS's steps between them (its 6-bit integers cost most of the
 * full program's time), and the fog's density read ready mixed, at a place the vertex shader makes. */
static const char *lean_vertex_source =
    "attribute vec4 a_pos;\n"
    "attribute vec4 a_col;\n"
    "attribute vec2 a_st;\n"
    "uniform vec2 u_st_scale;\n"
    "uniform float u_wbuffer;\n"
    "uniform vec4 u_fog;\n"
    "varying vec4 v_col;\n"
    "varying vec2 v_st;\n"
    "varying vec2 v_fog;\n"
    "void main() {\n"
    "    float w = max(a_pos.w, 1.0) / 4096.0;\n"
    "    float wb = step(0.5, u_wbuffer);\n"
    "    float z = mix(a_pos.z, clamp(a_pos.w / 16777215.0, 0.0, 1.0) * 2.0 - 1.0, wb);\n"
    "    float d = mix(a_pos.z * 16384.0 + 16383.0, a_pos.w, wb);\n"
    "    v_col = a_col / vec4(63.0, 63.0, 63.0, 31.0);\n"
    "    v_st = a_st * u_st_scale;\n"
    "    v_fog = vec2(((d - u_fog.x) / max(u_fog.y, 1.0) - 0.5) / 32.0, 0.5);\n"
    "    gl_Position = vec4((a_pos.x / 128.0 - 1.0) * w, (1.0 - a_pos.y / 96.0) * w, clamp(z, -1.0, 1.0) * w, w);\n"
    "}\n";
static const char *lean_plain =
    "varying vec4 v_col;\n"
    "varying vec2 v_st;\n"
    "varying vec2 v_fog;\n"
    "void main() {\n"
    "    vec4 c = texture2D(u_tex, v_st) * v_col;\n"
    "#if FOG\n"
    "    float density = texture2D(u_fogtab, v_fog).r * 255.0 / 127.0;\n"
    "#endif\n";
static const char *lean_quad =
    "    vec4 c = texture2D(u_tex, vst) * (vcol / vec4(63.0, 63.0, 63.0, 31.0));\n"
    "#if FOG\n"
    "    float density = texture2D(u_fogtab, vec2(((vdepth - u_fog.x) / max(u_fog.y, 1.0) - 0.5) / 32.0, 0.5)).r * 255.0 / 127.0;\n"
    "#endif\n";
static const char *lean_body =
    "#if SOLID\n"
    "    c.a = 1.0;\n"
    "#else\n"
    "    if (c.a * 31.0 < u_alpharef + 0.5) discard;\n"
    "#endif\n"
    "#if FOG\n"
    "    c = mix(c, u_fogcolor / vec4(63.0, 63.0, 63.0, 31.0), density);\n"
    "#endif\n"
    "    gl_FragColor = vec4(c.rgb * c.a, c.a);\n"
    "}\n";

void khr_gl3d_sources(const char **vertex, const char **fragment)
{
    static char text[16384];
    if (!text[0])
        snprintf(text, sizeof text, "#define GENERAL 1\n#define FOG 1\n%s%s%s%s", fragment_head, fragment_helpers,
                 fragment_plain, fragment_body);
    *vertex = vertex_source;
    *fragment = text;
}

static int state; /* 0 not set up, 1 ready, -1 failed */
/* [1]: the buffer objects that draw from the host's lent memory (glBufferData never touches those: it would free
 * memory that is not GL's) */
static GLuint vbo[2], qvbo[2], qibo[2];
static GLuint fbo, color_tex, depth_rb, toon_tex, fog_tex, white_tex;
static int has_stencil;
static int fb_cols, want_cols; /* columns drawn beyond the DS's 256 on each side (widescreen) */
static int fb_w, fb_h, want_w, want_h; /* the picture's size (khr_gl3d_set_size); wanted 0: by the scale */
static float row_scale = 1.0f; /* its rows to a DS row */

/* What the DS does that GL does not do by itself, each with a bit of KHR_3D_DS (default: all) to leave it out for
 * comparing and measuring (docs/port/render.md, "Like the DS"). */
enum {
    DS_OPAQUE_TEXELS = 1, /* a translucent polygon's pixels of alpha 31 are opaque ones */
    DS_FRONT_WINS = 2,    /* a front covers an opaque back at the same depth */
    DS_OWN_SHADOW = 4,    /* a shadow leaves opaque pixels of its own polygon ID alone */
    DS_TWISTED = 8,       /* the depth inside a quad whose corners are not on one plane */
    DS_ROWS = 16,         /* a polygon between two rows of pixels is still drawn, on the row the DS draws it */
};
static int like_ds = -1;

static void ds_mode(void)
{
    if (like_ds < 0)
        like_ds = getenv("KHR_3D_DS") ? atoi(getenv("KHR_3D_DS")) : 31;
}

/* The two programs (fans, and the quad interpolation) and their uniforms. */
typedef struct Program {
    GLuint name;
    GLint u_st_scale, u_wbuffer, u_textured, u_mode, u_highlight, u_alpharef, u_fog, u_fogcolor;
    GLint attr[6];
    int nattr;
    /* the batch uniforms' values as last sent (known: they were) */
    int known;
    float st_scale[2], textured, mode, fog[4], alpharef;
} Program;
/* progs[quad * 4 + general * 2 + fog]: GENERAL for decal and toon/highlight (else modulate and shadow),
 * FOG for fogged polygons; a variant per case, as the Vita's compiler cannot take branches on uniforms
 * and the full shader cost its GPU more than the rest of the frame (docs/port/vita.md). */
static Program progs[8];
static Program solid_progs[4]; /* [quad * 2 + fog]: modulate and shadow's, for batches with nothing transparent (SOLID) */
static const char *const variant_defines[6] = {
    "#define GENERAL 0\n#define FOG 0\n#define SOLID 0\n", "#define GENERAL 0\n#define FOG 1\n#define SOLID 0\n",
    "#define GENERAL 1\n#define FOG 0\n#define SOLID 0\n", "#define GENERAL 1\n#define FOG 1\n#define SOLID 0\n",
    "#define GENERAL 0\n#define FOG 0\n#define SOLID 1\n", "#define GENERAL 0\n#define FOG 1\n#define SOLID 1\n"};
static Program lean_progs[8]; /* [quad * 4 + solid * 2 + fog]: the sharper 3D's */
static int lean_state;        /* 0 not made, 1 ready, -1 not to be had (or KHR_3D_LEAN=0): the full ones do */
static Program *cur;
static int simple; /* KHR_3D_SIMPLE: the slots share programs, so no uniform is remembered per slot */

static void sampler(GLuint prog, const char *name, int unit)
{
    const GLint loc = glGetUniformLocation(prog, name);
    if (loc >= 0)
        glUniform1i(loc, unit);
}

static int make_program(Program *p, const char *what, const char *vs, const char *inputs,
                        const char *const *attribs, int variant, int lean)
{
    const char *const vsrc[] = {vs, NULL};
    const char *const fsrc[] = {variant_defines[variant], fragment_head, fragment_helpers, inputs,
                                lean == 2 ? lean_quad : lean ? lean_body : fragment_body, lean == 2 ? lean_body : NULL, NULL};
    int i;
    p->name = khr_gl_program(what, vsrc, fsrc, attribs);
    if (!p->name)
        return 0;
    glUseProgram(p->name);
    for (i = 0; attribs[i]; i++)
        p->attr[i] = glGetAttribLocation(p->name, attribs[i]);
    p->nattr = i;
    p->u_st_scale = glGetUniformLocation(p->name, "u_st_scale");
    p->u_wbuffer = glGetUniformLocation(p->name, "u_wbuffer");
    p->u_textured = glGetUniformLocation(p->name, "u_textured");
    p->u_mode = glGetUniformLocation(p->name, "u_mode");
    p->u_highlight = glGetUniformLocation(p->name, "u_highlight");
    p->u_alpharef = glGetUniformLocation(p->name, "u_alpharef");
    p->u_fog = glGetUniformLocation(p->name, "u_fog");
    p->u_fogcolor = glGetUniformLocation(p->name, "u_fogcolor");
    sampler(p->name, "u_tex", 0);
    sampler(p->name, "u_toon", 1);
    sampler(p->name, "u_fogtab", 2);
    return 1;
}

static const char *const attribs[] = {"a_pos", "a_col", "a_st", NULL};
static const char *const qattribs[] = {"a_pos", "a_l0", "a_l1", "a_r0", "a_r1", "a_alpha", NULL};

/* the sharper 3D's programs, made at the start with the others (on the Vita ~3 s each, the first time) */
static void lean_setup(void)
{
    static const char *const names[8] = {"3D lean", "3D lean fog", "3D lean solid", "3D lean solid fog", "3D lean quads",
                                         "3D lean quads fog", "3D lean solid quads", "3D lean solid quads fog"};
    int i;
    lean_state = -1;
    if (simple || (getenv("KHR_3D_LEAN") && !atoi(getenv("KHR_3D_LEAN"))))
        return;
    for (i = 0; i < 8; i++)
        if (!make_program(&lean_progs[i], names[i], i < 4 ? lean_vertex_source : quad_vertex_source,
                          i < 4 ? lean_plain : fragment_quad, i < 4 ? attribs : qattribs, (i & 2 ? 4 : 0) + (i & 1), i < 4 ? 1 : 2))
            return;
    lean_state = 1;
}

static GLuint small_texture(void)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return t;
}

static int framebuffer(int scale)
{
    const char *ext = (const char *)glGetString(GL_EXTENSIONS);
    const int w = want_w ? want_w : (W + 2 * want_cols) * scale, h = want_w ? want_h : H * scale;
    if (fbo) {
        glDeleteFramebuffers(1, &fbo);
        glDeleteTextures(1, &color_tex);
        glDeleteRenderbuffers(1, &depth_rb);
    }
    color_tex = small_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenRenderbuffers(1, &depth_rb);
    glBindRenderbuffer(GL_RENDERBUFFER, depth_rb);
    has_stencil = ext && strstr(ext, "GL_OES_packed_depth_stencil") != NULL;
    if (has_stencil)
        glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8_OES, w, h);
    else
        glRenderbufferStorage(GL_RENDERBUFFER, ext && strstr(ext, "GL_OES_depth24") ? GL_DEPTH_COMPONENT24_OES
                                                                                       : GL_DEPTH_COMPONENT16,
                              w, h);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color_tex, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_rb);
    if (has_stencil)
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth_rb);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "khrevita: 3D framebuffer incomplete\n");
        return 0;
    }
    fb_cols = want_cols;
    fb_w = w;
    fb_h = h;
    return 1;
}

static int setup(int scale)
{
    static const uint8_t white[4] = {255, 255, 255, 255};
    int i;
    state = -1;
    ds_mode();
    {
        if (getenv("KHR_3D_SIMPLE") && atoi(getenv("KHR_3D_SIMPLE"))) {
            /* measuring only: the texel times the colour, nothing else (the GPU's cost of the rest) */
            static const char *simple_body =
                "    gl_FragColor = texture2D(u_tex, vst) * vec4(vcol.rgb / 63.0, 1.0) + vec4(0.0 * vdepth);\n}\n";
            const char *const fs_plain[] = {fragment_head, fragment_helpers, fragment_plain, simple_body, NULL};
            const char *const fs_quad[] = {fragment_head, fragment_helpers, fragment_quad, simple_body, NULL};
            const char *const vs_plain[] = {vertex_source, NULL}, *const vs_quad[] = {quad_vertex_source, NULL};
            progs[0].name = khr_gl_program("3D simple", vs_plain, fs_plain, attribs);
            progs[1].name = khr_gl_program("3D quads simple", vs_quad, fs_quad, qattribs);
            if (!progs[0].name || !progs[1].name)
                return 0;
            for (i = 0; i < 2; i++) {
                const char *const *at = i ? qattribs : attribs;
                Program *pr = &progs[i];
                glUseProgram(pr->name);
                for (pr->nattr = 0; at[pr->nattr]; pr->nattr++)
                    pr->attr[pr->nattr] = glGetAttribLocation(pr->name, at[pr->nattr]);
                pr->u_st_scale = glGetUniformLocation(pr->name, "u_st_scale");
                pr->u_wbuffer = glGetUniformLocation(pr->name, "u_wbuffer");
                pr->u_textured = pr->u_mode = pr->u_highlight = pr->u_alpharef = pr->u_fog = pr->u_fogcolor = -1;
                glUniform1i(glGetUniformLocation(pr->name, "u_tex"), 0);
            }
            simple = 1;
            progs[4] = progs[1];
            for (i = 1; i < 8; i++)
                if (i != 4)
                    progs[i] = progs[i < 4 ? 0 : 4];
        } else {
            static const char *const names[8] = {"3D", "3D fog", "3D general", "3D general fog", "3D quads",
                                                 "3D quads fog", "3D quads general", "3D quads general fog"};
            for (i = 0; i < 8; i++)
                if (!make_program(&progs[i], names[i], i < 4 ? vertex_source : quad_vertex_source,
                                  i < 4 ? fragment_plain : fragment_quad, i < 4 ? attribs : qattribs, i & 3, 0))
                    return 0;
            for (i = 0; i < 4; i++) {
                static const char *const solid[4] = {"3D solid", "3D solid fog", "3D solid quads", "3D solid quads fog"};
                if (!make_program(&solid_progs[i], solid[i], i < 2 ? vertex_source : quad_vertex_source,
                                  i < 2 ? fragment_plain : fragment_quad, i < 2 ? attribs : qattribs, 4 + (i & 1), 0))
                    return 0;
            }
        }
    }
    glGenBuffers(2, vbo);
    glGenBuffers(2, qvbo);
    glGenBuffers(2, qibo);
    toon_tex = small_texture();
    fog_tex = small_texture();
    white_tex = small_texture();
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
    lean_setup();
    if (!framebuffer(scale))
        return 0;
    state = 1;
    return 1;
}

/* --- Textures ---------------------------------------------------------------------- */

typedef struct Texture {
    uint32_t param, pltt, hash;
    GLuint name;
    unsigned long checked, used, hashed; /* frames */
    unsigned int writes, map; /* khr_vram_writes and map_serial when last hashed */
    int width, height;
    unsigned int wrap; /* the wrap bits GL has for it, + 1 (0: unknown) */
    int solid;         /* no texel is transparent */
    int full, partial; /* it has texels of alpha 31; of alpha 1 to 30 */
    int mod;           /* the mods' picture for it + 1 (khr_mods.h), 0 none */
    unsigned int mod_bytes; /* that picture is in GL, this large; 0: the original is, */
    unsigned long mod_wait; /* and the picture was last asked for in this frame (0: not wanted) */
    int mod_lowers;         /* that picture has a smaller size to be sent instead */
    int mod_skip;           /* its largest sizes left out for want of room */
    int mod_look;           /* mods were switched since it was looked up (however often) */
    int mod_held;           /* the picture is ready and handed out, but there was no room for it */
    int mod_tries;          /* it was given back so many times */
    unsigned long mod_later; /* and is not asked for before this frame */
} Texture;

/* A texture's bytes are hashed again only when a write path marked a granule it reads (khr_vram_written),
 * the texture slots were mapped anew, or REHASH frames went by (the game's own stores into VRAM are not
 * all seen). KHR_RENDER3D=check hashes every frame and reports changes that no write announced. */
#define REHASH 64
static unsigned int map_serial;
static const uint8_t *map_pages[2][KHR_AREA_MAX_PAGES];
static int hash_always = -1;
static unsigned long unannounced;

#define TEXTURES 512
static Texture textures[TEXTURES];
static unsigned long frame, uploads, twice;

/* A hash (after FNV-1a) of `length` bytes of an area's pages from `address`. */
static uint32_t hash_area(const KhrVramPages *vram, int area, uint32_t address, uint32_t length, uint32_t wrap,
                          uint32_t h)
{
    while (length > 0) {
        const uint32_t a = address % wrap, in_page = KHR_VRAM_PAGE - a % KHR_VRAM_PAGE;
        const uint32_t n = length < in_page ? length : in_page;
        const uint8_t *page = vram->page[area][a / KHR_VRAM_PAGE];
        uint32_t i;
        khr_prof_count(KHR_COUNT_TEXHASH_KIB, n);
        if (page) {
            const uint8_t *p = page + a % KHR_VRAM_PAGE;
            if (!(((uintptr_t)p | n) & 3)) { /* (all there are: a word at a time) */
                uint32_t w;
                for (i = 0; i < n; i += 4) {
                    memcpy(&w, p + i, 4);
                    h = (h ^ w) * 16777619u;
                    h ^= h >> 15;
                }
            } else {
                for (i = 0; i < n; i++)
                    h = (h ^ p[i]) * 16777619u;
            }
        } else {
            h = (h ^ 0xa5u) * 16777619u;
        }
        address += n;
        length -= n;
    }
    return h;
}

/* The latest write number (khr_vram_grain_write) over `length` bytes of an area's pages from `address`. */
static unsigned int area_writes(const KhrVramPages *vram, int area, uint32_t address, uint32_t length, uint32_t wrap)
{
    unsigned int latest = 0;
    while (length > 0) {
        const uint32_t a = address % wrap, in_page = KHR_VRAM_PAGE - a % KHR_VRAM_PAGE;
        const uint32_t n = length < in_page ? length : in_page;
        const uint8_t *page = vram->page[area][a / KHR_VRAM_PAGE];
        if (page) {
            const uintptr_t at = (uintptr_t)(page + a % KHR_VRAM_PAGE) - (uintptr_t)khr_hw_vram;
            uintptr_t g;
            if (at >= KHR_VRAM_SIZE)
                return ~0u; /* not VRAM storage: always hashed */
            for (g = at >> KHR_VRAM_GRAIN_SHIFT; g <= (at + n - 1) >> KHR_VRAM_GRAIN_SHIFT; g++)
                if (khr_vram_grain_write[g] > latest)
                    latest = khr_vram_grain_write[g];
        }
        address += n;
        length -= n;
    }
    return latest;
}

/* The latest write to what texture `param`/`pltt` reads (the palette of a 4x4-compressed one whole). */
static unsigned int texture_writes(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    static const uint8_t bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const uint16_t colors[8] = {0, 32, 4, 16, 256, 0, 8, 0};
    const unsigned format = (param >> 26) & 7;
    const uint32_t base = (param & 0xffff) * 8;
    int width, height;
    unsigned int w, x;
    khr_tex_size(param, &width, &height);
    w = area_writes(vram, KHR_AREA_TEX, base, (uint32_t)(width * height) * bits[format] / 8, 0x80000);
    if (format == 5) {
        const uint32_t slot1 = 0x20000 + ((base & 0x1ffff) / 2) + (base >= 0x40000 ? 0x10000 : 0);
        x = area_writes(vram, KHR_AREA_TEX, slot1, (uint32_t)(width * height) / 16 * 2, 0x80000);
        w = x > w ? x : w;
        x = area_writes(vram, KHR_AREA_TEXPAL, 0, 0x18000, 0x18000);
        w = x > w ? x : w;
    } else if (colors[format]) {
        x = area_writes(vram, KHR_AREA_TEXPAL, pltt * (format == 2 ? 8 : 16), colors[format] * 2u, 0x18000);
        w = x > w ? x : w;
    }
    return w;
}

/* Whether the texture slots are mapped as at the last frame (else map_serial moves on). */
static void check_map(const KhrVramPages *vram)
{
    int a, p;
    for (a = 0; a < 2; a++)
        for (p = 0; p < KHR_AREA_MAX_PAGES; p++)
            if (map_pages[a][p] != vram->page[a ? KHR_AREA_TEXPAL : KHR_AREA_TEX][p]) {
                map_pages[a][p] = vram->page[a ? KHR_AREA_TEXPAL : KHR_AREA_TEX][p];
                if (!(a == 0 && p == 0 && map_serial == 0))
                    map_serial++;
            }
    if (map_serial == 0)
        map_serial = 1;
}

/* A hash of every VRAM byte the texture `param`/`pltt` reads. */
static uint32_t texture_hash(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    static const uint8_t bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const uint16_t colors[8] = {0, 32, 4, 16, 256, 0, 8, 0};
    const unsigned format = (param >> 26) & 7;
    const uint32_t base = (param & 0xffff) * 8;
    int width, height;
    uint32_t h = 2166136261u;
    khr_tex_size(param, &width, &height);
    h = hash_area(vram, KHR_AREA_TEX, base, (uint32_t)(width * height) * bits[format] / 8, 0x80000, h);
    if (format == 5) {
        /* the palette index data in slot 1, then the palette up to the highest block's colours */
        const uint32_t slot1 = 0x20000 + ((base & 0x1ffff) / 2) + (base >= 0x40000 ? 0x10000 : 0);
        const uint32_t blocks = (uint32_t)(width * height) / 16;
        uint32_t i, top = 0;
        h = hash_area(vram, KHR_AREA_TEX, slot1, blocks * 2, 0x80000, h);
        for (i = 0; i < blocks; i++) {
            const uint32_t info = khr_tex16(vram, slot1 + i * 2) & 0x3fff;
            if (info > top)
                top = info;
        }
        h = hash_area(vram, KHR_AREA_TEXPAL, pltt * 16, top * 4 + 8, 0x18000, h);
    } else if (colors[format]) {
        h = hash_area(vram, KHR_AREA_TEXPAL, pltt * (format == 2 ? 8 : 16), colors[format] * 2u, 0x18000, h);
    }
    return h;
}

static uint32_t decoded[1024 * 1024];
static uint8_t rgba[1024 * 1024 * 4];

/* --- mods' textures (port/mods/khr_mods_tex.c; nothing here runs without some) --- */

/* The most bytes of mods' pictures in GL at once: past it the ones not drawn for longest go back to the
 * original; and the most sent in one frame (one picture always goes). */
#ifdef __vita__
#define MOD_BYTES (24u << 20)
#else
#define MOD_BYTES (128u << 20)
#endif
#define MOD_FRAME_BYTES (1u << 20)
static KhrTexId mod_id;
static unsigned int mod_total, mod_sent, mod_most = MOD_BYTES; /* (KHR_MODS_TEX_MB: another most, to measure) */
static unsigned long mod_sent_frame;
static Texture *mod_lower; /* in GL, and asked for again to be sent smaller: another one needs the room */
int (*khr_gl3d_mod_texture)(const void *data, unsigned int bytes, int form, int w, int h, int levels);
static GLenum mod_filter = GL_LINEAR; /* how a replacement drawn smaller than it is is read */
#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83f0
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83f3
#endif

/* How the mods' larger pictures are made ready: the setting `mod_textures` (KHR_MOD_TEXTURES goes before it): "light" with
 * smaller sizes and compressed, "smooth" with smaller sizes, "plain" as they are; "auto", what suits the host: light on the
 * Vita, smooth in a window, plain without one, so that headless runs' pictures stay what they were. */
static void mods_how(void)
{
    static int done;
    const char *how = getenv("KHR_MOD_TEXTURES"), *extensions, *env;
    int flags;
    if (done)
        return;
    done = 1;
    if (!how)
        how = khr_setting("mod_textures", "auto");
    if (strcmp(how, "light") && strcmp(how, "smooth") && strcmp(how, "plain"))
        how = khr_gl3d_mod_texture ? "light" : khr_headless() ? "plain" : "smooth";
    flags = !strcmp(how, "plain") ? 0 : !strcmp(how, "smooth") ? KHR_TEX_MIPS : KHR_TEX_MIPS | KHR_TEX_SMALLER;
    if (khr_gl3d_mod_texture && flags) {
        flags |= KHR_TEX_SWIZZLED;
    } else if (flags & KHR_TEX_SMALLER) {
        extensions = (const char *)glGetString(GL_EXTENSIONS);
        if (!extensions || !strstr(extensions, "GL_EXT_texture_compression_s3tc"))
            flags &= ~KHR_TEX_SMALLER;
    }
    if (flags) {
        /* between two sizes: the nearer one on the Vita (both cost its GPU twice the reads), both elsewhere */
        env = getenv("KHR_MOD_TRILINEAR");
        mod_filter = (env ? atoi(env) : !khr_gl3d_mod_texture) ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_NEAREST;
    }
    env = getenv("KHR_MODS_TEX_MB");
    if (env && atoi(env) > 0 && atoi(env) < 1024)
        mod_most = (unsigned int)atoi(env) << 20;
    __atomic_store_n(&khr_mods_tex_how, flags, __ATOMIC_RELEASE);
}

/* KHR_TRACE_MODS: what the replacements take, every five seconds of pictures. */
static unsigned int mod_sent_all, mod_dropped, mod_lowered;
static void mods_report(void)
{
    static int trace = -1;
    int i, n = 0, waiting = 0;
    if (trace < 0)
        trace = getenv("KHR_TRACE_MODS") ? atoi(getenv("KHR_TRACE_MODS")) : 0;
    if (!trace || frame % 300 != 0)
        return;
    for (i = 0; i < TEXTURES; i++) {
        n += textures[i].mod_bytes != 0;
        waiting += textures[i].mod_wait != 0;
    }
    fprintf(stderr, "khrevita: mods: %d textures in the GPU's memory, %u KiB; %d waited for, %u KiB ready; since the last line %u KiB sent, %u let go, %u made smaller\n",
            n, mod_total / 1024, waiting, khr_mods_tex_in_hand() / 1024, mod_sent_all / 1024, mod_dropped, mod_lowered);
    mod_sent_all = mod_dropped = mod_lowered = 0;
}

static void mod_drop(Texture *t)
{
    if (t->mod && t->mod_wait)
        khr_mods_tex_forget(t->mod - 1);
    if (mod_lower == t)
        mod_lower = NULL;
    mod_total -= t->mod_bytes;
    mod_dropped += t->mod_bytes != 0;
    t->mod_bytes = 0;
    t->mod = 0;
    t->mod_wait = 0;
    t->mod_skip = 0;
    t->mod_held = 0;
    t->mod_later = 0;
    t->mod_tries = 0;
}

/* The pictures that found no room, given back when they are so many that the decoder rests: it is the decoder that must make another
 * one smaller for them, or read what the next room needs. Those still drawn are asked for again after half a second, one, two ... */
static void mods_make_way(void)
{
    int i;
    if (!khr_mods_tex_crowded())
        return;
    for (i = 0; i < TEXTURES; i++) {
        Texture *t = &textures[i];
        if (!t->mod_held)
            continue;
        khr_mods_tex_forget(t->mod - 1);
        t->mod_held = 0;
        t->mod_wait = ~0ul;
        if (t == mod_lower)
            continue; /* the others wait for this one */
        t->mod_later = frame + (30ul << t->mod_tries);
        t->mod_tries += t->mod_tries < 5;
    }
}

/* Whether the last picture was drawn with an original that a mod's picture is still to take the place of (photo mode draws again then). */
int khr_gl3d_mods_waiting(void)
{
    int i;
    for (i = 0; KHR_MODS_TEX() && i < TEXTURES; i++)
        if (textures[i].mod && textures[i].mod_wait && textures[i].used == frame)
            return 1;
    return 0;
}

/* `t` cannot be sent smaller (its file cannot be read any more, or no memory): it stays as it is, and another one is to make room. */
static void mod_stays(Texture *t)
{
    t->mod_wait = 0;
    if (mod_lower != t)
        return;
    mod_lower = NULL;
    t->mod_skip--;
    t->mod_lowers = 0;
}

/* At a frame's start: when mods were switched, each texture is hashed and looked up as it is next drawn. */
static void mods_check(void)
{
    int i;
    if (!KHR_MODS_TEX())
        return;
    mods_how();
    __atomic_store_n(&khr_mods_tex_frame, (unsigned int)frame, __ATOMIC_RELEASE);
    mods_report();
    if (khr_mods_tex_changed())
        for (i = 0; i < TEXTURES; i++) {
            textures[i].map = 0;
            textures[i].mod_look = 1;
        }
    mods_make_way();
}

/* A texture about to be uploaded: is there a mod's picture for it? Non-zero when it has that picture already. */
static int mod_look(Texture *t, const KhrVramPages *vram)
{
    int n;
    mod_id = khr_mods_tex_id(vram, t->param, t->pltt);
    n = khr_mods_tex_find(mod_id) + 1;
    if (n && t->mod == n && t->mod_bytes)
        return 1;
    mod_drop(t);
    t->mod = n;
    t->mod_wait = n ? ~0ul : 0; /* wanted, not asked for yet */
    return 0;
}

/* The bytes of a picture without its `skip` largest sizes. */
static unsigned int mod_size(const KhrModPicture *p, int skip)
{
    unsigned int bytes = p->bytes;
    int k, w = p->w, h = p->h;
    for (k = 0; k < skip; k++) {
        bytes -= (unsigned int)khr_mods_tex_level_bytes(p->form, w, h);
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    return bytes;
}

/* Whether a picture may lose one more size: it stays larger than the original. */
static int mod_can_lower(const KhrModPicture *p, int skip, int width)
{
    return skip + 1 < p->levels && p->w >> (skip + 1) > width;
}

/* Room for `t`'s picture: what is not drawn goes first, then the largest are sent again at half their size, one at a time.
 * 0: not yet, or never while all are drawn; the original stays. */
static int mod_room(Texture *t, const KhrModPicture *p)
{
    int i;
    for (;;) {
        const unsigned int bytes = mod_size(p, t->mod_skip), without = mod_total - t->mod_bytes;
        Texture *old = NULL, *large = NULL;
        if (without + bytes <= mod_most)
            return 1;
        for (i = 0; i < TEXTURES; i++) {
            Texture *o = &textures[i];
            if (!o->mod_bytes || o == t)
                continue;
            if (o->used + 2 < frame) {
                if (!old || o->used < old->used)
                    old = o;
            } else if (o->mod_lowers && (!large || o->mod_bytes > large->mod_bytes)) {
                large = o;
            }
        }
        if (old) {
            glDeleteTextures(1, &old->name);
            mod_drop(old);
            old->name = 0;
            continue;
        }
        if (mod_lower && mod_lower != t)
            return 0; /* one is on its way already */
        if (large && large->mod_bytes > bytes) {
            large->mod_skip++;
            mod_lowered++;
            large->mod_wait = ~0ul;
            mod_lower = large;
            return 0;
        }
        if (!mod_can_lower(p, t->mod_skip, t->width))
            return 0;
        t->mod_skip++;
        mod_lowered++;
    }
}

/* The picture goes to GL once it is ready and there is room. */
static void mod_try(Texture *t)
{
    int state, k, w, h, skip;
    const unsigned format = (t->param >> 26) & 7;
    const KhrModPicture *p;
    const uint8_t *data;
    unsigned int bytes;
    if (t->mod_later > frame)
        return;
    t->mod_wait = frame;
    if (mod_sent_frame != frame) {
        mod_sent_frame = frame;
        mod_sent = 0;
    }
    if (mod_sent >= MOD_FRAME_BYTES)
        return;
    p = khr_mods_tex_get(t->mod - 1, t->width, t->height, format == 1 || format == 6, &state);
    if (!p) {
        if (state < 0)
            mod_stays(t);
        return;
    }
    t->mod_held = !mod_room(t, p);
    if (t->mod_held)
        return;
    t->mod_tries = 0;
    skip = t->mod_skip;
    bytes = mod_size(p, skip);
    data = p->data + (p->bytes - bytes);
    w = p->w >> skip ? p->w >> skip : 1;
    h = p->h >> skip ? p->h >> skip : 1;
    glBindTexture(GL_TEXTURE_2D, t->name);
    /* an enlarged picture is smoothed; one of the DS's size keeps its dots, as the original. One with holes is not smoothed as it is made
     * smaller: its polygons are drawn without blending, so a half-seen edge as wide as a dot would be a dark line round it */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, p->levels > 1 ? (p->solid || format == 1 || format == 6 ? mod_filter : GL_NEAREST_MIPMAP_NEAREST) : p->w > t->width ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, p->w > t->width ? GL_LINEAR : GL_NEAREST);
    if (p->swizzled) {
        if (!khr_gl3d_mod_texture(data, bytes, p->form, w, h, p->levels - skip)) { /* no memory: what is there stays */
            if (!t->mod_bytes) {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            }
            khr_mods_tex_done(t->mod - 1);
            mod_stays(t);
            return;
        }
    } else {
        for (k = skip; k < p->levels; k++) {
            const int n = khr_mods_tex_level_bytes(p->form, w, h);
            if (p->form == KHR_TEX_RGBA)
                glTexImage2D(GL_TEXTURE_2D, k - skip, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
            else
                glCompressedTexImage2D(GL_TEXTURE_2D, k - skip,
                                       p->form == KHR_TEX_DXT1 ? GL_COMPRESSED_RGB_S3TC_DXT1_EXT : GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, w, h, 0, n, data);
            data += n;
            w = w > 1 ? w / 2 : 1;
            h = h > 1 ? h / 2 : 1;
        }
    }
    t->solid = p->solid;
    t->full = p->full;
    t->partial = p->partial;
    t->mod_lowers = mod_can_lower(p, skip, t->width);
    khr_mods_tex_done(t->mod - 1);
    t->wrap = 0;
    mod_total += bytes - t->mod_bytes;
    t->mod_bytes = bytes;
    t->mod_wait = 0;
    if (mod_lower == t)
        mod_lower = NULL;
    mod_sent += bytes;
    mod_sent_all += bytes;
    uploads++;
}

/* The GL texture for TEXIMAGE_PARAM `param` and PLTT_BASE `pltt`, decoded and uploaded when new or
 * when the VRAM it reads changed. */
static Texture *texture_find(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    const uint32_t key = param & 0x3ff0ffffu; /* not the wrap bits (16-19) or texgen (30-31) */
    const unsigned format = (param >> 26) & 7;
    Texture *t, *free_slot = NULL, *oldest = NULL;
    uint32_t h;
    int i, n;
    if (format == 0 || format == 7)
        pltt = 0; /* no palette */
    for (i = 0; i < TEXTURES; i++) {
        t = &textures[i];
        if (t->name == 0) {
            if (!free_slot)
                free_slot = t;
            continue;
        }
        if (t->param == key && t->pltt == pltt) {
            unsigned int w;
            int unchanged;
            if (t->checked == frame)
                return t;
            t->checked = t->used = frame;
            w = texture_writes(vram, key, pltt);
            unchanged = t->map == map_serial && w <= t->writes && frame - t->hashed < REHASH;
            if (unchanged && !hash_always)
                return t;
            t->writes = khr_vram_writes; /* before the hash: a write while or after it hashes is seen next time */
            h = texture_hash(vram, key, pltt);
            t->hashed = frame;
            t->map = map_serial;
            if (h == t->hash && !t->mod_look)
                return t;
            if (unchanged && unannounced++ < 8)
                fprintf(stderr, "khrevita: 3D texture 0x%08x changed with no write seen\n", (unsigned)key);
            t->hash = h;
            t->mod_look = 0;
            goto upload;
        }
        if (!oldest || t->used < oldest->used)
            oldest = t;
    }
    t = free_slot ? free_slot : oldest;
    if (t->name == 0)
        glGenTextures(1, &t->name);
    t->param = key;
    t->pltt = pltt;
    t->writes = khr_vram_writes;
    t->hash = texture_hash(vram, key, pltt);
    t->mod_look = 0;
    t->checked = t->used = t->hashed = frame;
    t->map = map_serial;
upload:
    khr_tex_size(key, &t->width, &t->height);
    if (KHR_MODS_TEX() && mod_look(t, vram))
        return t; /* the mods' picture it has stands for this one too */
    khr_tex_decode(vram, key, pltt, decoded);
    n = t->width * t->height;
    {
        static uint8_t six[32], five[32]; /* 6-bit colour (X*2+1) and 5-bit alpha, as the shader reads them back */
        uint32_t alphas = 0;              /* those it has, a bit each */
        if (!five[31])
            for (i = 0; i < 32; i++) {
                six[i] = (uint8_t)((i ? i * 2 + 1 : 0) * 255 / 63);
                five[i] = (uint8_t)(i * 255 / 31);
            }
        for (i = 0; i < n; i++) {
            const uint32_t c = decoded[i], a = (c >> 16) & 31;
            alphas |= 1u << a;
            rgba[i * 4 + 0] = six[c & 31];
            rgba[i * 4 + 1] = six[(c >> 5) & 31];
            rgba[i * 4 + 2] = six[(c >> 10) & 31];
            rgba[i * 4 + 3] = five[a];
        }
        t->solid = alphas == 1u << 31;
        t->full = alphas >> 31;
        t->partial = (alphas & 0x7ffffffeu) != 0;
    }
    glBindTexture(GL_TEXTURE_2D, t->name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, t->width, t->height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    t->wrap = 0;
    uploads++;
    if (KHR_MODS_TEX())
        khr_mods_tex_seen(mod_id, rgba, t->width, t->height);
    return t;
}

static Texture *texture_for(const KhrVramPages *vram, uint32_t param, uint32_t pltt)
{
    Texture *t = texture_find(vram, param, pltt);
    if (t->mod_wait && t->mod_wait != frame)
        mod_try(t);
    return t;
}

/* The textures khr_gl3d_prepare found for the next draw, by TEXIMAGE_PARAM and PLTT_BASE as the polygons
 * have them (open addressing; `prepared` 0: none, the draw looks them up itself). */
#define PREPARED 1024
static struct {
    uint32_t tex, pltt;
    Texture *t;
} prepared_tex[PREPARED];
static int prepared;

static unsigned prepared_slot(uint32_t tex, uint32_t pltt)
{
    return ((tex * 2654435761u) ^ (pltt * 0x85ebca6bu)) >> 22; /* 10 bits */
}

static Texture *prepared_find(uint32_t tex, uint32_t pltt)
{
    unsigned at = prepared_slot(tex, pltt), n;
    for (n = 0; n < PREPARED && prepared_tex[at].t; n++, at = (at + 1) % PREPARED)
        if (prepared_tex[at].tex == tex && prepared_tex[at].pltt == pltt)
            return prepared_tex[at].t;
    return NULL;
}

static void prepared_put(uint32_t tex, uint32_t pltt, Texture *t)
{
    unsigned at = prepared_slot(tex, pltt), n;
    for (n = 0; n < PREPARED && prepared_tex[at].t; n++, at = (at + 1) % PREPARED)
        ;
    if (n < PREPARED) {
        prepared_tex[at].tex = tex;
        prepared_tex[at].pltt = pltt;
        prepared_tex[at].t = t;
    }
}

static void check_map(const KhrVramPages *vram);

void khr_gl3d_prepare(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram)
{
    const int textures_on = (io[0x60] | io[0x61] << 8) & 1;
    uint32_t last_tex = 0, last_pltt = 0;
    int i, have_last = 0;
    if (state != 1)
        return; /* not set up yet: the draw does it */
    memset(prepared_tex, 0, sizeof prepared_tex);
    prepared = 1;
    frame++;
    if (hash_always < 0) {
        const char *env = getenv("KHR_RENDER3D");
        hash_always = env && strcmp(env, "check") == 0;
    }
    check_map(vram);
    mods_check();
    khr_prof_begin(KHR_PROF_TEXTURES);
    for (i = 0; list && i < list->npolys; i++) {
        const KhrG3dPolygon *p = &list->polys[i];
        if ((p->flags & KHR_G3D_BEYOND_DS) || !textures_on || ((p->tex >> 26) & 7) == 0)
            continue;
        if (have_last && p->tex == last_tex && p->pltt == last_pltt)
            continue;
        have_last = 1;
        last_tex = p->tex;
        last_pltt = p->pltt;
        if (!prepared_find(p->tex, p->pltt))
            prepared_put(p->tex, p->pltt, texture_for(vram, p->tex, p->pltt));
    }
    khr_prof_end(KHR_PROF_TEXTURES);
}

unsigned long khr_gl3d_twice(void)
{
    return twice;
}

unsigned int khr_gl3d_prepared(uint32_t tex, uint32_t pltt)
{
    return ((tex >> 26) & 7) == 0 ? 0 : (unsigned int)(uintptr_t)prepared_find(tex, pltt);
}

unsigned long khr_gl3d_uploads(void)
{
    return uploads;
}

static GLint wrap_mode(int repeat, int flip)
{
    return !repeat ? GL_CLAMP_TO_EDGE : flip ? GL_MIRRORED_REPEAT : GL_REPEAT;
}

/* --- Drawing ----------------------------------------------------------------------- */

typedef struct GlVertex {
    float x, y, z, w;
    float r, g, b, a;
    float s, t;
} GlVertex;

/* What a run of polygons shares to be drawn in one call. */
typedef struct Batch {
    uint32_t tex, pltt;
    uint32_t attr_bits; /* mode, depth-equal, depth write, fog, ID (translucent and shadow) */
    int translucent, wire, textured;
    int full, partial; /* it has polygons of alpha 31 (or wire-frame); of alpha 1 to 30 */
    int quad; /* drawn by the quad program, from qverts */
    int first, count; /* vertices */
} Batch;

#define ALL_IDS 0x3f000000u

/* The ID of an opaque polygon counts only where a shadow (always ID 63 in this game) may fall on it: `shadows`. */
static inline uint32_t batch_attr(const KhrG3dPolygon *p, int shadows)
{
    const uint32_t rest = p->attr & (0x30u | 0x4000u | 0x800u | 0x8000u);
    if (p->translucent || (p->attr & 0x30u) == 0x30u)
        return rest | (p->attr & ALL_IDS);
    return shadows && (p->attr & ALL_IDS) == ALL_IDS ? rest | ALL_IDS : rest;
}

/* Whether shadows of polygon ID 63 are in the list (they come last, with the translucent ones). */
static int has_shadows(const KhrG3dList *list)
{
    int i;
    for (i = list->npolys - 1; i >= 0 && list->polys[i].translucent; i--)
        if ((list->polys[i].attr & (ALL_IDS | 0x30u)) == (ALL_IDS | 0x30u))
            return 1;
    return 0;
}

static inline int32_t float_bits(const float *f)
{
    int32_t i;
    memcpy(&i, f, 4);
    return i;
}

/* The rows a polygon gets, as the DS and gpu3d.c have them, where GL gives it none: a polygon between two rows of pixel
 * centres is drawn on one all the same (made a pixel thick), and a row whose centre lies exactly on the upper edge is
 * the polygon's (GL's rule for such ties is the other way round in a picture stored bottom row first; the edge goes up
 * by a 128th of a pixel, two steps of the rasteriser). The stripes of the side-scrolling stages need both.
 * 0: `v` is good as it is; else the vertices go to `fixed`. */
static int fix_rows(const KhrG3dPolygon *p, const KhrG3dVertex *v, KhrG3dVertex *fixed, float scale)
{
    const float top = p->ymin * scale + 0.5f, height = (p->ymax - p->ymin) * scale;
    const float below = top - (float)(int)top; /* how far the edge is below the last centre above or on it, 0-1 */
    /* (compared as integers, which order as the numbers do: the Vita's CPU waits ~20 cycles for each comparison of floats) */
    const int32_t below_bits = float_bits(&below), height_bits = float_bits(&height);
    float f, up, bottom;
    int k;
    if ((below_bits << 1) == 0 || below_bits > 0x3f7f8000) { /* 0, or above 1 - 1/512: */ /* on a centre, or so little above that the rasteriser rounds it there */
        memcpy(fixed, v, sizeof *v * (size_t)p->count);
        for (k = 0; k < p->count; k++)
            if (v[k].y == p->ymin)
                fixed[k].y -= 1.0f / (128.0f * scale);
        return 1;
    }
    if (height_bits >= 0x3f800000 || height_bits <= 0) /* 1 or more, 0 or less */
        return 0;
    bottom = below + height;
    if (float_bits(&bottom) > 0x3f800000)
        return 0;
    f = 1.0f / height;
    up = p->ymin - 0.5f / scale;
    memcpy(fixed, v, sizeof *v * (size_t)p->count);
    for (k = 0; k < p->count; k++)
        fixed[k].y = up + (v[k].y - p->ymin) * f;
    return 1;
}

/* A back is drawn this much farther (z/w; a 64th of a step of the DS's 15-bit depth), so that a front at the same
 * depth passes GL_LESS over it. */
#define BACK_FARTHER (1.0f / 1048576.0f)

/* What lies along the DS screen's edges (khr_projection_to_edges) in the wider picture: the outer quarters moved out as they are, the
 * half between stretched to meet them. `c`: the columns on each side. */
static inline float edge_x(float x, float c)
{
    return x <= 64.0f ? x - c : x >= 192.0f ? x + c : x + (x - 128.0f) * c / 64.0f;
}

/* Screen x of a polygon of the HUD in widescreen (`hud` the columns drawn on each side; 0: not of the HUD; below 0: those of what
 * belongs at the edges). HUD_TO_LEFT, HUD_TO_RIGHT with it: a part of the HUD that goes with that edge (khr_hud.h). */
#define HUD_TO_LEFT 0x1000
#define HUD_TO_RIGHT 0x2000
static inline float hud_x(float x, int hud)
{
    if (hud >= HUD_TO_LEFT) {
        const int cols = hud & (HUD_TO_LEFT - 1);
        x += hud & HUD_TO_LEFT ? (float)-cols : (float)cols;
        hud = cols;
    }
    if (hud < 0) {
        x = edge_x(x, (float)-hud);
        hud = -hud;
    }
    return hud ? (x + (float)hud) * (float)W / (float)(W + 2 * hud) : x;
}

/* A polygon of the HUD drawn larger (khr_hudsize_polygon's `m`): its vertices just built, moved. */
static void hud_larger(struct KhrGl3dBuilt *t, int nv, int nq, const float m[4]);

#if HAVE_NEON
/* A vertex's two words of attributes: its colours (and a 0), its texture coordinates, 32 bits each. */
static inline uint32x4_t colors_wide(int32x2_t word)
{
    return vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_s32(word))));
}

static inline int32x2_t st_wide(int32x2_t word)
{
    return vget_high_s32(vmovl_s16(vreinterpret_s16_s32(word)));
}
#endif

static inline void add_vertex(GlVertex *o, const KhrG3dVertex *v, float alpha, int hud)
{
#if HAVE_NEON
    if (khr_g3d_neon) {
        const int32x2_t word = vld1_s32((const int32_t *)(const void *)&v->r); /* r g b 0, s t */
        vst1q_f32(&o->x, vld1q_f32(&v->x));
        vst1q_f32(&o->r, vsetq_lane_f32(alpha, vcvtq_f32_u32(colors_wide(word)), 3));
        vst1_f32(&o->s, vcvt_f32_s32(st_wide(word)));
        if (hud)
            o->x = hud_x(v->x, hud);
        return;
    }
#endif
    o->x = hud_x(v->x, hud);
    o->y = v->y;
    o->z = v->z;
    o->w = v->w;
    o->r = v->r;
    o->g = v->g;
    o->b = v->b;
    o->a = alpha;
    o->s = v->s;
    o->t = v->t;
}

/* Polygons of four or more vertices whose colours or texture coordinates are not one plane over the
 * screen (a texture mapped onto a trapezoid, a quad whose vertex colours do not fit a plane): the DS
 * interpolates along the left and right edges, then across each pixel row (both perspective-correct),
 * which a fan of triangles does not do; the system sectors' walls showed their texture shifted by up
 * to 20 texels. Such a polygon is cut into bands between its vertices' rows, and each band into rows
 * of at most BAND_ROWS pixels, with the cut vertices interpolated along the edges as the DS does: a
 * band's left and right edges are then single edges, and the fan's remaining error (bilinear against
 * linear across a band) shrinks with the band's height. Planar polygons (most) stay one fan. */
#define BAND_ROWS 2.0f
#define MAX_BAND_VERTS 4096 /* per polygon, beyond which it is drawn as a fan */


/* A vertex between two others: colours and coordinates of any value. */
typedef struct BandVertex {
    float x, y, z, w, r, g, b, s, t;
} BandVertex;

static int affine(const KhrG3dVertex *v, int n)
{
    /* every attribute over w, and 1/w, on the plane through the first three vertices (screen x, y) */
    const float x1 = v[1].x - v[0].x, y1 = v[1].y - v[0].y, x2 = v[2].x - v[0].x, y2 = v[2].y - v[0].y;
    const float det = x1 * y2 - x2 * y1;
    float iw[16], q[16], inv;
    int k, j;
    if (det == 0.0f || n > 16)
        return 0;
    inv = 1.0f / det;
    for (k = 0; k < n; k++)
        iw[k] = 1.0f / v[k].w;
    for (j = 0; j < 7; j++) {
        float a, b, tol;
        for (k = 0; k < n; k++) {
            const KhrG3dVertex *p = &v[k];
            q[k] = j == 0 ? iw[k] : (j == 1 ? p->s : j == 2 ? p->t : j == 3 ? p->r : j == 4 ? p->g : j == 5 ? p->b : 1.0f) * iw[k];
        }
        a = ((q[1] - q[0]) * y2 - (q[2] - q[0]) * y1) * inv;
        b = ((q[2] - q[0]) * x1 - (q[1] - q[0]) * x2) * inv;
        for (k = 3; k < n; k++) {
            const float plane = q[0] + a * (v[k].x - v[0].x) + b * (v[k].y - v[0].y);
            /* a 16th of a texel (s, t) or of a colour step, at this vertex's w */
            tol = (j == 0 ? 1e-4f : j <= 2 ? 1.0f : j <= 5 ? 1.0f / 16.0f : 1.0f / 512.0f) * iw[k];
            if (q[k] - plane > tol || plane - q[k] > tol)
                return 0;
        }
    }
    return 1;
}

/* The point of edge a-b at row y, interpolated as the DS does: 1/w and attributes over w linearly
 * in screen y, z linearly. */
static void edge_at(const KhrG3dVertex *a, const KhrG3dVertex *b, float y, BandVertex *o)
{
    const float f = b->y == a->y ? 0.0f : (y - a->y) / (b->y - a->y);
    const float ia = 1.0f / a->w, ib = 1.0f / b->w;
    const float iw = ia + (ib - ia) * f, w = 1.0f / iw;
#define PC(m) ((a->m * ia + (b->m * ib - a->m * ia) * f) * w)
    o->x = a->x + (b->x - a->x) * f;
    o->y = y;
    o->z = a->z + (b->z - a->z) * f;
    o->w = w;
    o->r = PC(r);
    o->g = PC(g);
    o->b = PC(b);
    o->s = PC(s);
    o->t = PC(t);
#undef PC
}

/* The polygon's left and right ends at row y (a convex polygon spans y). */
static BandVertex band_vertex(const KhrG3dVertex *v)
{
    const BandVertex o = {v->x, v->y, v->z, v->w, v->r, v->g, v->b, v->s, v->t};
    return o;
}

static void add_band_vertex(GlVertex *o, const BandVertex *v, float alpha, int hud)
{
    const GlVertex to = {hud_x(v->x, hud), v->y, v->z, v->w, v->r, v->g, v->b, alpha, v->s, v->t};
    *o = to;
}

static void section(const KhrG3dVertex *v, int n, float y, BandVertex *l, BandVertex *r)
{
    int k, found = 0;
    for (k = 0; k < n; k++) {
        const KhrG3dVertex *a = &v[k], *b = &v[(k + 1) % n];
        const float lo = a->y < b->y ? a->y : b->y, hi = a->y < b->y ? b->y : a->y;
        BandVertex p;
        if (y < lo || y > hi)
            continue;
        if (lo == hi)
            p = band_vertex(a);
        else
            edge_at(a, b, y, &p);
        if (!found || p.x < l->x)
            *l = p;
        if (!found || p.x > r->x)
            *r = p;
        if (lo == hi) {
            if (b->x < l->x)
                *l = band_vertex(b);
            if (b->x > r->x)
                *r = band_vertex(b);
        }
        found = 1;
    }
}

static int float_less(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/* The rows to cut at: every vertex's, and steps of BAND_ROWS between them. */
static int band_rows(const KhrG3dVertex *v, int n, float *ys, int max)
{
    float vy[16];
    int m = 0, k, c = 0;
    for (k = 0; k < n && k < 16; k++)
        vy[m++] = v[k].y;
    qsort(vy, (size_t)m, sizeof(float), float_less);
    for (k = 0; k < m; k++) {
        if (c > 0 && vy[k] == ys[c - 1])
            continue;
        if (c > 0) {
            const float from = ys[c - 1];
            const int steps = (int)((vy[k] - from) / BAND_ROWS);
            int s;
            for (s = 1; s <= steps && c < max - 1; s++)
                if (from + BAND_ROWS * (float)s < vy[k])
                    ys[c++] = from + BAND_ROWS * (float)s;
        }
        if (c < max)
            ys[c++] = vy[k];
    }
    return c;
}

static float band_ys[MAX_BAND_VERTS / 6 + 2];

/* Vertices a polygon needs drawn in bands (0: draw it as a fan). */
/* KHR_BAND: how polygons whose attributes are not one plane are drawn: 2 (default) by the quad program,
 * exactly; 1 in bands of BAND_ROWS rows (the earlier approximation); 0 as fans (as GL would) */
static int banding = -1;

/* 1: an edge that ends at the row gives its point there as a + (b - a) and w as 1 / (1 / w), which may be a unit
 * in the last place off the vertex: how the Linux build's frames have always been made, so they stay the same
 * to the pixel. The Vita takes the vertex itself (a fifth of this work less; of 147 play-test shots one pixel
 * differs). KHR_BAND_EXACT=0|1. */
#if defined(__vita__)
static int edge_ends = 0;
#else
static int edge_ends = 1;
#endif

static void band_mode(void)
{
    if (banding < 0) {
        if (getenv("KHR_BAND_EXACT"))
            edge_ends = atoi(getenv("KHR_BAND_EXACT"));
        banding = getenv("KHR_BAND") ? atoi(getenv("KHR_BAND")) : 2;
    }
}

static int band_count(const KhrG3dVertex *v, int n, int *rows)
{
    int c;
    band_mode();
    if (n < 4 || banding != 1 || affine(v, n))
        return 0;
    c = band_rows(v, n, band_ys, (int)(sizeof band_ys / sizeof band_ys[0]));
    *rows = c;
    return c < 2 || (c - 1) * 6 > MAX_BAND_VERTS ? 0 : (c - 1) * 6;
}

/* The quad program's vertices: a section's corner, and the left and right edges' values at its row. */
typedef struct QuadVertex {
    float x, y, z, w;
    float l0[4], l1[4], r0[4], r1[4]; /* x, 1/w, s/w, t/w; r/w, g/w, b/w, z */
    float alpha;
} QuadVertex;
/* Drawn indexed: each row's two corners once, six indices a section. */
#define MAX_QUAD_VERTS 65536

/* A list's vertices and batches as built for one draw (khr_gl3d_build). Its buffers are the C heap's, copied to GL
 * when drawn, or, where the host lends memory the GPU reads (khr_gl3d_stream_alloc), written straight there and
 * drawn from there without a copy: write-only memory (reads of it are very slow), which cannot grow. */
struct KhrGl3dBuilt {
    GlVertex *verts;
    QuadVertex *qverts;
    uint16_t *qindex;
    Batch *batches;
    int vert_capacity, qvert_capacity, qindex_capacity, batch_capacity;
    int lent;                /* the three buffers are the host's */
    void *resting[3];        /* the host's buffers of the draw before (the GPU may still read them): used next */
    int resting_capacity[3];
    int small;               /* they did not hold the last list (which needs nv, nq, nqi or more) */
    int nb, nv, nq, nqi;
    uint32_t serial;         /* the list's (0: nothing built) */
    int textures_on, cols;   /* what it was built for */
    uint32_t hud_look;       /* (KhrHudPlan) */
    float row_scale;
    int polygons;            /* of its list */
    uint32_t places;         /* a hash of its polygons' places (khr_gl3d_hash_places) */
    struct KhrGl3dBuilt *before; /* drawn just before it: the other half of its picture (khr_gl3d_between_end) */
};
static struct KhrGl3dBuilt own; /* what the draw builds for itself */

void *(*khr_gl3d_stream_alloc)(unsigned int size);
void (*khr_gl3d_stream_use)(unsigned int target, void *memory);
void (*khr_gl3d_stream_free)(void *memory);

#define MAX_BATCHES 8192

static int grow(void **p, int *capacity, int n, size_t size, int lent)
{
    if (n > *capacity) {
        int cap = *capacity ? *capacity : 1024;
        void *grown;
        if (lent)
            return 0;
        while (cap < n)
            cap *= 2;
        grown = realloc(*p, size * (size_t)cap);
        if (!grown)
            return 0;
        *p = grown;
        *capacity = cap;
    }
    return 1;
}

static inline int reserve(struct KhrGl3dBuilt *t, int n)
{
    return n <= t->vert_capacity || grow((void **)&t->verts, &t->vert_capacity, n, sizeof(GlVertex), t->lent);
}

static inline int reserve_quads(struct KhrGl3dBuilt *t, int verts, int indices)
{
    return verts <= MAX_QUAD_VERTS &&
           (verts <= t->qvert_capacity || grow((void **)&t->qverts, &t->qvert_capacity, verts, sizeof(QuadVertex), t->lent)) &&
           (indices <= t->qindex_capacity ||
            grow((void **)&t->qindex, &t->qindex_capacity, indices, sizeof(uint16_t), t->lent));
}

/* A vertex as the quad program interpolates it: an edge's values as they lie in a QuadVertex (x, 1/w and the
 * attributes over w, z), its place, alpha, and x and y as integers that order as they do (order_key: the Vita's
 * CPU waits ~20 cycles for each floating-point comparison). The arithmetic is the same in C and NEON,
 * operation for operation (none of these values is denormal, the one thing NEON would round otherwise):
 * khr_gl3d_bench_list compares the two. */
typedef struct Ow {
    float x, iw, s, t, r, g, b, z;
    float px, py, pz, pw;
    float a;
    int32_t kx, ky;
    int32_t unused;
} Ow;

static inline int32_t order_key(int32_t bits)
{
    return bits >= 0 ? bits : (bits << 1) == 0 ? 0 : bits ^ 0x7fffffff;
}

static inline void to_ow(const KhrG3dVertex *v, Ow *o)
{
    const float iw = 1.0f / v->w;
    o->kx = order_key(float_bits(&v->x));
    o->ky = order_key(float_bits(&v->y));
#if HAVE_NEON
    if (khr_g3d_neon) {
        const float32x4_t place = vld1q_f32(&v->x);
        const int32x2_t word = vld1_s32((const int32_t *)(const void *)&v->r); /* r g b 0, s t */
        vst1q_f32(&o->px, place);
        vst1q_f32(&o->r, vsetq_lane_f32(vgetq_lane_f32(place, 2), vmulq_n_f32(vcvtq_f32_u32(colors_wide(word)), iw), 3));
        vst1q_f32(&o->x, vcombine_f32(vset_lane_f32(iw, vget_low_f32(place), 1), vmul_n_f32(vcvt_f32_s32(st_wide(word)), iw)));
        o->a = 1.0f;
        return;
    }
#endif
    o->x = o->px = v->x;
    o->py = v->y;
    o->iw = iw;
    o->s = v->s * iw;
    o->t = v->t * iw;
    o->r = v->r * iw;
    o->g = v->g * iw;
    o->b = v->b * iw;
    o->z = o->pz = v->z;
    o->pw = v->w;
    o->a = 1.0f;
}

/* a 16th of a texel (s, t) or of a colour step, at the vertex's w */
#define TOL_IW 1e-4f
#define TOL_ST 1.0f
#define TOL_RGB (1.0f / 16.0f)
#define TOL_A (1.0f / 512.0f)

/* Whether every value over w, and 1/w, lies on the plane through the first three vertices (as affine()). */
static int affine_ow(const Ow *v, int n)
{
    const float x1 = v[1].x - v[0].x, y1 = v[1].py - v[0].py, x2 = v[2].x - v[0].x, y2 = v[2].py - v[0].py;
    const float det = x1 * y2 - x2 * y1;
    static const float tolerance[7] = {TOL_IW, TOL_ST, TOL_ST, TOL_RGB, TOL_RGB, TOL_RGB, TOL_A};
    float q[16][7], inv;
    int k, j;
    if ((float_bits(&det) << 1) == 0)
        return 0;
    inv = 1.0f / det;
#if HAVE_NEON
    if (khr_g3d_neon) {
        /* {r g b a} and {1/w s t -} over w, all at once */
        static const float tol0[4] = {TOL_RGB, TOL_RGB, TOL_RGB, TOL_A}, tol1[4] = {TOL_IW, TOL_ST, TOL_ST, TOL_ST};
#define RGBA(o) vsetq_lane_f32((o)->a * (o)->iw, vld1q_f32(&(o)->r), 3)
#define IST(o) vcombine_f32(vld1_f32(&(o)->iw), vdup_n_f32((o)->t))
        const float32x4_t p0 = RGBA(&v[0]), p1 = IST(&v[0]);
        const float32x4_t d1p = vsubq_f32(RGBA(&v[1]), p0), d2p = vsubq_f32(RGBA(&v[2]), p0);
        const float32x4_t d1q = vsubq_f32(IST(&v[1]), p1), d2q = vsubq_f32(IST(&v[2]), p1);
        const float32x4_t ap = vmulq_n_f32(vsubq_f32(vmulq_n_f32(d1p, y2), vmulq_n_f32(d2p, y1)), inv);
        const float32x4_t aq = vmulq_n_f32(vsubq_f32(vmulq_n_f32(d1q, y2), vmulq_n_f32(d2q, y1)), inv);
        const float32x4_t bp = vmulq_n_f32(vsubq_f32(vmulq_n_f32(d2p, x1), vmulq_n_f32(d1p, x2)), inv);
        const float32x4_t bq = vmulq_n_f32(vsubq_f32(vmulq_n_f32(d2q, x1), vmulq_n_f32(d1q, x2)), inv);
        for (k = 3; k < n; k++) {
            const float dx = v[k].x - v[0].x, dy = v[k].py - v[0].py;
            const float32x4_t offp = vsubq_f32(
                RGBA(&v[k]), vaddq_f32(vaddq_f32(p0, vmulq_n_f32(ap, dx)), vmulq_n_f32(bp, dy)));
            const float32x4_t offq = vsubq_f32(
                IST(&v[k]), vaddq_f32(vaddq_f32(p1, vmulq_n_f32(aq, dx)), vmulq_n_f32(bq, dy)));
            const uint32x4_t beyond = vorrq_u32(vcagtq_f32(offp, vmulq_n_f32(vld1q_f32(tol0), v[k].iw)),
                                                vcagtq_f32(offq, vmulq_n_f32(vld1q_f32(tol1), v[k].iw)));
            const uint32x2_t any = vorr_u32(vget_low_u32(beyond), vget_high_u32(beyond));
            if (vget_lane_u32(any, 0) | vget_lane_u32(any, 1))
                return 0;
        }
#undef RGBA
#undef IST
        return 1;
    }
#endif
    for (k = 0; k < n; k++) {
        q[k][0] = v[k].iw;
        q[k][1] = v[k].s;
        q[k][2] = v[k].t;
        q[k][3] = v[k].r;
        q[k][4] = v[k].g;
        q[k][5] = v[k].b;
        q[k][6] = v[k].a * v[k].iw;
    }
    for (j = 0; j < 7; j++) {
        const float d1 = q[1][j] - q[0][j], d2 = q[2][j] - q[0][j];
        const float a = (d1 * y2 - d2 * y1) * inv;
        const float b = (d2 * x1 - d1 * x2) * inv;
        for (k = 3; k < n; k++) {
            const float off = q[k][j] - (q[0][j] + a * (v[k].x - v[0].x) + b * (v[k].py - v[0].py));
            const float tol = tolerance[j] * v[k].iw;
            if (off > tol || -off > tol)
                return 0;
        }
    }
    return 1;
}

/* `o` = the point `f` along the edge a-b: everything linear along the edge. */
static inline void ow_between(const Ow *a, const Ow *b, float f, Ow *o)
{
#if HAVE_NEON
    if (khr_g3d_neon) {
        const float32x4_t a0 = vld1q_f32(&a->x), a1 = vld1q_f32(&a->r);
        const float32x4_t p0 = vaddq_f32(a0, vmulq_n_f32(vsubq_f32(vld1q_f32(&b->x), a0), f));
        const float32x4_t p1 = vaddq_f32(a1, vmulq_n_f32(vsubq_f32(vld1q_f32(&b->r), a1), f));
        vst1q_f32(&o->x, p0);
        vst1q_f32(&o->r, p1);
        vst1q_lane_f32(&o->px, p0, 0);
        vst1q_lane_f32(&o->pz, p1, 3);
        o->pw = 1.0f / vgetq_lane_f32(p0, 1);
    } else
#endif
    {
#define L(m) o->m = a->m + (b->m - a->m) * f
        L(x);
        L(iw);
        L(s);
        L(t);
        L(r);
        L(g);
        L(b);
        L(z);
#undef L
        o->px = o->x;
        o->pz = o->z;
        o->pw = 1.0f / o->iw;
    }
    o->py = a->py + (b->py - a->py) * f;
    o->a = a->a + (b->a - a->a) * f;
    {
        const float x = a->x + (b->x - a->x) * f; /* as above; not read back from what NEON just stored */
        o->kx = order_key(float_bits(&x));
    }
}

/* The polygon's left and right ends at the row of its vertex `at` (as section(), in Ow form: every edge that
 * reaches the row gives its point there). `work`: room for the edges' points. */
static inline void section_ow(const Ow *v, int n, const Ow *at, Ow *work, const Ow **left, const Ow **right)
{
    const Ow *l = NULL, *r = NULL;
    const int32_t key = at->ky;
    int k;
    for (k = 0; k < n; k++) {
        const Ow *a = &v[k], *b = &v[k + 1 < n ? k + 1 : 0], *p = a;
        if (a->ky != key) {
            if (b->ky == key && !edge_ends)
                continue; /* the vertex itself comes next */
            if (b->ky == key)
                ow_between(a, b, 1.0f, work);
            else if ((a->ky < key) == (b->ky < key))
                continue;
            else
                ow_between(a, b, (at->py - a->py) / (b->py - a->py), work);
            p = work++;
        }
        if (!l) {
            l = r = p;
        } else {
            if (p->kx < l->kx)
                l = p;
            if (p->kx > r->kx)
                r = p;
        }
        if (a->ky == key && b->ky == key) {
            if (b->kx < l->kx)
                l = b;
            if (b->kx > r->kx)
                r = b;
        }
    }
    *left = l;
    *right = r;
}

/* section_ow for all four rows of a quad whose vertices lie on rows of their own (`row` its vertices from the top; most
 * are): the top and the bottom are one vertex, and at each row between, the other end is on the one edge that passes it.
 * 0: a quad that turns back on itself (or with KHR_BAND_EXACT), nothing done. */
static inline int quad_sections(const Ow *v, const uint8_t *row, Ow *work, const Ow **left, const Ow **right)
{
    const int top = row[0], bottom = row[3];
    int j;
    if (edge_ends || ((row[1] - top) & 3) == 2 || ((bottom - row[2]) & 3) == 2)
        return 0;
    left[0] = right[0] = &v[top];
    left[3] = right[3] = &v[bottom];
    for (j = 1; j < 3; j++) {
        const int end = j == 1 ? top : bottom, at = row[j], other = (2 * end - at) & 3;
        const int from = other == ((end + 1) & 3) ? end : other; /* the edge, the way round the quad goes */
        const Ow *a = &v[from], *b = &v[(from + 1) & 3], *p = &v[at], *q = work++;
        ow_between(a, b, (p->py - a->py) / (b->py - a->py), (Ow *)q);
        if (p->kx == q->kx)
            left[j] = right[j] = at < from ? p : q;
        else if (p->kx < q->kx)
            left[j] = p, right[j] = q;
        else
            left[j] = q, right[j] = p;
    }
    return 1;
}

/* How many bands a section (between rows l0-r0 and l1-r1) is cut into for its depth. The quad program finds the
 * colours by edge and row, but GL's depth test takes the depth from the section's two triangles: where its four
 * corners are not on one plane (Sora's clothes), that is off by up to a quarter of the fourth corner's distance from
 * the others' plane, and what lies close on it (his belt chain) went under. n bands make it n times less. */
#define TWIST_STEP 4.0f /* left alone: steps of the DS's 15-bit depth */
static inline int twist_bands(const Ow *l0, const Ow *r0, const Ow *l1, const Ow *r1)
{
    const float span = r0->x - l0->x, h = l1->py - l0->py;
    float off;
    int n, most;
    if (float_bits(&span) < 0x3f800000 || float_bits(&h) < 0x40000000) /* under 1, under 2 (as integers: see fix_rows) */
        return 1;
    off = l1->z - r1->z + (r0->z - l0->z) * ((r1->x - l1->x) / span);
    if ((float_bits(&off) & 0x7fffffff) < 0x3a800000) /* under 1/1024: one band */
        return 1;
    n = (int)(fabsf(off) * (16384.0f / 4.0f) / TWIST_STEP) + 1;
    most = (int)h < 16 ? (int)h : 16;
    return n < most ? n : most;
}

/* A row's two corners: their places and the left and right edges' values there. */
static inline void quad_row(QuadVertex *lc, const Ow *l, const Ow *r, float alpha, int hud)
{
    QuadVertex *rc = lc + 1;
#if HAVE_NEON
    if (khr_g3d_neon) {
        const float32x4_t l0 = vld1q_f32(&l->x), l1 = vld1q_f32(&l->r), r0 = vld1q_f32(&r->x), r1 = vld1q_f32(&r->r);
        vst1q_f32(&lc->x, vld1q_f32(&l->px));
        vst1q_f32(lc->l0, l0);
        vst1q_f32(lc->l1, l1);
        vst1q_f32(lc->r0, r0);
        vst1q_f32(lc->r1, r1);
        lc->alpha = alpha * l->a;
        vst1q_f32(&rc->x, vld1q_f32(&r->px));
        vst1q_f32(rc->l0, l0);
        vst1q_f32(rc->l1, l1);
        vst1q_f32(rc->r0, r0);
        vst1q_f32(rc->r1, r1);
        rc->alpha = alpha * r->a;
    } else
#endif
    {
        memcpy(&lc->x, &l->px, 4 * sizeof(float));
        memcpy(&rc->x, &r->px, 4 * sizeof(float));
        memcpy(lc->l0, &l->x, 8 * sizeof(float));
        memcpy(lc->r0, &r->x, 8 * sizeof(float));
        memcpy(rc->l0, lc->l0, 16 * sizeof(float));
        lc->alpha = alpha * l->a;
        rc->alpha = alpha * r->a;
    }
    if (hud) {
        lc->x = lc->l0[0] = rc->l0[0] = hud_x(l->x, hud);
        rc->x = lc->r0[0] = rc->r0[0] = hud_x(r->x, hud);
    }
}

/* A row whose two corners are one and the same (most quads begin and end in a vertex): that corner once. */
static inline void quad_point(QuadVertex *o, const Ow *v, float alpha, int hud)
{
#if HAVE_NEON
    if (khr_g3d_neon) {
        const float32x4_t v0 = vld1q_f32(&v->x), v1 = vld1q_f32(&v->r);
        vst1q_f32(&o->x, vld1q_f32(&v->px));
        vst1q_f32(o->l0, v0);
        vst1q_f32(o->l1, v1);
        vst1q_f32(o->r0, v0);
        vst1q_f32(o->r1, v1);
    } else
#endif
    {
        memcpy(&o->x, &v->px, 4 * sizeof(float));
        memcpy(o->l0, &v->x, 8 * sizeof(float));
        memcpy(o->r0, &v->x, 8 * sizeof(float));
    }
    o->alpha = alpha * v->a;
    if (hud)
        o->x = o->l0[0] = o->r0[0] = hud_x(v->x, hud);
}

/* The rows a polygon's sections run between: a vertex of each different row, from the top. */
static inline int vertex_rows(const Ow *v, int n, uint8_t *at)
{
    int m = 0, k, j;
    for (k = 0; k < n; k++) {
        const int32_t y = v[k].ky;
        for (j = m; j > 0 && v[at[j - 1]].ky > y; j--)
            ;
        if (j > 0 && v[at[j - 1]].ky == y)
            continue;
        if (j < m)
            memmove(at + j + 1, at + j, (size_t)(m - j));
        at[j] = (uint8_t)k;
        m++;
    }
    return m;
}

static const uint8_t *cur_io; /* the rendering registers of the list being drawn */

/* The GL state the batches share, as last set: a call that would change nothing is left out (each costs
 * the Vita's CPU, and a field draws ~260 batches). Forgotten at each list's start. */
static struct {
    int valid;
    int marked; /* a translucent or shadow batch was drawn in this list */
    GLuint texture;
    GLenum depth_func;
    int color, depth_write, blend, stencil;
    GLuint stencil_mask;
    GLenum stencil_func, stencil_pass, stencil_zfail;
    GLint stencil_ref;
    GLuint stencil_read;
} gs;

static void set_color(int on)
{
    if (gs.color != on)
        glColorMask((GLboolean)on, (GLboolean)on, (GLboolean)on, (GLboolean)on);
    gs.color = on;
}

static void set_depth_write(int on)
{
    if (gs.depth_write != on)
        glDepthMask((GLboolean)on);
    gs.depth_write = on;
}

static void set_blend(int on)
{
    if (gs.blend != on) {
        if (on)
            glEnable(GL_BLEND);
        else
            glDisable(GL_BLEND);
    }
    gs.blend = on;
}

static void set_stencil(int on)
{
    if (gs.stencil != on) {
        if (on)
            glEnable(GL_STENCIL_TEST);
        else
            glDisable(GL_STENCIL_TEST);
    }
    gs.stencil = on;
}

static void set_stencil_how(GLuint mask, GLenum func, GLint ref, GLuint read, GLenum zfail, GLenum pass)
{
    if (!gs.valid || gs.stencil_mask != mask)
        glStencilMask(mask);
    if (!gs.valid || gs.stencil_func != func || gs.stencil_ref != ref || gs.stencil_read != read)
        glStencilFunc(func, ref, read);
    if (!gs.valid || gs.stencil_zfail != zfail || gs.stencil_pass != pass)
        glStencilOp(GL_KEEP, zfail, pass);
    gs.stencil_mask = mask;
    gs.stencil_func = func;
    gs.stencil_ref = ref;
    gs.stencil_read = read;
    gs.stencil_zfail = zfail;
    gs.stencil_pass = pass;
    gs.valid = 1;
}

static void forget_state(void)
{
    memset(&gs, 0, sizeof gs);
    gs.color = gs.depth_write = gs.blend = gs.stencil = -1;
}

static Texture *batch_texture(const Batch *b, const KhrVramPages *vram)
{
    Texture *t;
    if (!b->textured)
        return NULL;
    khr_prof_begin(KHR_PROF_TEXTURES);
    t = prepared ? prepared_find(b->tex, b->pltt) : NULL;
    if (!t) {
        t = texture_for(vram, b->tex, b->pltt);
        gs.texture = 0; /* it may have bound others */
    }
    khr_prof_end(KHR_PROF_TEXTURES);
    return t;
}

/* A batch, or a part of it (`part`): a translucent polygon's pixels of alpha 31 are opaque ones to the DS (they write
 * depth, cover pixels of its own ID and belong to no translucent ID); PART_OPAQUE draws those alone, as an opaque
 * batch, and PART_REST after it finds their depth there and leaves them. `ref`: the alpha test's. */
enum { PART_REST, PART_OPAQUE };

/* The parts a batch is drawn in: 1 << PART_*. An opaque polygon's batch is all PART_OPAQUE. */
static int batch_parts(const Batch *b, const Texture *t)
{
    const unsigned mode = (b->attr_bits >> 4) & 3;
    const int by_texel = t && mode != 1; /* a decal's alpha is its polygon's */
    int parts;
    if (!b->translucent && mode != 3)
        return 1 << PART_OPAQUE;
    if (mode == 3 || !(like_ds & DS_OPAQUE_TEXELS))
        return 1 << PART_REST;
    parts = (b->full && (!by_texel || t->full) ? 1 << PART_OPAQUE : 0) |
            (b->partial || (by_texel && t->partial) ? 1 << PART_REST : 0);
    return parts ? parts : 1 << PART_REST;
}

static void draw_batch(const Batch *b, Texture *t, uint32_t disp3dcnt, int part, float ref)
{
    const unsigned mode = (b->attr_bits >> 4) & 3;
    const unsigned id = (b->attr_bits >> 24) & 63;
    const GLenum depth_func = (b->attr_bits & 0x4000) ? GL_LEQUAL : GL_LESS;
    float sscale = 0, tscale = 0, fog[4] = {0, 0, 0, 0};
    GLuint name = white_tex;
    if (b->count == 0)
        return;
    if (t) {
        name = t->name;
        if (gs.texture != name)
            glBindTexture(GL_TEXTURE_2D, name);
        gs.texture = name;
        if (t->wrap != ((b->tex >> 16) & 15) + 1) {
            t->wrap = ((b->tex >> 16) & 15) + 1;
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap_mode((b->tex >> 16) & 1, (b->tex >> 18) & 1));
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap_mode((b->tex >> 17) & 1, (b->tex >> 19) & 1));
        }
        sscale = 1.0f / (16.0f * (float)t->width);
        tscale = 1.0f / (16.0f * (float)t->height);
    } else {
        if (gs.texture != name)
            glBindTexture(GL_TEXTURE_2D, name);
        gs.texture = name;
    }
    if (cur->u_st_scale >= 0 && (!cur->known || cur->st_scale[0] != sscale || cur->st_scale[1] != tscale))
        glUniform2f(cur->u_st_scale, sscale, tscale);
    if (cur->u_textured >= 0 && (!cur->known || cur->textured != (b->textured ? 1.0f : 0.0f)))
        glUniform1f(cur->u_textured, b->textured ? 1.0f : 0.0f);
    if (cur->u_mode >= 0 && (!cur->known || cur->mode != (float)mode))
        glUniform1f(cur->u_mode, (float)mode);
    if ((disp3dcnt & 0x80) && (b->attr_bits & 0x8000)) {
        fog[0] = (float)((cur_io[0x35c] | cur_io[0x35d] << 8) & 0x7fff);
        fog[1] = (float)(0x400 >> ((disp3dcnt >> 8) & 15));
        fog[2] = 1.0f;
        fog[3] = (disp3dcnt & 0x40) ? 1.0f : 0.0f;
    }
    if (cur->u_fog >= 0 && (!cur->known || memcmp(cur->fog, fog, sizeof fog) != 0))
        glUniform4f(cur->u_fog, fog[0], fog[1], fog[2], fog[3]);
    if (part == PART_OPAQUE && b->translucent && ref < 30.0f && (b->partial || (t && t->partial)))
        ref = 30.0f;
    if (cur->u_alpharef >= 0 && (!cur->known || cur->alpharef != ref))
        glUniform1f(cur->u_alpharef, ref);
    cur->alpharef = ref;
    cur->st_scale[0] = sscale;
    cur->st_scale[1] = tscale;
    cur->textured = b->textured ? 1.0f : 0.0f;
    cur->mode = (float)mode;
    memcpy(cur->fog, fog, sizeof fog);
    cur->known = !simple;
    if (gs.depth_func != depth_func)
        glDepthFunc(depth_func);
    gs.depth_func = depth_func;
    gs.marked |= mode == 3 || part == PART_REST;
    if (mode == 3 && has_stencil) {
        set_stencil(1);
        if (id == 0) { /* the mask: where the volume's face is behind what is drawn */
            set_color(0);
            set_depth_write(0);
            set_blend(0);
            set_stencil_how(0x80, GL_ALWAYS, 0x80, 0x80, GL_REPLACE, GL_KEEP);
        } else { /* the shadow: where the mask is, and its depth test passes; the mark is used up */
            set_color(1);
            set_depth_write((b->attr_bits & 0x800) != 0);
            set_blend((disp3dcnt & 8) != 0);
            /* bit 6: a pixel of ID 63, translucent (63 + 1) or opaque (0x7f), which its shadows leave alone */
            set_stencil_how(0x80, GL_EQUAL, 0x80, (like_ds & DS_OWN_SHADOW) && id == 63 ? 0xc0 : 0x80, GL_KEEP, GL_ZERO);
        }
    } else if (part == PART_REST) {
        set_color(1);
        set_depth_write((b->attr_bits & 0x800) != 0);
        set_blend((disp3dcnt & 8) != 0);
        if (has_stencil) { /* not over a translucent pixel of its own ID */
            set_stencil(1);
            set_stencil_how(0x7f, GL_NOTEQUAL, (GLint)(id + 1), 0x7f, GL_KEEP, GL_REPLACE);
        }
    } else {
        set_color(1);
        set_depth_write(1);
        set_blend(0);
        if (has_stencil && id == 63 && (like_ds & DS_OWN_SHADOW)) { /* no shadow of ID 63 falls on it */
            gs.marked = 1;
            set_stencil(1);
            set_stencil_how(0x7f, GL_ALWAYS, 0x7f, 0x7f, GL_KEEP, GL_REPLACE);
        } else if (has_stencil && !gs.marked) { /* nothing has marked the stencil yet: it is 0 as the opaque would make it */
            set_stencil(0);
        } else if (has_stencil) { /* an opaque pixel is no translucent polygon's */
            set_stencil(1);
            set_stencil_how(0x7f, GL_ALWAYS, 0, 0x7f, GL_KEEP, GL_REPLACE);
        }
    }
    if (b->wire && want_w)
        glLineWidth(row_scale); /* as thick as the DS's */
    if (b->quad)
        glDrawElements(GL_TRIANGLES, b->count, GL_UNSIGNED_SHORT, (void *)(sizeof(uint16_t) * (size_t)b->first));
    else
        glDrawArrays(b->wire ? GL_LINES : GL_TRIANGLES, b->first, b->count);
    if (b->wire && want_w)
        glLineWidth(1.0f);
}

static uint16_t io16(const uint8_t *io, uint32_t off)
{
    return (uint16_t)(io[off] | io[off + 1] << 8);
}

static void tables(const uint8_t *io)
{
    static int mixed; /* the fog's table read between its entries (the lean programs) */
    uint8_t toon[32 * 4], fog[32 * 4];
    int i;
    for (i = 0; i < 32; i++) {
        const uint16_t c = io16(io, 0x380 + 2 * (uint32_t)i);
        const int r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
        toon[i * 4 + 0] = (uint8_t)((r ? r * 2 + 1 : 0) * 255 / 63);
        toon[i * 4 + 1] = (uint8_t)((g ? g * 2 + 1 : 0) * 255 / 63);
        toon[i * 4 + 2] = (uint8_t)((b ? b * 2 + 1 : 0) * 255 / 63);
        toon[i * 4 + 3] = 255;
        fog[i * 4 + 0] = fog[i * 4 + 1] = fog[i * 4 + 2] = (uint8_t)(io[0x360 + i] & 0x7f);
        fog[i * 4 + 3] = 255;
    }
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, toon_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, toon);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, fog_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, fog);
    if (mixed != (want_w && lean_state == 1)) {
        mixed = !mixed;
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mixed ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mixed ? GL_LINEAR : GL_NEAREST);
    }
    glActiveTexture(GL_TEXTURE0);
}

static int expand5(int c)
{
    return c ? c * 2 + 1 : 0;
}

int khr_gl3d_hash_places;

/* What a build of a list's vertices goes by, the same for all its polygons. */
typedef struct Build {
    struct KhrGl3dBuilt *t;
    int textures_on, cols, shadows;
    const KhrHudPlan *plan;
    float scale;
    /* the last polygon's material, and what follows from it: hundreds of polygons come with the same one after the other.
     * known: the last batch is of it (not yet when a polygon was left out for want of room) */
    int known;
    uint32_t attr, tex, pltt, translucent;
    uint32_t attr_bits;
    int wire, textured, front; /* front: a back of it is drawn a little farther (DS_FRONT_WINS) */
    float alpha;
} Build;

static void build_material(Build *how, const KhrG3dPolygon *p)
{
    const unsigned alpha = (p->attr >> 16) & 31;
    how->known = 0;
    how->attr = p->attr;
    how->tex = p->tex;
    how->pltt = p->pltt;
    how->translucent = p->translucent;
    how->attr_bits = batch_attr(p, how->shadows);
    how->wire = alpha == 0;
    how->alpha = (float)alpha;
    how->textured = how->textures_on && ((p->tex >> 26) & 7) != 0;
    how->front = (like_ds & DS_FRONT_WINS) && (alpha == 31 || alpha == 0) && (p->attr & 0x30) != 0x30;
}

/* A polygon's vertices, a run of polygons drawn alike in one batch: into verts (fans, bands, lines) and qverts/qindex (the
 * quad program), the batches into batches[]. CPU only, no GL, nothing shared but `t` (a thread of its own may do it). 0 when
 * `t` has no room (lent memory), -1 when there are too many batches (the rest of the list is left out). */
static inline int build_polygon(Build *how, const KhrG3dPolygon *p, const KhrG3dVertex *v)
{
    struct KhrGl3dBuilt *t = how->t;
    const int cols = how->cols, same = how->known && how->attr == p->attr && how->tex == p->tex && how->pltt == p->pltt && how->translucent == p->translucent;
    const float scale = how->scale;
    Ow ow[16], work[2][16];
    KhrG3dVertex fixed[16];
    uint8_t row_at[17];
    int k, wire, rows = 0, banded, need, quad = 0, hud, larger = 0;
    const int nv0 = t->nv, nq0 = t->nq;
    float alpha, place[4];
    Batch *b;
    if (khr_gl3d_hash_places)
        for (k = 0; k < p->count; k++)
            t->places = ((t->places ^ (uint32_t)float_bits(&v[k].x)) * 16777619u ^ (uint32_t)float_bits(&v[k].y)) * 16777619u;
    if (p->flags & KHR_G3D_BEYOND_DS)
        return 1; /* the DS's RAM would not have held it */
    if (p->count < 3 && (p->attr & (31u << 16)) != 0)
        return 1; /* lines and dots: not drawn (approximated) */
    if (!same)
        build_material(how, p);
    wire = how->wire;
    alpha = how->alpha;
    if (p->count <= 16) {
        if ((like_ds & DS_ROWS) && !wire && fix_rows(p, v, fixed, scale))
            v = fixed;
        if (how->front && khr_g3d_back_facing(p, v)) {
            if (v != fixed)
                memcpy(fixed, v, sizeof *v * (size_t)p->count);
            for (k = 0; k < p->count; k++)
                fixed[k].z += BACK_FARTHER;
            v = fixed;
        }
    }
    banded = wire ? 0 : band_count(v, p->count, &rows);
    if (!wire && banding == 2 && p->count >= 4 && p->count <= 16) {
        for (k = 0; k < p->count; k++)
            to_ow(&v[k], &ow[k]);
        if (!affine_ow(ow, p->count)) {
            rows = vertex_rows(ow, p->count, row_at);
            for (k = 0; k < p->count && edge_ends; k++)
                ow[k].pw = 1.0f / ow[k].iw;
            quad = rows >= 2;
        }
    }
    need = wire ? 2 * p->count : quad ? 6 * (rows - 1) : banded ? banded : 3 * (p->count - 2);
    if (need <= 0)
        return 1;
    if (!(quad ? reserve_quads(t, t->nq + 2 * rows, t->nqi + need) : reserve(t, t->nv + need))) {
        if (t->lent) { /* larger ones are lent next (at least twice these) */
            t->small = 1;
            t->nv = 2 * t->vert_capacity;
            t->nq = 2 * t->qvert_capacity;
            t->nqi = 2 * t->qindex_capacity;
            return 0;
        }
        return 1;
    }
    b = t->nb > 0 ? &t->batches[t->nb - 1] : NULL;
    if (!same || !b || b->quad != quad) {
        const int textured = how->textured;
        if (!b || b->quad != quad || b->wire != wire || b->textured != textured || b->translucent != p->translucent ||
            b->attr_bits != how->attr_bits || (textured && (b->tex != p->tex || b->pltt != p->pltt))) {
            if (t->nb == MAX_BATCHES || (t->nb >= t->batch_capacity && !grow((void **)&t->batches, &t->batch_capacity, t->nb + 1,
                                                                       sizeof(Batch), 0)))
                return -1;
            b = &t->batches[t->nb++];
            b->tex = p->tex;
            b->pltt = p->pltt;
            b->attr_bits = how->attr_bits;
            b->full = b->partial = 0;
            b->translucent = p->translucent;
            b->wire = wire;
            b->textured = textured;
            b->quad = quad;
            b->first = quad ? t->nqi : t->nv;
            b->count = 0;
        }
        b->full |= wire || (p->attr >> 16 & 31) == 31;
        b->partial |= !wire && (p->attr >> 16 & 31) != 31;
        how->known = 1;
    }
    /* widescreen: a polygon drawn with an orthographic projection (the same w at every vertex, 1.0 or
     * the 1024.0 the game's HUD uses: its screen-space 3D, e.g. the command deck's backings) stays at
     * its DS place in the middle, unstretched */
    {
        const int32_t w = float_bits(&v[0].w);
        hud = w == 0x45800000 || w == 0x4a800000 ? cols : w == 0x45800800 ? -cols : 0; /* 4096.0f, 4194304.0f; 4097.0f */
        for (k = 1; k < p->count && hud; k++)
            if (float_bits(&v[k].w) != w)
                hud = 0;
        if (hud && w == 0x4a800000 && how->plan->on) {
            float x0 = v[0].x, x1 = x0, y0 = v[0].y, y1 = y0;
            int to;
            for (k = 1; k < p->count; k++) {
                x0 = v[k].x < x0 ? v[k].x : x0;
                x1 = v[k].x > x1 ? v[k].x : x1;
                y0 = v[k].y < y0 ? v[k].y : y0;
                y1 = v[k].y > y1 ? v[k].y : y1;
            }
            to = khr_hud_polygon(how->plan, x0, y0, x1, y1, ((p->tex >> 26) & 7) != 0);
            hud |= to == KHR_HUD_LEFT ? HUD_TO_LEFT : to == KHR_HUD_RIGHT ? HUD_TO_RIGHT : 0;
            larger = how->plan->size.n && khr_hudsize_polygon(how->plan, to, (y0 + y1) / 2, place);
        }
    }
    if (quad) {
        const Ow *l, *r, *above_l = NULL, *above_r = NULL;
        int tl = 0, tr = 0; /* the row above's corners in qverts; the same where it is a point */
        for (k = 0; k < 6; k++)
            __builtin_prefetch((const char *)&t->qverts[t->nq + 2 * rows] + 32 * k, 1);
        const Ow *lefts[4], *rights[4];
        const int known = rows == 4 && p->count == 4 && quad_sections(ow, row_at, work[0], lefts, rights);
        for (k = 0; k < rows; k++) {
            int bands = 1, j;
            if (known) {
                l = lefts[k];
                r = rights[k];
            } else {
                section_ow(ow, p->count, &ow[row_at[k]], work[k & 1], &l, &r);
            }
            if (k > 0 && (like_ds & DS_TWISTED)) {
                bands = twist_bands(above_l, above_r, l, r);
                if (bands > 1 && !reserve_quads(t, t->nq + 2 * (rows - k + bands), t->nqi + 6 * (rows - k + bands)))
                    bands = 1;
            }
            for (j = 1; j <= bands; j++) {
                const int bl = t->nq, br = j == bands && l == r ? bl : bl + 1;
                if (j < bands) {
                    Ow between_l, between_r;
                    ow_between(above_l, l, (float)j / (float)bands, &between_l);
                    ow_between(above_r, r, (float)j / (float)bands, &between_r);
                    quad_row(&t->qverts[bl], &between_l, &between_r, alpha, hud);
                } else if (bl == br) {
                    quad_point(&t->qverts[bl], l, alpha, hud);
                } else {
                    quad_row(&t->qverts[bl], l, r, alpha, hud);
                }
                t->nq = br + 1;
                if (k > 0) { /* the section above this row in two triangles, or the one that is left where an end of it is a point */
                    uint16_t *to = &t->qindex[t->nqi];
                    if (tl != tr) {
                        to[0] = (uint16_t)tl;
                        to[1] = (uint16_t)tr;
                        to[2] = (uint16_t)br;
                        to += 3;
                    }
                    if (bl != br) {
                        to[0] = (uint16_t)tl;
                        to[1] = (uint16_t)br;
                        to[2] = (uint16_t)bl;
                        to += 3;
                    }
                    t->nqi = (int)(to - t->qindex);
                }
                tl = bl;
                tr = br;
            }
            above_l = l;
            above_r = r;
        }
    } else if (wire) {
        for (k = 0; k < p->count; k++) {
            add_vertex(&t->verts[t->nv++], &v[k], 31.0f, hud);
            add_vertex(&t->verts[t->nv++], &v[(k + 1) % p->count], 31.0f, hud);
        }
    } else if (banded) {
        BandVertex l0, r0, l1, r1;
        section(v, p->count, band_ys[0], &l0, &r0);
        for (k = 1; k < rows; k++) {
            section(v, p->count, band_ys[k], &l1, &r1);
            add_band_vertex(&t->verts[t->nv++], &l0, alpha, hud);
            add_band_vertex(&t->verts[t->nv++], &r0, alpha, hud);
            add_band_vertex(&t->verts[t->nv++], &r1, alpha, hud);
            add_band_vertex(&t->verts[t->nv++], &l0, alpha, hud);
            add_band_vertex(&t->verts[t->nv++], &r1, alpha, hud);
            add_band_vertex(&t->verts[t->nv++], &l1, alpha, hud);
            l0 = l1;
            r0 = r1;
        }
    } else {
        for (k = 1; k + 1 < p->count; k++) {
            add_vertex(&t->verts[t->nv++], &v[0], alpha, hud);
            add_vertex(&t->verts[t->nv++], &v[k], alpha, hud);
            add_vertex(&t->verts[t->nv++], &v[k + 1], alpha, hud);
        }
    }
    if (larger)
        hud_larger(t, nv0, nq0, place);
    b->count = (quad ? t->nqi : t->nv) - b->first;
    if (banded || quad)
        khr_prof_count(KHR_COUNT_BANDED, 1);
    return 1;
}

static void hud_larger(struct KhrGl3dBuilt *t, int nv, int nq, const float m[4])
{
    for (; nv < t->nv; nv++) {
        t->verts[nv].x = t->verts[nv].x * m[0] + m[1];
        t->verts[nv].y = t->verts[nv].y * m[2] + m[3];
    }
    for (; nq < t->nq; nq++) {
        QuadVertex *q = &t->qverts[nq];
        q->x = q->x * m[0] + m[1];
        q->y = q->y * m[2] + m[3];
        q->l0[0] = q->l0[0] * m[0] + m[1];
        q->r0[0] = q->r0[0] * m[0] + m[1];
    }
}

static void build_begin(Build *how, struct KhrGl3dBuilt *t, const KhrG3dList *list, int textures_on, int cols)
{
    band_mode();
    ds_mode();
    how->t = t;
    t->before = NULL;
    how->textures_on = textures_on;
    how->cols = cols;
    how->plan = khr_hud_now;
    how->shadows = (like_ds & DS_OWN_SHADOW) && has_shadows(list);
    how->scale = row_scale;
    how->known = 0;
    t->nb = t->nv = t->nq = t->nqi = 0;
    t->places = 2166136261u;
}

static int build_end(const Build *how, uint32_t serial)
{
    struct KhrGl3dBuilt *t = how->t;
    t->serial = serial;
    t->textures_on = how->textures_on;
    t->cols = how->cols;
    t->hud_look = how->plan->look;
    t->row_scale = how->scale;
    return 1;
}

static int build_vertices(struct KhrGl3dBuilt *t, const KhrG3dList *list, int textures_on, int cols)
{
    Build how;
    int i, k;
    build_begin(&how, t, list, textures_on, cols);
    for (i = 0; i < list->npolys; i++) {
        const KhrG3dPolygon *p = &list->polys[i];
        int ok;
        if (i + 3 < list->npolys) { /* the lists are not in the cache: asked for early */
            const char *ahead = (const char *)&list->verts[list->polys[i + 3].first];
            __builtin_prefetch(&list->polys[i + 6]);
            for (k = 0; k < 5; k++)
                __builtin_prefetch(ahead + 32 * k);
        }
        ok = build_polygon(&how, p, &list->verts[p->first]);
        if (ok == 0)
            return 0;
        if (ok < 0)
            break;
    }
    t->polygons = list->npolys;
    return build_end(&how, list->serial);
}

/* The picture halfway between two lists, built as it is made, polygon by polygon: what khr_g3d_interpolate's list would give,
 * without that list. 1: `spare` is there to be drawn, with `t` or, where that had no room, without; 0: no memory, or no
 * polygon in it. */
typedef struct BuildBetween {
    Build how;
    int ok, polygons;
} BuildBetween;

static void build_one(const KhrG3dPolygon *p, const KhrG3dVertex *v, void *arg)
{
    BuildBetween *b = (BuildBetween *)arg;
    if (b->ok > 0)
        b->ok = build_polygon(&b->how, p, v);
    b->polygons++;
}

int khr_gl3d_build_between(struct KhrGl3dBuilt *t, KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer,
                           KhrG3dList *spare, uint32_t serial, int textures_on, int cols)
{
    BuildBetween b;
    t->serial = 0;
    if (!t->lent || (t->verts && t->qverts && t->qindex)) {
        build_begin(&b.how, t, newer, textures_on, cols);
        b.ok = 1;
        b.polygons = 0;
        if (!khr_g3d_interpolate_each(work, older, newer, 0.5f, spare, build_one, &b) || b.polygons == 0)
            return 0;
        spare->serial = serial;
        if (b.ok != 0) {
            spare->npolys = 0; /* (what is left in it is only the work's) */
            t->polygons = b.polygons;
            return build_end(&b.how, serial);
        }
    }
    /* The lent memory did not hold it: the picture as a list, whose draw builds it for itself and lends `t` larger memory
     * (draw_list). Were there nothing to draw here, `t` would never be drawn from, and stay too small for good. */
    if (!khr_g3d_interpolate(work, older, newer, 0.5f, spare) || spare->npolys == 0)
        return 0;
    spare->serial = serial;
    return 1;
}

/* The same in two halves, by two threads: khr_g3d_between_plan first, then each half (`second`) into a KhrGl3dBuilt and a list of its own, then _end,
 * which adds the translucent polygons of both to the second. What _build_between gives, but for polygons at the same depth. */
void khr_gl3d_between_half(struct KhrGl3dBuilt *t, KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, int second,
                           KhrG3dList *spare, int textures_on, int cols, KhrGl3dHalf *half)
{
    BuildBetween *b = (BuildBetween *)(void *)half;
    typedef char half_is_large_enough[sizeof(BuildBetween) <= sizeof(KhrGl3dHalf) ? 1 : -1];
    t->serial = 0;
    build_begin(&b->how, t, newer, textures_on, cols);
    b->ok = !t->lent || (t->verts && t->qverts && t->qindex);
    b->polygons = 0;
    (void)sizeof(half_is_large_enough);
    khr_g3d_between_part(work, older, newer, second, spare, build_one, b);
}

int khr_gl3d_between_end(KhrG3dInterp *work, const KhrG3dList *older, const KhrG3dList *newer, KhrG3dList *spare, KhrG3dList *spare2,
                         KhrGl3dHalf *half, KhrGl3dHalf *half2, uint32_t serial)
{
    BuildBetween *a = (BuildBetween *)(void *)half, *b = (BuildBetween *)(void *)half2;
    if (a->how.plan->look != b->how.plan->look || a->how.scale != b->how.scale)
        a->ok = 0; /* the HUD's places or the picture's size changed as the second thread began: the halves do not go together */
    if (a->ok > 0 && b->ok > 0 && khr_g3d_between_end(spare, spare2, build_one, b) && b->ok > 0) {
        if (a->polygons + b->polygons == 0)
            return 0;
        spare->serial = serial;
        spare->npolys = 0;
        a->how.t->polygons = a->polygons;
        b->how.t->polygons = b->polygons;
        build_end(&a->how, serial);
        b->how.t->before = a->how.t;
        return build_end(&b->how, serial);
    }
    /* no room: as in khr_gl3d_build_between, the draw builds it for itself and lends more */
    b->how.t->before = a->how.t;
    if (!khr_g3d_interpolate(work, older, newer, 0.5f, spare) || spare->npolys == 0)
        return 0;
    spare->serial = serial;
    return 1;
}

/* One of the host's buffers for the next build (the thread that draws): `*at` as it is when nothing took it, else
 * the resting one, `*at` NULL and a new one the first time; a larger one where `used` things did not fit. */
static void lend_one(void **at, int *capacity, void **resting, int *resting_capacity, int drawn, int used, int least,
                     size_t size)
{
    if (drawn) { /* what the GPU reads now rests until the draw after the next */
        void *p = *at;
        const int c = *capacity;
        *at = *resting;
        *capacity = *resting_capacity;
        *resting = p;
        *resting_capacity = c;
    }
    if (*at && *capacity < used) {
        khr_gl3d_stream_free(*at);
        *at = NULL;
    }
    if (!*at) {
        const int want = used * 3 / 2 > least ? used * 3 / 2 : least;
        *at = khr_gl3d_stream_alloc((unsigned int)(size * (size_t)want));
        *capacity = *at ? want : 0;
    }
}

static void lend(struct KhrGl3dBuilt *t, int drawn)
{
    if (!khr_gl3d_stream_alloc)
        return;
    if (!t->lent) {
        t->lent = 1;
        t->vert_capacity = t->qvert_capacity = t->qindex_capacity = 0;
    }
    lend_one((void **)&t->verts, &t->vert_capacity, &t->resting[0], &t->resting_capacity[0], drawn, t->nv, 4096,
             sizeof(GlVertex));
    lend_one((void **)&t->qverts, &t->qvert_capacity, &t->resting[1], &t->resting_capacity[1], drawn, t->nq, 5120,
             sizeof(QuadVertex));
    lend_one((void **)&t->qindex, &t->qindex_capacity, &t->resting[2], &t->resting_capacity[2], drawn, t->nqi, 9216,
             sizeof(uint16_t));
    t->small = 0;
}

struct KhrGl3dBuilt *khr_gl3d_built_new(void)
{
    struct KhrGl3dBuilt *t = (struct KhrGl3dBuilt *)calloc(1, sizeof *t);
    if (t)
        lend(t, 0);
    band_mode();
    return t;
}

int khr_gl3d_build(struct KhrGl3dBuilt *t, const KhrG3dList *list, int textures_on, int cols)
{
    t->serial = 0;
    if (t->lent && (!t->verts || !t->qverts || !t->qindex))
        return 0;
    return build_vertices(t, list, textures_on, cols);
}

static struct KhrGl3dBuilt *built; /* for the next draw */

void khr_gl3d_use_built(struct KhrGl3dBuilt *t)
{
    built = t;
}

/* The renderer's CPU work on a list, timed without drawing (the Vita's KHR_G3D_BENCH: host/vita/main.c):
 * the vertices built as a widescreen field draws them (KHR_BENCH_COLS columns each side, default 41). */
static double bench_ms_total[2], bench_ms_lent;
static double bench_ms_between[2];
static uint32_t bench_all = 2166136261u;
static unsigned long bench_betweens, bench_between_differ;
static unsigned long bench_lists, bench_verts, bench_batches, bench_polys, bench_differ;

int khr_gl3d_built_fits(const struct KhrGl3dBuilt *t, const uint8_t *io, int scale)
{
    /* (its other half was built with it) */
    const int h = want_w ? want_h : H * (scale < 1 ? 1 : scale);
    return t->serial != 0 && t->textures_on == (io[0x60] & 1) && t->cols == want_cols && t->hud_look == khr_hud_now->look && t->row_scale == (float)h / (float)H;
}

int khr_gl3d_places(const KhrG3dList *list, uint32_t *hash)
{
    if (!built || built->serial == 0 || built->serial != list->serial)
        return 0;
    *hash = built->places;
    return 1;
}

static uint32_t bench_hash(const void *data, size_t n)
{
    const uint32_t *w = (const uint32_t *)data;
    uint32_t h = 2166136261u;
    size_t i;
    for (i = 0; i < n / 4; i++)
        h = (h ^ w[i]) * 16777619u;
    return h;
}

void khr_gl3d_bench_list(const KhrG3dList *list, void *arg)
{
    const int neon = khr_g3d_neon, cols = getenv("KHR_BENCH_COLS") ? atoi(getenv("KHR_BENCH_COLS")) : 41;
    static struct KhrGl3dBuilt *lent;
    static KhrG3dList older;
    int m;
    uint32_t h[2];
    (void)arg;
    for (m = 0; m < 2; m++) {
        static char flush[2 * 1024 * 1024 + 4096];
        const unsigned long long t0 = (memset(flush, m, sizeof flush), khr_host_counter()); /* the list out of the caches */
        khr_g3d_neon = m;
        build_vertices(&own, list, 1, cols);
        bench_ms_total[m] += (double)(khr_host_counter() - t0) * 1000.0 / (double)khr_host_counter_hz();
        h[m] = bench_hash(own.verts, sizeof(GlVertex) * (size_t)own.nv) ^
               bench_hash(own.qverts, sizeof(QuadVertex) * (size_t)own.nq) * 31 ^
               bench_hash(own.qindex, sizeof(uint16_t) * (size_t)own.nqi) * 7;
    }
    bench_all = (bench_all ^ h[1]) * 16777619u;
    khr_g3d_neon = neon;
    if (older.serial != 0 && older.serial + 1 == list->serial) { /* the picture between the two: by way of a list, and at once */
        static struct KhrGl3dBuilt fused;
        static KhrG3dInterp work;
        static KhrG3dList between;
        const unsigned long long t0 = khr_host_counter();
        unsigned long long t1, t2;
        khr_g3d_interpolate(&work, &older, list, 0.5f, &between);
        build_vertices(&own, &between, 1, cols);
        t1 = khr_host_counter();
        khr_gl3d_build_between(&fused, &work, &older, list, &between, list->serial, 1, cols);
        t2 = khr_host_counter();
        bench_ms_between[0] += (double)(t1 - t0) * 1000.0 / (double)khr_host_counter_hz();
        bench_ms_between[1] += (double)(t2 - t1) * 1000.0 / (double)khr_host_counter_hz();
        bench_betweens++;
        bench_between_differ += own.nv != fused.nv || own.nq != fused.nq || own.nqi != fused.nqi || own.nb != fused.nb ||
                                memcmp(own.batches, fused.batches, sizeof(Batch) * (size_t)own.nb) != 0 ||
                                memcmp(own.verts, fused.verts, sizeof(GlVertex) * (size_t)own.nv) != 0 ||
                                memcmp(own.qverts, fused.qverts, sizeof(QuadVertex) * (size_t)own.nq) != 0;
    }
    khr_g3d_list_copy(&older, list);
    if (!lent)
        lent = khr_gl3d_built_new();
    if (lent && lent->lent) {
        const unsigned long long t0 = khr_host_counter();
        khr_gl3d_build(lent, list, 1, cols);
        bench_ms_lent += (double)(khr_host_counter() - t0) * 1000.0 / (double)khr_host_counter_hz();
    }
    bench_differ += h[0] != h[1];
    bench_lists++;
    bench_verts += (unsigned long)(own.nv + own.nq);
    bench_batches += (unsigned long)own.nb;
    bench_polys += (unsigned long)list->npolys;
}

void khr_gl3d_bench_report(FILE *out)
{
    if (bench_lists)
        fprintf(out, "gl3d bench: %lu lists: vertices built in %.3f ms a list in C, %.3f with NEON, %.3f into the GPU's memory, %lu lists differ, all vertices' hash %08x "
                     "(%lu polygons, %lu vertices, %lu batches)\n",
                bench_lists, bench_ms_total[0] / (double)bench_lists, bench_ms_total[1] / (double)bench_lists,
                bench_ms_lent / (double)bench_lists, bench_differ, bench_all,
                bench_polys / bench_lists, bench_verts / bench_lists, bench_batches / bench_lists);
    if (bench_betweens)
        fprintf(out, "gl3d bench: %lu pictures between: %.3f ms each made and built, %.3f in one go, %lu differ\n", bench_betweens,
                bench_ms_between[0] / (double)bench_betweens, bench_ms_between[1] / (double)bench_betweens, bench_between_differ);
}

/* Whether the picture has the size and columns wanted. */
static int size_is(int scale)
{
    return want_cols == fb_cols && (want_w ? fb_w == want_w && fb_h == want_h
                                           : fb_w == (W + 2 * want_cols) * scale && fb_h == H * scale);
}

static int draw_list(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, int scale, uint32_t *out)
{
    const uint32_t disp3dcnt = io16(io, 0x60);
    const uint32_t clear = (uint32_t)io16(io, 0x350) | (uint32_t)io16(io, 0x352) << 16;
    const uint32_t cd = io16(io, 0x354) & 0x7fff;
    struct KhrGl3dBuilt *t = built;
    const Batch *batches;
    struct KhrGl3dBuilt *last;
    int nb, nv, nq, nqi, i, k, from_host;
    built = NULL;
    if (t && t->small)
        lend(t, 0);
    if (t && t->before && t->before->small)
        lend(t->before, 0);
    if (scale < 1)
        scale = 1;
    if (state == 0)
        setup(scale);
    if (state != 1)
        return 0;
    if (!size_is(scale) && !framebuffer(scale))
        return 0;
    row_scale = (float)fb_h / (float)H;
    if (!prepared) {
        frame++;
        if (hash_always < 0) {
            const char *env = getenv("KHR_RENDER3D");
            hash_always = env && strcmp(env, "check") == 0;
        }
        check_map(vram);
        mods_check();
    }
    cur_io = io;
    band_mode();
    khr_prof_begin(KHR_PROF_VERTICES);
    if (!t || t->serial == 0 || t->serial != list->serial || t->textures_on != (int)(disp3dcnt & 1) || t->cols != fb_cols || t->hud_look != khr_hud_now->look ||
        t->row_scale != row_scale) {
        t = &own;
        t->before = NULL;
        build_vertices(t, list, disp3dcnt & 1, fb_cols);
    }
    last = t;
    if (t->before)
        t = t->before;
    khr_prof_end(KHR_PROF_VERTICES);
    khr_prof_begin(KHR_PROF_SUBMIT);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, fb_w, fb_h);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_DITHER);
    glEnable(GL_DEPTH_TEST);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); /* premultiplied */
    tables(io);

    /* the rear plane (its bitmap form is not drawn: the plain colour stands for it) */
    {
        const float a = (float)((clear >> 16) & 31) / 31.0f;
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDepthMask(GL_TRUE);
        glStencilMask(0xff);
        glClearColor((float)expand5(clear & 31) / 63.0f * a, (float)expand5((clear >> 5) & 31) / 63.0f * a,
                     (float)expand5((clear >> 10) & 31) / 63.0f * a, a);
        glClearDepthf((float)(cd * 0x200 + ((cd + 1) / 0x8000) * 0x1ff) / 16777215.0f);
        glClearStencil(0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | (has_stencil ? GL_STENCIL_BUFFER_BIT : 0));
    }

half:
    nb = t->nb;
    nv = t->nv;
    nq = t->nq;
    nqi = t->nqi;
    batches = t->batches;
    from_host = t->lent;
    khr_prof_count(KHR_COUNT_VERTS, (unsigned long)(nv + nq));
    khr_prof_count(KHR_COUNT_BATCHES, (unsigned long)nb);
    khr_prof_count(KHR_COUNT_POLYS, (unsigned long)t->polygons);
    if (nv > 0) {
        glBindBuffer(GL_ARRAY_BUFFER, vbo[from_host]);
        if (t->lent) {
            khr_gl3d_stream_use(GL_ARRAY_BUFFER, t->verts);
        } else {
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(GlVertex) * (size_t)nv), t->verts, GL_STREAM_DRAW);
        }
    }
    if (nq > 0) {
        glBindBuffer(GL_ARRAY_BUFFER, qvbo[from_host]);
        if (t->lent) {
            khr_gl3d_stream_use(GL_ARRAY_BUFFER, t->qverts);
        } else {
            glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(QuadVertex) * (size_t)nq), t->qverts, GL_STREAM_DRAW);
        }
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, qibo[from_host]);
        if (t->lent) {
            khr_gl3d_stream_use(GL_ELEMENT_ARRAY_BUFFER, t->qindex);
        } else {
            glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(sizeof(uint16_t) * (size_t)nqi), t->qindex, GL_STREAM_DRAW);
        }
    }
    if (t->lent) {
        t->serial = 0;
        lend(t, 1);
    }
    cur = NULL;
    forget_state();
    glActiveTexture(GL_TEXTURE0);
    for (i = 0; i < nb; i++) {
        const unsigned mode = (batches[i].attr_bits >> 4) & 3;
        const int general = mode == 1 || mode == 2, fog = (disp3dcnt & 0x80) && (batches[i].attr_bits & 0x8000);
        const float ref = (disp3dcnt & 4) ? (float)(io16(io, 0x340) & 31) : 0.0f;
        Texture *tex = batches[i].count > 0 ? batch_texture(&batches[i], vram) : NULL;
        const int parts = batch_parts(&batches[i], tex);
        const int plain = batches[i].count > 0 && parts == 1 << PART_OPAQUE && !batches[i].partial && !batches[i].wire &&
                          mode == 0 && ref < 31.0f && !simple;
        Program *want = plain && (!tex || tex->solid) ? &solid_progs[batches[i].quad * 2 + fog]
                                                      : &progs[batches[i].quad * 4 + general * 2 + fog];
        if (want_w && lean_state == 1 && !general && !batches[i].wire && !(fog && (disp3dcnt & 0x40)))
            want = &lean_progs[batches[i].quad * 4 + (plain && (!tex || tex->solid)) * 2 + fog];
        if (want != cur) {
            /* the program, its vertices and the frame's uniforms */
            if (cur)
                for (k = 0; k < cur->nattr; k++)
                    glDisableVertexAttribArray((GLuint)cur->attr[k]);
            cur = want;
            glUseProgram(cur->name);
            if (batches[i].quad) {
                static const int size[6] = {4, 4, 4, 4, 4, 1};
                size_t off = 0;
                glBindBuffer(GL_ARRAY_BUFFER, qvbo[from_host]);
                for (k = 0; k < 6; k++) {
                    glEnableVertexAttribArray((GLuint)cur->attr[k]);
                    glVertexAttribPointer((GLuint)cur->attr[k], size[k], GL_FLOAT, GL_FALSE, sizeof(QuadVertex),
                                          (void *)off);
                    off += (size_t)size[k] * sizeof(float);
                }
            } else {
                glBindBuffer(GL_ARRAY_BUFFER, vbo[from_host]);
                for (k = 0; k < 3; k++)
                    glEnableVertexAttribArray((GLuint)cur->attr[k]);
                glVertexAttribPointer((GLuint)cur->attr[0], 4, GL_FLOAT, GL_FALSE, sizeof(GlVertex), (void *)0);
                glVertexAttribPointer((GLuint)cur->attr[1], 4, GL_FLOAT, GL_FALSE, sizeof(GlVertex),
                                      (void *)(4 * sizeof(float)));
                glVertexAttribPointer((GLuint)cur->attr[2], 2, GL_FLOAT, GL_FALSE, sizeof(GlVertex),
                                      (void *)(8 * sizeof(float)));
            }
            if (cur->u_wbuffer >= 0) glUniform1f(cur->u_wbuffer, (list->swap_params & 2) ? 1.0f : 0.0f);
            if (cur->u_highlight >= 0) glUniform1f(cur->u_highlight, (disp3dcnt & 2) ? 1.0f : 0.0f);
            {
                const uint32_t fc = (uint32_t)io16(io, 0x358) | (uint32_t)io16(io, 0x35a) << 16;
                if (cur->u_fogcolor >= 0) glUniform4f(cur->u_fogcolor, (float)expand5(fc & 31), (float)expand5((fc >> 5) & 31),
                            (float)expand5((fc >> 10) & 31), (float)((fc >> 16) & 31));
            }
        }
        if (parts == (1 << PART_REST | 1 << PART_OPAQUE)) {
            khr_prof_count(KHR_COUNT_BATCHES, 1);
            twice++;
            /* (a depth test that passes at equal depth would draw the opaque pixels again after themselves) */
            draw_batch(&batches[i], tex, disp3dcnt, (batches[i].attr_bits & 0x4000) ? PART_REST : PART_OPAQUE, ref);
            draw_batch(&batches[i], tex, disp3dcnt, (batches[i].attr_bits & 0x4000) ? PART_OPAQUE : PART_REST, ref);
        } else {
            draw_batch(&batches[i], tex, disp3dcnt, parts == 1 << PART_OPAQUE ? PART_OPAQUE : PART_REST, ref);
        }
    }
    if (cur)
        for (k = 0; k < cur->nattr; k++)
            glDisableVertexAttribArray((GLuint)cur->attr[k]);
    if (t != last) {
        t = last;
        goto half;
    }
    glDisable(GL_STENCIL_TEST);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    khr_prof_end(KHR_PROF_SUBMIT);

    if (out && fb_cols == 0 && !want_w) {
        static uint8_t *readback;
        static int readback_size;
        const int rw = W * scale, rh = H * scale;
        int x, y;
        if (readback_size < rw * rh * 4) {
            free(readback);
            readback = (uint8_t *)malloc((size_t)rw * rh * 4);
            readback_size = readback ? rw * rh * 4 : 0;
        }
        if (!readback)
            return 0;
        glReadPixels(0, 0, rw, rh, GL_RGBA, GL_UNSIGNED_BYTE, readback);
        for (y = 0; y < H; y++) {
            const uint8_t *row = readback + (size_t)((rh - 1 - y * scale) * rw) * 4;
            for (x = 0; x < W; x++) {
                const uint8_t *px = row + (size_t)(x * scale) * 4;
                const int a8 = px[3];
                uint32_t r, g, b, a5;
                if (a8 == 0) {
                    out[y * W + x] = 0;
                    continue;
                }
                a5 = (uint32_t)((a8 * 31 + 127) / 255);
                if (a5 == 0) {
                    out[y * W + x] = 0;
                    continue;
                }
                /* unpremultiplied, 6 bits */
                r = (uint32_t)((px[0] * 63 + a8 / 2) / a8);
                g = (uint32_t)((px[1] * 63 + a8 / 2) / a8);
                b = (uint32_t)((px[2] * 63 + a8 / 2) / a8);
                out[y * W + x] = (r > 63 ? 63 : r) | (g > 63 ? 63 : g) << 8 | (b > 63 ? 63 : b) << 16 | a5 << 24;
            }
        }
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    return 1;
}

static unsigned int drawn_version;

int khr_gl3d_draw(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, int scale, uint32_t *out)
{
    /* The list drawn last again (30 lists a second on 60 VBlanks, with no picture between them), with the
     * same rendering registers and textures: the picture is there already. */
    static struct {
        uint32_t serial;
        unsigned long uploads;
        unsigned int map;
        int scale, cols;
        uint32_t hud_look;
        uint8_t cnt[2], regs[0x90]; /* DISP3DCNT; 0x04000330-0x040003bf */
    } last;
    int ok;
    if (state == 1 && prepared && !out && list->serial != 0 && list->serial == last.serial &&
        last.uploads == uploads && last.map == map_serial && last.scale == scale && last.cols == want_cols && last.hud_look == khr_hud_now->look &&
        size_is(scale) && memcmp(last.cnt, io + 0x60, 2) == 0 &&
        memcmp(last.regs, io + 0x330, sizeof last.regs) == 0) {
        prepared = 0;
        built = NULL;
        return 1;
    }
    ok = draw_list(list, io, vram, scale, out);
    prepared = 0; /* what khr_gl3d_prepare found was for this draw */
    drawn_version++;
    last.serial = ok ? list->serial : 0;
    last.uploads = uploads;
    last.map = map_serial;
    last.scale = scale;
    last.cols = want_cols;
    last.hud_look = khr_hud_now->look;
    memcpy(last.cnt, io + 0x60, 2);
    memcpy(last.regs, io + 0x330, sizeof last.regs);
    return ok;
}

unsigned int khr_gl3d_version(void)
{
    return drawn_version;
}

void khr_gl3d_set_size(int w, int h)
{
    want_w = w > 0 && h > 0 ? w : 0;
    want_h = want_w ? h : 0;
}

void khr_gl3d_set_columns(int columns)
{
    want_cols = columns < 0 ? 0 : columns;
}

unsigned int khr_gl3d_texture(int *width, int *height)
{
    if (width)
        *width = fb_w;
    if (height)
        *height = fb_h;
    return state == 1 ? color_tex : 0;
}
