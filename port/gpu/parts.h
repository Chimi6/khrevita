/* Some of an engine's layers by themselves, in software (the GPU's way: khr_gl2d_part). Our own code. */
#ifndef KHR_PARTS_H
#define KHR_PARTS_H

#include "gpu2d.h"

enum {
    KHR_PART_ALONE = 1,   /* without the windows and the blending: a layer to look at */
    KHR_PART_UNFADED = 2, /* without the master brightness and a forced blank */
};

/* Whether the engine whose registers are at `r` is faded to black altogether. What lies on its ground is then not there, rather than
 * black: the other screen's ground may show under it (text left from the menu before, as a new one opens). */
static inline int khr_part_dark(const unsigned char *r)
{
    const int master = r[0x6c] & 31, all = (r[0x50] >> 6) == 3 && (r[0x50] & 0x3f) == 0x3f && (r[0x54] & 31) >= 16;
    return (r[0x6d] >> 6 == 2 && master >= 16) || all;
}

/* The layers of `mask` (bit 0-3: BG0-BG3, 4: OBJ) of engine `engine` into `out`, 256x192 as 0xAARRGGBB: alpha 255 where one of
 * them shows, 0 (and black) elsewhere. `state` is left as it is. */
void khr_gpu2d_part(const KhrGpuInput *in, const KhrGpu2dState *state, int engine, unsigned mask, int how, uint32_t *out);

#endif
