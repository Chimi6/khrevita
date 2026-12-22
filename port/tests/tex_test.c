/* khr_tex_decode (gpu/texdecode.c) against khr_tex_texel, texel by texel, on random VRAM: every format and size, bases that run over the
 * end of the texture slots, pages that are not mapped. Our own code. */
#include "../gpu/texdecode.h"

#include <stdio.h>
#include <stdlib.h>

static uint8_t memory[KHR_VRAM_PAGE * 48];
static uint32_t out[1024 * 1024];
static uint32_t seed = 1;

static uint32_t rnd(void)
{
    seed = seed * 1664525u + 1013904223u;
    return seed >> 8 ^ seed << 16;
}

int main(void)
{
    static KhrVramPages vram;
    int k, i, bad = 0, checked = 0;
    for (i = 0; i < (int)sizeof memory; i++)
        memory[i] = (uint8_t)rnd();
    for (i = 0; i < 32; i++)
        vram.page[KHR_AREA_TEX][i] = i % 11 == 7 ? NULL : &memory[KHR_VRAM_PAGE * i];
    for (i = 0; i < 6; i++)
        vram.page[KHR_AREA_TEXPAL][i] = i == 4 ? NULL : &memory[KHR_VRAM_PAGE * (32 + i)];
    for (k = 0; k < 8 * 64 * 6; k++) {
        const uint32_t format = (uint32_t)k & 7, size = ((uint32_t)k >> 3) & 63;
        const uint32_t base = k >> 9 == 5 ? 0xfff0u : rnd() & 0xffff;
        const uint32_t param = base | size << 20 | format << 26 | (rnd() & 1) << 29, pltt = rnd() & 0x1fff;
        int w, h, s, t, wrong = 0;
        khr_tex_size(param, &w, &h);
        khr_tex_decode(&vram, param, pltt, out);
        for (t = 0; t < h; t++)
            for (s = 0; s < w; s++)
                wrong += out[t * w + s] != khr_tex_texel(&vram, param, pltt, s, t);
        checked++;
        if (wrong && bad++ < 10)
            printf("FAILED: param %08x palette %x: %d of %d texels\n", param, pltt, wrong, w * h);
    }
    printf("%d textures, %d wrong\n", checked, bad);
    return bad != 0;
}
