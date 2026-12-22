/* The geometry engine's registers (0x04000400-0x040006a3) between the game and the geometry engine
 * (gfx/g3d.h).
 *
 * The register model is plain memory, and a store to a command port has no hook. So the build's
 * KHR_HW (port/include/khr_hw.h) sends every use of an address in this range here: khr_gx_reg hands
 * out the register's word in khr_hw_io, which holds a marker value, and arms it; the game's store
 * replaces the marker; at the next use of any geometry register (or a block send, or VBlank) every
 * armed word that no longer holds the marker goes to the geometry engine, in the order they were
 * handed out, as a GXFIFO word (0x400-0x43f) or a command port store (0x440-0x5ff), and the marker
 * goes back. A word still holding the marker stays armed (its address may have been taken before
 * the store: a pointer formed at the top of a function, or an address evaluated before a call on
 * the right-hand side), up to ARMED of them. When a word handed out since the last delivery was not
 * stored to, the store may have gone beside it (the SDK's G3_Direct1 adds the command's offset to
 * MTX_MODE's address): then every port word is looked at and the changed ones delivered, in address
 * order. Each `reg_G3_X = v` re-evaluates the address, so a run of stores arrives one by one and in
 * order. What this cannot see: several stores to one word through a pointer formed once (a loop
 * over a fixed pointer) between two uses; khr_gx_check reports a port word that changed and was not
 * delivered.
 *
 * Block sends to a GX address (DMA, MIi_CpuSend32, MI_Copy36B/48B/64B, GX_SendFifo48B) come in
 * through khr_gx_block. Reads of the status and result registers (GXSTAT, RAM_COUNT, the test
 * results, the clip and vector matrices) find them brought up to date first; a GXSTAT store is seen
 * at the next use (stack error acknowledge, FIFO IRQ mode). */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <execinfo.h>
#include <string.h>

#include "../gfx/g3d.h"
#include "../gfx/g3d_queue.h"
#include "khr_hw.h"
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#define MARK 0x7e5a1e7du /* "no store yet": a command word or parameter of this value is taken as none */
#define IO32(off) (*(volatile uint32_t *)(khr_hw_io + (off)))

static int ready;
#define ARMED 32
static uint32_t armed[ARMED]; /* offsets of the words handed out and not stored to yet, in order */
static int narmed, fresh; /* armed[fresh..] were handed out since the last delivery */
static uint32_t gxstat_stored;
static unsigned long missed;

/* KHR_TRACE_GX=N: every command of list N (the N-th SwapBuffers' list) on stderr. */
static uint32_t trace_list;

static void trace(unsigned command, const uint32_t *params, int count, uint32_t swaps)
{
    int i;
    if (swaps + 1 != trace_list)
        return;
    fprintf(stderr, "gx %02x", command);
    for (i = 0; i < count; i++)
        fprintf(stderr, " %08x", params[i]);
    fputc('\n', stderr);
    if (getenv("KHR_TRACE_GX_BT") && command == strtoul(getenv("KHR_TRACE_GX_BT"), NULL, 16)) {
        void *bt[12];
        backtrace_symbols_fd(bt, backtrace(bt, 12), 2);
    }
}

static void init(void)
{
    uint32_t off;
    const char *env = getenv("KHR_TRACE_GX");
    ready = 1;
    if (env && (trace_list = (uint32_t)strtoul(env, NULL, 0)))
        khr_g3d_trace = trace;
    for (off = 0x400; off < 0x600; off += 4)
        IO32(off) = MARK;
    khr_g3d_reset();
    khr_g3dq_start();
}

static void deliver(uint32_t off, uint32_t value)
{
    if (off < 0x440)
        khr_g3dq_words(&value, 1);
    else
        khr_g3dq_port(off, value);
}

/* Whether every port word still holds the marker. */
static int all_marked(void)
{
    const uint32_t *w = (const uint32_t *)(khr_hw_io + 0x400), *end = w + 0x80;
    __asm__ volatile("" ::: "memory"); /* (the game's stores are plain memory's) */
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    {
        const uint32x4_t mark = vdupq_n_u32(MARK);
        uint32x4_t differ = vdupq_n_u32(0);
        uint32x2_t any;
        for (; w < end; w += 8)
            differ = vorrq_u32(differ, vorrq_u32(veorq_u32(vld1q_u32(w), mark), veorq_u32(vld1q_u32(w + 4), mark)));
        any = vorr_u32(vget_low_u32(differ), vget_high_u32(differ));
        return (vget_lane_u32(any, 0) | vget_lane_u32(any, 1)) == 0;
    }
#else
    {
        uint32_t differ = 0;
        for (; w < end; w += 4)
            differ |= (w[0] ^ MARK) | (w[1] ^ MARK) | (w[2] ^ MARK) | (w[3] ^ MARK);
        return differ == 0;
    }
#endif
}

