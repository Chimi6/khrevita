/* Adapted from khdays-port port/gpu/texdecode.c, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names renamed khr_/KHR_. */
/* Decodes whole textures in the DS's formats (see texdecode.h). */
#include "texdecode.h"

/* The texel of each byte (formats 1, 4, 6) or index (2, 3) of a texture. */
static void texel_table(const KhrVramPages *vram, uint32_t param, uint32_t pltt, unsigned format, uint32_t *table)
{
    const uint32_t pal = pltt * (format == 2 ? 8 : 16);
    const unsigned n = format == 2 ? 4 : format == 3 ? 16 : 256;
    unsigned i;
    for (i = 0; i < n; i++) {
        const unsigned index = format == 1 ? i & 31 : format == 6 ? i & 7 : i, a3 = i >> 5;
        const uint32_t alpha = format == 1 ? a3 * 4 + a3 / 2 : format == 6 ? i >> 3 : 31;
        table[i] = (khr_pal16(vram, pal + index * 2) & 0x7fff) | alpha << 16;
    }
    if (((param >> 29) & 1) && format >= 2 && format <= 4)
        table[0] = 0;
}

/* The four colours of a 4x4 block (khr_tex_texel's case 5). */
static void block_colors(const KhrVramPages *vram, uint32_t pltt, uint16_t info, uint32_t c[4])
{
    const uint32_t pa = pltt * 16 + (info & 0x3fff) * 4;
    const unsigned mode = info >> 14;
    unsigned k;
    int sh;
    for (k = 0; k < 4; k++)
        c[k] = (k < 2 || mode == 0 || mode == 2) ? (khr_pal16(vram, pa + k * 2) & 0x7fff) | 31u << 16 : 0;
    if (mode < 2)
        c[3] = 0;
    if (mode == 1 || mode == 3)
        for (k = 2; k < (mode == 1 ? 3u : 4u); k++) {
            c[k] = 31u << 16;
            for (sh = 0; sh < 15; sh += 5) {
                const unsigned a = (c[0] >> sh) & 31, b = (c[1] >> sh) & 31;
                c[k] |= (mode == 1 ? (a + b) / 2 : k == 2 ? (a * 5 + b * 3) / 8 : (a * 3 + b * 5) / 8) << sh;
            }
        }
}

/* khr_tex_texel for every texel, the palette and the pages looked up once instead of for each: the textures of a room come
 * all in one picture, which waited 70 ms for them on the Vita. */
void khr_tex_decode(const KhrVramPages *vram, uint32_t param, uint32_t pltt, uint32_t *out)
{
    static const uint8_t bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static uint32_t table[256];
    const unsigned format = (param >> 26) & 7;
    uint32_t at = (param & 0xffff) * 8, left;
    int width, height;
    khr_tex_size(param, &width, &height);
    if (format == 5) {
        int x, y, r;
        for (y = 0; y < height; y += 4)
            for (x = 0; x < width; x += 4, at += 4) {
                const uint32_t slot1 = 0x20000 + ((at & 0x1ffff) / 2) + (at >= 0x40000 ? 0x10000 : 0);
                uint32_t c[4];
                block_colors(vram, pltt, khr_tex16(vram, slot1), c);
                for (r = 0; r < 4; r++) {
                    const unsigned b = khr_tex8(vram, at + (uint32_t)r);
                    uint32_t *o = &out[(y + r) * width + x];
                    o[0] = c[b & 3];
                    o[1] = c[(b >> 2) & 3];
                    o[2] = c[(b >> 4) & 3];
                    o[3] = c[b >> 6];
                }
            }
        return;
    }
    if (format == 0 || format == 7) {
        int s, t;
        for (t = 0; t < height; ++t)
            for (s = 0; s < width; ++s)
                out[t * width + s] = khr_tex_texel(vram, param & 0x3ff0ffffu, pltt, s, t);
        return;
    }
    texel_table(vram, param, pltt, format, table);
    for (left = (uint32_t)(width * height) * bits[format] / 8; left > 0;) { /* page by page */
        const uint32_t a = at & 0x7ffff, in_page = KHR_VRAM_PAGE - a % KHR_VRAM_PAGE, n = left < in_page ? left : in_page;
        const uint8_t *p = vram->page[KHR_AREA_TEX][a / KHR_VRAM_PAGE];
        uint32_t i;
        if (p)
            p += a % KHR_VRAM_PAGE;
        for (i = 0; i < n; i++) {
            const unsigned v = p ? p[i] : 0;
            if (format == 3) {
                *out++ = table[v & 15];
                *out++ = table[v >> 4];
            } else if (format == 2) {
                *out++ = table[v & 3];
                *out++ = table[(v >> 2) & 3];
                *out++ = table[(v >> 4) & 3];
                *out++ = table[v >> 6];
            } else {
                *out++ = table[v];
            }
        }
        at += n;
        left -= n;
    }
}
