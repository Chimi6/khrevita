/* NitroSDK MI memory routines and MSL's ITCM memset/memcpy/memmove, kept as
 * assembly in the decomp. Argument order follows the assembly (source first
 * for copies; value first for clears). Our own C, from the assembly. */
#include "hal.h"

#include <string.h>

void MIi_CpuClear16_01ff8684(u16 value, void *dst, u32 size)
{
    volatile u16 *d = dst;
    u32 i;
    for (i = 0; i < size / 2; i++)
        d[i] = value;
}

void MIi_CpuCopy16_01ff869c(const void *src, void *dst, u32 size)
{
    const volatile u16 *s = src;
    volatile u16 *d = dst;
    u32 i;
    for (i = 0; i < size / 2; i++)
        d[i] = s[i];
}

void MIi_CpuCopy16Backward_01ff86b8(const void *src, void *dst, u32 size)
{
    const volatile u16 *s = src;
    volatile u16 *d = dst;
    u32 i = size / 2;
    while (i-- > 0)
        d[i] = s[i];
}

void MIi_CpuClear32_01ff86fc(u32 value, void *dst, u32 size)
{
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        d[i] = value;
}

void MIi_CpuCopy32_01ff8710(const void *src, void *dst, u32 size)
{
    const volatile u32 *s = src;
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        d[i] = s[i];
}

/* every word to the same destination: a FIFO port */
void MIi_CpuSend32_01ff8728(const void *src, volatile void *dst, u32 size)
{
    const volatile u32 *s = src;
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        *d = s[i];
}

void MIi_CpuClearFast_01ff8740(u32 value, void *dst, u32 size)
{
    MIi_CpuClear32_01ff86fc(value, dst, size);
}

void MIi_CpuCopyFast_01ff878c(const void *src, void *dst, u32 size)
{
    MIi_CpuCopy32_01ff8710(src, dst, size);
}

void MI_Copy36B_01ff87c4(void *src, void *dst) { memmove(dst, src, 36); }
void MI_Copy48B_01ff87e0(void *src, void *dst) { memmove(dst, src, 48); }
void MI_Copy64B_01ff8804(void *src, void *dst) { memmove(dst, src, 64); }
void MI_Zero36B_01ff90dc(void *dst) { memset(dst, 0, 36); }

void MI_CpuFill8_01ff8830(void *dst, u32 value, u32 size)
{
    volatile u8 *d = dst;
    u32 i;
    for (i = 0; i < size; i++)
        d[i] = (u8)value;
}

void MI_CpuCopy8_01ff89a8(const void *src, void *dst, u32 size)
{
    const volatile u8 *s = src;
    volatile u8 *d = dst;
    u32 i;
    for (i = 0; i < size; i++)
        d[i] = s[i];
}

/* The startup clear primitive (three linked copies): words from dst up to
 * dst + size. */
static void clear_words(u32 value, void *dst, u32 size)
{
    u32 *d = dst, *end = (u32 *)((u8 *)dst + size);
    while (d < end)
        *d++ = value;
}
void func_01ff840c_01ff840c(u32 value, void *dst, u32 size) { clear_words(value, dst, size); }
void func_0200093c_0200093c(u32 value, void *dst, u32 size) { clear_words(value, dst, size); }

/* MSL's ITCM memset (dst, byte, n), forward copy (src r0 to dst r1, n) and
 * overlap-safe copy (same order). */
void func_01ff88c4(void *dst, int value, u32 size) { memset(dst, value, size); }
void func_01ff8ad8(const void *src, void *dst, u32 size) { memcpy(dst, src, size); }
void func_01ff8dc8(const void *src, void *dst, u32 size) { memmove(dst, src, size); }
