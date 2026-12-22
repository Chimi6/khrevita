/* The game's calls recorded (checking builds only: KHR_CALLTRACE=ON, docs/port/sanitize.md). The game is
 * compiled with -finstrument-functions; every (function, return address) pair seen is kept once and written
 * to the file KHR_CALLTRACE names when the program ends. tools/sansweep.py calls picks the indirect calls
 * out and compares what each site passes and uses with what the function it reached takes and returns: a
 * function defined void whose caller reads the result, or one that reads more arguments than it is given,
 * works on the DS (the value is in the register) and reads garbage natively.
 *
 * With KHR_CALLTRACE_EAX=<value> the exit hook also leaves that value in the result register: a function
 * that returns a value sets it afterwards, a void one returns with it, so runs with different values that
 * play differently (or crash) hold a use of a void function's "result" (x86 only).
 *
 * With KHR_CALLLOG=<file>:<first>-<last> every call in those frames is written in order, two words each: the function
 * and a hash of Sora's position, HP and the random states as it is entered. tools/sansweep.py part finds the first
 * call at which an x86 and an armhf run differ. */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

/* --- The calls in order --- */
#define W(p, off) (*(const uint32_t *)((const unsigned char *)(p) + (off)))
static int log_on = 1; /* until it is known that there is none */
static FILE *log_file;
static unsigned long log_first, log_last;

static uint32_t play_state(void)
{
    extern unsigned char data_020604d8[], *g_manager_020a049c;
    const unsigned char *slot = NULL, *hp = NULL;
    uint32_t h = 2166136261u;
    int i;
    for (i = 0; i <= 16; i += 4)
        h = (h ^ W(data_020604d8, i)) * 16777619u;
    if (g_manager_020a049c && (int32_t)W(g_manager_020a049c, 0x7c) > 0)
        slot = *(const unsigned char *const *)(g_manager_020a049c + 8);
    if (slot) {
        for (i = 0; i < 12; i += 4)
            h = (h ^ W(slot, 0xbc + i)) * 16777619u;
        if ((hp = *(const unsigned char *const *)(slot + 0x1d4)) != NULL)
            h = (h ^ *(const uint16_t *)(hp + 2)) * 16777619u;
    }
    return h;
}

static void log_call(unsigned int fn)
{
    unsigned long frame;
    if (!log_file) {
        const char *env = getenv("KHR_CALLLOG"), *colon = env ? strrchr(env, ':') : NULL;
        char path[512];
        if (!colon || sscanf(colon + 1, "%lu-%lu", &log_first, &log_last) != 2 ||
            (size_t)(colon - env) >= sizeof path) {
            log_on = 0;
            return;
        }
        memcpy(path, env, (size_t)(colon - env));
        path[colon - env] = 0;
        if (!(log_file = fopen(path, "wb"))) {
            log_on = 0;
            return;
        }
    }
    frame = khr_frame_number();
    if (frame > log_last) {
        log_on = 0;
        fclose(log_file);
    } else if (frame >= log_first) {
        const uint32_t w[2] = {fn, play_state()};
        fwrite(w, sizeof w, 1, log_file);
    }
}

void __cyg_profile_func_enter(void *fn, void *site)
{
    unsigned int a = (unsigned int)(unsigned long)fn, b = (unsigned int)(unsigned long)site, h;
    if (log_on)
        log_call(a);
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

#if defined(__i386__)
/* eax and edx as they were, or the value asked for; the other registers are left alone */
__asm__(".text\n.globl __cyg_profile_func_exit\n.type __cyg_profile_func_exit, @function\n"
        "__cyg_profile_func_exit:\n"
        "cmpl $0, khr_calltrace_poison\n"
        "je 1f\n"
        "movl khr_calltrace_eax, %eax\n"
        "movl %eax, %edx\n"
        "1: ret\n");
#else
void __cyg_profile_func_exit(void *fn, void *site)
{
    (void)fn;
    (void)site;
}
#endif
