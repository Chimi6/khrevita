/* The two DS screens, once per VBlank: both 2D engines rendered in software
 * (port/gpu/gpu2d.c) from the register, palette, OAM and VRAM model, stacked
 * into one 256x384 picture (the top screen first), then handed to the host
 * (window) and, when asked, written to a file.
 *
 * VRAM: the game writes BG and OBJ data through the engines' own address
 * ranges (0x06000000, 0x06200000, 0x06400000, 0x06600000), which the memory
 * model keeps as separate storage, and extended palettes and textures through
 * the LCDC range (0x06800000, one block per bank). So the 2D areas read the
 * engine storage wherever VRAMCNT maps a bank (zero elsewhere), and the
 * extended-palette and 3D areas read the banks' LCDC storage. A bank remapped
 * from one use to another does not carry its contents across (docs/tech_debt.md).
 *
 * 3D: at each VBlank the geometry engine (gfx/g3d.h, fed by render/khr_gx.c) shows the oldest
 * polygon list a SwapBuffers closed; when engine A shows BG0 as 3D, the list is drawn into a
 * 256x192 layer (render/khr_render3d.c: GL ES 2, or the software reference rasteriser) that the 2D
 * engine composes as BG0, by the DS's priority and blending rules.
 *
 * Switches: KHR_HEADLESS=1 (no window), KHR_DUMP_FRAME=N[,N...] (write frame N
 * as build/frame_<N>.ppm, or under KHR_DUMP_DIR; headless runs exit after the
 * last one), KHR_INPUT="start-end[/period]:KEYS;..." or KHR_INPUT=@file (scripted
 * buttons by frame, docs/port/input_scripts.md; KEYS
 * joined by '+': A B X Y L R START SELECT UP DOWN LEFT RIGHT), KHR_RENDER3D=soft|check (the 3D
 * by the software rasteriser, or by both with the differences reported), KHR_RENDER2D=gpu|soft|check (the
 * 2D engines composed on the GPU, render/khr_gl2d.c, the default with a window; in software,
 * gpu/gpu2d.c, the default headless; or both, the GPU's picture used and the differing pixels
 * reported, docs/port/render.md), KHR_SCALE=N (the 3D, and the GPU composition, at N x 256x192; 1 in
 * check mode), KHR_CHECK_PERIOD=N (headless: also compose, and check, every Nth frame), KHR_WIDE=0 (no
 * widescreen 3D even where a layout asks for it; headless runs never widen it, so that they stay the
 * DS's: the game's view tests follow the projection; KHR_WIDE=2 forces it, also headless). */
#include "khr_runtime.h"
#include "khr_context.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../gfx/g3d.h"
#include "../gfx/g3d_interp.h"
#include "../gpu/gpu2d.h"
#include "khr_render3d.h"
#include "khr_gl2d.h"
#include "khr_layout.h"
#include "khr_menu.h"
#include "khr_gl3d.h"
#include <GLES2/gl2.h>

extern unsigned int khr_projection_aspect; /* render/khr_layout.c */
#include "khr_hw.h"
#include "../runtime/khr_prof.h"

#define W KHR_SCREEN_W
#define H KHR_SCREEN_H

static uint32_t pixels[W * H * 2];
static uint32_t layer3d[W * H];
static KhrGpu2dState state[2];
static KhrVramPages pages;
static unsigned long frame_no;
static int headless = -1;
static unsigned long dump_frames[32];
static int dump_count;
static char dump_dir[256] = "build";
enum { R2D_SOFT, R2D_GPU, R2D_CHECK };
static int render2d = R2D_SOFT;
static int gl_scale = 1;
static unsigned long check_period;
static int gl_failed2d;
static int last_gpu_frame; /* the frame being dumped was composed on the GPU */
static int interp_on = -1;  /* KHR_INTERP: 3D between the game's frames (60 fps) */
static int gpu_timing;      /* KHR_PROF_GPU=1: wait for the GPU after the 3D and after the 2D (measuring) */

typedef struct {
    unsigned long first, last;
    unsigned long period, hold; /* period 0: held over the whole range */
    unsigned int keys;
} ScriptStep;
#define SCRIPT_MAX 512
typedef struct {
    ScriptStep step[SCRIPT_MAX];
    int len;
} Script;
static Script script;      /* KHR_INPUT: the game's buttons by frame */
static Script host_script; /* KHR_HOST_INPUT: the player's buttons by host poll (below) */

static unsigned int script_keys(const Script *sc, unsigned long at)
{
    unsigned int keys = 0;
    int i;
    for (i = 0; i < sc->len; i++)
        if (at >= sc->step[i].first && at <= sc->step[i].last &&
            (!sc->step[i].period || (at - sc->step[i].first) % sc->step[i].period < sc->step[i].hold))
            keys |= sc->step[i].keys;
    return keys;
}

static const struct {
    const char *name;
    unsigned int bit;
} key_names[] = {
    {"A", KHR_KEY_A},         {"B", KHR_KEY_B},       {"SELECT", KHR_KEY_SELECT}, {"START", KHR_KEY_START},
    {"RIGHT", KHR_KEY_RIGHT}, {"LEFT", KHR_KEY_LEFT}, {"UP", KHR_KEY_UP},         {"DOWN", KHR_KEY_DOWN},
    {"R", KHR_KEY_R},         {"L", KHR_KEY_L},       {"X", KHR_KEY_X},           {"Y", KHR_KEY_Y},
};

