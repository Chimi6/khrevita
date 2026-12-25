/* Some of an engine's layers by themselves (parts.h): the engine is asked for them over two backdrops, black and white, so that a
 * dot that shows the backdrop is known from one of its colour. */
#include "parts.h"

#include <string.h>

#include "khr_hw.h"

#define DOTS (KHR_SCREEN_W * KHR_SCREEN_H)

void khr_gpu2d_part(const KhrGpuInput *in, const KhrGpu2dState *state, int engine, unsigned mask, int how, uint32_t *out)
{
    static uint8_t io[KHR_IO_SIZE], pal[KHR_PAL_SIZE];
    static uint32_t white[DOTS];
    KhrGpuInput one = *in;
    uint8_t *r = io + (engine ? 0x1000 : 0), *back = pal + (engine ? 0x400 : 0);
    int i;
    memcpy(io, in->io, sizeof io);
    memcpy(pal, in->palette, sizeof pal);
    one.io = io;
    one.palette = pal;
    if (how & KHR_PART_UNFADED) {
        r[0] &= 0x7f;
        r[0x6c] = r[0x6d] = 0;
    } else if (r[0] & 0x80) { /* a forced blank: white, all of it the ground's */
        for (i = 0; i < DOTS; i++)
            out[i] = (mask & (mask - 1)) ? 0 : 0xffffffffu;
        return;
    }
    if (!(how & (KHR_PART_UNFADED | KHR_PART_ALONE)) && (mask & (mask - 1)) && khr_part_dark(r)) {
        memset(out, 0, DOTS * sizeof *out);
        return;
    }
    if (how & KHR_PART_ALONE) {
        r[1] &= 0x1f;
        r[0x50] = r[0x51] = 0;
    }
    r[1] &= (uint8_t)(0xe0 | mask);
    for (i = 0; i < 2; i++) {
        KhrGpu2dState st = *state;
        back[0] = i ? 0 : 0xff;
        back[1] = i ? 0 : 0x7f;
        khr_gpu2d_frame(&one, &st, engine, i ? out : white, NULL);
    }
    for (i = 0; i < DOTS; i++)
        out[i] = out[i] == white[i] ? 0xff000000u | out[i] : 0;
}
