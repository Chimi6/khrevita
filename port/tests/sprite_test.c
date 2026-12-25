/* The sprites as the GPU draws them (render/khr_gl2d.c) against the software engine: every size and kind, 16 and 256 colours, extended palettes,
 * bitmaps, flipped and turned ones, at random, on both engines. Drawn as they are and with KHR_GL_COARSE=1, where the numbers that go from the corners of a
 * sprite to its dots are cut as the Vita's GPU cuts them (white marks in the menus' TIME came from there). Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "../gpu/gpu2d.h"
#include "../render/khr_gl2d.h"

int khr_gl_offscreen_current(void);
unsigned long khr_frame_number(void) { return 0; }
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1; }
volatile void *khr_gx_reg(unsigned int address);
volatile void *khr_gx_reg(unsigned int address) { (void)address; return NULL; }

struct KhrHudRoom;
int khr_layout_hud_room(struct KhrHudRoom *room);
int khr_layout_hud_room(struct KhrHudRoom *room) { (void)room; return 0; }

static unsigned int seed = 1;
static unsigned int rnd(unsigned int n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

static void put16(uint8_t *p, unsigned int v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static int run(void)
{
    static uint8_t io[0x2000], palette[0x800], oam[0x800], memory[KHR_AREA_COUNT][0x40000];
    static uint32_t hard[256 * 192], soft[256 * 192];
    static KhrVramPages vram;
    const KhrGpuInput in = {.io = io, .palette = palette, .oam = oam, .vram = &vram};
    static const int areas[4] = {KHR_AREA_AOBJ, KHR_AREA_BOBJ, KHR_AREA_AOBJEXT, KHR_AREA_BOBJEXT};
    int a, e, f, i, bad = 0, seen = 0;
    if (!khr_gl_offscreen_current())
        return 77;
    for (i = 0; i < 0x800; i += 2)
        put16(palette + i, rnd(0x8000));
    for (a = 0; a < 4; a++) {
        const uint32_t size = khr_vram_area_size[areas[a]];
        uint32_t at;
        for (at = 0; at < size; at++)
            memory[a][at] = (uint8_t)rnd(256);
        for (at = 0; at < size; at += KHR_VRAM_PAGE)
            vram.page[areas[a]][at / KHR_VRAM_PAGE] = memory[a] + at;
    }
    for (f = 0; f < 40; f++) {
        KhrGpu2dState st[2];
        memset(st, 0, sizeof st);
        for (e = 0; e < 2; e++) {
            /* sprites on, 1D or 2D mapping, the step of a tile's number, 1D bitmaps or not, extended palettes in every other frame */
            const uint32_t cnt = 0x11000u | rnd(2) << 4 | rnd(4) << 20 | rnd(2) << 6 | rnd(2) << 5 | (e ? 0 : rnd(2) << 22) | (uint32_t)(f & 1) << 31;
            put16(io + 0x1000 * e, cnt & 0xffff);
            put16(io + 0x1000 * e + 2, cnt >> 16);
        }
        for (i = 0; i < 256; i++) {
            uint8_t *o = oam + 8 * i;
            static const unsigned int kinds[3] = {0, 1, 3};
            const unsigned int kind = kinds[rnd(3)], turned = rnd(4) == 0;
            put16(o, rnd(256) | (turned ? 0x100 | rnd(2) << 9 : rnd(8) ? 0 : 0x200) | kind << 10 | (kind == 3 ? 0 : rnd(2) << 13) | rnd(3) << 14);
            put16(o + 2, rnd(512) | rnd(128) << 9);
            put16(o + 4, rnd(0x10000));
        }
        for (i = 0; i < 64; i++) /* the turned ones' matrices: whole steps, so that both sides look at the middle of a dot */
            for (a = 0; a < 4; a++)
                put16(oam + 32 * i + 8 * a + 6, (rnd(5) - 2u) * 256u);
        khr_gl2d_sync(&in, 1);
        for (e = 0; e < 2; e++) {
            KhrGpu2dState s = st[e];
            if (!khr_gl2d_frame(&in, &st[e], e, 0, 0, 0, 1, 0))
                return 1;
            khr_gl2d_read(e, hard);
            khr_gpu2d_frame(&in, &s, e, soft, NULL);
            for (i = 0; i < 256 * 192; i++) {
                bad += hard[i] != soft[i];
                seen += soft[i] != soft[0];
            }
        }
    }
    fprintf(stderr, "sprite_test: %s: %d of %d dots differ\n", getenv("KHR_GL_COARSE") ? "coarse" : "as they are", bad, seen);
    return bad != 0 || seen < 100000;
}

int main(void)
{
    int k, failed = 0, status;
    for (k = 0; k < 2; k++) { /* each in a process of its own: the programs are made once */
        const pid_t p = fork();
        if (p == 0) {
            if (k)
                setenv("KHR_GL_COARSE", "1", 1);
            exit(run());
        }
        waitpid(p, &status, 0);
        if (WIFEXITED(status) && WEXITSTATUS(status) == 77)
            fprintf(stderr, "sprite_test: no offscreen GL ES context: skipped\n");
        else
            failed |= !WIFEXITED(status) || WEXITSTATUS(status) != 0;
    }
    if (!failed)
        printf("sprite_test: ok\n");
    return failed;
}
