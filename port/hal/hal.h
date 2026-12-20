/* The HAL: C for the NitroSDK routines the decomp keeps as original assembly
 * (asm_matches.json). Each function is named with the asm unit's
 * `source_symbol` (name plus DS address), so the native link
 * (tools/gen/link.py, --port-objects) puts it at that routine's address in place
 * of a stub. Our model is 32-bit native pointers: no address rewriting. */
#ifndef KHR_HAL_H
#define KHR_HAL_H

#include "khr_hw.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef signed char s8;
typedef short s16;
typedef int s32;
typedef long long s64;

/* The ARM9 CPSR as far as it means anything natively: the mode (bits 0-4) and
 * the IRQ/FIQ disable bits (0x80/0x40). crt0 leaves system mode (0x1f). */
extern u32 khr_cpsr;

#define KHR_PSR_IRQ 0x80u
#define KHR_PSR_FIQ 0x40u
#define KHR_MODE_IRQ 0x12u
#define KHR_MODE_SYS 0x1fu

/* Plain access to an I/O register's storage, for the runtime and HAL. */
#define KHR_IO16(a) (*(volatile u16 *)(khr_hw_io + KHR_IO_OFF(a)))
#define KHR_IO32(a) (*(volatile u32 *)(khr_hw_io + KHR_IO_OFF(a)))

/* Stops the process naming a HAL routine that is not written yet. */
void khr_hal_unimplemented(const char *what) __attribute__((noreturn));

#endif
