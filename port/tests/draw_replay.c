/* Draws dumped frames again (KHR_DUMP_STATE=1 KHR_DUMP_GX=8, docs/port/oracle.md) with this build's renderers, without the
 * game: a change to the drawing is seen over all the play tests' frames in seconds (tools/oracle.py redraw).
 *   draw_replay gl|soft < list      a line per frame: state_N.bin gx_N.bin out.ppm (both screens, 256x384)
 * Prints a line per frame: the 3D list's polygons, the batches GL drew in two parts. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gfx/g3d.h"
#include "../gpu/gpu2d.h"
#include "../gpu/gpu3d.h"
#include "../render/khr_gl3d.h"
#include "../render/khr_render3d.h"
#include "khr_hw.h"
#include "khr_runtime.h"

#define W 256
#define H 192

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

static uint8_t *load(const char *path, long *size)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data = NULL;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    *size = ftell(f);
    rewind(f);
    data = malloc((size_t)*size + 1);
    if (data && fread(data, 1, (size_t)*size, f) != (size_t)*size) {
        free(data);
        data = NULL;
    }
    fclose(f);
    return data;
}

/* The memory of state_N.bin: registers, palettes, OAM, VRAM, as khr_display.c wrote them. */
static int load_state(const char *path, KhrVramPages *pages)
{
    static const uint32_t direct[4] = {0x00000, 0xa0000, 0x80000, 0xe0000}; /* ABG, AOBJ, BBG, BOBJ */
    uint8_t cnt[KHR_VRAM_BANKS], *memory[KHR_VRAM_BANKS];
    long size;
    uint8_t *s = load(path, &size);
    int b, area;
    unsigned p;
    if (!s || size != 0x5000 + KHR_VRAM_SIZE) {
        free(s);
        return 0;
    }
    memcpy(khr_hw_io, s, 0x4000);
    memcpy(khr_hw_pal, s + 0x4000, 0x800);
    memcpy(khr_hw_oam, s + 0x4800, 0x800);
    memcpy(khr_hw_vram, s + 0x5000, KHR_VRAM_SIZE);
    khr_vram_written(khr_hw_vram, KHR_VRAM_SIZE);
    free(s);
    for (b = 0; b < KHR_VRAM_BANKS; b++) {
        cnt[b] = khr_hw_io[khr_vram_cnt_reg[b]];
        memory[b] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[b];
    }
    khr_vram_build_pages(cnt, memory, pages);
    for (area = KHR_AREA_ABG; area <= KHR_AREA_BOBJ; area++)
        for (p = 0; p < khr_vram_area_size[area] / KHR_VRAM_PAGE; p++)
            if (pages->page[area][p])
                pages->page[area][p] = khr_hw_vram + direct[area] + p * KHR_VRAM_PAGE;
    return 1;
}

/* The lists of gx_N.bin through the geometry engine; the last one becomes the one shown. */
static const KhrG3dList *load_lists(const char *path)
{
    long size;
    uint32_t *w = (uint32_t *)load(path, &size), lists, i, at = 2, k;
    khr_g3d_reset();
    if (!w)
        return NULL;
    lists = w[1];
    for (i = 0; i < lists; i++) {
        const uint32_t count = w[at + 1];
        at += 2;
        for (k = 0; k < count;) {
            const unsigned c = w[at + k];
            khr_g3d_command(c, &w[at + k + 1]);
            k += 1 + (uint32_t)khr_g3d_param_count(c);
        }
        at += count;
        khr_g3d_vblank();
    }
    free(w);
    return khr_g3d_shown();
}

int main(int argc, char **argv)
{
    static uint32_t layer[W * H], out[2 * W * H], blank[W * H];
    static uint8_t rgb[2 * W * H * 3];
    unsigned long twice = 0;
    char state[1024], gx[1024], ppm[1024];
    const int gl = argc > 1 && strcmp(argv[1], "gl") == 0;
    if (argc != 2 || (!gl && strcmp(argv[1], "soft") != 0)) {
        fprintf(stderr, "usage: draw_replay gl|soft < list of: state_N.bin gx_N.bin out.ppm\n");
        return 2;
    }
    if (gl && !khr_gl_offscreen_current()) {
        fprintf(stderr, "draw_replay: no offscreen GL ES context\n");
        return 1;
    }
    while (scanf("%1023s %1023s %1023s", state, gx, ppm) == 3) {
        KhrGpu2dState st[2];
        KhrVramPages pages;
        KhrGpuInput in;
        const KhrG3dList *list;
        int i, top_is_a;
        FILE *f;
        if (!load_state(state, &pages)) {
            fprintf(stderr, "draw_replay: %s: not a state dump\n", state);
            return 1;
        }
        list = load_lists(gx);
        memset(st, 0, sizeof st);
        memset(&in, 0, sizeof in);
        in.io = khr_hw_io;
        in.palette = khr_hw_pal;
        in.oam = khr_hw_oam;
        in.vram = &pages;
        for (i = 0; i < 4; i++)
            in.bank[i] = khr_hw_vram + 0x100000 + khr_vram_bank_offset[i];
        memcpy(layer, blank, sizeof layer);
        if (khr_hw_io[0] & 8) {
            if (list && gl)
                khr_gl3d_draw(list, khr_hw_io, &pages, 1, layer);
            else if (list)
                khr_gpu3d_draw(list, khr_hw_io, &pages, layer);
            in.layer3d = layer;
        }
        top_is_a = (khr_hw_io[0x305] & 0x80) != 0;
        khr_gpu2d_frame(&in, &st[0], 0, out + (top_is_a ? 0 : W * H), NULL);
        khr_gpu2d_frame(&in, &st[1], 1, out + (top_is_a ? W * H : 0), NULL);
        for (i = 0; i < 2 * W * H; i++) {
            rgb[i * 3] = (uint8_t)(out[i] >> 16);
            rgb[i * 3 + 1] = (uint8_t)(out[i] >> 8);
            rgb[i * 3 + 2] = (uint8_t)out[i];
        }
        if (!(f = fopen(ppm, "wb"))) {
            fprintf(stderr, "draw_replay: cannot write %s\n", ppm);
            return 1;
        }
        fprintf(f, "P6\n%d %d\n255\n", W, 2 * H);
        fwrite(rgb, 1, sizeof rgb, f);
        fclose(f);
        printf("%s polys %d, batches drawn twice %lu\n", ppm, list ? list->npolys : 0, khr_gl3d_twice() - twice);
        twice = khr_gl3d_twice();
    }
    return 0;
}
