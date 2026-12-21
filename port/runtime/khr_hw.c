/* Host storage for the DS's fixed addresses (port/include/khr_hw.h) and the
 * register model's read hooks. */
#include "khr_hw.h"
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned char khr_hw_io[KHR_IO_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_shared[KHR_SHARED_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_dtcm[KHR_DTCM_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_itcm[KHR_ITCM_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_pal[KHR_PAL_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_oam[KHR_OAM_SIZE] __attribute__((aligned(32)));
unsigned char khr_hw_vram[KHR_VRAM_SIZE] __attribute__((aligned(32)));

#define IO(off, type) (*(volatile type *)(khr_hw_io + (off)))

void *khr_hw_ptr(unsigned int address)
{
    khr_vram_sync();
    return KHR_HW(address);
}

/* The divider: DIVCNT mode 0 is 32/32, 1 is 64/32, 2 (and 3) 64/64. Results
 * are ready at once (the busy bit never reads set); bit 14 flags a zero
 * 64-bit denominator. */
static void divide(void)
{
    uint16_t cnt = IO(0x280, uint16_t);
    int64_t num, den, quo, rem;
    switch (cnt & 3) {
    case 0:
        num = IO(0x290, int32_t);
        den = IO(0x298, int32_t);
        break;
    case 1:
        num = IO(0x290, int64_t);
        den = IO(0x298, int32_t);
        break;
    default:
        num = IO(0x290, int64_t);
        den = IO(0x298, int64_t);
        break;
    }
    if (IO(0x298, int64_t) == 0)
        cnt |= 0x4000;
    else
        cnt &= ~0x4000;
    if (den == 0) {
        quo = num < 0 ? 1 : -1;
        rem = num;
    } else if (num == INT64_MIN && den == -1) {
        quo = num;
        rem = 0;
    } else {
        quo = num / den;
        rem = num % den;
    }
    if ((cnt & 3) == 0) { /* 32-bit results sign-extend into the high words */
        quo = (int32_t)quo;
        rem = (int32_t)rem;
    }
    IO(0x2a0, int64_t) = quo;
    IO(0x2a8, int64_t) = rem;
    IO(0x280, uint16_t) = cnt & ~0x8000;
}

static void square_root(void)
{
    uint16_t cnt = IO(0x2b0, uint16_t);
    uint64_t x = (cnt & 1) ? IO(0x2b8, uint64_t) : IO(0x2b8, uint32_t);
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > x)
        bit >>= 2;
    while (bit) {
        if (x >= r + bit) {
            x -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    IO(0x2b4, uint32_t) = (uint32_t)r;
    IO(0x2b0, uint16_t) = cnt & ~0x8000;
}

void *khr_io_hook(unsigned int address)
{
    unsigned int off = address - 0x04000000u;
    if (off >= 0x280 && off < 0x2b0)
        divide();
    else if (off >= 0x2b0 && off < 0x2c0)
        square_root();
    else if (off == 0x006) /* VCOUNT: moves on at each look */
        IO(0x006, uint16_t) = (uint16_t)((IO(0x006, uint16_t) + 1) % 263);
    return KHR_HW(address);
}

/* Registers as they read after the boot ROM: no key pressed, VBlank IRQ
 * request off, IME off. */
void khr_io_init(void)
{
    /* KHR_HW passes host addresses through, which needs host storage outside
     * the DS ranges it maps (khr_hw.h). */
    if ((unsigned int)(uintptr_t)khr_hw_io < 0x08000000u ||
        (unsigned int)(uintptr_t)khr_hw_vram < 0x08000000u) {
        fprintf(stderr, "khrevita: host storage lies inside the DS address ranges\n");
        abort();
    }
    memset(khr_hw_io, 0, sizeof khr_hw_io);
    IO(0x130, uint16_t) = 0x03ff; /* KEYINPUT: active low, nothing pressed */
    IO(0x136, uint16_t) = 0x007f; /* EXTKEYIN (ARM7's): nothing pressed, lid open */
}
