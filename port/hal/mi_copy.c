/* NitroSDK MI memory routines and MSL's ITCM memset/memcpy/memmove, kept as
 * assembly in the decomp. Argument order follows the assembly (source first
 * for copies; value first for clears). Our own C, from the assembly. */
#include "hal.h"

#include <string.h>

#include "khr_runtime.h"

void MIi_CpuClear16_01ff8684(u16 value, void *dst, u32 size)
{
    khr_vram_sync();
    khr_vram_written(dst, size);
    volatile u16 *d = dst;
    u32 i;
    for (i = 0; i < size / 2; i++)
        d[i] = value;
}

void MIi_CpuCopy16_01ff869c(const void *src, void *dst, u32 size)
{
    khr_vram_sync();
    khr_vram_written(dst, size);
    const volatile u16 *s = src;
    volatile u16 *d = dst;
    u32 i;
    for (i = 0; i < size / 2; i++)
        d[i] = s[i];
}

void MIi_CpuCopy16Backward_01ff86b8(const void *src, void *dst, u32 size)
{
    khr_vram_sync();
    khr_vram_written(dst, size);
    const volatile u16 *s = src;
    volatile u16 *d = dst;
    u32 i = size / 2;
    while (i-- > 0)
        d[i] = s[i];
}

#ifdef KHR_ASAN
/* The game's heap clears blocks through this before they are handed out (runtime/khr_sanheap.c). */
extern int khr_sanheap_busy;
void khr_san_check(const volatile void *p, unsigned long size);
__attribute__((no_sanitize_address))
#endif
void MIi_CpuClear32_01ff86fc(u32 value, void *dst, u32 size)
{
#ifdef KHR_ASAN
    if (!khr_sanheap_busy)
        khr_san_check(dst, size);
#endif
    khr_vram_sync();
    khr_vram_written(dst, size);
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        d[i] = value;
}

void MIi_CpuCopy32_01ff8710(const void *src, void *dst, u32 size)
{
    khr_vram_sync();
    if (khr_gx_block(dst, src, size / 4, 0))
        return; /* to the geometry engine's ports (render/khr_gx.c) */
    khr_vram_written(dst, size);
    const volatile u32 *s = src;
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        d[i] = s[i];
}

/* every word to the same destination: a FIFO port */
void MIi_CpuSend32_01ff8728(const void *src, volatile void *dst, u32 size)
{
    khr_vram_sync();
    if (khr_gx_block(dst, src, size / 4, 1))
        return; /* GXFIFO or a command port (render/khr_gx.c) */
    khr_vram_written(dst, 4);
    const volatile u32 *s = src;
    volatile u32 *d = dst;
    u32 i;
    for (i = 0; i < size / 4; i++)
        *d = s[i];
}

void MIi_CpuClearFast_01ff8740(u32 value, void *dst, u32 size)
{
    khr_vram_sync();
    MIi_CpuClear32_01ff86fc(value, dst, size);
}

void MIi_CpuCopyFast_01ff878c(const void *src, void *dst, u32 size)
{
    khr_vram_sync();
    MIi_CpuCopy32_01ff8710(src, dst, size);
}

/* (the geometry commands' matrices go to GXFIFO this way: render/khr_gx.c) */
void MI_Copy36B_01ff87c4(void *src, void *dst) { khr_vram_sync(); if (!khr_gx_block(dst, src, 9, 0)) { khr_vram_written(dst, 36); memmove(dst, src, 36); } }
void MI_Copy48B_01ff87e0(void *src, void *dst) { khr_vram_sync(); if (!khr_gx_block(dst, src, 12, 0)) { khr_vram_written(dst, 48); memmove(dst, src, 48); } }
void MI_Copy64B_01ff8804(void *src, void *dst) { khr_vram_sync(); if (!khr_gx_block(dst, src, 16, 0)) { khr_vram_written(dst, 64); memmove(dst, src, 64); } }
void MI_Zero36B_01ff90dc(void *dst) { khr_vram_sync(); khr_vram_written(dst, 36); memset(dst, 0, 36); }

void MI_CpuFill8_01ff8830(void *dst, u32 value, u32 size)
{
    khr_vram_sync();
    khr_vram_written(dst, size);
    volatile u8 *d = dst;
    u32 i;
    for (i = 0; i < size; i++)
        d[i] = (u8)value;
}

