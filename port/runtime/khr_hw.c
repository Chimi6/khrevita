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

/* num / den, both not the cases divide() keeps out, truncated. The Cortex-A9 has no integer division, and a 64-bit one
 * in software costs some hundred cycles; where a double holds the numbers and the quotient, its division gives the quotient
 * or one beside it, which the remainder tells. */
static int64_t quotient(int64_t num, int64_t den, int64_t *rem)
{
    int64_t q, r;
#if defined(__arm__)
    const uint64_t n = num < 0 ? 0 - (uint64_t)num : (uint64_t)num, d = den < 0 ? 0 - (uint64_t)den : (uint64_t)den;
    if (d >> 32 == 0) {
        /* (the conversions in 32-bit halves: the VFP has no 64-bit ones; `n` is rounded to 53 bits) */
        const double nd = (double)(uint32_t)(n >> 32) * 4294967296.0 + (double)(uint32_t)n, qd = nd / (double)(uint32_t)d;
        if (qd < 1125899906842624.0) { /* 2^50: its error is below one */
            const uint32_t high = (uint32_t)(qd * (1.0 / 4294967296.0));
            uint64_t uq = (uint64_t)high << 32 | (uint32_t)(qd - (double)high * 4294967296.0);
            int64_t ur = (int64_t)(n - uq * d);
            while (ur < 0) {
                uq--;
                ur += (int64_t)d;
            }
            while (ur >= (int64_t)d) {
                uq++;
                ur -= (int64_t)d;
            }
            *rem = num < 0 ? -ur : ur;
            return (num < 0) != (den < 0) ? -(int64_t)uq : (int64_t)uq;
        }
    }
#endif
    q = num / den;
    r = num - q * den;
    *rem = r;
    return q;
}

/* The divider: DIVCNT mode 0 is 32/32, 1 is 64/32, 2 (and 3) 64/64. Results
 * are ready at once (the busy bit never reads set); bit 14 flags a zero
 * 64-bit denominator. A division touches the registers three times or more (the mode set, the busy bit asked for,
 * the result read), each time through here: one whose numbers are those of the last is not done again. */
static void divide(void)
{
    static int64_t last_num, last_den, quo = -1, rem; /* (as after the boot: 0 / 0) */
    static uint16_t last_mode;
    uint16_t cnt = IO(0x280, uint16_t);
    const int64_t whole_num = IO(0x290, int64_t), whole_den = IO(0x298, int64_t);
    if (whole_den == 0)
        cnt |= 0x4000;
    else
        cnt &= ~0x4000;
    if (whole_num != last_num || whole_den != last_den || (cnt & 3) != last_mode) {
        const int64_t num = (cnt & 3) == 0 ? (int32_t)whole_num : whole_num;
        const int64_t den = (cnt & 3) < 2 ? (int32_t)whole_den : whole_den;
        last_num = whole_num;
        last_den = whole_den;
        last_mode = cnt & 3;
        if (den == 0) {
            quo = num < 0 ? 1 : -1;
            rem = num;
        } else if (num == INT64_MIN && den == -1) {
            quo = num;
            rem = 0;
        } else {
            quo = quotient(num, den, &rem);
        }
        if ((cnt & 3) == 0) { /* 32-bit results sign-extend into the high words */
            quo = (int32_t)quo;
            rem = (int32_t)rem;
        }
    }
    IO(0x2a0, int64_t) = quo;
    IO(0x2a8, int64_t) = rem;
    IO(0x280, uint16_t) = cnt & ~0x8000;
}

static void square_root(void)
{
    static uint64_t last_x;
    static uint32_t root;
    uint16_t cnt = IO(0x2b0, uint16_t);
    const uint64_t x = (cnt & 1) ? IO(0x2b8, uint64_t) : IO(0x2b8, uint32_t);
    if (x != last_x) { /* (as the division) */
        /* the double's root is the whole root or one beside it */
        const double d = (double)(uint32_t)(x >> 32) * 4294967296.0 + (double)(uint32_t)x;
        double rd = __builtin_sqrt(d);
        uint64_t r = rd >= 4294967295.0 ? 0xffffffffu : (uint32_t)rd;
        while (r * r > x)
            r--;
        while (r < 0xffffffffu && (r + 1) * (r + 1) <= x)
            r++;
        last_x = x;
        root = (uint32_t)r;
    }
    IO(0x2b4, uint32_t) = root;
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
