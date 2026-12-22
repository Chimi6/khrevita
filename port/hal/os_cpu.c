/* NitroSDK OS routines kept as assembly in the decomp: CPSR interrupt bits,
 * caches, the protection unit, lock ids, halt and spin waits.
 *
 * Adapted from khdays-port port/hal/sdk_os.c (commit 2037f79a171524eafcf40a1d641b16da14667a64),
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. Changes: Re:coded's
 * names and addresses, our runtime calls, 32-bit native pointers. */
#include "hal.h"
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

u32 khr_cpsr = KHR_MODE_SYS;

void khr_hal_unimplemented(const char *what)
{
    fprintf(stderr, "khrevita: HAL routine not written yet: %s\n", what);
    abort();
}

/* --- CPSR interrupt bits ---------------------------------------------------
 * Interrupts reach the game only at delivery points (khr_irq_poll); lifting the
 * I bit is one, as a pending IRQ would be taken at once on the CPU. */
static void unmasked(u32 old)
{
    if (old != 0 && (khr_cpsr & KHR_PSR_IRQ) == 0)
        khr_irq_poll();
}

u32 OS_EnableInterrupts_02004924(void)
{
    u32 old = khr_cpsr & KHR_PSR_IRQ;
    khr_cpsr &= ~KHR_PSR_IRQ;
    unmasked(old);
    return old;
}

u32 OS_DisableInterrupts_02004938(void)
{
    u32 old = khr_cpsr & KHR_PSR_IRQ;
    khr_cpsr |= KHR_PSR_IRQ;
    return old;
}

u32 OS_RestoreInterrupts_0200494c(u32 state)
{
    u32 old = khr_cpsr & KHR_PSR_IRQ;
    khr_cpsr = (khr_cpsr & ~KHR_PSR_IRQ) | (state & KHR_PSR_IRQ);
    unmasked(old);
    return old;
}

u32 OS_DisableInterrupts_IrqAndFiq_02004964(void)
{
    u32 old = khr_cpsr & (KHR_PSR_IRQ | KHR_PSR_FIQ);
    khr_cpsr |= KHR_PSR_IRQ | KHR_PSR_FIQ;
    return old;
}

u32 OS_RestoreInterrupts_IrqAndFiq_02004978(u32 state)
{
    u32 old = khr_cpsr & (KHR_PSR_IRQ | KHR_PSR_FIQ);
    khr_cpsr = (khr_cpsr & ~(KHR_PSR_IRQ | KHR_PSR_FIQ)) | (state & (KHR_PSR_IRQ | KHR_PSR_FIQ));
    unmasked(old & KHR_PSR_IRQ);
    return old;
}

u32 OS_GetCpsrIrq_02004990(void) { return khr_cpsr & KHR_PSR_IRQ; }
u32 OS_GetProcMode_0200499c(void) { return khr_cpsr & 0x1fu; }

/* --- caches, write buffer, protection unit: nothing native ------------------ */
u32 DC_StoreAll_020033b4(void) { return 0; }
u32 DC_FlushAll_020033e0(void) { return 0; }
void DC_InvalidateRange_02003414(void *p, u32 n) { (void)p; (void)n; }
void DC_StoreRange_02003430(const void *p, u32 n) { (void)p; (void)n; }
void DC_FlushRange_0200344c(const void *p, u32 n) { (void)p; (void)n; }
void DC_WaitWriteBufferEmpty_02003470(void) {}
void IC_InvalidateAll_0200347c(void) {}
void IC_InvalidateRange_02003488(void *p, u32 n) { (void)p; (void)n; }
void OS_EnableProtectionUnit_02003b50(void) {}
void OS_DisableProtectionUnit_02003b60(void) {}
void OS_EnableICacheForProtectionRegion_02003b70(u32 f) { (void)f; }
void OS_DisableICacheForProtectionRegion_02003b80(u32 f) { (void)f; }
void OS_EnableDCacheForProtectionRegion_02003b90(u32 f) { (void)f; }
void OS_DisableDCacheForProtectionRegion_02003ba0(u32 f) { (void)f; }
void OS_SetDPermissionsForProtectionRegion_02003bb0(u32 s, u32 f) { (void)s; (void)f; }
void OS_EnableWriteBufferForProtectionRegion_02003bc4(u32 f) { (void)f; }
void OS_DisableWriteBufferForProtectionRegion_02003bd4(u32 f) { (void)f; }

