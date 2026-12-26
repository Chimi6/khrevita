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
 * joined by '+': A B X Y L R START SELECT UP DOWN LEFT RIGHT; in KHR_HOST_INPUT also RS_UP ..., RS@x,y), KHR_RENDER3D=soft|check (the 3D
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
#include "../gfx/g3d_queue.h"
#include "khr_power.h"
#include "../gpu/gpu2d.h"
#include "../gpu/parts.h"
#include "khr_render3d.h"
#include "khr_gl2d.h"
#include "khr_hud.h"
#include "khr_icons.h"
#include "khr_layout.h"
#include "khr_menu.h"
#include "khr_photo.h"
#include "../mods/khr_mods.h"
#include "khr_script.h"
#include "khr_shortcuts.h"
#include "khr_gl3d.h"
#include <GLES2/gl2.h>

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
#define DUMP_MAX 64
static unsigned long dump_frames[DUMP_MAX];
static int dump_count;
static char dump_dir[256] = "build";
enum { R2D_SOFT, R2D_GPU, R2D_CHECK };
static int render2d = R2D_SOFT;
static int gl_scale = 1;
static unsigned long check_period;
static int gl_failed2d;
static int last_gpu_frame; /* the frame being dumped was composed on the GPU */
static int trace_motion = -1; /* KHR_TRACE_MOTION: the 3D pictures that differ from the one before counted ("moved") */
static int interp_on = -1;  /* KHR_INTERP: 3D between the game's frames (60 fps) */
static int gpu_timing;      /* KHR_PROF_GPU=1: wait for the GPU after the 3D and after the 2D (measuring) */

static KhrScript script;      /* KHR_INPUT: the game's buttons by frame (render/khr_script.c) */
static KhrScript host_script; /* KHR_HOST_INPUT: the player's buttons by host poll (below) */

static void load_script(KhrScript *sc, const char *env)
{
    if (khr_script_load(sc, env) < 0)
        exit(2);
}

static void setup(void)
{
    const char *env;
    headless = getenv("KHR_HEADLESS") && atoi(getenv("KHR_HEADLESS")) != 0;
    khr_g3d_unlimited = getenv("KHR_3D_LIMIT") ? !atoi(getenv("KHR_3D_LIMIT")) : !headless;
    if ((env = getenv("KHR_DUMP_DIR")) && *env)
        snprintf(dump_dir, sizeof dump_dir, "%s", env);
    if ((env = getenv("KHR_DUMP_FRAME"))) {
        char *p = (char *)env;
        while (*p && dump_count < DUMP_MAX) {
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

/* The live session's "dump" (khr_live.c): this frame's picture too. */
static int threaded = -1;

void khr_display_dump_now(void)
{
    static int slot;
    if (threaded > 0) /* (pictures are written by the thread that has the game's memory to itself) */
        return;
    dump_frames[slot++ % DUMP_MAX] = frame_no;
    if (dump_count < slot)
        dump_count = slot < DUMP_MAX ? slot : DUMP_MAX;
}

unsigned long khr_frame_number(void)
{
    return frame_no;
}

static void build_pages_of(KhrVramPages *to)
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
    khr_vram_build_pages(cnt, memory, to);
    for (area = KHR_AREA_ABG; area <= KHR_AREA_BOBJ; area++)
        for (p = 0; p < khr_vram_area_size[area] / KHR_VRAM_PAGE; p++)
            if (to->page[area][p])
                to->page[area][p] = khr_hw_vram + direct[area] + p * KHR_VRAM_PAGE;
}

static void build_pages(void)
{
    build_pages_of(&pages);
}

/* --- A VBlank's picture: begun, and drawn when its textures are loaded ----------------------------------
 * A VBlank's picture is the 2D as the frame that ended left it, with the 3D list that this VBlank shows. The DS draws
 * that list from line 214 on, 22 lines into the VBlank, with the texture memory of then: the game's VBlank handler has
 * run, and its main loop, woken by the VBlank, has sent the textures and palettes queued for the list (func_02014008).
 * So the 3D waits for that here (khr_display_loaded; runtime/khr_irq.c says when else). Drawn at once, a character
 * whose palette comes in that VBlank was a black silhouette for a frame. The 2D stays as it was at the VBlank: the GPU
 * has its own copy of its memory by then (khr_gl2d_sync), the software engines draw from `kept`. */
typedef struct Kept {
    uint8_t io[KHR_IO_SIZE], pal[KHR_PAL_SIZE], oam[KHR_OAM_SIZE], vram[KHR_VRAM_SIZE];
    KhrVramPages pages;
    int last_dump;
} Kept;
static Kept *kept;      /* not with a render thread */
static enum { NOTHING, BEGUN_SOFT, BEGUN_GPU } begun; /* this VBlank's picture waits for its textures */

static void keep_memory(int last_dump)
{
    int area, p;
    if (!kept && !(kept = malloc(sizeof *kept))) {
        fprintf(stderr, "khrevita: no memory for the display\n");
        exit(1);
    }
    memcpy(kept->io, khr_hw_io, KHR_IO_SIZE);
    memcpy(kept->pal, khr_hw_pal, KHR_PAL_SIZE);
    memcpy(kept->oam, khr_hw_oam, KHR_OAM_SIZE);
    memcpy(kept->vram, khr_hw_vram, KHR_VRAM_SIZE);
    kept->pages = pages;
    for (area = 0; area < KHR_AREA_COUNT; area++)
        for (p = 0; p < KHR_AREA_MAX_PAGES; p++)
            if (pages.page[area][p])
                kept->pages.page[area][p] = kept->vram + (pages.page[area][p] - khr_hw_vram);
    kept->last_dump = last_dump;
}

/* the software 2D engines' memory: what was kept */
static void kept_input(KhrGpuInput *in)
{
    int i;
    in->palette = kept->pal;
    in->oam = kept->oam;
    in->vram = &kept->pages;
    for (i = 0; i < 4; i++)
        in->bank[i] = kept->vram + 0x100000 + khr_vram_bank_offset[i];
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
            fprintf(f, "  %7.2f %7.2f z %6.3f w %8.1f rgb %2d %2d %2d st %7.1f %7.1f\n", v->x,
                    v->y, v->z, v->w, v->r, v->g, v->b, (double)v->s, (double)v->t);
        }
    }
    fclose(f);
}

/* The parts of the screens the layout shows by themselves, in software. */
static void soft_parts(void)
{
    static uint32_t part[W * H];
    const int top_is_a = (kept->io[0x305] & 0x80) != 0;
    KhrGpuInput in;
    KhrGpu2dState st;
    int lower, i;
    memset(&in, 0, sizeof in);
    memset(&st, 0, sizeof st);
    in.io = kept->io;
    kept_input(&in);
    if (kept->io[0] & 8) /* BG0 is the 3D */
        in.layer3d = layer3d;
    for (lower = 0; lower < 2; lower++) {
        unsigned char masks[KHR_LAYOUT_PARTS];
        const int n = khr_layout_parts(lower, masks);
        khr_layout_set_part(lower, 0, NULL);
        for (i = 0; i < n; i++) {
            khr_gpu2d_part(&in, &st, lower ? top_is_a : !top_is_a, masks[i], 0, part);
            khr_layout_set_part(lower, masks[i], part);
        }
    }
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
        const unsigned int top_is_a = (kept->io[0x305] & 0x80) != 0;
        /* by GL when the frame was composed on the GPU (widescreen and filtering as shown), else in software */
        if (!(last_gpu_frame && khr_layout_read_gl(top_is_a ? 0 : 1, one)))
            {
                soft_parts();
                khr_layout_render(pixels, pixels + W * H, one);
            }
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
    khr_gxdump_write(dump_dir, frame_no); /* KHR_DUMP_GX */
    if (getenv("KHR_DUMP_ARENA")) {
        extern void khr_arena_dump(const char *path);
        snprintf(path, sizeof path, "%s/arena_%05lu.bin", dump_dir, frame_no);
        khr_arena_dump(path);
    }
    if (getenv("KHR_DUMP_STATE")) { /* registers, palettes, OAM and VRAM as they are (debugging) */
        snprintf(path, sizeof path, "%s/state_%05lu.bin", dump_dir, frame_no);
        if ((f = fopen(path, "wb"))) {
            /* what the picture was drawn from: the memory kept, its textures as they are now */
            KhrVramPages now;
            int area, p;
            build_pages_of(&now);
            for (area = KHR_AREA_TEX; area <= KHR_AREA_TEXPAL; area++)
                for (p = 0; p < KHR_AREA_MAX_PAGES; p++)
                    if (now.page[area][p])
                        memcpy(kept->vram + (now.page[area][p] - khr_hw_vram), now.page[area][p], KHR_VRAM_PAGE);
            fwrite(kept->io, 1, KHR_IO_SIZE, f);
            fwrite(kept->pal, 1, KHR_PAL_SIZE, f);
            fwrite(kept->oam, 1, KHR_OAM_SIZE, f);
            fwrite(kept->vram, 1, KHR_VRAM_SIZE, f);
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
 * A frame goes in three steps. Its inputs at the VBlank: the 2D memory brought up to date for the GPU (khr_gl2d_sync)
 * and the 3D list taken (a copy, when a new one is shown). Its textures checked and sent (khr_gl3d_prepare) when the
 * game has loaded them in this VBlank. Both read the game's memory, so the game waits meanwhile. Then the drawing,
 * from the frame's own copy of the registers, palettes and OAM: the 3D (the in-between list at 60 fps), both engines' 2D and the
 * presentation. With a render thread (the Vita: khr_host_render_thread; KHR_RENDER_THREAD=0 turns it off)
 * all of them run on it, the drawing while the game goes on with its next frame; a VBlank that finds the
 * thread still drawing (after waiting up to KHR_RENDER_WAIT microseconds, default 8000) is not drawn (the
 * game is never held back longer). Without one, both run here at the VBlank. Dumps and the 2D check draw
 * here. */
typedef struct Ahead Ahead;
typedef struct Frame {
    unsigned long frame;
    uint8_t io[KHR_IO_SIZE], pal[KHR_PAL_SIZE], oam[KHR_OAM_SIZE];
    KhrVramPages pages;   /* the 2D's */
    KhrVramPages pages3d; /* the textures', once the game has loaded them */
    KhrGpu2dState state[2]; /* the windows' state at the frame's start */
    int top_is_a, cols, sharp, want_pixels, between, dump;
    int threaded; /* drawn on the render thread */
    int present_only; /* the picture presented again as it is (the settings menu over it) */
    unsigned long dump_menu; /* with present_only: the picture written as a menu dump at this host poll (KHR_MENU_DUMP) */
    int larger;         /* the sizes of the HUD and the bubbles then */
    unsigned int parts; /* what the layout showed as it was drawn (parts_shown) */
    int view; /* only the parts of the screens the layout shows are drawn (with a window; not for dumps or checks) */
    struct Ahead *ahead; /* what the helper made for its 3D list (NULL: nothing) */
    int paused; /* the game is paused (khr_layout_paused) */
    int photo; /* photo mode: the last 3D list as photo_view sees it, without the 2D */
    KhrPhotoView photo_view;
    int place;         /* khr_layout_place */
    int hold;           /* drawn but not shown: the picture before stays (khr_layout_frozen) */
    unsigned long held; /* VBlanks not drawn on purpose so far (khr_layout_frozen) */
    unsigned int keys; /* the buttons held */
    int half_2d; /* a 2D-only screen drawn at most every other frame (KHR_2D_HALF, on with the render thread) */
} Frame;

#define BETWEEN_SERIAL 0x80000000u /* set in the serial of a picture between two lists */
static Frame fr;
static unsigned long held_so_far;
static KhrG3dList rlists[2]; /* the drawing's copies of the last two lists shown: rlists[rcur] the newer */
static int rcur;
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
    }
}

/* the frame's textures (the game waits; it has loaded them) */
static void frame_textures(Frame *f)
{
    if (rd32_io(f->io) & 8)
        khr_gl3d_prepare(&rlists[rcur], f->io, &f->pages3d);
}

/* --- The 3D made ready ahead of its VBlank ------------------------------------------------------------
 * With a render thread, a helper thread on the third core starts on each list the moment the game closes it, a
 * VBlank before it can be shown: the picture between it and the one before, and both pictures' vertices, which
 * otherwise are the largest part of the render thread's work and all fall due in the frame that shows it. The
 * render thread takes what is ready (waits for what is being made), and makes itself what was not asked for.
 * Two sets of results, by the list's serial, so that one is drawn while the next is made. */
struct Ahead {
    KhrG3dList older, newer;     /* the lists' polygons and vertices are the engine's (khr_g3d_after_swap) */
    KhrG3dList between;          /* the helper's own */
    KhrGl3dBuilt *built[3];      /* the between picture's vertices, the newer list's, the between picture's first half */
    KhrG3dList between2;         /* the second half's translucent polygons */
    KhrGl3dHalf half[2];
    volatile int half_taken, half_there; /* the first half: some thread has begun it; done */
    int want_between, textures_on, cols;
    int rested;                  /* closed while the pictures between rested: none is made for it later either */
    volatile uint32_t serial;    /* the newer list's; 0: nothing */
    volatile int stage;          /* 1: the between picture is there (or was not wanted) */
    volatile int newer_there;    /* 1: the newer's vertices are */
};
static Ahead ahead[2];
static unsigned long list_gap; /* VBlanks between the last two lists shown */
static unsigned long gap_before; /* and between the two before */

/* Whether a list that comes now gets a picture between it and the one before. Lists come two VBlanks apart; one a VBlank late (a sound read from
 * the card as Sora jumps) and the next at once are no reason to drop it: the whole view would go a full step and stand, just when it moves
 * fast. Not where lists come every VBlank for good (their 3D is at 60 itself), nor after a stop. */
static int in_step(void)
{
    return list_gap <= 4 && !(list_gap == 1 && gap_before <= 1);
}

/* Too much to draw for 60 (a high-poly mod in Castle Oblivion: 40 pictures a second, at uneven steps): the pictures between rest, and the game's
 * own 30 come evenly. Begins after REST_WINDOWS windows in a row of REST_LISTS lists (a second each) with a third of their second pictures missed;
 * ends when the lists have been a seventh smaller for half a second, or to try again after 20 s (then 40, to 160: it may have been the card, not
 * the scene). Views under REST_POLYS are never too much: what is missed there is a load. KHR_3D_REST=0: never. */
enum { REST_LISTS = 30, REST_MISSED = 10, REST_WINDOWS = 2, REST_LIGHTER = 15, REST_POLYS = 900, REST_TRY = 600, REST_TRY_MOST = 4800 };
static int resting, rest_allowed = 1;
static void rest_count(int polys, unsigned int missed)
{
    static unsigned int missed0;
    static int lists, heavy, sum, limit, lighter, rested, try_after = REST_TRY;
    if (!rest_allowed || !interp_on) {
        resting = 0;
        return;
    }
    if (khr_fast_clock() || khr_speed() > 1) { /* a scripted run's start; no pictures between at twice the speed */
        lists = heavy = sum = 0;
        missed0 = missed;
        return;
    }
    if (resting) {
        lighter = polys < limit ? lighter + 1 : 0;
        if (lighter >= REST_LIGHTER)
            try_after = REST_TRY;
        else if (++rested < try_after)
            return;
        else if (try_after < REST_TRY_MOST)
            try_after *= 2;
        resting = lists = heavy = sum = 0;
        missed0 = missed;
        fprintf(stderr, "khrevita: pictures between again (%d polygons)\n", polys);
        return;
    }
    sum += polys;
    if (++lists < REST_LISTS)
        return;
    heavy = missed - missed0 >= REST_MISSED && sum / lists >= REST_POLYS ? heavy + 1 : 0;
    if (heavy >= REST_WINDOWS) {
        resting = 1;
        lighter = rested = 0;
        limit = sum / lists * 6 / 7;
        fprintf(stderr, "khrevita: pictures between rest (%d polygons, %u of %d missed)\n", sum / lists, missed - missed0, lists);
    }
    missed0 = missed;
    lists = sum = 0;
}
static volatile int want_helper;
static volatile int helper; /* 1: there is a helper thread */
static void *sem_ahead, *sem_stage;
static Ahead *volatile ahead_job;
static KhrG3dList last_closed; /* where the list closed last lies */
static volatile unsigned long drawn_frame; /* the last frame the render thread finished */
static int ahead_cols, ahead_textures = 1;

static void ahead_wait(volatile int *there)
{
    while (!*there)
        khr_host_sem_wait(sem_stage, 1000);
    __sync_synchronize();
}

/* The newer list's vertices: a thread of its own beside the helper, on whichever core has nothing better to do. One after the other on the third
 * core they took 39 ms a list with a high-poly Sora on Destiny Islands' beach, of the 33 there are (30 pictures a second, the other two cores
 * half idle). */
static void *sem_newer;
static int newer_apart;

/* The picture between is made by two threads, a half each: by one it took 28 ms at that beach, and is due some 16 after the list is closed. */
static KhrG3dInterp between_work;
static void *sem_half, *sem_halves_done;
static int in_halves;

static void build_half(Ahead *a)
{
    khr_gl3d_between_half(a->built[2], &between_work, &a->older, &a->newer, 0, &a->between, a->textures_on, a->cols, &a->half[0]);
    __sync_synchronize();
    a->half_there = 1;
    khr_host_sem_post(sem_halves_done);
}

static void half_thread(void)
{
    for (;;) {
        Ahead *a;
        khr_host_sem_wait(sem_half, 0);
        a = ahead_job;
        __sync_synchronize();
        if (a && !a->half_there && __sync_bool_compare_and_swap(&a->half_taken, 0, 1))
            build_half(a);
    }
}

static int build_between(Ahead *a)
{
    if (!in_halves)
        return khr_gl3d_build_between(a->built[0], &between_work, &a->older, &a->newer, &a->between, a->newer.serial | BETWEEN_SERIAL,
                                      a->textures_on, a->cols);
    if (!khr_g3d_between_plan(&between_work, &a->older, &a->newer))
        return 0;
    __sync_synchronize();
    a->half_taken = 0; /* (1 till now: nothing to take) */
    khr_host_sem_post(sem_half);
    khr_gl3d_between_half(a->built[0], &between_work, &a->older, &a->newer, 1, &a->between2, a->textures_on, a->cols, &a->half[1]);
    if (__sync_bool_compare_and_swap(&a->half_taken, 0, 1))
        build_half(a); /* no core had time for it */
    while (!a->half_there)
        khr_host_sem_wait(sem_halves_done, 1000);
    __sync_synchronize();
    return khr_gl3d_between_end(&between_work, &a->older, &a->newer, &a->between, &a->between2, &a->half[0], &a->half[1],
                                a->newer.serial | BETWEEN_SERIAL);
}

static void build_newer(Ahead *a)
{
    khr_gl3d_build(a->built[1], &a->newer, a->textures_on, a->cols);
    __sync_synchronize();
    a->newer_there = 1;
    khr_host_sem_post(sem_stage);
}

static void newer_thread(void)
{
    for (;;) {
        Ahead *a;
        khr_host_sem_wait(sem_newer, 0);
        a = ahead_job;
        __sync_synchronize();
        if (a && !a->newer_there)
            build_newer(a);
    }
}

static void helper_thread(void)
{
    for (;;) {
        Ahead *a;
        khr_host_sem_wait(sem_ahead, 0);
        a = ahead_job;
        __sync_synchronize();
        if (!a || a->stage)
            continue;
        khr_prof_begin(KHR_PROF_AHEAD);
        a->between.serial = 0;
        if (a->want_between && build_between(a))
            a->between.serial = a->newer.serial | BETWEEN_SERIAL; /* (its polygons are there only where built[0] had no room) */
        else
            a->between.serial = 0;
        __sync_synchronize();
        a->stage = 1;
        khr_host_sem_post(sem_stage);
        if (!newer_apart)
            build_newer(a);
        khr_prof_end(KHR_PROF_AHEAD);
    }
}

/* the game's thread, at a SwapBuffers: the helper is done with the lists it reads before the engine reuses one */
static void before_swap(void)
{
    if (ahead_job) {
        ahead_wait(&ahead_job->stage);
        ahead_wait(&ahead_job->newer_there);
    }
}

static void after_swap(const KhrG3dList *list)
{
    Ahead *a = &ahead[list->serial & 1];
    const int follows = last_closed.serial != 0 && last_closed.serial + 1 == list->serial;
    if (fr.ahead == a && drawn_frame != fr.frame) { /* the picture being drawn uses it: this list goes without */
        last_closed = *list;
        return;
    }
    a->serial = 0;
    a->older = last_closed;
    a->newer = *list;
    a->rested = resting;
    a->want_between = interp_on && khr_speed() == 1 && !a->rested && follows && in_step();
    a->textures_on = ahead_textures;
    a->cols = ahead_cols;
    last_closed = *list;
    if (a->newer.npolys == 0)
        return;
    a->half_taken = 1;
    a->half_there = 0;
    a->stage = a->newer_there = 0;
    a->serial = list->serial;
    __sync_synchronize();
    ahead_job = a;
    khr_host_sem_post(sem_ahead);
    if (newer_apart)
        khr_host_sem_post(sem_newer);
}

/* The helper's work for the picture of `f`, or NULL. */
static const KhrG3dList *ahead_list(const Frame *f)
{
    Ahead *a = f->ahead;
    const KhrG3dList *newer = &rlists[rcur];
    int between;
    if (!a || a->serial == 0 || a->serial != newer->serial)
        return NULL;
    between = f->between && a->want_between && rlists[rcur ^ 1].serial + 1 == newer->serial;
    if (f->between && !between && rlists[rcur ^ 1].serial + 1 == newer->serial)
        return NULL; /* a between picture nobody asked for: made here */
    ahead_wait(between ? &a->stage : &a->newer_there);
    if (between && (a->between.serial == 0 ||
                    (a->between.npolys == 0 && !khr_gl3d_built_fits(a->built[0], f->io, gl_scale))))
        return NULL; /* (built for another size or view, just changed in the menu: made here) */
    khr_gl3d_use_built(a->built[between ? 0 : 1]);
    if (between)
        khr_prof_count(KHR_COUNT_BETWEEN, 1);
    return between ? &a->between : newer;
}

/* The 3D list to draw: on the VBlank a new list comes (every other one, 30 a second) the picture halfway
 * between it and the one before, on the next the new one itself: the 3D moves every VBlank, half a game
 * frame (17 ms) late (gfx/g3d_interp.h). When lists come every VBlank for good, or not one after the other, the list as it is (in_step). */
static const KhrG3dList *list_to_draw(const Frame *f)
{
    static KhrG3dInterp work;
    static KhrG3dList between;
    const KhrG3dList *newer = &rlists[rcur], *older = &rlists[rcur ^ 1], *ready;
    khr_prof_begin(KHR_PROF_INTERP);
    ready = ahead_list(f); /* (waiting for the helper counts as the interpolation's) */
    khr_prof_end(KHR_PROF_INTERP);
    if (ready)
        return ready;
    if (!f->between || older->serial == 0 || older->serial + 1 != newer->serial)
        return newer;
    khr_prof_begin(KHR_PROF_INTERP);
    if (getenv("KHR_TEST_HALVES")) { /* the two threads' way, one half after the other (to compare the pictures) */
        static KhrGl3dBuilt *b[2];
        static KhrG3dList between2;
        KhrGl3dHalf half[2];
        const int on = f->io[0x60] & 1;
        if (!b[0])
            b[0] = khr_gl3d_built_new(), b[1] = khr_gl3d_built_new();
        if (khr_g3d_between_plan(&work, older, newer)) {
            khr_gl3d_between_half(b[0], &work, older, newer, 0, &between, on, f->cols, &half[0]);
            khr_gl3d_between_half(b[1], &work, older, newer, 1, &between2, on, f->cols, &half[1]);
            if (khr_gl3d_between_end(&work, older, newer, &between, &between2, &half[0], &half[1], newer->serial | BETWEEN_SERIAL)) {
                static int said;
                if (!said++)
                    fprintf(stderr, "khrevita: pictures between made in halves\n");
                khr_gl3d_use_built(b[1]);
                khr_prof_end(KHR_PROF_INTERP);
                return &between;
            }
        }
    }
    if (!khr_g3d_interpolate(&work, older, newer, 0.5f, &between) || between.npolys == 0) {
        khr_prof_end(KHR_PROF_INTERP);
        return newer;
    }
    khr_prof_end(KHR_PROF_INTERP);
    khr_prof_count(KHR_COUNT_BETWEEN, 1);
    between.serial = newer->serial | BETWEEN_SERIAL; /* not the list itself (khr_gl3d_draw draws a list once) */
    return &between;
}

/* Photo mode: the 3D list held, from its free camera, with its textures (the game stands still: they are the list's). */
static const KhrG3dList *photo_list(Frame *f)
{
    const KhrG3dList *list = khr_photo_list(&rlists[rcur], &f->photo_view);
    if (list)
        khr_gl3d_prepare(list, f->io, &f->pages3d);
    return list;
}

/* The fps counter (the settings menu's): frames presented and the game's lists, each second of host time. */
static volatile unsigned int game_lists;
static void count_fps(void)
{
    static unsigned long long t0;
    static unsigned int drawn, lists0, film0;
    static int film;
    const unsigned long long now = khr_host_counter();
    drawn++;
    if (!t0) {
        t0 = now;
        lists0 = game_lists;
    } else if (now - t0 >= khr_host_counter_hz()) {
        const unsigned int pictures = khr_movie_pictures();
        const int film1 = khr_movie_shown();
        if (film1 == film) /* (not the second in which one begins or ends) */
            khr_menu_set_fps((int)drawn, (int)(game_lists - lists0), film ? (int)(pictures - film0) : -1);
        film = film1;
        film0 = pictures;
        t0 = now;
        drawn = 0;
        lists0 = game_lists;
    }
}

static unsigned long long frame_start; /* when the render thread got it */

/* Which parts of the two screens the layout shows, as a number. */
static unsigned int parts_shown(void)
{
    unsigned int n = 0;
    int i, x, y, w, h;
    for (i = 0; i < 2; i++)
        n = n * 16777619u + (khr_layout_screen_view(i, &x, &y, &w, &h)
                                 ? (unsigned)x + 256u * ((unsigned)y + 256u * ((unsigned)w + 257u * (unsigned)h)) + (unsigned)khr_layout_shows_whole(i) * 40503u : 0);
    return n;
}

static int fill_traced(void)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_TRACE_FILL") && atoi(getenv("KHR_TRACE_FILL"));
    return on;
}

static int whole2d_env(void)
{
    static int v = -2;
    if (v == -2)
        v = getenv("KHR_2D_WHOLE") ? atoi(getenv("KHR_2D_WHOLE")) : -1;
    return v;
}

/* Where this frame's 3D differs from the one drawn before (khr_gl2d_set_3d_box): the polygons that are not the same at the same place in both
 * lists, with the same texture; all of both where the lists have not as many or are long; the whole screen where one of the registers that make the
 * rest of its picture changed (the rear plane, fog, edges, the 3D's control). */
enum { BOX_POLYS = 512, BOX_VERTS = 4 * BOX_POLYS };
static void box_3d(const KhrG3dList *list, const uint8_t *io)
{
    static uint8_t then[0x90 + 4];
    static KhrG3dPolygon polys[BOX_POLYS];
    static unsigned int texture[BOX_POLYS];
    static KhrG3dVertex verts[BOX_VERTS];
    static int npolys = -1, nverts; /* of the one before; -1: none kept */
    static unsigned long uploads;
    static float before[4];
    static int there;
    uint8_t regs[0x90 + 4];
    float now[4] = {W, H, 0, 0}, moved[4] = {W, H, 0, 0};
    const int hofs = (io[0x10] | io[0x11] << 8) & 0x1ff, right = hofs > 255 ? hofs - 512 : hofs; /* BG0 scrolled: the 3D that far to the left */
    const int keeps = list && list->npolys <= BOX_POLYS && list->nverts <= BOX_VERTS;
    const int compare = keeps && npolys == list->npolys && nverts == list->nverts && uploads == khr_gl3d_uploads();
    int p, v, k;
    memcpy(regs, io + 0x330, 0x90);
    memcpy(regs + 0x90, io + 0x60, 2);
    memcpy(regs + 0x92, io + 0x10, 2);
    for (p = 0; list && p < list->npolys; p++) {
        const KhrG3dPolygon *q = &list->polys[p];
        const unsigned int tex = keeps ? khr_gl3d_prepared(q->tex, q->pltt) : 0;
        const int same = compare && !memcmp(q, &polys[p], sizeof *q) && tex == texture[p] &&
                         !memcmp(&list->verts[q->first], &verts[q->first], sizeof *verts * (size_t)q->count);
        for (v = q->first; v < q->first + q->count; v++)
            for (k = 0; k < (compare && !same ? 2 : 1); k++) {
                const KhrG3dVertex *at = k ? &verts[v] : &list->verts[v];
                float *to = k ? moved : now;
                for (;;) {
                    to[0] = at->x < to[0] ? at->x : to[0];
                    to[1] = at->y < to[1] ? at->y : to[1];
                    to[2] = at->x > to[2] ? at->x : to[2];
                    to[3] = at->y > to[3] ? at->y : to[3];
                    if (to == moved || !compare || same)
                        break;
                    to = moved;
                }
            }
        if (keeps)
            texture[p] = tex;
    }
    if (!list || !there || memcmp(regs, then, sizeof regs)) {
        khr_gl2d_set_3d_box(0, 0, W, H);
    } else {
        if (!compare)
            for (k = 0; k < 4; k++)
                moved[k] = (k < 2) == (before[k] < now[k]) ? before[k] : now[k];
        if (moved[2] < moved[0])
            khr_gl2d_set_3d_box(0, 0, 0, 0);
        else
            khr_gl2d_set_3d_box((int)moved[0] - 2 - right, (int)moved[1] - 2, (int)moved[2] + 3 - right, (int)moved[3] + 3);
    }
    there = list != NULL;
    npolys = keeps ? list->npolys : -1;
    if (keeps)
        nverts = list->nverts;
    if (keeps && list->npolys) { /* (an empty list may have no arrays) */
        memcpy(polys, list->polys, sizeof *polys * (size_t)npolys);
        memcpy(verts, list->verts, sizeof *verts * (size_t)nverts);
    }
    uploads = khr_gl3d_uploads();
    memcpy(then, regs, sizeof then);
    memcpy(before, now, sizeof before);
}

/* KHR_TRACE_FILL=1: every frame is drawn, headless too, and a line gives the dots its passes drew and the picture's hash (the same with and
 * without KHR_LAYOUT_KEEP=0, where nothing went wrong). */
static void fill_trace(const Frame *f)
{
    static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
    static unsigned long long then[KHR_COUNT_N];
    uint32_t h[2] = {2166136261u, 1};
    int i;
    if (!fill_traced())
        return;
    if (!khr_layout_read_gl(f->top_is_a ? 0 : 1, one))
        return;
    for (i = 0; i < KHR_LAYOUT_W * KHR_LAYOUT_H; i++) {
        h[0] = (h[0] ^ one[i]) * 16777619u;
        h[1] = (h[1] << 5 | h[1] >> 27) + one[i];
    }
    fprintf(stderr, "khrevita: fill %lu", f->frame);
    for (i = KHR_COUNT_LAYER_KPX; i <= KHR_COUNT_BLENDED_KPX; i++) {
        fprintf(stderr, " %llu", khr_prof_counted(i) - then[i]);
        then[i] = khr_prof_counted(i);
    }
    fprintf(stderr, " %s %08x%08x\n", khr_layout_name(), (unsigned)h[0], (unsigned)h[1]);
}

/* What a menu's opening, a turn of its page and a move of its cursor cost to look at (KHR_PROF): from the button, or the first change, until its
 * picture has stood still for WATCH_STILL frames but for sprites and the 3D. The longest time from one picture to the next, and the VBlanks
 * for which none was drawn. The same for every way of showing the menus, so that they can be compared. */
enum { WATCH_STILL = 10 };
static unsigned long long watch_last;
static void menu_watch(const Frame *f)
{
    static unsigned long last_frame, first_frame;
    static int place = -1, from_place, running, still, missed, pressed, frames;
    static unsigned long long longest;
    static unsigned int keys, faded;
    static unsigned long held;
    static int held_all;
    const unsigned long long now = khr_host_counter();
    const unsigned int fade = rd32_io(f->io + 0x6c) | rd32_io(f->io + 0x106c) << 16;
    const int moved = f->place != place, press = (f->keys & ~keys) != 0 && (f->place >= 0 || (f->keys & ~keys & KHR_KEY_START));
    const int change = (f->place >= 0 && (khr_gl2d_busy(0) || khr_gl2d_busy(1))) || fade != faded; /* (a field's map moves all the time) */
    const int holds = (int)(f->held - held); /* VBlanks for which the layout let the picture before stand on purpose (khr_layout_frozen) */
    if (!khr_prof_on())
        return;
    if ((press || moved || (change && f->place >= 0)) && !running) {
        running = 1;
        missed = frames = pressed = held_all = 0;
        longest = 0;
        from_place = place;
        first_frame = f->frame;
    }
    if (running) {
        pressed |= press;
        still = change || press || moved ? 0 : still + 1;
        frames++;
        if (watch_last) {
            const unsigned long long hold = khr_host_counter_hz() / 60 * (unsigned long long)holds, gap = now - watch_last > hold ? now - watch_last - hold : 0;
            missed += (int)(f->frame - last_frame) - 1 - holds;
            held_all += holds;
            longest = gap > longest ? gap : longest;
        }
        if (still >= WATCH_STILL || (still && frames > 600)) {
            const char *what = from_place < 0 && f->place >= 0 ? "opened" : from_place >= 0 && f->place < 0 ? "closed"
                               : from_place != f->place ? "page turned" : f->place >= 0 && pressed ? "cursor moved" : NULL;
            char text[200];
            running = 0;
            snprintf(text, sizeof text, "khrevita: menu %s: %d frames from %lu on, longest %.1f ms, %d VBlanks missed, %d held (menu %d, page %d, layout %s)\n", what ? what : "",
                     frames - WATCH_STILL, first_frame, (double)longest * 1000.0 / (double)khr_host_counter_hz(), missed, held_all, f->place < 0 ? -1 : f->place >> 8, f->place < 0 ? -1 : (f->place & 255) - 1,
                     khr_layout_name());
            if (what)
                khr_prof_note(text);
        }
    }
    held = f->held;
    place = f->place;
    keys = f->keys;
    faded = fade;
    last_frame = f->frame;
    watch_last = now;
}

/* the frame drawn and presented (from its own copies of the registers) */
static void frame_draw(Frame *f)
{
    KhrGpuInput in;
    KhrGpu2dState st[2];
    static int drew_last[2], skipped[2], middle;
    unsigned int tex3d = 0;
    int w3d = 0, h3d = 0, e, i, redrawn = 0;
    memset(&in, 0, sizeof in);
    in.io = f->io;
    in.palette = f->pal;
    in.oam = f->oam;
    in.vram = &f->pages;
    for (i = 0; i < 4; i++)
        in.bank[i] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[i];
    f->parts = parts_shown();
    f->larger = khr_layout_hud_size() + 4 * khr_layout_talk_size();
    st[0] = f->state[0];
    st[1] = f->state[1];
    khr_gl3d_set_columns(f->cols);
    khr_gl2d_plan_hud(f->io, render2d == R2D_GPU ? f->cols : 0);
    if (khr_hud_trace()) { /* KHR_TRACE_HUD=1: each change of the HUD's place, and why; every frame is drawn then (headless too) */
        static int was = -1;
        int now = khr_hud_now->on | khr_hud_message << 1;
        for (i = 0; i < KHR_HUD_ROWS; i++)
            now |= khr_hud_notice[i] ? 4 : 0;
        if (now != was)
            fprintf(stderr, "khrevita: HUD %lu %s%s%s dispcnt %08x bldcnt %04x rear %08x bg %08x %08x\n", f->frame, khr_hud_now->on ? "edges" : "middle",
                    khr_hud_message ? " message" : "", now & 4 ? " notice" : "", (unsigned)rd32_io(f->io), (unsigned)(rd32_io(f->io + 0x50) & 0xffff), (unsigned)rd32_io(f->io + 0x350),
                    (unsigned)rd32_io(f->io + 8), (unsigned)rd32_io(f->io + 12));
        was = now;
    }
    /* Widescreen has nothing beyond the DS's columns where the 2D makes the picture: no 3D, or one laid over the 2D
     * (its rear plane see-through: the story's talk scenes, 2D rooms with their people as flat 3D). Black bars there,
     * where the 2D's backdrop colour would show (a bright blue in every such scene). Fields, battles and 3D events have an
     * opaque rear plane. The game's Pause box over a talk scene has one too (it darkens the scene): there it stays as it was. */
    if (!(rd32_io(f->io) & 8) || !(rd32_io(f->io + 0x350) & 0x1f0000))
        middle = 1;
    else if (!f->paused)
        middle = 0;
    khr_layout_set_middle_only(f->cols && middle);
    if (khr_sharp_size(f->sharp, !f->top_is_a, f->cols, &w3d, &h3d)) { /* a sharper 3D, the 2D laid over it (khr_gl2d_lay) */
        khr_gl3d_set_size(w3d, h3d);
        khr_gl2d_set_split(1);
    } else {
        khr_gl3d_set_size(0, 0);
        khr_gl2d_set_split(khr_hud_now->size.n > 0); /* (parts of the 2D drawn larger: only that way) */
    }
    w3d = h3d = 0;
    if (rd32_io(f->io) & 8) { /* DISPCNT: BG0 is the 3D */
        const KhrG3dList *list = f->photo ? photo_list(f) : list_to_draw(f);
        if (trace_motion < 0)
            khr_gl3d_hash_places = trace_motion = getenv("KHR_TRACE_MOTION") && atoi(getenv("KHR_TRACE_MOTION"));
        if (trace_motion && list) { /* how many of the pictures shown one after the other differ (places only) */
            static uint32_t before;
            uint32_t h = 2166136261u;
            int v;
            for (v = 0; !khr_gl3d_places(list, &h) && v < list->nverts; v++) {
                uint32_t w[2];
                memcpy(w, &list->verts[v].x, sizeof w);
                h = ((h ^ w[0]) * 16777619u ^ w[1]) * 16777619u;
            }
            khr_prof_count(KHR_COUNT_MOVED, h != before);
            if (h != before)
                khr_power_moved();
            before = h;
        }
        khr_prof_begin(KHR_PROF_3D);
        if (list)
            tex3d = khr_render3d_gl(list, f->io, &f->pages3d, gl_scale, render2d == R2D_CHECK ? layer3d : NULL, &w3d,
                                    &h3d);
        if (!tex3d || render2d == R2D_CHECK) {
            if (!tex3d) {
                if (list)
                    khr_render3d(list, f->io, &f->pages3d, layer3d);
                else
                    memset(layer3d, 0, sizeof layer3d);
            }
            in.layer3d = layer3d;
        }
        if (khr_layout_keeps())
            box_3d(list, f->io);
        khr_gl2d_set_3d_version(khr_gl3d_version());
        if (gpu_timing)
            glFinish(); /* KHR_PROF_GPU: the GPU's time counted where its work is sent */
        khr_prof_end(KHR_PROF_3D);
    }
    khr_power_gpu_starts(); /* the 3D's scene is sent: the GPU begins to shade */
    khr_prof_begin(KHR_PROF_2D);
    {
        /* The one-screen menus are kept as a picture (khr_layout_keeps): they take the screens without their master brightness, and only what
         * changed of them. Not where the DS's own screens are looked at. */
        static int kept_last;
        const int modes = (int)((rd32_io(f->io) >> 16) & 3) < 2;
        const int keeps = render2d == R2D_GPU && modes && khr_layout_keeps() && (whole2d_env() == 0 || (whole2d_env() < 0 && f->view && !f->want_pixels));
        const int fades = keeps && khr_layout_fades();
        khr_gl2d_set_boxed(keeps);
        khr_gl2d_set_unfaded(fades);
        for (e = 0; e < 2; e++) {
            const uint32_t dispcnt = rd32_io(f->io + (e ? 0x1000 : 0)), master = rd32_io(f->io + (e ? 0x106c : 0x6c));
            const int blank = !((dispcnt >> 16) & 3) || (dispcnt & 0x80), coefficient = (int)(master & 31) > 16 ? 16 : (int)(master & 31);
            khr_layout_set_fade(e, fades && !blank && (master >> 14 & 3) != 3 ? (int)(master >> 14 & 3) : 0, coefficient);
            if (keeps + fades != kept_last)
                drew_last[e] = 0;
        }
        kept_last = keeps + fades;
    }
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
            if (khr_gl2d_set_view(e, vx, vy, vw, vh))
                drew_last[e] = 0; /* more of it may show than was drawn: now, whatever its turn */
        }
        {
            const int whole2d = whole2d_env();
            unsigned char masks[KHR_LAYOUT_PARTS];
            const int n = khr_layout_parts((e == 0) != (f->top_is_a != 0), masks);
            if (khr_gl2d_set_parts(e, n, masks))
                drew_last[e] = 0; /* not those of the picture kept */
            /* (KHR_2D_WHOLE=0 also where the DS's screens are written: they are then stale, the one-screen picture must not be) */
            khr_gl2d_parts_alone(e, n && (whole2d == 0 || (whole2d < 0 && f->view && !f->want_pixels)) &&
                                        !khr_layout_shows_whole((e == 0) != (f->top_is_a != 0)));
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
        redrawn |= !ok || drew_last[e];
        if (!ok) {
            KhrGpuInput soft = in;
            if (!f->threaded)
                kept_input(&soft);
            soft.layer3d = in.layer3d;
            st[e] = before;
            khr_gpu2d_frame(&soft, &st[e], e, dst, NULL);
            khr_gl2d_set_pixels(e, dst);
        } else if (render2d == R2D_CHECK) {
            static uint32_t soft[W * H];
            KhrGpu2dState s = before;
            KhrGpuInput from = in;
            kept_input(&from);
            khr_gpu2d_frame(&from, &s, e, soft, NULL);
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
        fill_trace(f);
        if (fill_traced())
            menu_watch(f);
        khr_prof_frame();
        return;
    }
    static int unshown; /* something was drawn while the picture before was held */
    redrawn |= unshown;
    unshown = f->hold && redrawn;
    if (!f->hold) {
        /* nothing on the screen changed since the picture presented last: it stays (presented anew a few times a
         * second all the same) */
        static unsigned int shown3d, look;
        static int kept;
        const unsigned int now3d = khr_gl3d_version(), now_look = khr_layout_look() * 31u + khr_menu_look() * 7u + (unsigned int)f->top_is_a;
        if (f->threaded && !redrawn && now3d == shown3d && now_look == look && ++kept < 15) {
            khr_prof_count(KHR_COUNT_KEPT, 1);
        } else {
            kept = 0;
            shown3d = now3d;
            look = now_look;
            khr_prof_begin(KHR_PROF_PRESENT);
            if (!(khr_host_gl_current() && khr_host_present_gl(f->top_is_a ? 0 : 1, NULL)))
                khr_host_present(pixels, W, H * 2);
            khr_prof_end(KHR_PROF_PRESENT);
        }
    }
    menu_watch(f);
    count_fps();
    khr_prof_frame();
}

static void menu_dump_write(const uint32_t *one, unsigned long step);

/* the helper started by the thread that draws, once the 3D is set up (its memory comes from GL) */
static void helper_start(void)
{
    int i;
    want_helper = 0;
    for (i = 0; i < 2; i++) {
        ahead[i].built[0] = khr_gl3d_built_new();
        ahead[i].built[1] = khr_gl3d_built_new();
        ahead[i].built[2] = khr_gl3d_built_new();
        if (!ahead[i].built[0] || !ahead[i].built[1] || !ahead[i].built[2])
            return;
    }
    sem_ahead = khr_host_sem(0);
    sem_stage = khr_host_sem(0);
    sem_newer = khr_host_sem(0);
    if (!sem_ahead || !sem_stage || !khr_host_helper_thread(helper_thread, 0))
        return;
    rest_allowed = !(getenv("KHR_3D_REST") && !atoi(getenv("KHR_3D_REST")));
    newer_apart = sem_newer && !(getenv("KHR_3D_APART") && !atoi(getenv("KHR_3D_APART"))) && khr_host_helper_thread(newer_thread, 1);
    sem_half = khr_host_sem(0);
    sem_halves_done = khr_host_sem(0);
    in_halves = newer_apart && sem_half && sem_halves_done && !(getenv("KHR_3D_HALVES") && !atoi(getenv("KHR_3D_HALVES"))) &&
                khr_host_helper_thread(half_thread, 2);
    fprintf(stderr, "khrevita: 3D helper thread\n");
    khr_g3d_before_swap = before_swap;
    __sync_synchronize();
    khr_g3d_after_swap = after_swap;
    helper = 1;
}

/* The settings menu is open and the sharpness was changed there, or a part of a screen shows that was not drawn: the
 * picture held is drawn anew. */
static int redrawn_sharp(void)
{
    const int larger = khr_layout_hud_size() + 4 * khr_layout_talk_size();
    if (render2d != R2D_GPU || !fr.frame || (fr.sharp == khr_sharp() && fr.larger == larger && (!fr.view || fr.parts == parts_shown())))
        return 0;
    fr.sharp = khr_sharp();
    fr.ahead = NULL;
    fr.between = fr.dump = fr.want_pixels = 0;
    frame_draw(&fr);
    return 1;
}

static volatile int photo_mods; /* photo mode: the last picture still has originals that a mod's textures are to replace */

static void render_thread(void)
{
    for (;;) {
        if (want_helper && khr_gl3d_version() > 0)
            helper_start();
        khr_prof_begin(KHR_PROF_IDLE);
        khr_host_sem_wait(sem_go, 0);
        khr_prof_end(KHR_PROF_IDLE);
        if (fr.photo) {
            khr_host_sem_post(sem_taken);
            watch_last = 0;
            frame_draw(&fr); /* (the game waits in photo_loop, which does not end before this has) */
            photo_mods = khr_gl3d_mods_waiting();
            if (fr.dump_menu) {
                static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
                if (khr_layout_read_gl(fr.top_is_a ? 0 : 1, one))
                    menu_dump_write(one, fr.dump_menu);
            }
            khr_host_sem_post(sem_free);
            continue;
        }
        if (fr.present_only) {
            watch_last = 0; /* the game stands still */
            redrawn_sharp(); /* (reads the textures: the game waits, in the menu) */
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
        frame_start = khr_host_counter();
        khr_prof_begin(KHR_PROF_INPUTS);
        frame_inputs(&fr);
        khr_prof_end(KHR_PROF_INPUTS);
        khr_host_sem_post(sem_taken);
        {
            const unsigned long long from = khr_host_counter();
            khr_host_sem_wait(sem_go, 0); /* until the game has loaded the textures (gpu_loaded) */
            frame_start += khr_host_counter() - from; /* not this thread's work (khr_power_frame) */
        }
        khr_prof_begin(KHR_PROF_INPUTS);
        frame_textures(&fr);
        khr_prof_end(KHR_PROF_INPUTS);
        khr_host_sem_post(sem_taken);
        frame_draw(&fr);
        khr_power_frame((unsigned int)((khr_host_counter() - frame_start) * 1000000ull / khr_host_counter_hz()));
        __sync_synchronize();
        drawn_frame = fr.frame;
        khr_host_sem_post(sem_free);
    }
}

/* A shortcut of the right stick is done while nothing is being drawn, so that no picture is half before and half after
 * it: with a render thread, once that is done with the last frame (gpu_vblank). */
static int shortcut;
static void shortcut_due(void)
{
    const int action = shortcut;
    shortcut = KHR_ACT_NONE;
    khr_layout_settle();
    khr_shortcuts_do(action);
}

/* The frame of this VBlank, as the game leaves it (the game's thread); gpu_loaded does the rest. */
static void gpu_vblank(int last_dump)
{
    static uint32_t last_serial;
    static unsigned long last_change, last_drawn;
    static unsigned int missed_frames;
    Frame *f = &fr;
    const KhrG3dList *shown = khr_g3d_shown();
    int changed = 0, i, cols = 0;
    KhrGpuInput in;
    const int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
    /* KHR_INTERP overrides the setting (the settings menu's 60 fps interpolation; headless runs: off) */
    interp_on = getenv("KHR_INTERP") ? atoi(getenv("KHR_INTERP")) != 0 : !headless && khr_menu_interp() && !khr_power_native_rate();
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
            want_helper = threaded && (!getenv("KHR_3D_AHEAD") || atoi(getenv("KHR_3D_AHEAD")) != 0);
        }
        khr_prof_threaded(threaded);
        half_2d = threaded && (!getenv("KHR_2D_HALF") || atoi(getenv("KHR_2D_HALF")) != 0);
        if (getenv("KHR_2D_OVERLAY_EVERY") && atoi(getenv("KHR_2D_OVERLAY_EVERY")) > 0)
            overlay_every = atoi(getenv("KHR_2D_OVERLAY_EVERY"));
    }
    /* whether this VBlank shows a new list, two VBlanks after the one before (then drawn in between) */
    /* (khr_g3d_take_shown leaves an older list behind once the render thread has taken the new one) */
    if (shown && shown->serial > last_serial) {
        gap_before = list_gap;
        list_gap = frame_no - last_change;
        last_change = frame_no;
        last_serial = shown->serial;
        changed = 1;
        game_lists++;
        khr_prof_count(KHR_COUNT_LISTS, 1);
    }
    memset(&in, 0, sizeof in);
    in.io = khr_hw_io;
    if (threaded) {
        khr_power_vblank(game_lists, missed_frames);
        if (changed)
            rest_count(shown->npolys, missed_frames);
        if ((khr_power_native_rate() || khr_speed() > 1) && !changed && frame_no - last_drawn < 2) {
            /* Battery saver, and twice the speed: the game's own frames only (30 a second; 60), not the same picture again between them */
            khr_gpu2d_skip_frame(&in, &state[0], 0);
            khr_gpu2d_skip_frame(&in, &state[1], 1);
            return;
        }
        last_drawn = frame_no;
        khr_prof_begin(KHR_PROF_HANDOFF);
        if (khr_host_sem_wait(sem_free, render_wait_us) != 0) {
            /* still drawing the last frame: this one is not drawn; the windows' state moves on */
            khr_prof_end(KHR_PROF_HANDOFF);
            khr_prof_count(KHR_COUNT_SKIPPED, 1);
            missed_frames++;
            khr_gpu2d_skip_frame(&in, &state[0], 0);
            khr_gpu2d_skip_frame(&in, &state[1], 1);
            return;
        }
    }
    khr_layout_latch();
    shortcut_due();
    /* widescreen (a layout's `wide` shape): with a window only, so that headless runs stay the DS's */
    if (khr_layout_can_widen && top_is_a && render2d != R2D_CHECK)
        cols = khr_layout_wide_columns(); /* KHR_WIDE=2 forces it headless too (pictures to look at; the run differs) */
    khr_projection_set_columns(cols);
    f->frame = frame_no;
    f->present_only = 0;
    f->photo = 0;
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
    f->held = held_so_far;
    f->hold = threaded && khr_layout_frozen(); /* (what changed is drawn as it comes, not all of it in the first frame shown again) */
    f->place = khr_prof_on() ? khr_layout_place() : -1;
    f->keys = ~rd32_io(khr_hw_io + 0x130) & 0x3ff;
    f->paused = khr_layout_paused();
    f->sharp = render2d == R2D_GPU ? khr_sharp() : KHR_SHARP_ORIGINAL;
    f->ahead = helper && shown ? &ahead[last_serial & 1] : NULL;
    f->between = interp_on && khr_speed() == 1 && changed && in_step() && !resting && !(f->ahead && f->ahead->serial == last_serial && f->ahead->rested);
    ahead_cols = cols;
    ahead_textures = khr_hw_io[0x60] & 1;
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
        khr_prof_end(KHR_PROF_HANDOFF);
        begun = BEGUN_GPU;
        return;
    }
    frame_inputs(f);
    keep_memory(last_dump);
    begun = BEGUN_GPU;
}

