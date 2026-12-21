/* Data stubs filled from the ROM. Some game data has no data unit in the decomp
 * yet (the link gives it a zeroed stub, sized to the gap before the next DS
 * symbol): the MobiClip decoder's coefficient tables in ov022, for example.
 * When an overlay loads, each stub of that overlay is filled with the bytes the
 * ROM's overlay image has at its DS address, as the DS load would leave them.
 *
 * The overlay image is read through the ARM9 overlay table and the FAT, and
 * decompressed when its table entry says so (the backward LZ the SDK's
 * MI_UncompressBackward undoes). Nothing from the ROM is kept beyond the stubs'
 * own storage. The ARM9 static module is not done (its stubs stay zero).
 * Pointers in a stub (words the module's relocations name: a state-function
 * table, for example) are then given their host addresses (khr_data_relocs,
 * from the link). */
#include "khr_runtime.h"
#include "stub_support.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned int rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24;
}

/* MI_UncompressBackward: `data` holds `size` bytes and room for the decoded
 * image; returns the decoded size, or 0 if the footer does not fit. */
static unsigned int blz_decode(unsigned char *data, unsigned int size, unsigned int room)
{
    unsigned int bounds, extra, enc_len, hdr_len, src, dst, start;
    if (size < 8)
        return 0;
    bounds = rd32(data + size - 8);
    extra = rd32(data + size - 4);
    enc_len = bounds & 0xffffffu;
    hdr_len = bounds >> 24;
    if (enc_len > size || hdr_len > enc_len || size + extra > room)
        return 0;
    src = size - hdr_len;
    dst = size + extra;
    start = size - enc_len;
    while (src > start) {
        unsigned int flags = data[--src], bit;
        for (bit = 0; bit < 8 && src > start; bit++, flags <<= 1) {
            if (flags & 0x80) {
                unsigned int v, len, disp;
                if (src < start + 2)
                    return 0;
                v = data[src - 1] << 8 | data[src - 2];
                src -= 2;
                len = (v >> 12) + 3;
                disp = (v & 0xfffu) + 3;
                while (len-- && dst > 0) {
                    dst--;
                    data[dst] = dst + disp < size + extra ? data[dst + disp] : 0;
                }
            } else if (dst > 0) {
                data[--dst] = data[--src];
            }
        }
    }
    return size + extra;
}

/* Reads overlay `id`'s RAM image; *base gets its DS address. Caller frees. */
static unsigned char *read_overlay(unsigned int id, unsigned int *base, unsigned int *size)
{
    unsigned char header[0x60], entry[32], fat[8], *image;
    unsigned int y9, y9_size, fat_off, file_id, start, end, ram_size, flags, file_size;
    khr_card_read(header, 0, sizeof header);
    fat_off = rd32(header + 0x48);
    y9 = rd32(header + 0x50);
    y9_size = rd32(header + 0x54);
    if ((id + 1) * 32 > y9_size)
        return NULL;
    khr_card_read(entry, y9 + id * 32, 32);
    if (rd32(entry) != id)
        return NULL;
    *base = rd32(entry + 4);
    ram_size = rd32(entry + 8);
    file_id = rd32(entry + 24);
    flags = rd32(entry + 28);
    khr_card_read(fat, fat_off + file_id * 8, 8);
    start = rd32(fat);
    end = rd32(fat + 4);
    if (end < start || end - start > 0x400000u || ram_size > 0x400000u)
        return NULL;
    file_size = end - start;
    image = calloc(1, ram_size > file_size ? ram_size : file_size);
    if (!image)
        return NULL;
    khr_card_read(image, start, file_size);
    if (flags & 0x01000000u) { /* compressed: the low 24 bits are its size */
        unsigned int packed = flags & 0xffffffu;
        if (packed == 0 || packed > file_size)
            packed = file_size;
        if (blz_decode(image, packed, ram_size > file_size ? ram_size : file_size) == 0) {
            free(image);
            return NULL;
        }
    }
    *size = ram_size;
    return image;
}

void khr_romfill_overlay(unsigned int id)
{
    char name[8];
    const struct khr_data_stub *s;
    unsigned char *image = NULL;
    unsigned int base = 0, size = 0, filled = 0;
    snprintf(name, sizeof name, "ov%03u", id);
    for (s = khr_data_stubs; s->module; s++) {
        unsigned int off, n;
        if (strcmp(s->module, name) != 0)
            continue;
        if (!image && !(image = read_overlay(id, &base, &size))) {
            fprintf(stderr, "khrevita: overlay %s: no image in the ROM for its data stubs\n", name);
            return;
        }
        if (s->ds_address < base || s->ds_address >= base + size)
            continue; /* in the overlay's .bss: stays zero */
        off = s->ds_address - base;
        n = s->size < size - off ? s->size : size - off;
        memcpy(s->storage, image + off, n);
        filled++;
    }
    if (image) {
        const struct khr_data_reloc *r;
        for (r = khr_data_relocs; r->module; r++)
            if (strcmp(r->module, name) == 0)
                memcpy(r->storage + r->offset, &r->target, sizeof r->target);
    }
    if (image && getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: overlay %s: %u data stubs filled from the ROM\n", name, filled);
    free(image);
}