void MI_CpuCopy8_01ff89a8(const void *src, void *dst, u32 size)
{
    khr_vram_sync();
    khr_vram_written(dst, size);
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
void func_01ff840c_01ff840c(u32 value, void *dst, u32 size) { khr_vram_sync(); khr_vram_written(dst, size); clear_words(value, dst, size); }
void func_0200093c_0200093c(u32 value, void *dst, u32 size) { khr_vram_sync(); khr_vram_written(dst, size); clear_words(value, dst, size); }

/* MSL's ITCM memset (dst, byte, n), forward copy (src r0 to dst r1, n) and
 * overlap-safe copy (same order). */
void func_01ff88c4(void *dst, int value, u32 size) { khr_vram_sync(); khr_vram_written(dst, size); memset(dst, value, size); }
void func_01ff8ad8(const void *src, void *dst, u32 size) { khr_vram_sync(); khr_vram_written(dst, size); memcpy(dst, src, size); }
void func_01ff8dc8(const void *src, void *dst, u32 size) { khr_vram_sync(); khr_vram_written(dst, size); memmove(dst, src, size); }

/* MI_ReadUncompLZ8: the streaming LZ77 decompressor (8-bit writes), resumable
 * at any input byte. A line-by-line translation of the assembly's register
 * state machine (r3 dest, r4 destCount, r5 flags, r6 flagIndex, r7 length,
 * r8 lengthFlg, r11 exFormat). Returns the bytes still to write. */
typedef struct {
    u8 *destp;
    s32 destCount;
    u32 length;
    u16 destTmp;
    u8 destTmpCnt;
    u8 flags;
    u8 flagIndex;
    u8 lengthFlg;
    u8 exFormat;
    u8 padding;
} MIUncompContextLZ;

s32 MI_ReadUncompLZ8_02005794(MIUncompContextLZ *ctx, const u8 *data, u32 len)
{
    u8 *dst = ctx->destp;
    s32 count = ctx->destCount;
    u32 flags = ctx->flags, index = ctx->flagIndex, length = ctx->length;
    u32 lflg = ctx->lengthFlg, ex = ctx->exFormat, disp, n;

    for (;;) {
        if (count <= 0)
            goto done;
        if (index == 0)
            goto next_flags;
    block:
        if (len == 0)
            goto done;
        if (!(flags & 0x80)) {
            *dst++ = *data++;
            count--;
            len--;
            goto after;
        }
    ref:
        if (lflg != 0) {
            if (ex == 1) {
                lflg--;
                if (lflg == 0) {
                    length += *data++;
                    goto got_header;
                }
                if (lflg == 1) {
                    length += (u32)*data++ << 8;
                    goto more_header;
                }
                length = *data++;
                if (length & 0xe0) {
                    length += 0x10;
                    lflg = 0;
                    goto got_header;
                }
                if (length & 0x10)
                    length = 0x1110 + ((length & 0xf) << 16);
                else {
                    length = 0x110 + ((length & 0xf) << 8);
                    lflg = 1;
                }
            more_header:
                if (--len == 0)
                    goto done;
                goto ref;
            }
            length = *data++ + 0x30u;
            lflg = 0;
        got_header:
            if (--len == 0)
                goto done;
        }
        disp = (((length & 0xf) << 8) | *data++) + 1;
        lflg = 3;
        len--;
        n = length >> 4;
        while (n > 0) {
            *dst = dst[-(s32)disp];
            dst++;
            count--;
            n--;
        }
    after:
        if (count == 0)
            goto done;
        flags <<= 1;
        if (--index != 0)
            goto block;
    next_flags:
        if (len == 0)
            goto done;
        flags = *data++;
        index = 8;
        len--;
    }
done:
    khr_vram_written(ctx->destp, (unsigned long)(dst - ctx->destp));
    ctx->destp = dst;
    ctx->destCount = count;
    ctx->flags = (u8)flags;
    ctx->flagIndex = (u8)index;
    ctx->length = length;
    ctx->lengthFlg = (u8)lflg;
    ctx->exFormat = (u8)ex;
    return count;
}