static unsigned int parse_keys(const char *s, const char *end)
{
    unsigned int keys = 0;
    while (s < end) {
        const char *plus = memchr(s, '+', (size_t)(end - s));
        size_t n = (size_t)((plus ? plus : end) - s);
        size_t i;
        for (i = 0; i < sizeof key_names / sizeof key_names[0]; i++)
            if (strlen(key_names[i].name) == n && strncasecmp(s, key_names[i].name, n) == 0)
                keys |= key_names[i].bit;
        s += n + (plus ? 1 : 0);
    }
    return keys;
}

/* One step: "FIRST[-LAST][/PERIOD[*HOLD]] KEYS" (':' or blanks before KEYS).
 * With a period the keys are pressed for HOLD frames (default 4) at the start
 * of every PERIOD frames from FIRST to LAST. */
static void parse_step(Script *sc, const char *s, const char *end)
{
    char *q;
    ScriptStep *st;
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    if (s >= end || *s == '#' || sc->len >= SCRIPT_MAX)
        return;
    st = &sc->step[sc->len];
    memset(st, 0, sizeof *st);
    st->first = strtoul(s, &q, 10);
    if (q == s) {
        fprintf(stderr, "khrevita: input script: no frame number in \"%.*s\"\n", (int)(end - s), s);
        return;
    }
    st->last = *q == '-' ? strtoul(q + 1, &q, 10) : st->first;
    if (*q == '/') {
        st->period = strtoul(q + 1, &q, 10);
        st->hold = *q == '*' ? strtoul(q + 1, &q, 10) : 4;
    }
    while (q < end && (*q == ':' || *q == ' ' || *q == '\t'))
        q++;
    {
        const char *kend = q;
        while (kend < end && *kend != '#' && *kend != ' ' && *kend != '\t' && *kend != '\r')
            kend++;
        st->keys = parse_keys(q, kend);
    }
    if (st->keys)
        sc->len++;
}

static void parse_script(Script *sc, const char *s)
{
    while (*s) {
        const char *semi = strchr(s, ';'), *end = semi ? semi : s + strlen(s);
        parse_step(sc, s, end);
        s = semi ? semi + 1 : end;
    }
}

/* KHR_INPUT=@file: one step per line, '#' starts a comment
 * (format: docs/port/input_scripts.md). */
static void load_script_file(Script *sc, const char *path)
{
    char line[256];
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "khrevita: cannot read input script %s: %s\n", path, strerror(errno));
        exit(2);
    }
    while (fgets(line, sizeof line, f)) {
        char *nl = strchr(line, '\n');
        if (nl)
            *nl = 0;
        parse_step(sc, line, line + strlen(line));
    }
    fclose(f);
    fprintf(stderr, "khrevita: input script %s: %d steps\n", path, sc->len);
}

static void load_script(Script *sc, const char *env)
{
    if (!env || !*env)
        return;
    if (*env == '@')
        load_script_file(sc, env + 1);
    else
        parse_script(sc, env);
}

static void setup(void)
{
    const char *env;
    headless = getenv("KHR_HEADLESS") && atoi(getenv("KHR_HEADLESS")) != 0;
    if ((env = getenv("KHR_DUMP_DIR")) && *env)
        snprintf(dump_dir, sizeof dump_dir, "%s", env);
    if ((env = getenv("KHR_DUMP_FRAME"))) {
        char *p = (char *)env;
        while (*p && dump_count < 32) {
            dump_frames[dump_count++] = strtoul(p, &p, 10);
            while (*p == ',' || *p == ' ')
                p++;
        }
    }
    env = getenv("KHR_RENDER2D");
    render2d = env && !strcmp(env, "check") ? R2D_CHECK
               : env && !strcmp(env, "soft") ? R2D_SOFT
               : env && !strcmp(env, "gpu")  ? R2D_GPU
               : headless                    ? R2D_SOFT
                                             : R2D_GPU;
    if ((env = getenv("KHR_SCALE")) && atoi(env) > 0)
        gl_scale = atoi(env);
    if (render2d == R2D_CHECK)
        gl_scale = 1;
    gpu_timing = getenv("KHR_PROF_GPU") && atoi(getenv("KHR_PROF_GPU"));
    if ((env = getenv("KHR_CHECK_PERIOD")))
        check_period = strtoul(env, NULL, 10);
    /* the wide display mode needs the 3D widened: with a window only (headless runs stay the DS's), unless
     * KHR_WIDE=0, or forced with KHR_WIDE=2 */
    khr_layout_can_widen = (!headless && render2d == R2D_GPU && (!getenv("KHR_WIDE") || atoi(getenv("KHR_WIDE")))) ||
                           (getenv("KHR_WIDE") && atoi(getenv("KHR_WIDE")) == 2);
    load_script(&script, getenv("KHR_INPUT"));
    load_script(&host_script, getenv("KHR_HOST_INPUT"));
}

int khr_headless(void)
{
    if (headless < 0)
        setup();
    return headless;
}

unsigned long khr_frame_number(void)
{
    return frame_no;
}

