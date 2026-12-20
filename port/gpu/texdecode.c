/* Adapted from khdays-port port/gpu/texdecode.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed khr_/KHR_. */
/* Decodes whole textures in the DS's formats (see texdecode.h). */
#include "texdecode.h"

void khr_tex_decode(const KhrVramPages *vram, uint32_t param, uint32_t pltt, uint32_t *out)
{
    int width, height;
    khr_tex_size(param, &width, &height);
    for (int t = 0; t < height; ++t) {
        for (int s = 0; s < width; ++s) {
            out[t * width + s] = khr_tex_texel(vram, param, pltt, s, t);
        }
    }
}
