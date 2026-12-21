/* The ARM9 BIOS calls (SVC wrappers kept as assembly in the decomp), as C. Our
 * own code, from GBATEK's description of the BIOS functions. */
#include "hal.h"
#include "khr_runtime.h"

#include <string.h>

/* CpuSet: count units (bits 0-20), fill if bit 24, 32-bit units if bit 26. */
void CpuSet_020002fe(const void *src, void *dst, u32 ctrl)
{
    u32 n = ctrl & 0x1fffffu, i;
    int fill = (ctrl >> 24) & 1;
    khr_vram_written(dst, n * ((ctrl & (1u << 26)) ? 4u : 2u));
    if (ctrl & (1u << 26)) {
        const u32 *s = src;
        u32 *d = dst;
        for (i = 0; i < n; i++)
            d[i] = fill ? s[0] : s[i];
    } else {
        const u16 *s = src;
        u16 *d = dst;
        for (i = 0; i < n; i++)
            d[i] = fill ? s[0] : s[i];
    }
}

/* CpuFastSet: words, count rounded up to a multiple of 8. */
void CpuFastSet_020001ba(const void *src, void *dst, u32 ctrl)
{
    u32 n = ((ctrl & 0x1fffffu) + 7u) & ~7u, i;
    const u32 *s = src;
    u32 *d = dst;
    khr_vram_written(dst, n * 4u);
    for (i = 0; i < n; i++)
        d[i] = (ctrl & (1u << 24)) ? s[0] : s[i];
}

s32 Div_02000436(s32 n, s32 d) { return d ? n / d : (n < 0 ? 1 : -1); }
s32 Mod_0200059c(s32 n, s32 d) { return d ? n % d : n; }

u16 Sqrt_0200066a(u32 x)
{
    u32 r = 0, bit = 1u << 30;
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
    return (u16)r;
}

/* CRC-16 (polynomial 0xa001, reflected), as the BIOS computes it. */
u16 GetCRC16_0200060a(u16 crc, const void *data, u32 size)
{
    const u8 *p = data;
    u32 i;
    int b;
    for (i = 0; i < size; i++) {
        crc ^= p[i];
        for (b = 0; b < 8; b++)
            crc = (crc & 1) ? (u16)((crc >> 1) ^ 0xa001u) : (u16)(crc >> 1);
    }
    return crc;
}

int IsDebugger_02000070(void) { return 0; }
void WaitByLoop_020006c6(s32 count) { (void)count; }
void Halt_0200072e(void) { khr_irq_wait(); }

/* IntrWait: wait for one of `mask` in the IRQ check word (DTCM + 0x3ff8),
 * which the game's handlers set; clearPending discards bits already there. */
void IntrWait_02000792(int clear_pending, u32 mask)
{
    volatile u32 *check = (volatile u32 *)KHR_HW(0x027e3ff8u);
    if (clear_pending)
        *check &= ~mask;
    for (;;) {
        if (*check & mask) {
            *check &= ~mask;
            return;
        }
        khr_irq_wait();
    }
}

void VBlankIntrWait_02000230(void) { IntrWait_02000792(1, 1); }

void SoftReset_020004b2(void) { khr_hal_unimplemented("SoftReset"); }

/* LZ77 (type 0x10), from a header word: type in bits 4-7, size in bits 8-31. */
void LZ77UnCompReadNormalWrite8bit_0200036c(const void *src, void *dst)
{
    const u8 *s = src;
    u8 *d = dst;
    u32 size = (s[1] | (s[2] << 8) | (s[3] << 16)), out = 0;
    s += 4;
    khr_vram_written(dst, size);
    while (out < size) {
        u8 flags = *s++;
        int b;
        for (b = 0; b < 8 && out < size; b++, flags <<= 1) {
            if (flags & 0x80) {
                u32 len = (s[0] >> 4) + 3, disp = (((s[0] & 0xf) << 8) | s[1]) + 1;
                s += 2;
                while (len-- && out < size) {
                    d[out] = d[out - disp];
                    out++;
                }
            } else {
                d[out++] = *s++;
            }
        }
    }
}

/* Run-length (type 0x30). */
void RLUnCompReadNormalWrite8bit_0200013c(const void *src, void *dst)
{
    const u8 *s = src;
    u8 *d = dst;
    u32 size = (s[1] | (s[2] << 8) | (s[3] << 16)), out = 0;
    s += 4;
    khr_vram_written(dst, size);
    while (out < size) {
        u8 f = *s++;
        if (f & 0x80) {
            u32 len = (f & 0x7f) + 3;
            u8 v = *s++;
            while (len-- && out < size)
                d[out++] = v;
        } else {
            u32 len = (f & 0x7f) + 1;
            while (len-- && out < size)
                d[out++] = *s++;
        }
    }
}

void BitUnPack_02000520(void) { khr_hal_unimplemented("BitUnPack"); }
void LZ77UnCompReadByCallbackWrite16bit_020000dc(void) { khr_hal_unimplemented("LZ77UnCompReadByCallbackWrite16bit"); }
void RLUnCompReadByCallbackWrite16bit_02000296(void) { khr_hal_unimplemented("RLUnCompReadByCallbackWrite16bit"); }
void HuffUnCompReadByCallback_020003d0(void) { khr_hal_unimplemented("HuffUnCompReadByCallback"); }