static void build_pages(void)
{
    static const uint32_t direct[4] = {0x00000, 0xa0000, 0x80000, 0xe0000}; /* ABG, AOBJ, BBG, BOBJ */
    uint8_t cnt[KHR_VRAM_BANKS];
    uint8_t *memory[KHR_VRAM_BANKS];
    int b, area;
    unsigned int p;
    for (b = 0; b < KHR_VRAM_BANKS; b++) {
        cnt[b] = khr_hw_io[khr_vram_cnt_reg[b]];
        memory[b] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[b];
    }
    khr_vram_build_pages(cnt, memory, &pages);
    for (area = KHR_AREA_ABG; area <= KHR_AREA_BOBJ; area++)
        for (p = 0; p < khr_vram_area_size[area] / KHR_VRAM_PAGE; p++)
            if (pages.page[area][p])
                pages.page[area][p] = khr_hw_vram + direct[area] + p * KHR_VRAM_PAGE;
}

/* KHR_DUMP_POLYS=1: beside each dumped frame, the 3D list shown as text (polygons, vertices). */
static void dump_polys(void)
{
    char path[320];
    FILE *f;
    const KhrG3dList *l = khr_g3d_shown();
    int i, j;
    snprintf(path, sizeof path, "%s/polys_%05lu.txt", dump_dir, frame_no);
    if (!l || !(f = fopen(path, "w")))
        return;
    fprintf(f, "list %u: %d polys %d verts swap %x\n", l->serial, l->npolys, l->nverts, l->swap_params);
    for (i = 0; i < l->npolys; i++) {
        const KhrG3dPolygon *p = &l->polys[i];
        fprintf(f, "poly %d attr %08x tex %08x pltt %04x n %d%s\n", i, p->attr, p->tex, p->pltt,
                p->count, p->flags & KHR_G3D_BEYOND_DS ? " beyond" : "");
        for (j = 0; j < p->count; j++) {
            const KhrG3dVertex *v = &l->verts[p->first + j];
            fprintf(f, "  %7.2f %7.2f z %6.3f w %8.1f rgb %2.0f %2.0f %2.0f st %7.1f %7.1f\n", v->x,
                    v->y, v->z, v->w, v->r, v->g, v->b, v->s, v->t);
        }
    }
    fclose(f);
}

