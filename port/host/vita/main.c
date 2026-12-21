/* Host entry for the PS Vita. Files live in ux0:data/khrevita/: rom.nds (the user's own dump),
 * the save (recoded.sav), the log (log.txt: stderr), and env.txt, optional KEY=VALUE lines set as
 * environment variables before start (the runtime's KHR_* switches). The CPU runs at 444 MHz.
 * Then the same start-up as host/sdl2/main.c. Our own code. */
#include <alloca.h>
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
 * from (host/vita/context_arm.c); main only starts it and waits. */
#define CONTEXT_POOL (24u * 1024 * 1024)
#define RUNTIME_STACK (CONTEXT_POOL + 2u * 1024 * 1024)

int khr_game_main(void);
void khr_placed_init(void);
void khr_code_tables_init(void);
int khr_vita_stack_owns(unsigned long p); /* host/vita/context_arm.c */
void khr_vita_stack_pool(void *base, unsigned int size);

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
           (a >= (unsigned long)__data_start && a < (unsigned long)_end) || khr_vita_stack_owns(a);
}

static int gl_up;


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

/* KHR_WATCHDOG=<s>: when no frame has been shown for that long, a thread of its own faults on
 * purpose, so the system's core dump (a .psp2dmp file in ux0:data) shows where the game's thread is. */
static int watchdog_thread(SceSize len, void *argp)
{
    unsigned int seconds = (unsigned int)atoi(getenv("KHR_WATCHDOG"));
    unsigned long last = ~0ul;
    (void)len;
    (void)argp;
    for (;;) {
        sceKernelDelayThread(seconds * 1000000u);
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        if (khr_frame_number() == last) {
            fprintf(stderr, "khrevita: watchdog: no frame for %u s (frame %lu): faulting for a core dump\n",
                    seconds, last);
            *(volatile int *)0 = 0;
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

static int runtime_thread(SceSize len, void *argp)
{
    const char *rom;
    (void)len;
    (void)argp;
    /* this function never returns (the game runs on contexts), so its frame outlives them */
    khr_vita_stack_pool(alloca(CONTEXT_POOL), CONTEXT_POOL);
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    fprintf(stderr, "khrevita: Vita build, CPU %d MHz, bus %d MHz, GPU %d MHz\n", scePowerGetArmClockFrequency(),
            scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    setenv("KHR_SAVE", DIR "/recoded.sav", 0);
    setenv("KHR_PROF", "1", 0);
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
    sceKernelStartThread(t, 0, NULL);
    sceKernelWaitThreadEnd(t, NULL, NULL);
    return 0;
}
