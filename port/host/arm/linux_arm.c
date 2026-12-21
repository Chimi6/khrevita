/* Host glue for the armhf Linux build (docs/port/arm.md), which runs under qemu-user to find ARM
 * problems in the game's code without the Vita: the Vita's context switch and its checked stack
 * pool (host/arm/context_arm.c), and by default the Vita's high addresses: the executable is
 * linked at 0x81000000 and the pool mapped above 0x80000000, so the game's bit-31 file-id tests
 * meet host pointers with bit 31 set (runtime/khr_fileid.c). Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#include "khr_context.h"

#define POOL_SIZE (24u * 1024 * 1024) /* as on the Vita (host/vita/main.c) */
#ifdef KHR_ARM_HIGH
#define POOL_HINT 0x90000000ul
#else
#define POOL_HINT 0x40000000ul /* below 0x80000000, as the x86 build's stacks */
#endif

int khr_arm_stack_owns(unsigned long p); /* host/arm/context_arm.c */
void khr_arm_stack_pool(void *base, unsigned int size);
void khr_arm_stack_report(FILE *out);

extern char __executable_start[], _end[];

void khr_host_fatal(void)
{
    khr_arm_stack_report(stderr);
    fprintf(stderr, "khrevita: stopping (fatal runtime error)\n");
    _exit(70);
}

static void report_at_exit(void)
{
    if (getenv("KHR_STACK_REPORT"))
        khr_arm_stack_report(stderr);
}

__attribute__((constructor)) static void arm_stack_pool(void)
{
    /* the page below the pool is PROT_NONE: here, unlike on the Vita, a run past the guard faults */
    unsigned char *p = mmap((void *)POOL_HINT, POOL_SIZE + 4096, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("khrevita: context stack pool");
        _exit(70);
    }
#ifdef KHR_ARM_HIGH
    if ((unsigned long)p < 0x80000000ul)
        fprintf(stderr, "khrevita: context stack pool at %p, not above 0x80000000 as on the Vita\n", (void *)p);
#endif
    mprotect(p, 4096, PROT_NONE);
    khr_arm_stack_pool(p + 4096, POOL_SIZE);
    atexit(report_at_exit);
}

/* Memory the host owns, where the game's file names can be (runtime/khr_fileid.c): the
 * executable's image (text, rodata, data, bss: the arenas) and the contexts' stacks. */
int khr_host_owns(const void *p)
{
    unsigned long a = (unsigned long)p;
    return (a >= (unsigned long)__executable_start && a < (unsigned long)_end) || khr_arm_stack_owns(a);
}
