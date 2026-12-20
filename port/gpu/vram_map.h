/* Adapted from khdays-port port/gpu/vram_map.h, commit 2037f79a171524eafcf40a1d641b16da14667a64,
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: khdays_/KHDAYS_ names
 * renamed khr_/KHR_; otherwise as it was. */
/* Where the DS's nine VRAM banks appear, from the VRAMCNT registers (GBATEK,
 * "DS Memory Control - VRAM"). Pure: the game runtime (runtime/core/vram.c) and
 * the savestate test both build their page tables with it. */
#ifndef KHR_VRAM_MAP_H
#define KHR_VRAM_MAP_H

#include <stdint.h>

#define KHR_VRAM_BANKS 9        /* A-I */
#define KHR_VRAM_TOTAL 0xa4000u /* 656 KB, banks in LCDC order */
#define KHR_VRAM_PAGE 0x4000u   /* 16 KB: the smallest bank */

/* The spaces the banks can be placed in, as the display hardware sees them. */
enum {
    KHR_AREA_ABG,     /* engine A BG, 512 KB (CPU 0x06000000) */
    KHR_AREA_AOBJ,    /* engine A OBJ, 256 KB (CPU 0x06400000) */
    KHR_AREA_BBG,     /* engine B BG, 128 KB (CPU 0x06200000) */
    KHR_AREA_BOBJ,    /* engine B OBJ, 128 KB (CPU 0x06600000) */
    KHR_AREA_ABGEXT,  /* engine A BG extended palettes, slots 0-3 of 8 KB */
    KHR_AREA_AOBJEXT, /* engine A OBJ extended palette, 8 KB */
    KHR_AREA_BBGEXT,
    KHR_AREA_BOBJEXT,
    KHR_AREA_TEX,    /* 3D texture image slots 0-3 of 128 KB */
    KHR_AREA_TEXPAL, /* 3D texture palette slots 0-5 of 16 KB */
    KHR_AREA_COUNT
};

#define KHR_AREA_MAX_PAGES 32

/* Each area's 16 KB pages: the memory holding that page, or NULL where no
 * bank is mapped (the hardware reads zero there). */
typedef struct KhrVramPages {
    uint8_t *page[KHR_AREA_COUNT][KHR_AREA_MAX_PAGES];
} KhrVramPages;

extern const uint32_t khr_vram_bank_offset[KHR_VRAM_BANKS]; /* in LCDC order */
extern const uint32_t khr_vram_bank_size[KHR_VRAM_BANKS];
extern const uint32_t khr_vram_area_size[KHR_AREA_COUNT];

/* Where bank `bank` sits for its control value `cnt`: the area and the byte
 * offset in it (area -1: nowhere the display hardware reads, e.g. disabled,
 * LCDC or the ARM7), and the ARM9 address it is visible at (0: none). */
typedef struct KhrBankPlace {
    int area;
    uint32_t offset;
    uint32_t cpu;
} KhrBankPlace;

/* Returns 0 for a control value GBATEK does not define (the bank then maps
 * nowhere). */
int khr_vram_place(int bank, uint8_t cnt, KhrBankPlace *place);

/* Builds the page tables. `memory[b]` holds bank b's contents. Returns the
 * number of pages two banks were mapped to at once (the hardware would OR
 * their reads; here the later bank wins). */
int khr_vram_build_pages(const uint8_t cnt[KHR_VRAM_BANKS], uint8_t *const memory[KHR_VRAM_BANKS],
                            KhrVramPages *pages);

/* The VRAMCNT register offsets (from 0x04000000) of banks A-I. */
extern const uint32_t khr_vram_cnt_reg[KHR_VRAM_BANKS];

#endif