/* The game has loaded this VBlank's textures: they are taken, and the frame is drawn. */
static void gpu_loaded(void)
{
    Frame *f = &fr;
    khr_icons_vram();
    build_pages_of(&f->pages3d);
    if (threaded) {
        khr_prof_begin(KHR_PROF_HANDOFF);
        khr_host_sem_post(sem_go);
        khr_host_sem_wait(sem_taken, 0);
        if (render_sync) { /* KHR_RENDER_SYNC=1 (measuring): the game waits for the whole frame, as without the thread */
            khr_host_sem_wait(sem_free, 0);
            khr_host_sem_post(sem_free);
        }
        khr_prof_end(KHR_PROF_HANDOFF);
        return;
    }
    frame_textures(f);
    frame_draw(f);
    if (headless && dump_count && kept->last_dump) {
        fprintf(stderr, "khrevita: last frame dumped, exiting\n");
        exit(0);
    }
}

int khr_menu_request;

/* R held down in a talk goes through its text (patches of the game's three places that turn a page): a third of a second
 * after the press, then as a press every 8 VBlanks. Questions do not look at R: they wait for an answer as ever. */
static unsigned int r_held;
int khr_rush(void)
{
    return r_held > 20 && r_held % 8 < 2; /* (the game looks every second VBlank) */
}

