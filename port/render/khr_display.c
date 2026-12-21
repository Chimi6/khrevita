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
 * by the software rasteriser, or by both with the differences reported). */
#include "khr_runtime.h"
#include "khr_context.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../gfx/g3d.h"
#include "../gpu/gpu2d.h"
#include "khr_render3d.h"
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

typedef struct {
    unsigned long first, last;
    unsigned long period, hold; /* period 0: held over the whole range */
    unsigned int keys;
} ScriptStep;
#define SCRIPT_MAX 512
static ScriptStep script[SCRIPT_MAX];
static int script_len;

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
static void parse_step(const char *s, const char *end)
{
    char *q;
    ScriptStep *st;
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    if (s >= end || *s == '#' || script_len >= SCRIPT_MAX)
        return;
    st = &script[script_len];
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
        script_len++;
}

static void parse_script(const char *s)
{
    while (*s) {
        const char *semi = strchr(s, ';'), *end = semi ? semi : s + strlen(s);
        parse_step(s, end);
        s = semi ? semi + 1 : end;
    }
}

/* KHR_INPUT=@file: one step per line, '#' starts a comment
 * (format: docs/port/input_scripts.md). */
static void load_script_file(const char *path)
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
        parse_step(line, line + strlen(line));
    }
    fclose(f);
    fprintf(stderr, "khrevita: input script %s: %d steps\n", path, script_len);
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
    if ((env = getenv("KHR_INPUT")) && *env) {
        if (*env == '@')
            load_script_file(env + 1);
        else
            parse_script(env);
    }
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
    khr_vram_sync();
    khr_gx_vblank();
    khr_gx_check();

    /* input for the frame that starts now */
    host_keys = headless ? 0 : khr_host_poll();
    keys = host_keys;
    for (i = 0; i < script_len; i++)
        if (frame_no >= script[i].first && frame_no <= script[i].last &&
            (!script[i].period || (frame_no - script[i].first) % script[i].period < script[i].hold))
            keys |= script[i].keys;
    *(volatile uint16_t *)(khr_hw_io + 0x130) = (uint16_t)(~keys & 0x3ff);
    *(volatile uint16_t *)KHR_HW(0x027fffa8u) =
        (uint16_t)(0x2c00 & ~((keys & KHR_KEY_X ? 0x0400 : 0) | (keys & KHR_KEY_Y ? 0x0800 : 0)));

    for (i = 0; i < dump_count; i++)
        if (dump_frames[i] > frame_no)
            last_dump = 0;
    if (headless) {
        int wanted = 0;
        for (i = 0; i < dump_count; i++)
            wanted |= dump_frames[i] == frame_no;
        if (!wanted) {
            /* nothing looks at the picture: only the windows' state moves on */
            memset(&in, 0, sizeof in);
            in.io = khr_hw_io;
            khr_gpu2d_skip_frame(&in, &state[0], 0);
            khr_gpu2d_skip_frame(&in, &state[1], 1);
            return;
        }
    }

    memset(&in, 0, sizeof in);
    build_pages();
    in.io = khr_hw_io;
    in.palette = khr_hw_pal;
    in.oam = khr_hw_oam;
    in.vram = &pages;
    for (i = 0; i < 4; i++)
        in.bank[i] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[i];
    if (*(volatile uint32_t *)khr_hw_io & 8) { /* DISPCNT: BG0 is the 3D */
        khr_prof_begin(KHR_PROF_3D);
        khr_render3d(khr_g3d_shown(), khr_hw_io, &pages, layer3d);
        khr_prof_end(KHR_PROF_3D);
        in.layer3d = layer3d;
    }
    top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
    khr_prof_begin(KHR_PROF_2D);
    khr_gpu2d_frame(&in, &state[0], 0, pixels + (top_is_a ? 0 : W * H), NULL);
    khr_gpu2d_frame(&in, &state[1], 1, pixels + (top_is_a ? W * H : 0), NULL);
    khr_prof_end(KHR_PROF_2D);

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
    khr_host_present(pixels, W, H * 2);
    khr_prof_end(KHR_PROF_PRESENT);
    khr_prof_frame();
}
