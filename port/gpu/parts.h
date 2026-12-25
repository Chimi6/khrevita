/* Some of an engine's layers by themselves, in software (the GPU's way: khr_gl2d_part). Our own code. */
#ifndef KHR_PARTS_H
#define KHR_PARTS_H

#include "gpu2d.h"

enum {
    KHR_PART_ALONE = 1,   /* without the windows and the blending: a layer to look at */
    KHR_PART_UNFADED = 2, /* without the master brightness and a forced blank */
};

/* The layers of `mask` (bit 0-3: BG0-BG3, 4: OBJ) of engine `engine` into `out`, 256x192 as 0xAARRGGBB: alpha 255 where one of
 * them shows, 0 (and black) elsewhere. `state` is left as it is. */
void khr_gpu2d_part(const KhrGpuInput *in, const KhrGpu2dState *state, int engine, unsigned mask, int how, uint32_t *out);

#endif