/* `block`: the offset a block send goes to (0: none). Its word was handed out for the send, not for a store. */
static void flush(uint32_t block)
{
    int i, kept = 0, beside = 0;
    if (!ready)
        init();
    for (i = 0; i < narmed; i++) {
        const uint32_t off = armed[i], value = IO32(off);
        if (value == MARK) {
            beside |= i >= fresh && off != block;
            armed[kept++] = off;
            continue;
        }
        IO32(off) = MARK;
        deliver(off, value);
    }
    narmed = fresh = kept;
    if (beside && !all_marked()) {
        uint32_t off;
        for (off = 0x400; off < 0x600; off += 4) {
            const uint32_t value = IO32(off);
            if (value != MARK) {
                IO32(off) = MARK;
                deliver(off, value);
            }
        }
    }
}

void khr_gx_flush(void)
{
    flush(0);
}

static void arm(uint32_t off)
{
    int i;
    for (i = 0; i < narmed; i++)
        if (armed[i] == off) {
            if (i >= fresh)
                return;
            /* handed out again: a fresh hand-out (a store beside it is looked for at the next
             * delivery, as for a new one), in its new place in the order */
            memmove(armed + i, armed + i + 1, sizeof armed[0] * (narmed - i - 1));
            narmed--;
            fresh--;
            break;
        }
    if (narmed == ARMED) { /* the oldest word never stored to is let go */
        memmove(armed, armed + 1, sizeof armed[0] * (ARMED - 1));
        narmed--;
        if (fresh > 0)
            fresh--;
    }
    armed[narmed++] = off;
}

static void refresh_status(uint32_t address)
{
    uint32_t off;
    if (IO32(0x600) != gxstat_stored)
        khr_g3dq_status_written(IO32(0x600));
    gxstat_stored = khr_g3dq_read(0x600);
    IO32(0x600) = gxstat_stored;
    if (address == 0x604) /* (RAM_COUNT: the one register that waits for an engine on another core) */
        IO32(0x604) = khr_g3dq_read(0x604);
    for (off = 0x620; off < 0x630; off += 4)
        IO32(off) = khr_g3dq_read(off);
    for (off = 0x630; off < 0x636; off += 2)
        *(volatile uint16_t *)(khr_hw_io + off) = (uint16_t)khr_g3dq_read(off);
    for (off = 0x640; off < 0x6a4; off += 4)
        IO32(off) = khr_g3dq_read(off);
}

void *khr_gx_reg(unsigned int address)
{
    uint32_t off = (address - 0x04000000u) & ~3u;
    khr_gx_flush();
    if (off >= 0x600) {
        refresh_status(off);
        return khr_hw_io + (address - 0x04000000u);
    }
    arm(off);
    return khr_hw_io + (address - 0x04000000u);
}

int khr_gx_target(const volatile void *p, uint32_t *offset)
{
    const volatile unsigned char *c = (const volatile unsigned char *)p;
    uint32_t a = (uint32_t)(uintptr_t)p;
    if (c >= khr_hw_io + 0x400 && c < khr_hw_io + 0x600) {
        *offset = (uint32_t)(c - khr_hw_io) & ~3u;
        return 1;
    }
    if (a >= 0x04000400u && a < 0x04000600u) {
        *offset = (a - 0x04000000u) & ~3u;
        return 1;
    }
    return 0;
}

int khr_gx_block(const volatile void *dst, const void *src, uint32_t words, int fixed)
{
    const unsigned char *s = (const unsigned char *)src;
    uint32_t off, i, w;
    if (!khr_gx_target(dst, &off))
        return 0;
    flush(off);
    if (off < 0x440) {
        /* GXFIFO (0x400-0x43f): every word feeds the FIFO, a copy walking through it too; sent to the geometry
         * engine in runs rather than one call a word (the same words in the same order) */
        uint32_t run[256];
        if (((uintptr_t)s & 3) == 0) {
            khr_g3dq_words((const uint32_t *)src, words);
            return 1;
        }
        for (i = 0; i < words;) {
            const uint32_t n = words - i < 256 ? words - i : 256;
            memcpy(run, s + 4 * i, 4 * n);
            khr_g3dq_words(run, n);
            i += n;
        }
        return 1;
    }
    for (i = 0; i < words; i++) {
        memcpy(&w, s + 4 * i, 4);
        deliver(fixed ? off : off + 4 * i, w);
    }
    return 1;
}

void khr_gx_vblank(void)
{
    khr_gx_flush();
    khr_g3dq_vblank();
}

int khr_gx_check(void)
{
    uint32_t off;
    int found = 0;
    if (!ready)
        return 0;
    khr_gx_flush();
    for (off = 0x400; off < 0x600; off += 4) {
        if (IO32(off) != MARK) {
            if (missed++ < 16)
                fprintf(stderr, "khrevita: a store to GX register 0x%08x (0x%08x) did not reach the geometry engine\n",
                        0x04000000u + off, IO32(off));
            IO32(off) = MARK;
            found++;
        }
    }
    return found;
}
