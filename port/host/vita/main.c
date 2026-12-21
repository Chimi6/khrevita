/* Host entry for the PS Vita. Files live in ux0:data/khrevita/: rom.nds (the user's own dump),
 * the save (recoded.sav), the log (log.txt: stderr), and env.txt, optional KEY=VALUE lines set as
 * environment variables before start (the runtime's KHR_* switches). The CPU runs at 444 MHz.
 * Then the same start-up as host/sdl2/main.c. Our own code. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>

#include "khr_context.h"
#include "khr_prof.h"
#include "khr_runtime.h"
#include "stub_support.h"

#define DIR "ux0:data/khrevita"

/* newlib's heap (the game's contexts' stacks, the runtime's buffers); the game's own arenas are
 * static. vitaGL takes its pools from the rest of user memory (extended: ATTRIBUTE2=12). */
unsigned int _newlib_heap_size_user = 160 * 1024 * 1024;
/* Everything runs on one thread of our own, whose stack the game's contexts' stacks are carved
 * from (host/arm/context_arm.c: the Vita's system calls fault when sp is outside the calling
 * thread's stack); main only starts it and waits. The pool is the part of that stack below the
 * runtime thread's own frame, with bounds read back from the kernel (sceKernelGetThreadInfo), not
 * assumed: no alloca, nothing on the main thread, whose stack size the kernel may not honour. */
#define CONTEXT_POOL_MIN (16u * 1024 * 1024) /* the game's stacks: 1 MiB + 512 KiB per thread */
#define RUNTIME_RESERVE (1u * 1024 * 1024)   /* the runtime thread's own frames (vitaGL init) */
#define RUNTIME_STACK (24u * 1024 * 1024 + RUNTIME_RESERVE)
#define POOL_GAP (64u * 1024)                /* between the pool's top and the runtime thread's sp */

int khr_game_main(void);
void khr_placed_init(void);
void khr_code_tables_init(void);
int khr_arm_stack_owns(unsigned long p); /* host/arm/context_arm.c */
void khr_arm_stack_pool(void *base, unsigned int size);
void khr_arm_stack_report(FILE *out);

extern char __executable_start[], __exidx_end[], __data_start[], _end[];

unsigned long long khr_host_counter(void)
{
    return (unsigned long long)sceKernelGetProcessTimeWide();
}

unsigned long long khr_host_counter_hz(void)
{
    return 1000000ull;
}

void khr_host_sleep_ms(unsigned int ms)
{
    sceKernelDelayThread(ms * 1000u);
}

/* Memory the host owns, where the game's file names can be (runtime/khr_fileid.c): the
 * executable's image (text and read-only data to the end of .ARM.exidx; data and bss: the arenas) and the contexts' stacks. */
int khr_host_owns(const void *p)
{
    unsigned long a = (unsigned long)p;
    return (a >= (unsigned long)__executable_start && a < (unsigned long)__exidx_end) ||
           (a >= (unsigned long)__data_start && a < (unsigned long)_end) || khr_arm_stack_owns(a);
}

static int gl_up;

/* A fatal runtime error was logged (a context stack check, no room for a stack): end the process
 * cleanly, never by a fault, and never run on (khr_context.h). */
void khr_host_fatal(void)
{
    fprintf(stderr, "khrevita: stopping (fatal runtime error)\n");
    sceKernelExitProcess(1);
    for (;;)
        sceKernelDelayThread(1000000);
}


static void memory_report(void)
{
    struct mallinfo mi = mallinfo();
    SceKernelFreeMemorySizeInfo info;
    info.size = sizeof info;
    sceKernelGetFreeMemorySize(&info);
    fprintf(stderr,
            "khrevita: memory: image %lu KiB, newlib heap in use %lu KiB of %lu KiB arena, vitaGL free %lu KiB; "
            "free user %lu KiB, cdram %lu KiB, phycont %lu KiB\n",
            (unsigned long)(_end - __executable_start) / 1024, (unsigned long)mi.uordblks / 1024,
            (unsigned long)mi.arena / 1024, gl_up ? (unsigned long)vglMemFree(VGL_MEM_ALL) / 1024 : 0ul,
            (unsigned long)info.size_user / 1024, (unsigned long)info.size_cdram / 1024,
            (unsigned long)info.size_phycont / 1024);
    khr_arm_stack_report(stderr);
}

