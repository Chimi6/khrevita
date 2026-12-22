/* VRAM banks that keep their contents from one place to the next (docs/port/memory.md).
 *
 * The game's VRAM addresses fold at build time to fixed host storage (KHR_HW): the engines' BG
 * and OBJ ranges each have storage of their own, and the LCDC range (0x06800000) is the nine
 * banks' own storage, in LCDC order. On the DS a bank's contents go with the bank: what was
 * written to bank E through the LCDC range, or while E was engine A's BG, is what engine A reads
 * when E is mapped there again, wherever it was before.
 *
 * So the banks' storage holds their contents, and a bank mapped into one of the four BG/OBJ
 * ranges is copied in there while it is mapped (the renderer and the game's stores use the
 * range's storage): when a bank's VRAMCNT changes, the range it leaves is copied back into the
 * bank, then the bank is copied into the range it goes to. Texture, texture palette and
 * extended palette slots read the banks' storage directly (render/khr_display.c).
 *
 * VRAMCNT stores are plain memory; the changes are taken up at the next sync point: any use of a
 * VRAMCNT address (KHR_HW calls khr_vram_reg for 0x04000240-0x04000249), the HAL's memory copies
 * and clears, DMA, and VBlank. A store into a range between a bank change and the next sync
 * point would be overwritten by the bank's contents; the SDK's bank routines are followed by a
 * load (a copy or DMA) in the game, so none is known. */
#include <stdint.h>
#include <string.h>

#include "../gpu/vram_map.h"
#include "khr_hw.h"
#include "khr_runtime.h"

/* Where each of the four ranges is in khr_hw_vram (KHR_VRAM_OFF). */
static const uint32_t range_offset[4] = {0x00000, 0xa0000, 0x80000, 0xe0000}; /* ABG, AOBJ, BBG, BOBJ */
#define BANKS_AT 0x100000u

unsigned int khr_vram_grain_write[KHR_VRAM_GRAINS];
unsigned int khr_vram_writes;

void khr_vram_written(const volatile void *dst, unsigned long size)
{
    const uintptr_t at = (uintptr_t)dst - (uintptr_t)khr_hw_vram;
    uintptr_t end, g;
    if (at >= KHR_VRAM_SIZE || size == 0)
        return;
    end = at + size > KHR_VRAM_SIZE ? KHR_VRAM_SIZE : at + size;
    khr_vram_writes++;
    for (g = at >> KHR_VRAM_GRAIN_SHIFT; g <= (end - 1) >> KHR_VRAM_GRAIN_SHIFT; g++)
        khr_vram_grain_write[g] = khr_vram_writes;
}

static uint8_t synced[KHR_VRAM_BANKS]; /* each bank's VRAMCNT as last taken up (power-on: 0) */

/* The bank's place in a BG/OBJ range (its storage there), or NULL. */
static uint8_t *range_place(int bank, uint8_t cnt)
{
    KhrBankPlace place;
    if (!(cnt & 0x80) || !khr_vram_place(bank, cnt, &place) || place.area < KHR_AREA_ABG ||
        place.area > KHR_AREA_BOBJ)
        return NULL;
    if (place.offset + khr_vram_bank_size[bank] > khr_vram_area_size[place.area])
        return NULL;
    return khr_hw_vram + range_offset[place.area] + place.offset;
}

void khr_vram_sync(void)
{
    static uint32_t seen[2] = {~0u, ~0u}; /* VRAMCNT_A-G with WRAMCNT, and H, I, as they were (asked for at every copy) */
    const uint32_t cnt[2] = {*(volatile uint32_t *)(khr_hw_io + 0x240), *(volatile uint32_t *)(khr_hw_io + 0x244)};
    const uint16_t last = *(volatile uint16_t *)(khr_hw_io + 0x248);
    static uint16_t seen_last = 0xffff;
    uint8_t now[KHR_VRAM_BANKS];
    int b, changed = 0;
    if (cnt[0] == seen[0] && cnt[1] == seen[1] && last == seen_last)
        return;
    seen[0] = cnt[0];
    seen[1] = cnt[1];
    seen_last = last;
    for (b = 0; b < KHR_VRAM_BANKS; b++) {
        now[b] = khr_hw_io[khr_vram_cnt_reg[b]];
        changed |= now[b] != synced[b];
    }
    if (!changed)
        return;
    /* every bank leaving a range first, so banks trading places keep their own contents */
    for (b = 0; b < KHR_VRAM_BANKS; b++) {
        uint8_t *from;
        if (now[b] != synced[b] && (from = range_place(b, synced[b]))) {
            memcpy(khr_hw_vram + BANKS_AT + khr_vram_bank_offset[b], from, khr_vram_bank_size[b]);
            khr_vram_written(khr_hw_vram + BANKS_AT + khr_vram_bank_offset[b], khr_vram_bank_size[b]);
        }
    }
    for (b = 0; b < KHR_VRAM_BANKS; b++) {
        uint8_t *to;
        if (now[b] != synced[b] && (to = range_place(b, now[b]))) {
            memcpy(to, khr_hw_vram + BANKS_AT + khr_vram_bank_offset[b], khr_vram_bank_size[b]);
            khr_vram_written(to, khr_vram_bank_size[b]);
        }
        synced[b] = now[b];
    }
}

void *khr_vram_reg(unsigned int address)
{
    khr_vram_sync();
    return khr_hw_io + (address - 0x04000000u);
}