/* The protection regions keep what was set, for code that reads them back. */
static u32 protection[8];
void OS_SetProtectionRegion0_02003c00(u32 p) { protection[0] = p; }
void OS_SetProtectionRegion1_02003c08(u32 p) { protection[1] = p; }
void OS_SetProtectionRegion2_02003c10(u32 p) { protection[2] = p; }
void OS_SetProtectionRegion3_02003c18(u32 p) { protection[3] = p; }
void OS_SetProtectionRegion4_02003c20(u32 p) { protection[4] = p; }
void OS_SetProtectionRegion5_02003c28(u32 p) { protection[5] = p; }
void OS_SetProtectionRegion6_02003c30(u32 p) { protection[6] = p; }
void OS_SetProtectionRegion7_02003c38(u32 p) { protection[7] = p; }
u32 OS_GetProtectionRegion0_02003c40(void) { return protection[0]; }
u32 OS_GetProtectionRegion1_02003c48(void) { return protection[1]; }
u32 OS_GetProtectionRegion2_02003c50(void) { return protection[2]; }
u32 OS_GetProtectionRegion3_02003c58(void) { return protection[3]; }
u32 OS_GetProtectionRegion4_02003c60(void) { return protection[4]; }
u32 OS_GetProtectionRegion5_02003c68(void) { return protection[5]; }
u32 OS_GetProtectionRegion6_02003c70(void) { return protection[6]; }
u32 OS_GetProtectionRegion7_02003c78(void) { return protection[7]; }

void OS_UnLockCartridge_020022d4(int processor) { (void)processor; }

/* The DTCM's DS address: the game compares and offsets it as a number. */
u32 OS_GetDTCMAddress_02003b3c(void) { return 0x027e0000u; }

/* --- lock ids: two flag words in the shared area at 0x027fffb0 --------------
 * A set bit is a free id; the highest free bit is taken (CLZ). Ids 0x40-0x5f
 * come from the first word, 0x60-0x7f from the second; OS_LOCK_ID_ERROR
 * (0xfffffffd) when both are full. */
static u32 clz(u32 x)
{
    return x ? (u32)__builtin_clz(x) : 32u;
}

int OS_GetLockID_020023a0(void)
{
    volatile u32 *flags = (volatile u32 *)KHR_HW(0x027fffb0u);
    u32 base = 0x40, zeros = clz(flags[0]);
    if (zeros == 32) {
        flags++;
        zeros = clz(flags[0]);
        if (zeros == 32)
            return (int)0xfffffffdu;
        base = 0x60;
    }
    *flags &= ~(0x80000000u >> zeros);
    return (int)(base + zeros);
}

void OS_ReleaseLockID_020023f8(int id)
{
    volatile u32 *flags = (volatile u32 *)KHR_HW(0x027fffb0u);
    if (id >= 0x60) {
        flags++;
        id -= 0x60;
    } else {
        id -= 0x40;
    }
    *flags |= 0x80000000u >> id;
}

u32 OS_CountZeroBits_02004b64(u32 value) { return clz(value); }
/* MATH_CountLeadingZeros (`clz r0, r0`), the effect slot allocator's free-bit search. */
u32 func_0200d5a0_0200d58c(u32 value) { return clz(value); }

/* `swp`: one host thread runs the game, so a plain exchange is atomic. */
u32 MI_SwapWord_020056cc(u32 value, volatile u32 *destination)
{
    u32 old = *destination;
    *destination = value;
    return old;
}

/* --- waits ------------------------------------------------------------------ */
void OS_SpinWaitCpuCycles_020049a8(u32 cycles) { (void)cycles; }
void OS_Halt_02004d30(void) { khr_irq_wait(); }

/* OSi_CancelDma0: waits for line 0 with IME off so a running DMA is not cut
 * mid-frame. The port's DMAs complete at once; only IME's dance remains. */
void OSi_CancelDma0_020034a4(void)
{
    u32 saved = KHR_IO32(0x04000208u);
    KHR_IO32(0x04000208u) = 0;
    KHR_IO32(0x04000208u) = saved;
}

/* OSi_AlarmHandler: the timer IRQ's entry for OS alarms, a shim around
 * OSi_ArrangeTimer. */
extern void OSi_ArrangeTimer_0200443c(void);
void OSi_AlarmHandler_0200442c(void) { OSi_ArrangeTimer_0200443c(); }

/* RtcWaitBusy: spins while the RTC request word is 1 (busy) until the ARM7's
 * reply (khr_rtc.c) clears it: the reply is queued by now, so the one delivery
 * point does, except where interrupts are off or there is no clock. */
extern volatile unsigned int data_02057c10;
void RtcWaitBusy_0200e8cc(void)
{
    if (data_02057c10 == 1) {
        khr_irq_poll();
        data_02057c10 = 0;
    }
}

void OSi_ExceptionHandler_02003d20(void) { khr_hal_unimplemented("OSi_ExceptionHandler"); }
void OSi_GetAndDisplayContext_02003d94(void) { khr_hal_unimplemented("OSi_GetAndDisplayContext"); }
void OSi_SetExContext_02003da8(void) { khr_hal_unimplemented("OSi_SetExContext"); }
void OSi_DisplayExContext_02003e28(void) { khr_hal_unimplemented("OSi_DisplayExContext"); }