/* --- The player's buttons ---------------------------------------------------------------------------
 * khr_host_poll's buttons, and KHR_HOST_INPUT's (a script in KHR_INPUT's format, docs/port/input_scripts.md,
 * whose numbers count host polls: the frame number until the settings menu first opens, then also one per
 * poll of the open menu, every 16 ms; it tests the chord and the menu as the player meets them, headless too). */
static unsigned long host_step;
static unsigned int menu_suppress; /* held as the menu closed: kept from the game until released */

static unsigned int host_poll(void)
{
    unsigned int keys = headless ? 0 : khr_host_poll();
    host_step++;
    keys |= khr_script_keys(&host_script, host_step);
    if (headless)
        memset(&khr_sticks, 0, sizeof khr_sticks);
    khr_script_stick(&host_script, host_step, 1, &khr_sticks.lx, &khr_sticks.ly);
    khr_script_stick(&host_script, host_step, 2, &khr_sticks.rx, &khr_sticks.ry);
    return keys;
}

/* Directions of the right stick that come as keys alone (the keyboard's, a script's): all the way out. */
static void stick_from_keys(unsigned int keys)
{
    if (!(keys & KHR_KEYS_RS) || khr_sticks.rx * khr_sticks.rx + khr_sticks.ry * khr_sticks.ry > 32 * 32)
        return;
    khr_sticks.rx = keys & KHR_KEY_RS_LEFT ? -127 : keys & KHR_KEY_RS_RIGHT ? 127 : 0;
    khr_sticks.ry = keys & KHR_KEY_RS_UP ? -127 : keys & KHR_KEY_RS_DOWN ? 127 : 0;
}