static void load_env(void)
{
    char line[512];
    FILE *f = fopen(DIR "/env.txt", "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '='), *end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' '))
            *--end = 0;
        if (line[0] == '#' || !eq)
            continue;
        *eq = 0;
        setenv(line, eq + 1, 1);
        fprintf(stderr, "khrevita: env %s=%s\n", line, eq + 1);
    }
    fclose(f);
}

/* The watchdog (on by default: KHR_WATCHDOG=<s>, 30; 0 turns it off): when no frame has been shown
 * for that long, it logs and ends the process, so a hang never keeps the Vita busy (an earlier run
 * left it off the network). With KHR_WATCHDOG_CORE=1 it faults on purpose instead, so the system's
 * core dump (a .psp2dmp file in ux0:data) shows where the game's thread is. */
static int watchdog_thread(SceSize len, void *argp)
{
    unsigned int seconds = (unsigned int)atoi(getenv("KHR_WATCHDOG"));
    int core = getenv("KHR_WATCHDOG_CORE") && atoi(getenv("KHR_WATCHDOG_CORE")) != 0;
    unsigned long last = ~0ul;
    (void)len;
    (void)argp;
    for (;;) {
        sceKernelDelayThread(seconds * 1000000u);
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        if (khr_frame_number() == last) {
            fprintf(stderr, "khrevita: watchdog: no frame for %u s (frame %lu): %s\n", seconds, last,
                    core ? "faulting for a core dump" : "exiting");
            if (core)
                *(volatile int *)0 = 0;
            sceKernelExitProcess(2);
        }
        last = khr_frame_number();
    }
    return 0;
}

static void game_entry(void *arg)
{
    (void)arg;
    khr_game_main();
    fprintf(stderr, "khrevita: the game's main returned\n");
    sceKernelExitProcess(0);
}

/* The context stacks' pool: this thread's stack below the current frame, from the kernel's own
 * figures. Called last before the game starts, from runtime_thread, whose frame never returns
 * while the game runs (the game runs on contexts; nothing runs on this thread's frames again). */
static void stack_pool_from_this_thread(void)
{
    SceKernelThreadInfo info;
    unsigned long lo, hi, sp, top;
    int r;
    info.size = sizeof info;
    r = sceKernelGetThreadInfo(sceKernelGetThreadId(), &info);
    __asm__ volatile("mov %0, sp" : "=r"(sp));
    if (r < 0) {
        fprintf(stderr, "khrevita: sceKernelGetThreadInfo failed (0x%08x)\n", (unsigned int)r);
        khr_host_fatal();
    }
    lo = (unsigned long)info.stack;
    hi = lo + (unsigned long)info.stackSize;
    fprintf(stderr, "khrevita: runtime thread stack %p-%p (%d KiB), sp 0x%08lx\n", info.stack, (void *)hi,
            info.stackSize / 1024, sp);
    if (info.stackSize < (SceInt32)RUNTIME_STACK || sp <= lo || sp > hi) {
        fprintf(stderr, "khrevita: the runtime thread's stack is not what was asked for (%u KiB)\n",
                RUNTIME_STACK / 1024);
        khr_host_fatal();
    }
    top = (sp - POOL_GAP) & ~15ul;
    if (top <= lo || top - lo < CONTEXT_POOL_MIN) {
        fprintf(stderr, "khrevita: only %lu KiB of the runtime thread's stack left for the game's stacks\n",
                top > lo ? (top - lo) / 1024 : 0);
        khr_host_fatal();
    }
    khr_arm_stack_pool((void *)lo, (unsigned int)(top - lo));
}

