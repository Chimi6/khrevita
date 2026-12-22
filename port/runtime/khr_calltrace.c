/* The game's calls recorded (checking builds only: KHR_CALLTRACE=ON, docs/port/sanitize.md). The game is
 * compiled with -finstrument-functions; every (function, return address) pair seen is kept once and written
 * to the file KHR_CALLTRACE names when the program ends. tools/sansweep.py calls picks the indirect calls
 * out and compares what each site passes and uses with what the function it reached takes and returns: a
 * function defined void whose caller reads the result, or one that reads more arguments than it is given,
 * works on the DS (the value is in the register) and reads garbage natively.
 *
 * With KHR_CALLTRACE_EAX=<value> the exit hook also leaves that value in the result register: a function
 * that returns a value sets it afterwards, a void one returns with it, so runs with different values that
 * play differently (or crash) hold a use of a void function's "result". */
#include <stdio.h>
#include <stdlib.h>

#define SLOTS (1u << 20)
static struct { unsigned int fn, site; } pairs[SLOTS];
static unsigned int used;
static int state; /* 0: not looked, 1: on, 2: off */
unsigned int khr_calltrace_eax, khr_calltrace_poison;

/* at exit, and from the crash handler (runtime/stub_support.c) */
void khr_calltrace_write(void)
{
    const char *path = getenv("KHR_CALLTRACE");
    FILE *f = path ? fopen(path, "w") : NULL;
    unsigned int i;
    if (!f)
        return;
    for (i = 0; i < SLOTS; i++)
        if (pairs[i].fn)
            fprintf(f, "%08x %08x\n", pairs[i].fn, pairs[i].site);
    fclose(f);
}

void __cyg_profile_func_enter(void *fn, void *site)
{
    unsigned int a = (unsigned int)(unsigned long)fn, b = (unsigned int)(unsigned long)site, h;
    if (state != 1) {
        const char *eax = getenv("KHR_CALLTRACE_EAX");
        if (state == 2)
            return;
        if (eax) {
            khr_calltrace_eax = strtoul(eax, NULL, 0);
            khr_calltrace_poison = 1;
        }
        state = getenv("KHR_CALLTRACE") ? 1 : 2;
        if (state == 2)
            return;
        atexit(khr_calltrace_write);
    }
    for (h = (a * 2654435761u ^ b * 2246822519u) >> 12;; h = (h + 1) & (SLOTS - 1)) {
        if (pairs[h].fn == a && pairs[h].site == b)
            return;
        if (!pairs[h].fn)
            break;
    }
    if (++used > SLOTS / 2) {
        fprintf(stderr, "khrevita: KHR_CALLTRACE table full\n");
        exit(1);
    }
    pairs[h].fn = a;
    pairs[h].site = b;
}

/* eax and edx as they were, or the value asked for; the other registers are left alone */
__asm__(".text\n.globl __cyg_profile_func_exit\n.type __cyg_profile_func_exit, @function\n"
        "__cyg_profile_func_exit:\n"
        "cmpl $0, khr_calltrace_poison\n"
        "je 1f\n"
        "movl khr_calltrace_eax, %eax\n"
        "movl %eax, %edx\n"
        "1: ret\n");
