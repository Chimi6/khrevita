/* Host glue for the armhf Linux build (docs/port/arm.md), which runs under qemu-user to find ARM
 * problems in the game's code without the Vita: the Vita's context switch (host/arm/context_arm.c)
 * on a stack pool of its own, and the Vita's high addresses. The executable is linked at
 * 0x81000000 and the pool mapped above 0x80000000, as on the Vita, so the game's file-id test meets
 * host pointers with bit 31 set (runtime/khr_fileid.c). Our own code. */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#define POOL_SIZE (24u * 1024 * 1024)
#ifdef KHR_ARM_HIGH
#define POOL_HINT 0x90000000ul
#else
#define POOL_HINT 0x40000000ul /* below 0x80000000, as the x86 build's stacks */
#endif

int khr_vita_stack_owns(unsigned long p); /* host/arm/context_arm.c */
void khr_vita_stack_pool(void *base, unsigned int size);

extern char __executable_start[], _end[];

__attribute__((constructor)) static void arm_stack_pool(void)
{
    /* one page below the pool stays unmapped-like (PROT_NONE): a run past the lowest stack faults */
    unsigned char *p = mmap((void *)POOL_HINT, POOL_SIZE + 4096, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED) {
        perror("khrevita: context stack pool");
        exit(70);
    }
#ifdef KHR_ARM_HIGH
    if ((unsigned long)p < 0x80000000ul)
        fprintf(stderr, "khrevita: context stack pool at %p, not above 0x80000000 as on the Vita\n", (void *)p);
#endif
    mprotect(p, 4096, PROT_NONE);
    khr_vita_stack_pool(p + 4096, POOL_SIZE);
}

/* Memory the host owns, where the game's file names can be (runtime/khr_fileid.c): the
 * executable's image (text, rodata, data, bss: the arenas) and the contexts' stacks. */
int khr_host_owns(const void *p)
{
    unsigned long a = (unsigned long)p;
    return (a >= (unsigned long)__executable_start && a < (unsigned long)_end) || khr_vita_stack_owns(a);
}