static void dump(void)
{
    char path[320];
    FILE *f;
    int i;
    mkdir(dump_dir, 0755);
    snprintf(path, sizeof path, "%s/frame_%05lu.ppm", dump_dir, frame_no);
    if (!(f = fopen(path, "wb"))) {
        fprintf(stderr, "khrevita: cannot write %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", W, H * 2);
    for (i = 0; i < W * H * 2; i++) {
        unsigned char rgb[3] = {(unsigned char)(pixels[i] >> 16), (unsigned char)(pixels[i] >> 8),
                                (unsigned char)pixels[i]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    fprintf(stderr, "khrevita: wrote %s\n", path);
    {
        /* the one-screen view (layouts/), as the host presents it */
        static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
        const unsigned int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
        /* by GL when the frame was composed on the GPU (widescreen and filtering as shown), else in software */
        if (!(last_gpu_frame && khr_layout_read_gl(top_is_a ? 0 : 1, one)))
            khr_layout_render(pixels, pixels + W * H, one);
        if (!last_gpu_frame)
            khr_menu_render(one);
        snprintf(path, sizeof path, "%s/frame_%05lu_one.ppm", dump_dir, frame_no);
        if ((f = fopen(path, "wb"))) {
            fprintf(f, "P6\n%d %d\n255\n", KHR_LAYOUT_W, KHR_LAYOUT_H);
            for (i = 0; i < KHR_LAYOUT_W * KHR_LAYOUT_H; i++) {
                unsigned char rgb[3] = {(unsigned char)(one[i] >> 16), (unsigned char)(one[i] >> 8),
                                        (unsigned char)one[i]};
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
        }
    }
    if (getenv("KHR_DUMP_POLYS"))
        dump_polys();
    if (getenv("KHR_DUMP_ARENA")) {
        extern void khr_arena_dump(const char *path);
        snprintf(path, sizeof path, "%s/arena_%05lu.bin", dump_dir, frame_no);
        khr_arena_dump(path);
    }
    if (getenv("KHR_DUMP_STATE")) { /* registers, palettes, OAM and VRAM as they are (debugging) */
        snprintf(path, sizeof path, "%s/state_%05lu.bin", dump_dir, frame_no);
        if ((f = fopen(path, "wb"))) {
            fwrite(khr_hw_io, 1, KHR_IO_SIZE, f);
            fwrite(khr_hw_pal, 1, KHR_PAL_SIZE, f);
            fwrite(khr_hw_oam, 1, KHR_OAM_SIZE, f);
            fwrite(khr_hw_vram, 1, KHR_VRAM_SIZE, f);
            fclose(f);
        }
    }
}

static void write_ppm(const char *path, const uint32_t *px, int w, int h)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) {
        fprintf(stderr, "khrevita: cannot write %s: %s\n", path, strerror(errno));
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (i = 0; i < w * h; i++) {
        const unsigned char rgb[3] = {(unsigned char)(px[i] >> 16), (unsigned char)(px[i] >> 8), (unsigned char)px[i]};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

/* KHR_RENDER2D=check: the GPU's picture of an engine against the software engine's. */
static void check2d(int engine, const uint32_t *gpu, const uint32_t *soft)
{
    static unsigned long frames, frames_differ;
    long differ = 0;
    int worst = 0, first = -1, k, c;
    for (k = 0; k < W * H; k++) {
        if (gpu[k] == soft[k])
            continue;
        if (first < 0)
            first = k;
        differ++;
        for (c = 0; c < 24; c += 8) {
            const int a = (int)((gpu[k] >> c) & 255), b = (int)((soft[k] >> c) & 255);
            if ((a > b ? a - b : b - a) > worst)
                worst = a > b ? a - b : b - a;
        }
    }
    frames++;
    if (differ)
        frames_differ++;
    fprintf(stderr, "khrevita: 2D check frame %lu engine %c: %ld of %d pixels differ (largest %d of 255)", frame_no,
            engine ? 'B' : 'A', differ, W * H, worst);
    if (first >= 0)
        fprintf(stderr, ", first at %d,%d gpu %06x soft %06x", first % W, first / W, (unsigned)gpu[first],
                (unsigned)soft[first]);
    fprintf(stderr, " [%lu of %lu engine frames differ]\n", frames_differ, frames);
}

static uint32_t rd32_io(const uint8_t *io)
{
    return (uint32_t)io[0] | (uint32_t)io[1] << 8 | (uint32_t)io[2] << 16 | (uint32_t)io[3] << 24;
}

/* --- Frames drawn with GL ---------------------------------------------------------------------------
 * A frame goes in two steps. Its inputs: the 2D memory brought up to date for the GPU (khr_gl2d_sync), the
 * 3D list taken (a copy, when a new one is shown) and its textures checked and sent (khr_gl3d_prepare) --
 * all of it reads the game's memory, so the game waits meanwhile. Then the drawing, from the frame's own
 * copy of the registers, palettes and OAM: the 3D (the in-between list at 60 fps), both engines' 2D and the
 * presentation. With a render thread (the Vita: khr_host_render_thread; KHR_RENDER_THREAD=0 turns it off)
 * both steps run on it, the drawing while the game goes on with its next frame; a VBlank that finds the
 * thread still drawing (after waiting up to KHR_RENDER_WAIT microseconds, default 8000) is not drawn (the
 * game is never held back longer). Without one, both run here at the VBlank. Dumps and the 2D check draw
 * here. */
typedef struct Frame {
    unsigned long frame;
    uint8_t io[KHR_IO_SIZE], pal[KHR_PAL_SIZE], oam[KHR_OAM_SIZE];
    KhrVramPages pages;
    KhrGpu2dState state[2]; /* the windows' state at the frame's start */
    int top_is_a, cols, want_pixels, between, dump;
    int threaded; /* drawn on the render thread */
    int present_only; /* the picture presented again as it is (the settings menu over it) */
    unsigned long dump_menu; /* with present_only: the picture written as a menu dump at this host poll (KHR_MENU_DUMP) */
    int view; /* only the parts of the screens the layout shows are drawn (with a window; not for dumps or checks) */
    int half_2d; /* a 2D-only screen drawn at most every other frame (KHR_2D_HALF, on with the render thread) */
} Frame;

static Frame fr;
static KhrG3dList rlists[2]; /* the drawing's copies of the last two lists shown: rlists[rcur] the newer */
static int rcur;
static int threaded = -1;
static void *sem_go, *sem_taken, *sem_free;
static unsigned int render_wait_us = 8000;
static int render_sync;
static int half_2d;
static int overlay_every = 4; /* KHR_2D_OVERLAY_EVERY: a screen shown only in an overlay box is drawn every Nth frame */

/* the frame's inputs (the game's memory is read: the game waits) */
static void frame_inputs(Frame *f)
{
    KhrGpuInput live;
    memset(&live, 0, sizeof live);
    live.io = khr_hw_io;
    live.palette = khr_hw_pal;
    live.oam = khr_hw_oam;
    live.vram = &f->pages;
    khr_gl2d_sync(&live, render2d == R2D_CHECK);
    if (rd32_io(f->io) & 8) { /* DISPCNT: BG0 is the 3D */
        static uint32_t taken; /* the newest list taken (lists count up from 1) */
        const KhrG3dList *shown = khr_g3d_shown();
        if (shown && shown->serial > taken) {
            taken = shown->serial;
            rcur ^= 1;
            if (f->threaded)
                khr_g3d_take_shown(&rlists[rcur]); /* handed over: the game's side never draws it */
            else
                khr_g3d_list_copy(&rlists[rcur], shown);
        }
        khr_gl3d_prepare(&rlists[rcur], f->io, &f->pages);
    }
}

/* The 3D list to draw: on the VBlank a new list comes (every other one, 30 a second) the picture halfway
 * between it and the one before, on the next the new one itself: the 3D moves every VBlank, half a game
 * frame (17 ms) late (gfx/g3d_interp.h). When lists come every VBlank, or further apart, or not one
 * after the other, the list as it is. */
static const KhrG3dList *list_to_draw(const Frame *f)
{
    static KhrG3dInterp work;
    static KhrG3dList between;
    const KhrG3dList *newer = &rlists[rcur], *older = &rlists[rcur ^ 1];
    if (!f->between || older->serial == 0 || older->serial + 1 != newer->serial)
        return newer;
    khr_prof_begin(KHR_PROF_INTERP);
    if (!khr_g3d_interpolate(&work, older, newer, 0.5f, &between) || between.npolys == 0) {
        khr_prof_end(KHR_PROF_INTERP);
        return newer;
    }
    khr_prof_end(KHR_PROF_INTERP);
    khr_prof_count(KHR_COUNT_BETWEEN, 1);
    return &between;
}

/* The fps counter (the settings menu's): frames presented and the game's lists, each second of host time. */
static volatile unsigned int game_lists;
static void count_fps(void)
{
    static unsigned long long t0;
    static unsigned int drawn, lists0;
    const unsigned long long now = khr_host_counter();
    drawn++;
    if (!t0) {
        t0 = now;
        lists0 = game_lists;
    } else if (now - t0 >= khr_host_counter_hz()) {
        khr_menu_set_fps((int)drawn, (int)(game_lists - lists0));
        t0 = now;
        drawn = 0;
        lists0 = game_lists;
    }
}

/* the frame drawn and presented (from its own copies of the registers) */
static void frame_draw(Frame *f)
{
    KhrGpuInput in;
    KhrGpu2dState st[2];
    static int drew_last[2], skipped[2];
    unsigned int tex3d = 0;
    int w3d = 0, h3d = 0, e, i;
    memset(&in, 0, sizeof in);
    in.io = f->io;
    in.palette = f->pal;
    in.oam = f->oam;
    in.vram = &f->pages;
    for (i = 0; i < 4; i++)
        in.bank[i] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[i];
    st[0] = f->state[0];
    st[1] = f->state[1];
    khr_gl3d_set_columns(f->cols);
    if (rd32_io(f->io) & 8) { /* DISPCNT: BG0 is the 3D */
        const KhrG3dList *list = list_to_draw(f);
        khr_prof_begin(KHR_PROF_3D);
        if (list)
            tex3d = khr_render3d_gl(list, f->io, &f->pages, gl_scale, render2d == R2D_CHECK ? layer3d : NULL, &w3d,
                                    &h3d);
        if (!tex3d || render2d == R2D_CHECK) {
            if (!tex3d) {
                if (list)
                    khr_render3d(list, f->io, &f->pages, layer3d);
                else
                    memset(layer3d, 0, sizeof layer3d);
            }
            in.layer3d = layer3d;
        }
        if (gpu_timing)
            glFinish(); /* KHR_PROF_GPU: the GPU's time counted where its work is sent */
        khr_prof_end(KHR_PROF_3D);
    }
    khr_prof_begin(KHR_PROF_2D);
    for (e = 0; e < 2; e++) {
        uint32_t *dst = pixels + ((e == 0) == (f->top_is_a != 0) ? 0 : W * H);
        const KhrGpu2dState before = st[e];
        const int needs_3d = e == 0 && (rd32_io(f->io) & 8) && !tex3d;
        int ok;
        if (f->view) {
            /* only what the layout shows of the screen is drawn; a screen it does not show at all is not drawn */
            int vx, vy, vw, vh;
            if (!khr_layout_screen_view((e == 0) != (f->top_is_a != 0), &vx, &vy, &vw, &vh)) {
                drew_last[e] = 0;
                continue;
            }
            khr_gl2d_set_view(e, vx, vy, vw, vh);
        }
        if (f->half_2d && !(e == 0 && (rd32_io(f->io) & 8)) && drew_last[e]) {
            /* an engine without the 3D drawn again at most every other frame (its picture kept between), and
             * one shown only in an overlay box (the minimap) at most every OVERLAY_EVERY-th */
            if (++skipped[e] < (f->view && khr_layout_screen_overlay_only((e == 0) != (f->top_is_a != 0))
                                    ? overlay_every : 2))
                continue;
        }
        skipped[e] = 0;
        ok = !needs_3d && khr_gl2d_frame(&in, &st[e], e, tex3d, w3d, h3d, gl_scale, e == 0 ? f->cols : 0);
        drew_last[e] = ok && khr_gl2d_drew(e);
        if (!ok) {
            st[e] = before;
            khr_gpu2d_frame(&in, &st[e], e, dst, NULL);
            khr_gl2d_set_pixels(e, dst);
        } else if (render2d == R2D_CHECK) {
            static uint32_t soft[W * H];
            KhrGpu2dState s = before;
            khr_gpu2d_frame(&in, &s, e, soft, NULL);
            khr_gl2d_read(e, dst);
            check2d(e, dst, soft);
        } else if (f->want_pixels) {
            khr_gl2d_read(e, dst);
        }
    }
    if (gpu_timing)
        glFinish();
    khr_prof_end(KHR_PROF_2D);
    last_gpu_frame = 1;
    if (f->dump)
        dump();
    if (headless) {
        khr_prof_frame();
        return;
    }
    khr_prof_begin(KHR_PROF_PRESENT);
    if (!(khr_host_gl_current() && khr_host_present_gl(f->top_is_a ? 0 : 1, NULL)))
        khr_host_present(pixels, W, H * 2);
    khr_prof_end(KHR_PROF_PRESENT);
    count_fps();
    khr_prof_frame();
}

static void menu_dump_write(const uint32_t *one, unsigned long step);

static void render_thread(void)
{
    for (;;) {
        khr_prof_begin(KHR_PROF_IDLE);
        khr_host_sem_wait(sem_go, 0);
        khr_prof_end(KHR_PROF_IDLE);
        if (fr.present_only) {
            khr_host_sem_post(sem_taken);
            if (fr.dump_menu) {
                static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
                if (khr_layout_read_gl(fr.top_is_a ? 0 : 1, one))
                    menu_dump_write(one, fr.dump_menu);
            }
            khr_host_present_gl(fr.top_is_a ? 0 : 1, NULL);
            khr_host_sem_post(sem_free);
            continue;
        }
        khr_prof_begin(KHR_PROF_INPUTS);
        frame_inputs(&fr);
        khr_prof_end(KHR_PROF_INPUTS);
        khr_host_sem_post(sem_taken);
        frame_draw(&fr);
        khr_host_sem_post(sem_free);
    }
}

/* The frame of this VBlank, as the game leaves it (the game's thread). */
static void gpu_vblank(int last_dump)
{
    static uint32_t last_serial;
    static unsigned long last_change, gap;
    Frame *f = &fr;
    const KhrG3dList *shown = khr_g3d_shown();
    int changed = 0, i, cols = 0;
    KhrGpuInput in;
    const int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
    /* KHR_INTERP overrides the setting (the settings menu's 60 fps interpolation; headless runs: off) */
    interp_on = getenv("KHR_INTERP") ? atoi(getenv("KHR_INTERP")) != 0 : !headless && khr_menu_interp();
    if (threaded < 0) {
        const char *env = getenv("KHR_RENDER_THREAD");
        threaded = 0;
        if ((env = getenv("KHR_RENDER_WAIT")) && *env)
            render_wait_us = (unsigned int)strtoul(env, NULL, 10);
        render_sync = getenv("KHR_RENDER_SYNC") && atoi(getenv("KHR_RENDER_SYNC"));
        env = getenv("KHR_RENDER_THREAD");
        if (!headless && render2d == R2D_GPU && dump_count == 0 && (!env || atoi(env) != 0)) {
            sem_go = khr_host_sem(0);
            sem_taken = khr_host_sem(0);
            sem_free = khr_host_sem(1);
            threaded = sem_go && sem_taken && sem_free && khr_host_render_thread(render_thread);
        }
        khr_prof_threaded(threaded);
        half_2d = threaded && (!getenv("KHR_2D_HALF") || atoi(getenv("KHR_2D_HALF")) != 0);
        if (getenv("KHR_2D_OVERLAY_EVERY") && atoi(getenv("KHR_2D_OVERLAY_EVERY")) > 0)
            overlay_every = atoi(getenv("KHR_2D_OVERLAY_EVERY"));
    }
    /* widescreen (a layout's `wide` shape): with a window only, so that headless runs stay the DS's */
    if (khr_layout_can_widen && top_is_a && render2d != R2D_CHECK)
        cols = khr_layout_wide_columns(); /* KHR_WIDE=2 forces it headless too (pictures to look at; the run differs) */
    khr_projection_aspect = (unsigned int)(0x1555 * (KHR_SCREEN_W + 2 * cols) / KHR_SCREEN_W);
    /* whether this VBlank shows a new list, two VBlanks after the one before (then drawn in between) */
    if (shown && shown->serial != last_serial) {
        gap = frame_no - last_change;
        last_change = frame_no;
        last_serial = shown->serial;
        changed = 1;
        game_lists++;
        khr_prof_count(KHR_COUNT_LISTS, 1);
    }
    memset(&in, 0, sizeof in);
    in.io = khr_hw_io;
    if (threaded) {
        khr_prof_begin(KHR_PROF_HANDOFF);
        if (khr_host_sem_wait(sem_free, render_wait_us) != 0) {
            /* still drawing the last frame: this one is not drawn; the windows' state moves on */
            khr_prof_end(KHR_PROF_HANDOFF);
            khr_prof_count(KHR_COUNT_SKIPPED, 1);
            khr_gpu2d_skip_frame(&in, &state[0], 0);
            khr_gpu2d_skip_frame(&in, &state[1], 1);
            return;
        }
    }
    f->frame = frame_no;
    f->present_only = 0;
    memcpy(f->io, khr_hw_io, KHR_IO_SIZE);
    memcpy(f->pal, khr_hw_pal, KHR_PAL_SIZE);
    memcpy(f->oam, khr_hw_oam, KHR_OAM_SIZE);
    build_pages();
    f->pages = pages;
    f->state[0] = state[0];
    f->state[1] = state[1];
    khr_gpu2d_skip_frame(&in, &state[0], 0); /* the game's copy moves on as the drawing's will */
    khr_gpu2d_skip_frame(&in, &state[1], 1);
    f->top_is_a = top_is_a;
    f->cols = cols;
    f->between = interp_on && changed && gap == 2;
    f->want_pixels = render2d == R2D_CHECK;
    f->dump = 0;
    f->half_2d = half_2d;
    f->threaded = threaded;
    f->view = !headless && render2d == R2D_GPU && !f->dump;
    for (i = 0; i < dump_count; i++)
        if (dump_frames[i] == frame_no)
            f->want_pixels = f->dump = 1;
    if (threaded) {
        khr_host_sem_post(sem_go);
        khr_host_sem_wait(sem_taken, 0);
        if (render_sync) { /* KHR_RENDER_SYNC=1 (measuring): the game waits for the whole frame, as without the thread */
            khr_host_sem_wait(sem_free, 0);
            khr_host_sem_post(sem_free);
        }
        khr_prof_end(KHR_PROF_HANDOFF);
        return;
    }
    frame_inputs(f);
    frame_draw(f);
    if (headless && dump_count && last_dump) {
        fprintf(stderr, "khrevita: last frame dumped, exiting\n");
        exit(0);
    }
}

int khr_menu_request;

/* --- The player's buttons ---------------------------------------------------------------------------
 * khr_host_poll's buttons, and KHR_HOST_INPUT's (a script in KHR_INPUT's format, docs/port/input_scripts.md,
 * whose numbers count host polls: the frame number until the settings menu first opens, then also one per
 * poll of the open menu, every 16 ms; it tests the chord and the menu as the player meets them, headless too). */
static unsigned long host_step;
static unsigned int menu_suppress; /* held as the menu closed: kept from the game until released */

static unsigned int host_poll(void)
{
    const unsigned int keys = headless ? 0 : khr_host_poll();
    host_step++;
    return keys | script_keys(&host_script, host_step);
}

/* Start and Select together open the settings menu, and the game never sees that chord. Start reaches the
 * game at once; Select is held back for its first SELECT_WAIT VBlanks (a press that ends sooner reaches the
 * game afterwards, as long as it was), so that Start joining it makes the chord. Start pressed first and
 * Select then opens the menu too, but the game has had that Start (docs/port/vita.md "How to play"). From a
 * chord until both are released neither reaches the game. */
enum { SELECT_WAIT = 3 };
static unsigned int host_buttons(unsigned int raw)
{
    static int in_chord;
    static unsigned int select_for, select_owed;
    const unsigned int chord = KHR_KEY_START | KHR_KEY_SELECT;
    unsigned int out = raw;
    menu_suppress &= raw;
    out &= ~menu_suppress;
    if ((out & chord) == chord && !in_chord) {
        in_chord = 1;
        khr_menu_request = 1;
        select_for = select_owed = 0; /* the Select held back never reaches the game */
    }
    if (!(raw & chord))
        in_chord = 0;
    if (in_chord)
        return out & ~chord;
    if (out & KHR_KEY_SELECT) {
        if (select_for < SELECT_WAIT) {
            select_for++;
            out &= ~KHR_KEY_SELECT;
        }
    } else {
        if (select_for > 0 && select_for < SELECT_WAIT)
            select_owed = select_for; /* a short press, late but as long */
        select_for = 0;
        if (select_owed) {
            select_owed--;
            out |= KHR_KEY_SELECT;
        }
    }
    return out;
}

/* KHR_MENU_DUMP=N[,N...]: the one-screen picture with the menu over it written at those host polls, as
 * menu_<N>.ppm in the dump folder (the menu's pages for the gallery, tools/vita_gallery.py). */
static unsigned long menu_dumps[32];
static int menu_dump_count = -1;
static void write_ppm(const char *path, const uint32_t *px, int w, int h);

static void menu_dump_write(const uint32_t *one, unsigned long step)
{
    char path[320];
    mkdir(dump_dir, 0755);
    snprintf(path, sizeof path, "%s/menu_%05lu.ppm", dump_dir, step);
    write_ppm(path, one, KHR_LAYOUT_W, KHR_LAYOUT_H);
    fprintf(stderr, "khrevita: wrote %s\n", path);
}

static int menu_dump_due(void)
{
    int i;
    if (menu_dump_count < 0) {
        const char *env = getenv("KHR_MENU_DUMP");
        char *p = (char *)env;
        menu_dump_count = 0;
        while (p && *p && menu_dump_count < 32) {
            menu_dumps[menu_dump_count++] = strtoul(p, &p, 10);
            while (*p == ',' || *p == ' ')
                p++;
        }
    }
    for (i = 0; i < menu_dump_count; i++)
        if (menu_dumps[i] == host_step)
            return 1;
    return 0;
}

/* the one-screen picture with the menu, in software (no GL: headless) */
static void menu_dump_soft(void)
{
    static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
    khr_layout_render(pixels, pixels + W * H, one);
    khr_menu_render(one);
    menu_dump_write(one, host_step);
}

/* The settings menu (render/khr_menu.h): the game waits (its clock held) while the picture it left is
 * presented again with the menu over it, until the menu closes; "Quit game" ends the process here. */
static void menu_loop(void)
{
    unsigned int held = ~0u, keys = 0;
    khr_clock_hold(1);
    khr_menu_open();
    while (khr_menu_active() && !khr_menu_quit_chosen()) {
        keys = host_poll();
        khr_menu_keys(keys & ~held);
        held = keys;
        if (threaded < 0 || !threaded) {
            const int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
            if (menu_dump_due() && !(render2d != R2D_SOFT && khr_host_gl_current()))
                menu_dump_soft();
            if (render2d != R2D_SOFT && khr_host_gl_current()) {
                if (menu_dump_due()) {
                    static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
                    if (khr_layout_read_gl(top_is_a ? 0 : 1, one))
                        menu_dump_write(one, host_step);
                }
                khr_host_present_gl(top_is_a ? 0 : 1, NULL);
            }
        } else if (khr_host_sem_wait(sem_free, menu_dump_due() ? 0 : 100000) == 0) { /* a dump waits its turn */
            fr.present_only = 1;
            fr.dump_menu = menu_dump_due() ? host_step : 0;
            khr_host_sem_post(sem_go);
            khr_host_sem_wait(sem_taken, 0);
        }
        khr_host_sleep_ms(16);
    }
    if (khr_menu_quit_chosen()) {
        fprintf(stderr, "khrevita: exit (menu)\n");
        fflush(stderr);
        khr_host_quit();
    }
    khr_menu_request = 0;
    menu_suppress = keys; /* the button that closed it (Cross, Start) is not the game's */
    khr_clock_hold(0);
}

void khr_display_vblank(void)
{
    KhrGpuInput in;
    unsigned int host_keys, keys, top_is_a;
    int i, last_dump = 1;
    if (headless < 0)
        setup();
    frame_no++;
    khr_trace_player();
    khr_trace_triggers();
    khr_host_context_check();
    if (khr_prof_on() && (frame_no == 1 || frame_no % 600 == 0))
        fprintf(stderr, "khrevita: frame %lu\n", frame_no);
    {
        /* KHR_EXIT_FRAME=N: end the run cleanly at frame N (timed device runs) */
        static long exit_frame = -1;
        if (exit_frame < 0)
            exit_frame = getenv("KHR_EXIT_FRAME") ? atol(getenv("KHR_EXIT_FRAME")) : 0;
        if (exit_frame > 0 && frame_no >= (unsigned long)exit_frame) {
            fprintf(stderr, "khrevita: exit (frame %lu)\n", frame_no);
            fflush(stderr);
            exit(0);
        }
    }
    khr_prof_begin(KHR_PROF_SYNC);
    khr_vram_sync();
    khr_gx_vblank();
    khr_gx_check();
    khr_prof_end(KHR_PROF_SYNC);

    /* input for the frame that starts now */
    host_keys = host_buttons(host_poll());
    if (khr_menu_request) {
        menu_loop();
        host_keys = host_buttons(host_poll()); /* what is held as it closes is kept from the game until released */
    }
    {
        /* KHR_MENU_TEST=N: the settings menu shown over frame N only (dumps of it, headless) */
        static long menu_test = -1;
        if (menu_test < 0)
            menu_test = getenv("KHR_MENU_TEST") ? atol(getenv("KHR_MENU_TEST")) : 0;
        if (menu_test > 0 && frame_no == (unsigned long)menu_test)
            khr_menu_open();
        if (menu_test > 0 && frame_no == (unsigned long)menu_test + 1)
            khr_menu_keys(KHR_KEY_B);
    }
    if (!headless)
        khr_pxi_touch_vblank(khr_touch.down, khr_touch.x, khr_touch.y);
    keys = host_keys | script_keys(&script, frame_no);
    *(volatile uint16_t *)(khr_hw_io + 0x130) = (uint16_t)(~keys & 0x3ff);
    *(volatile uint16_t *)KHR_HW(0x027fffa8u) =
        (uint16_t)(0x2c00 & ~((keys & KHR_KEY_X ? 0x0400 : 0) | (keys & KHR_KEY_Y ? 0x0800 : 0)));

    khr_layout_update(); /* every frame: its choice waits for a scene to hold */
    for (i = 0; i < dump_count; i++)
        if (dump_frames[i] > frame_no)
            last_dump = 0;
    if (headless) {
        int wanted = 0;
        for (i = 0; i < dump_count; i++)
            wanted |= dump_frames[i] == frame_no;
        if (check_period && frame_no % check_period == 0)
            wanted = 1;
        if (!wanted) {
            /* nothing looks at the picture: only the windows' state moves on */
            memset(&in, 0, sizeof in);
            in.io = khr_hw_io;
            khr_gpu2d_skip_frame(&in, &state[0], 0);
            khr_gpu2d_skip_frame(&in, &state[1], 1);
            return;
        }
    }

    if (render2d != R2D_SOFT && !gl_failed2d && khr_host_gl_current()) {
        gpu_vblank(last_dump);
        return;
    }

    memset(&in, 0, sizeof in);
    build_pages();
    in.io = khr_hw_io;
    in.palette = khr_hw_pal;
    in.oam = khr_hw_oam;
    in.vram = &pages;
    for (i = 0; i < 4; i++)
        in.bank[i] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[i];
    top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
    if (*(volatile uint32_t *)khr_hw_io & 8) { /* DISPCNT: BG0 is the 3D */
        khr_prof_begin(KHR_PROF_3D);
        khr_render3d(khr_g3d_shown(), khr_hw_io, &pages, layer3d);
        khr_prof_end(KHR_PROF_3D);
        in.layer3d = layer3d;
    }
    khr_prof_begin(KHR_PROF_2D);
    khr_gpu2d_frame(&in, &state[0], 0, pixels + (top_is_a ? 0 : W * H), NULL);
    khr_gpu2d_frame(&in, &state[1], 1, pixels + (top_is_a ? W * H : 0), NULL);
    khr_prof_end(KHR_PROF_2D);

    last_gpu_frame = 0;
    for (i = 0; i < dump_count; i++)
        if (dump_frames[i] == frame_no)
            dump();
    if (headless) {
        if (dump_count && last_dump) {
            fprintf(stderr, "khrevita: last frame dumped, exiting\n");
            exit(0);
        }
        return;
    }
    khr_prof_begin(KHR_PROF_PRESENT);
    if (!(khr_host_gl_current() && khr_host_present_gl(top_is_a ? 0 : 1, pixels)))
        khr_host_present(pixels, W, H * 2);
    khr_prof_end(KHR_PROF_PRESENT);
    khr_prof_frame();
}