/* A system call on a context stack, once, before the game: the device runs that faulted on heap
 * stacks did so at the first file read. If this faults, the log's last line says where. */
static khr_host_context *probe_return;
static void stack_probe(void *arg)
{
    struct stat st;
    int r;
    (void)arg;
    fprintf(stderr, "khrevita: probing a system call on a context stack\n");
    r = stat(DIR, &st);
    fprintf(stderr, "khrevita: system call on a context stack: ok (%d)\n", r);
    khr_host_context_switch(0, probe_return);
}

static int runtime_thread(SceSize len, void *argp)
{
    const char *rom;
    khr_host_context *probe;
    (void)len;
    (void)argp;
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    fprintf(stderr, "khrevita: Vita build, CPU %d MHz, bus %d MHz, GPU %d MHz\n", scePowerGetArmClockFrequency(),
            scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    setenv("KHR_SAVE", DIR "/recoded.sav", 0);
    setenv("KHR_PROF", "1", 0);
    setenv("KHR_WATCHDOG", "30", 0);
    load_env();
    rom = getenv("KHR_ROM") ? getenv("KHR_ROM") : DIR "/rom.nds";
    khr_prof_report_hook(memory_report);
    memory_report();
    if (khr_host_video_init() != 0) {
        fprintf(stderr, "khrevita: no display\n");
        return 1;
    }
    gl_up = 1;
    fprintf(stderr, "khrevita: display up\n");
    khr_io_init();
    khr_placed_init();
    fprintf(stderr, "khrevita: placed data in\n");
    khr_code_tables_init();
    khr_shared_init(rom);
    if (khr_card_open(rom) != 0)
        fprintf(stderr, "khrevita: no ROM at %s\n", rom);
    khr_time_start();
    memory_report();
    if (getenv("KHR_WATCHDOG") && atoi(getenv("KHR_WATCHDOG")) > 0) {
        SceUID t = sceKernelCreateThread("khr watchdog", watchdog_thread, 0x10000100, 0x4000, 0, 0, NULL);
        if (t >= 0)
            sceKernelStartThread(t, 0, NULL);
    }
    stack_pool_from_this_thread();
    probe_return = khr_host_context_current();
    probe = khr_host_context_create(stack_probe, 0, 64 * 1024);
    khr_host_context_switch(probe_return, probe);
    khr_host_context_destroy(probe);
    memory_report();
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_host_context_switch(khr_host_context_current(), khr_host_context_create(game_entry, 0, 1024 * 1024));
    return 0;
}

int main(int argc, char **argv)
{
    SceUID t;
    (void)argc;
    (void)argv;
    mkdir(DIR, 0777);
    {
        /* stderr to the log; freopen on stderr kept only the first write */
        FILE *log = fopen(DIR "/log.txt", "w");
        if (!log)
            return 1;
        setvbuf(log, 0, _IONBF, 0);
        stderr = log;
    }
    t = sceKernelCreateThread("khrevita", runtime_thread, 0x10000100, RUNTIME_STACK, 0, 0, NULL);
    if (t < 0) {
        fprintf(stderr, "khrevita: no runtime thread (0x%08x)\n", (unsigned int)t);
        return 1;
    }
    {
        SceKernelThreadInfo info;
        info.size = sizeof info;
        if (sceKernelGetThreadInfo(t, &info) < 0 || info.stackSize < (SceInt32)RUNTIME_STACK) {
            fprintf(stderr, "khrevita: runtime thread stack %d KiB, %u KiB asked for\n", info.stackSize / 1024,
                    RUNTIME_STACK / 1024);
            return 1;
        }
    }
    sceKernelStartThread(t, 0, NULL);
    sceKernelWaitThreadEnd(t, NULL, NULL);
    return 0;
}
