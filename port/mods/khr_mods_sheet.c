/* 2D pictures: a tile sheet (NCGR, "RGCN") of a file drawn anew from a PNG of the same size with its colours
 * numbered as in the sheet (khdays-port's rule for indexed PNGs: its pixels are the game's palette numbers, so the
 * game's palettes, fades and flashes stay). graphics/<file>[#<entry>]/chr/<n>.png, <n> the sheet's number in the
 * file. Also the PNG reader (stb_image). Our own code. */
#include "mods_int.h"

#include <stdlib.h>
#include <string.h>

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_GIF
#define STBI_MAX_DIMENSIONS 4096
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../third_party/stb_image.h"
#pragma GCC diagnostic pop

uint8_t *mods_png(const ModFile *f, int *w, int *h)
{
    uint32_t size;
    uint8_t *data = mods_load(f, &size), *out;
    int n;
    if (!data)
        return NULL;
    out = stbi_load_from_memory(data, (int)size, w, h, &n, 4);
    if (!out)
        mods_log(f, "is no PNG that can be read (%s): the original is used", stbi_failure_reason());
    free(data);
    return out;
}

/* The pixels of an indexed 8-bit or 4-bit PNG as numbers, w x h (stb_image gives colours only: with the palette
 * replaced by one that says each entry's number, the "colours" are the numbers). */
static uint8_t *numbers(const ModFile *f, int *w, int *h)
{
    uint32_t size, p;
    uint8_t *data = mods_load(f, &size), *out = NULL;
    int palette = 0, i, n;
    if (!data)
        return NULL;
    if (size < 33 || memcmp(data, "\x89PNG\r\n\x1a\n", 8) || data[25] != 3) {
        mods_log(f, "is not an indexed PNG (its pixels must be the game's colour numbers): the original is used");
        free(data);
        return NULL;
    }
    for (p = 8; p + 12 <= size;) { /* the chunks */
        const uint32_t len = (uint32_t)data[p] << 24 | (uint32_t)data[p + 1] << 16 | (uint32_t)data[p + 2] << 8 | data[p + 3];
        if (len > size - p - 12)
            break;
        if (!memcmp(data + p + 4, "PLTE", 4)) {
            for (i = 0; i < (int)len / 3; i++)
                data[p + 8 + (uint32_t)i * 3] = (uint8_t)i;
            palette = (int)len / 3;
        } else if (!memcmp(data + p + 4, "tRNS", 4)) {
            memcpy(data + p + 4, "xxNS", 4); /* not wanted: a name with a small first letter is passed over */
        }
        p += len + 12;
    }
    if (palette)
        out = stbi_load_from_memory(data, (int)size, w, h, &n, 3);
    if (!out)
        mods_log(f, "is no PNG that can be read (%s): the original is used", palette ? stbi_failure_reason() : "it has no palette");
    else
        for (i = 0; i < *w * *h; i++)
            out[i] = out[i * 3];
    free(data);
    return out;
}

int mods_sheet_apply(uint8_t *data, uint32_t size, int n, const ModFile *png)
{
    uint32_t p;
    for (p = 0; p + 0x30 <= size; p += 4) {
        uint32_t bytes, start, tiles, columns, depth, x, y;
        uint8_t *in, *to;
        int w, h, linear, high = 0;
        if (memcmp(data + p, "RGCN", 4) || memcmp(data + p + 0x10, "RAHC", 4) || n-- > 0)
            continue;
        /* CHAR: size; rows, columns (0xffff: not said); 3 four bits, 4 eight; ...; linear; bytes; their place after +0x18 */
        depth = mods_u32(data + p + 0x1c) == 4 ? 8 : 4;
        linear = data[p + 0x24] & 1;
        bytes = mods_u32(data + p + 0x28);
        start = p + 0x18 + mods_u32(data + p + 0x2c);
        if (start > size || bytes > size - start)
            break;
        to = data + start;
        tiles = bytes / (depth * 8);
        columns = mods_u16(data + p + 0x1a);
        if (columns == 0xffff || columns == 0 || tiles % columns)
            columns = tiles < 32 ? (tiles ? tiles : 1) : 32;
        if (!(in = numbers(png, &w, &h)))
            return 0;
        if ((uint32_t)w != columns * 8 || (uint32_t)h != (tiles + columns - 1) / columns * 8) {
            mods_log(png, "is %d x %d, the original %u x %u: the original is used", w, h, (unsigned)columns * 8,
                     (unsigned)((tiles + columns - 1) / columns * 8));
            stbi_image_free(in);
            return 0;
        }
        for (y = 0; y < (uint32_t)h; y++)
            for (x = 0; x < (uint32_t)w; x++) {
                const uint32_t tile = y / 8 * columns + x / 8;
                const uint32_t at = linear ? y * (uint32_t)w + x : tile * 64 + (y & 7) * 8 + (x & 7);
                const uint8_t v = in[y * (uint32_t)w + x];
                if (tile >= tiles || at >= tiles * 64)
                    continue;
                if (depth == 8) {
                    to[at] = v;
                } else { /* four bits: the number's upper part only says which palette row it was shown with */
                    to[at / 2] = (uint8_t)(at & 1 ? (to[at / 2] & 0x0f) | (v & 15) << 4 : (to[at / 2] & 0xf0) | (v & 15));
                    high |= v >> 4;
                }
            }
        (void)high;
        stbi_image_free(in);
        return 1;
    }
    mods_log(png, "the file has no 2D picture with that number: not used");
    return 0;
}