/* Start and Select together open the settings menu, and the game never sees that chord. Start reaches the
 * game at once; Select is held back for its first SELECT_WAIT VBlanks (a press that ends sooner reaches the
 * game afterwards, as long as it was), so that Start joining it makes the chord, or the right stick a hot key. Start pressed first and
 * Select then opens the menu too, but the game has had that Start (docs/port/vita.md "How to play"). From a
 * chord until both are released neither reaches the game. */
enum { SELECT_WAIT = 15 };
static unsigned int hot_keys; /* this VBlank's keys that are a hot key's (khr_shortcuts_own) */
static unsigned int host_buttons(unsigned int raw)
{
    static int in_chord, select_used;
    static unsigned int select_for, select_owed;
    const unsigned int chord = KHR_KEY_START | KHR_KEY_SELECT;
    unsigned int out = raw;
    menu_suppress &= raw;
    stick_from_keys(raw);
    hot_keys = khr_shortcuts_own(raw);
    out &= ~(menu_suppress | KHR_KEYS_RS | hot_keys);
    if ((out & chord) == chord && !in_chord) {
        in_chord = 1;
        khr_menu_request = 1;
        select_for = select_owed = 0; /* the Select held back never reaches the game */
    }
    if (!(raw & chord))
        in_chord = 0;
    if (in_chord)
        return out & ~chord;
    if (!(raw & KHR_KEY_SELECT))
        select_used = 0;
    else if (hot_keys)
        select_used = 1; /* held for a hot key: not the game's, till it is let go */
    if (select_used) {
        select_for = select_owed = 0;
        out &= ~KHR_KEY_SELECT;
    } else if (out & KHR_KEY_SELECT) {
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
    if (kept)
        soft_parts();
    khr_layout_render(pixels, pixels + W * H, one);
    khr_menu_render(one);
    menu_dump_write(one, host_step);
}

/* The settings menu (render/khr_menu.h): the game waits (its clock held) while the picture it left is
 * presented again with the menu over it, until the menu closes; "Quit game" ends the process here. */
static void menu_loop(void)
{
    unsigned int held = ~0u, keys = 0;
    unsigned int look = 0, still = 0, polls = 0;
    khr_clock_hold(1);
    khr_menu_open();
    khr_power_idle(1);
    while (khr_menu_active() && !khr_menu_quit_chosen()) {
        keys = host_poll();
        {
            unsigned int pressed = keys & ~held; /* (KHR_KEY_A is circle, KHR_KEY_B cross) */
            if (khr_menu_confirm_is_cross() && !(pressed & KHR_KEY_A) != !(pressed & KHR_KEY_B))
                pressed ^= KHR_KEY_A | KHR_KEY_B;
            khr_menu_keys(pressed);
        }
        held = khr_menu_typing() ? ~0u : keys; /* (what ends the typing is not the menu's) */
        khr_menu_step();
        if (khr_battery_menu(khr_power_pictures()))
            khr_menu_keys(KHR_KEY_START); /* the battery test goes on with its next step */
        if (threaded < 0 || !threaded) {
            const int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
            if (menu_dump_due() && !(render2d != R2D_SOFT && khr_host_gl_current()))
                menu_dump_soft();
            if (render2d != R2D_SOFT && khr_host_gl_current()) {
                redrawn_sharp();
                if (menu_dump_due()) {
                    static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
                    if (khr_layout_read_gl(top_is_a ? 0 : 1, one))
                        menu_dump_write(one, host_step);
                }
                khr_host_present_gl(top_is_a ? 0 : 1, NULL);
            }
        } else if (khr_menu_look() == look && ++still < 30 && !menu_dump_due() && !khr_menu_typing()) {
            ; /* the menu as it was: the picture stays */
        } else if (khr_host_sem_wait(sem_free, menu_dump_due() ? 0 : 100000) == 0) { /* a dump waits its turn */
            look = khr_menu_look();
            still = 0;
            fr.present_only = 1;
            fr.dump_menu = menu_dump_due() ? host_step : 0;
            khr_host_sem_post(sem_go);
            khr_host_sem_wait(sem_taken, 0);
        }
        khr_host_sleep_ms(16);
        if (++polls % 300 == 0)
            khr_prof_note("khrevita: settings menu open\n");
    }
    if (khr_menu_quit_chosen() == 2) {
        fprintf(stderr, "khrevita: restart (menu)\n");
        khr_host_restart(-2); /* to the title */
    }
    if (khr_menu_quit_chosen()) {
        fprintf(stderr, "khrevita: exit (menu)\n");
        fflush(stderr);
        khr_host_quit();
    }
    khr_menu_request = 0;
    khr_power_idle(0);
    menu_suppress = keys; /* the button that closed it (Cross, Start) is not the game's */
    khr_clock_hold(0);
}

/* --- Photo mode (render/khr_photo.h) -------------------------------------------------------------------
 * Asked for, it lets the game draw PHOTO_LISTS more lists with everything counted as in view: one was begun before, the next may show objects
 * whose state was worked out before. Then the game waits as for the settings menu, and the last list is drawn from a camera of its own. */
enum { PHOTO_LISTS = 4, PHOTO_WAIT = 60 };
static int photo_left;            /* lists still to come; 0: not asked for */
static unsigned int photo_lists;  /* game_lists as looked at last */
static int photo_waited, photo_polls; /* VBlanks; a test's polls (KHR_PHOTO) */

static void photo_draw(int have_free)
{
    fr.photo = 1;
    fr.photo_view = *khr_photo_view();
    fr.ahead = NULL;
    fr.between = fr.dump = fr.want_pixels = fr.present_only = fr.hold = 0;
    fr.dump_menu = menu_dump_due() ? host_step : 0;
    /* the 3D alone: no other layer, no window, no fade over it */
    fr.io[1] = 1;
    fr.io[0x50] = fr.io[0x51] = 0;
    fr.io[0x6c] = fr.io[0x6d] = 0; /* (nor the master brightness: opened while a room comes out of the dark, it would stay dark) */
    if (have_free) {
        khr_host_sem_post(sem_go);
        khr_host_sem_wait(sem_taken, 0);
        return;
    }
    frame_draw(&fr);
    photo_mods = khr_gl3d_mods_waiting();
    if (fr.dump_menu) {
        static uint32_t one[KHR_LAYOUT_W * KHR_LAYOUT_H];
        if (khr_layout_read_gl(fr.top_is_a ? 0 : 1, one))
            menu_dump_write(one, fr.dump_menu);
    }
}

/* What the camera is asked by the player, or by a test at random. */
static void photo_steer(unsigned int keys, double seconds)
{
    float lx, ly, rx, ry;
    double up = (keys & KHR_KEY_R ? 1 : 0) - (keys & KHR_KEY_L ? 1 : 0);
    if (photo_polls > 0) {
        static unsigned int dice = 0x2545f491u;
        static int want[5];
        int k;
        for (k = 0; photo_polls % 20 == 0 && k < 5; k++) {
            dice ^= dice << 13;
            dice ^= dice >> 17;
            dice ^= dice << 5;
            want[k] = (int)(dice >> 8) % 256 - 128;
        }
        khr_photo_move(seconds, want[0] / 128.0, want[1] / 128.0, want[2] / 128.0, want[3] / 128.0, want[4] / 128.0);
        return;
    }
    stick_from_keys(keys);
    khr_stick_shape(khr_sticks.lx, khr_sticks.ly, &lx, &ly);
    khr_stick_shape(khr_sticks.rx, khr_sticks.ry, &rx, &ry);
    if (lx == 0 && ly == 0) { /* the D-pad moves it too */
        lx = (float)((keys & KHR_KEY_RIGHT ? 1 : 0) - (keys & KHR_KEY_LEFT ? 1 : 0));
        ly = (float)((keys & KHR_KEY_DOWN ? 1 : 0) - (keys & KHR_KEY_UP ? 1 : 0));
    }
    if (khr_camera_inverted() & 1)
        ry = -ry;
    if (khr_camera_inverted() & 2)
        rx = -rx;
    khr_photo_move(seconds, lx, ly, up, rx, ry);
}

static void photo_loop(void)
{
    unsigned int held = ~0u, keys = 0, look = 0, polls = 0;
    unsigned long long before = khr_host_counter();
    int first = 1, help = 1, dirty = 1;
    double still = 0; /* seconds since something else than a mod's texture changed the picture */
    const int test = photo_polls > 0;
    if (threaded)
        khr_host_sem_wait(sem_free, 0); /* the last picture is through: the frame and its lists are ours */
    if (!khr_photo_begin(&rlists[rcur], khr_camera_look() / 4096.0)) {
        if (threaded)
            khr_host_sem_post(sem_free);
        khr_menu_note("No photo mode here");
        return;
    }
    khr_clock_hold(1);
    khr_menu_photo(KHR_MENU_PHOTO_HELP);
    fprintf(stderr, "khrevita: photo mode (frame %lu)\n", frame_no);
    for (;;) {
        const unsigned long long t = khr_host_counter();
        double seconds = headless ? 1.0 / 60 : (double)(t - before) / (double)khr_host_counter_hz();
        KhrPhotoView was = *khr_photo_view();
        unsigned int pressed;
        before = t;
        keys = host_poll();
        pressed = keys & ~held;
        held = keys;
        if (pressed & (KHR_KEY_A | KHR_KEY_B | KHR_KEY_START))
            break;
        if (test ? photo_polls-- <= 0 : headless && ++polls > 20000)
            break;
        if (pressed & KHR_KEY_X) {
            help = !help;
            if (getenv("KHR_TRACE_PHOTO"))
                fprintf(stderr, "khrevita: photo: help %d (poll %lu, %s)\n", help, host_step,
                        khr_script_keys(&host_script, host_step) & KHR_KEY_X ? "script" : "host");
            khr_menu_photo(help ? KHR_MENU_PHOTO_HELP : KHR_MENU_PHOTO_BARE);
        }
        if (pressed & KHR_KEY_Y)
            khr_photo_reset();
        photo_steer(keys, seconds > 0.05 ? 0.05 : seconds);
        dirty |= memcmp(&was, khr_photo_view(), sizeof was) != 0 || khr_menu_look() != look || menu_dump_due();
        still = dirty ? 0 : still + seconds;
        /* A mod's textures come as they are read, and what lay behind the game's camera is wanted for the first time now: a camera that
         * stands still would keep the originals. Not for ever: those that find no room stay originals. */
        dirty |= !first && photo_mods && still < 10;
        if (threaded) {
            if (!first && dirty && khr_host_sem_wait(sem_free, menu_dump_due() ? 0 : 1000) != 0) {
                khr_host_sleep_ms(2); /* still drawing the last one */
                continue;
            }
            if (dirty) {
                look = khr_menu_look();
                photo_draw(1);
                dirty = first = 0;
            }
        } else if (dirty && (!headless || !test || photo_polls % 10 == 0)) {
            look = khr_menu_look();
            photo_draw(0);
            dirty = first = 0;
        }
        if (!headless || photo_mods) /* (the mods' files are read in their own time, headless too) */
            khr_host_sleep_ms(dirty ? 2 : 8);
    }
    if (threaded && !first)
        khr_host_sem_wait(sem_free, 0); /* (it reads the textures: not before it is done) */
    fr.photo = 0;
    if (threaded)
        khr_host_sem_post(sem_free);
    khr_menu_photo(0);
    if (photo_mods)
        fprintf(stderr, "khrevita: photo: the last picture had originals that mods' textures were still to replace\n");
    fprintf(stderr, "khrevita: photo mode left (frame %lu)\n", frame_no);
    menu_suppress = keys;      /* the button that ended it is not the game's */
    khr_stick_camera_rest();   /* nor is a stick still held */
    khr_clock_hold(0);
}

static void photo_layout(int on)
{
    if (threaded > 0)
        khr_host_sem_wait(sem_free, 0); /* not in the middle of a picture */
    khr_layout_set_photo(on);
    if (threaded > 0)
        khr_host_sem_post(sem_free);
}

/* Once a VBlank, before its input is read. */
static void photo_vblank(void)
{
    if (!photo_left) {
        const int polls = khr_photo_due(frame_no);
        if (polls) {
            photo_polls = polls;
            khr_photo_request();
        }
        if (!khr_photo_requested())
            return;
        if (!khr_layout_in_field() || render2d != R2D_GPU || gl_failed2d || !khr_host_gl_current()) {
            khr_menu_note("No photo mode here");
            photo_polls = 0;
            return;
        }
        photo_layout(1);
        khr_view_all = 1;
        photo_left = PHOTO_LISTS + 1; /* (the one under way as the first change is seen) */
        photo_lists = game_lists;
        photo_waited = 0;
        return;
    }
    if (photo_lists != game_lists) {
        photo_lists = game_lists;
        photo_left--;
    }
    if (photo_left > 1 && khr_layout_in_field() && ++photo_waited < PHOTO_WAIT)
        return;
    if (photo_left == 1) {
        photo_loop();
        khr_menu_request = 0; /* (Start and Select just before it, or F2: not a menu that opens as it ends) */
    } else
        khr_menu_note("No photo mode here");
    photo_left = photo_polls = 0;
    khr_photo_requested(); /* (pressed again meanwhile) */
    khr_view_all = 0;
    photo_layout(0);
}

static void picture_begin(int last_dump);

void khr_display_vblank(void)
{
    unsigned int raw_keys, host_keys, keys;
    int i, last_dump = 1;
    if (headless < 0)
        setup();
    khr_display_loaded(); /* the last VBlank's, if the game has had its interrupts off all the while */
    frame_no++;
    khr_backup_vblank();
    khr_trace_player();
    khr_trace_sync();
    khr_trace_triggers();
    khr_host_context_check();
    /* (not on the host clock: on the Vita the line's write to the card held the game up ~20 ms every ten seconds) */
    if (khr_prof_on() && (frame_no == 1 || (frame_no % 600 == 0 && khr_fast_clock())))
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
    {
        /* KHR_G3D_RECORD=<file>:<frame>:<vblanks>: the geometry engine's command stream from that frame on,
         * for replaying and measuring it (gfx/g3d.h, port/tests/g3d_replay.c) */
        static long record_at = -1;
        static char record_path[256];
        if (record_at < 0) {
            const char *env = getenv("KHR_G3D_RECORD");
            const char *colon = env ? strchr(env, ':') : NULL;
            record_at = 0;
            if (colon && (size_t)(colon - env) < sizeof record_path) {
                memcpy(record_path, env, (size_t)(colon - env));
                record_path[colon - env] = 0;
                record_at = atol(colon + 1);
            }
        }
        if (record_at > 0 && frame_no == (unsigned long)record_at) {
            const char *count = strchr(strchr(getenv("KHR_G3D_RECORD"), ':') + 1, ':');
            khr_g3dq_finish();
            if (!khr_g3d_record(record_path, count ? (uint32_t)atol(count + 1) : 300))
                fprintf(stderr, "khrevita: cannot record the 3D commands to %s\n", record_path);
        }
    }
    khr_prof_begin(KHR_PROF_SYNC);
    khr_vram_sync();
    khr_gx_vblank();
    khr_gx_check();
    khr_prof_end(KHR_PROF_SYNC);

    /* input for the frame that starts now */
    if (!khr_backup_busy())
        photo_vblank();
    raw_keys = host_poll();
    host_keys = host_buttons(raw_keys);
    if (khr_menu_request && !photo_left && !khr_backup_busy()) { /* (a save under way ends first: one can quit from the menu) */
        menu_loop();
        raw_keys = host_poll();
        host_keys = host_buttons(raw_keys); /* what is held as it closes is kept from the game until released */
    }
    {
        const int action = khr_shortcuts_push((hot_keys & ~menu_suppress) | (raw_keys & KHR_KEY_SELECT));
        if (action != KHR_ACT_NONE)
            shortcut = action;
    }
    host_keys = khr_buttons_map(host_keys);
    /* twice the speed, but for a film: it comes from the card, and Start ends it */
    khr_speed_set(khr_fast_play() && khr_layout_kind() != KHR_LAYOUT_MOVIE ? 2 : 1);
    khr_mods_shake(frame_no);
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
    static int tapped;
    int tap_x, tap_y;
    if (khr_shortcuts_tap(&tap_x, &tap_y)) {
        khr_pxi_touch_vblank(1, tap_x, tap_y);
        tapped = 1;
    } else if (tapped) { /* let go of, also in a run without a window */
        khr_pxi_touch_vblank(0, 0, 0);
        tapped = 0;
    } else if (khr_script_has_touch(&host_script, host_step)) { /* a finger on the 960x544 picture: through the layout, as the host's */
        int x = 0, y = 0;
        khr_touch.down = khr_script_touch(&host_script, host_step, &x, &y) && khr_layout_touch(x, y, khr_touch.down, &khr_touch.x, &khr_touch.y);
        khr_pxi_touch_vblank(khr_touch.down, khr_touch.x, khr_touch.y);
    } else if (!headless)
        khr_pxi_touch_vblank(khr_touch.down, khr_touch.x, khr_touch.y);
    else if (khr_script_has_touch(&script, frame_no)) {
        int x = 0, y = 0, down = khr_script_touch(&script, frame_no, &x, &y);
        khr_pxi_touch_vblank(down, x, y);
    }
    keys = host_keys | khr_script_keys(&script, frame_no) | khr_live_keys(frame_no);
    r_held = keys & KHR_KEY_R ? r_held + 1 : 0;
    *(volatile uint16_t *)(khr_hw_io + 0x130) = (uint16_t)(~keys & 0x3ff);
    *(volatile uint16_t *)KHR_HW(0x027fffa8u) =
        (uint16_t)(0x2c00 & ~((keys & KHR_KEY_X ? 0x0400 : 0) | (keys & KHR_KEY_Y ? 0x0800 : 0)));

    if (khr_live_on())
        last_dump = 0; /* the session says when to stop */
    khr_layout_update(); /* every frame: its choice waits for a scene to hold */
    if (khr_layout_frozen())
        held_so_far++;
    if (khr_layout_frozen() && threaded <= 0) { /* the picture before stays; one asked for is taken when the next is drawn */
        KhrGpuInput in;
        memset(&in, 0, sizeof in);
        in.io = khr_hw_io;
        khr_gpu2d_skip_frame(&in, &state[0], 0);
        khr_gpu2d_skip_frame(&in, &state[1], 1);
        for (i = 0; i < dump_count; i++)
            dump_frames[i] += dump_frames[i] == frame_no;
        return;
    }
    if (threaded <= 0) {
        khr_layout_latch();
        shortcut_due();
    }
    for (i = 0; i < dump_count; i++)
        if (dump_frames[i] > frame_no)
            last_dump = 0;
    picture_begin(last_dump);
}

/* This VBlank's picture: the registers, the 2D's memory and the 3D list. */
static void picture_begin(int last_dump)
{
    KhrGpuInput in;
    int i;
    if (headless) {
        int wanted = 0;
        for (i = 0; i < dump_count; i++)
            wanted |= dump_frames[i] == frame_no;
        if (check_period && frame_no % check_period == 0)
            wanted = 1;
        if (khr_hud_trace() || fill_traced() || photo_left)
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

    khr_icons_vram();
    if (render2d != R2D_SOFT && !gl_failed2d && khr_host_gl_current()) {
        gpu_vblank(last_dump);
        return;
    }

    build_pages();
    keep_memory(last_dump);
    begun = BEGUN_SOFT;
}

/* the same in software: all of it is drawn once the textures are loaded */
static void soft_loaded(void)
{
    KhrGpuInput in;
    unsigned int top_is_a;
    int i;
    memset(&in, 0, sizeof in);
    in.io = kept->io;
    kept_input(&in);
    top_is_a = (kept->io[0x305] & 0x80) != 0;
    if (rd32_io(kept->io) & 8) { /* DISPCNT: BG0 is the 3D */
        khr_icons_vram();
        build_pages(); /* the textures' pages as they are now */
        khr_prof_begin(KHR_PROF_3D);
        khr_render3d(khr_g3d_shown(), kept->io, &pages, layer3d);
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
        if (dump_count && kept->last_dump) {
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

void khr_display_loaded(void)
{
    const int how = begun;
    begun = NOTHING;
    if (how == BEGUN_GPU)
        gpu_loaded();
    else if (how == BEGUN_SOFT)
        soft_loaded();
}
