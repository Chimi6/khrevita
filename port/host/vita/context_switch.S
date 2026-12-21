@ The context switch for host/vita/context_arm.c (ARMv7, AAPCS with VFP). Our own code.
    .syntax unified
    .text
    .arm
    .align 2

@ void khr_arm_switch(unsigned long *save_sp, unsigned long load_sp)
    .global khr_arm_switch
    .type khr_arm_switch, %function
khr_arm_switch:
    push {r4-r11, lr}
    vpush {d8-d15}
    str sp, [r0]
    mov sp, r1
    vpop {d8-d15}
    pop {r4-r11, pc}
    .size khr_arm_switch, .-khr_arm_switch

@ a new context's first switch lands here: r4 = the context, r5 = its start routine
    .global khr_arm_trampoline
    .type khr_arm_trampoline, %function
khr_arm_trampoline:
    mov r0, r4
    blx r5
    bkpt #0
    .size khr_arm_trampoline, .-khr_arm_trampoline
