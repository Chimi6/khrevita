/* The 3D layer: GL ES 2 or the software reference (khr_render3d.h). */
#include "khr_render3d.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../gpu/gpu3d.h"
#include "khr_gl3d.h"

#define W 256
#define H 192

enum { MODE_AUTO, MODE_SOFT, MODE_CHECK };

static int mode = -1;
static int gl_failed;

static void compare(const uint32_t *gl, const uint32_t *soft)
{
    static unsigned long frames;
    long differ = 0, far = 0;
    int i;
    for (i = 0; i < W * H; i++) {
        if (gl[i] != soft[i]) {
            const int a = (int)((gl[i] >> 24) & 31), b = (int)((soft[i] >> 24) & 31);
            int c, worst = a > b ? a - b : b - a;
            differ++;
            for (c = 0; c < 24; c += 8) {
                const int x = (int)((gl[i] >> c) & 63), y = (int)((soft[i] >> c) & 63);
                if ((x > y ? x - y : y - x) > worst)
                    worst = x > y ? x - y : y - x;
            }
            if (worst > 4)
                far++;
        }
    }
    frames++;
    fprintf(stderr, "khrevita: 3D check frame %lu: %ld of %d pixels differ, %ld by more than 4 steps\n", frames,
            differ, W * H, far);
}

void khr_render3d(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, uint32_t *out)
{
    static uint32_t soft[W * H];
    if (mode < 0) {
        const char *env = getenv("KHR_RENDER3D");
        mode = env && strcmp(env, "soft") == 0 ? MODE_SOFT : env && strcmp(env, "check") == 0 ? MODE_CHECK : MODE_AUTO;
    }
    if (mode != MODE_SOFT && !gl_failed && khr_host_gl_current() && khr_gl3d_draw(list, io, vram, 1, out)) {
        if (mode == MODE_CHECK) {
            khr_gpu3d_draw(list, io, vram, soft);
            compare(out, soft);
        }
        return;
    }
    if (mode != MODE_SOFT && !gl_failed) {
        gl_failed = 1;
        fprintf(stderr, "khrevita: no GL ES 2 for the 3D: drawn by the software rasteriser\n");
    }
    khr_gpu3d_draw(list, io, vram, out);
}

unsigned int khr_render3d_gl(const KhrG3dList *list, const uint8_t *io, const KhrVramPages *vram, int scale,
                             uint32_t *out, int *w, int *h)
{
    if (mode < 0) {
        const char *env = getenv("KHR_RENDER3D");
        mode = env && strcmp(env, "soft") == 0 ? MODE_SOFT : env && strcmp(env, "check") == 0 ? MODE_CHECK : MODE_AUTO;
    }
    if (mode == MODE_SOFT || gl_failed || !khr_host_gl_current() || !khr_gl3d_draw(list, io, vram, scale, out))
        return 0;
    return khr_gl3d_texture(w, h);
}
