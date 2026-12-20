/* NitroSDK thread contexts (OS_InitContext, OS_SaveContext, OS_LoadContext) and
 * the divider/square-root coprocessor context, on the runtime's host contexts
 * (port/runtime/khr_threads.c). The register image is still written for code
 * that reads it (the thread's arg is r0, its exit hook lr).
 *
 * OS_InitContext's register image is adapted from khdays-port
 * port/hal/sdk_thread.c (commit 2037f79a171524eafcf40a1d641b16da14667a64),
 * MIT, Copyright (c) 2026 Yokimitsuro and contributors. */
#include "hal.h"
#include "khr_runtime.h"

#include <string.h>

typedef struct {
    u32 cpsr;
    u32 r[13];
    u32 sp;
    u32 lr;
    u32 pc_plus4;
    u32 sp_svc;
    u8 cp_context[0x1c];
} OSContext;

void CP_SaveContext_0200a15c(void *ctx)
{
    u8 *c = ctx;
    memcpy(c, khr_hw_io + 0x290, 16);         /* DIV_NUMER, DIV_DENOM */
    memcpy(c + 16, khr_hw_io + 0x2b8, 8);     /* SQRT_PARAM */
    *(u16 *)(c + 24) = KHR_IO16(0x04000280u) & 3u;
    *(u16 *)(c + 26) = KHR_IO16(0x040002b0u) & 1u;
}

void CPi_RestoreContext_0200a19c(const void *ctx)
{
    const u8 *c = ctx;
    memcpy(khr_hw_io + 0x290, c, 16);
    KHR_IO16(0x04000280u) = *(const u16 *)(c + 24);
    KHR_IO16(0x040002b0u) = *(const u16 *)(c + 26);
    memcpy(khr_hw_io + 0x2b8, c + 16, 8);
}

void OS_InitContext_02002ddc(OSContext *context, u32 newpc, u32 newsp)
{
    int i;
    newpc += 4;
    context->pc_plus4 = newpc;
    context->sp_svc = newsp;
    newsp -= 0x40; /* HW_SVC_STACK_SIZE */
    if (newsp & 4)
        newsp -= 4;
    context->sp = newsp;
    context->cpsr = (newpc & 1) ? 0x3fu : 0x1fu; /* system mode, Thumb or ARM */
    for (i = 0; i < 13; i++)
        context->r[i] = 0;
    context->lr = 0;
    memset(context->cp_context, 0, sizeof context->cp_context);
    khr_thread_init(context);
}

int OS_SaveContext_02002e48(OSContext *context)
{
    khr_thread_adopt(context);
    CP_SaveContext_0200a15c(context->cp_context);
    context->cpsr = khr_cpsr;
    return 0;
}

void OS_LoadContext_02002e94(OSContext *context)
{
    CPi_RestoreContext_0200a19c(context->cp_context);
    khr_cpsr = context->cpsr; /* the thread resumes in its own mode and I/F state */
    khr_thread_switch(context);
}
