/* The four ARM9 DMA channels (0x040000b0 + 12 * n: source, destination,
 * control). The SDK programs every channel through MIi_DmaSetParameters, which
 * the build patches to call khr_dma_start after writing the control word.
 * Immediate transfers run at once and clear the enable bit (so busy-waits end);
 * VBlank-timed ones run at each VBlank (khr_dma_vblank). Other timings (HBlank,
 * display, card, geometry FIFO) run once at start for now. Addresses are DS
 * values or host addresses; both go through khr_hw_ptr. Word transfers to
 * GXFIFO or the command ports go to the geometry engine (render/khr_gx.c). */
#include "khr_runtime.h"

#include <stdint.h>

#include "khr_hw.h"

#define REG(n, i) (*(volatile uint32_t *)(khr_hw_io + 0xb0 + 12 * (n) + 4 * (i)))

static void run(unsigned int n)
{
    uint32_t src = REG(n, 0), dst = REG(n, 1), ctrl = REG(n, 2);
    uint32_t count = ctrl & 0x1fffffu, unit = (ctrl & (1u << 26)) ? 4 : 2, i;
    int dstep, sstep;
    unsigned char *s = khr_hw_ptr(src), *d = khr_hw_ptr(dst);

    if (count == 0)
        count = 0x200000u;
    switch ((ctrl >> 21) & 3) {
    case 1: dstep = -(int)unit; break;
    case 2: dstep = 0; break;
    default: dstep = (int)unit; break;
    }
    switch ((ctrl >> 23) & 3) {
    case 1: sstep = -(int)unit; break;
    case 2: sstep = 0; break;
    default: sstep = (int)unit; break;
    }
    if (unit == 4 && sstep == 4 && khr_gx_block((const volatile void *)(uintptr_t)dst, s, count, dstep == 0)) {
        /* to GXFIFO or the command ports: the geometry engine (render/khr_gx.c) */
        REG(n, 0) = src + 4 * count;
        if (ctrl & (1u << 30))
            khr_irq_raise(1u << (8 + n));
        return;
    }
    if (dstep >= 0)
        khr_vram_written(d, dstep ? count * unit : unit);
    else
        khr_vram_written(d - (count - 1) * unit, count * unit);
    for (i = 0; i < count; i++) {
        if (unit == 4)
            *(volatile uint32_t *)d = *(volatile uint32_t *)s;
        else
            *(volatile uint16_t *)d = *(volatile uint16_t *)s;
        s += sstep;
        d += dstep;
    }
    if (((ctrl >> 21) & 3) != 3)
        REG(n, 1) = dst + (uint32_t)(dstep * (int)count);
    REG(n, 0) = src + (uint32_t)(sstep * (int)count);
    if (ctrl & (1u << 30))
        khr_irq_raise(1u << (8 + n)); /* DMA0-3 IRQ bits 8-11 */
}

void khr_dma_start(unsigned int n)
{
    uint32_t ctrl;
    if (n > 3)
        return;
    ctrl = REG(n, 2);
    if (!(ctrl & 0x80000000u))
        return;
    khr_vram_sync();
    switch ((ctrl >> 27) & 7) {
    case 1: /* VBlank: at the next VBlank */
        return;
    default:
        run(n);
        if (!(ctrl & (1u << 25)) || ((ctrl >> 27) & 7) == 0)
            REG(n, 2) = ctrl & ~0x80000000u;
        return;
    }
}

void khr_dma_vblank(void)
{
    unsigned int n;
    for (n = 0; n < 4; n++) {
        uint32_t ctrl = REG(n, 2);
        if ((ctrl & 0x80000000u) && ((ctrl >> 27) & 7) == 1) {
            run(n);
            if (!(ctrl & (1u << 25)))
                REG(n, 2) = ctrl & ~0x80000000u;
        }
    }
}
