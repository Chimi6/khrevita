@ 64-bit division as the DS does it, for the ARM builds (host/arm/div_ds.c has the 32-bit routines).
@ The game's 64-bit `/` and `%` become calls to libgcc's __aeabi_ldivmod / __aeabi_uldivmod
@ (quotient in r0:r1, remainder in r2:r3), which for a zero divisor give a saturated quotient
@ (0xffffffffffffffff, or the signed limit) and call __aeabi_ldiv0. mwcc's _ll_div/_ll_mod and
@ _ll_udiv/_ull_mod (hal/msl_rt.c) give the dividend back for both. Linked with --wrap.
@ Our own code.
    .syntax unified
    .text
    .arm
    .align 2

    .macro div0_wrap name
    .global __wrap_\name
    .type __wrap_\name, %function
__wrap_\name:
    orrs ip, r2, r3
    beq 1f
    b __real_\name
1:  push {r0, r1, r4, lr}
    mov r0, lr
    bl khr_div0_note
    pop {r0, r1, r4, lr}
    mov r2, r0
    mov r3, r1
    bx lr
    .size __wrap_\name, .-__wrap_\name
    .endm

    div0_wrap __aeabi_ldivmod
    div0_wrap __aeabi_uldivmod
