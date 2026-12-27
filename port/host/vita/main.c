/* Host entry for the PS Vita. Files live in ux0:data/khrevita/: rom.nds (the user's own dump),
 * the save (recoded.sav), the log (log.txt: stderr), and env.txt, optional KEY=VALUE lines set as
 * environment variables before start (the runtime's KHR_* switches). The CPU runs at 444 MHz.
 * Then the same start-up as host/sdl2/main.c. Our own code. */
#include <malloc.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>

#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/audioout.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/registrymgr.h>
#include <psp2/rtc.h>
#include <psp2/system_param.h>
#include <vitaGL.h>

#include "khr_context.h"
#include "khr_prof.h"
#include "../../gfx/g3d_bench.h"
/* render/khr_gl3d.c: the renderer's CPU work on a list, timed (its GL ES header clashes with vitaGL.h) */
void khr_gl3d_bench_list(const KhrG3dList *list, void *arg);
void khr_gl3d_bench_report(FILE *out);
#include "../../mods/khr_mods.h"
#include "khr_runtime.h"
extern volatile int khr_gl_compiling; /* render/khr_glcache.h (its GL ES header clashes with vitaGL.h) */
#include "stub_support.h"
#include "../../render/khr_menu.h"
#include "../../render/khr_power.h"

#define DIR "ux0:data/khrevita"

/* newlib's heap (the game's contexts' stacks, the runtime's buffers); the game's own arenas are
 * static. vitaGL takes its pools from the rest of user memory (extended: ATTRIBUTE2=12). */
unsigned int _newlib_heap_size_user = 96 * 1024 * 1024;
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
void khr_vita_stay_awake(void); /* video.c */
void khr_vita_cannot_start(const char *title, const char *line); /* video.c */
void khr_vita_shader_check(void (*crumb)(const char *fmt, ...)); /* video.c */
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

void khr_host_sleep_us(unsigned int us)
{
    sceKernelDelayThread(us);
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

/* The render thread (render/khr_display.c) on the second core; the runtime thread (the game) on the first. */
static void (*render_fn)(void);

static int render_entry(SceSize len, void *argp)
{
    (void)len;
    (void)argp;
    fprintf(stderr, "khrevita: render thread affinity 0x%08x\n", (unsigned int)sceKernelGetThreadCpuAffinityMask(0));
    render_fn();
    return 0;
}

int khr_host_render_thread(void (*fn)(void))
{
    SceUID t;
    render_fn = fn;
    /* KHR_RENDER_CORE=0-2 (default 1), or -1 for any core */
    const int core = getenv("KHR_RENDER_CORE") ? atoi(getenv("KHR_RENDER_CORE")) : 1;
    t = sceKernelCreateThread("khr render", render_entry, 0x10000100, 1024 * 1024, 0,
                              core < 0 ? 0 : SCE_KERNEL_CPU_MASK_USER_0 << core, NULL);
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) {
        fprintf(stderr, "khrevita: no render thread (0x%08x): drawing on the game's thread\n", (unsigned int)t);
        return 0;
    }
    fprintf(stderr, "khrevita: render thread on the second core\n");
    return 1;
}

/* The 3D's helper (render/khr_display.c) on the third core, below the sound thread there. */
static void (*helper_fn[3])(void);

static int helper_entry(SceSize len, void *argp)
{
    (void)len;
    helper_fn[*(const int *)argp]();
    return 0;
}

/* The clocks (render/khr_power.c). The system takes the nearest it has at or under what is asked. */
int khr_host_set_clocks(int cpu, int bus, int gpu, int xbar)
{
    scePowerSetArmClockFrequency(cpu);
    scePowerSetBusClockFrequency(bus);
    scePowerSetGpuClockFrequency(gpu);
    scePowerSetGpuXbarClockFrequency(xbar);
    return 1;
}

void khr_host_get_clocks(int mhz[4])
{
    mhz[0] = scePowerGetArmClockFrequency();
    mhz[1] = scePowerGetBusClockFrequency();
    mhz[2] = scePowerGetGpuClockFrequency();
    mhz[3] = scePowerGetGpuXbarClockFrequency();
}

/* The system can change what the buttons press, in every app (Settings > Accessibility > Button Assignment): with circle and cross swapped an app
 * is told of cross when circle is pressed. Its list has a byte for each button, the number of the one it presses: circle is 11, cross 12.
 * Read once, at the start. */
int khr_host_buttons_swapped(void) /* (video.c: khr_host_poll) */
{
    static int swapped = -1;
    if (swapped < 0) {
        unsigned char list[16];
        int enabled = 0;
        memset(list, 0, sizeof list);
        swapped = sceRegMgrGetKeyInt("/CONFIG/ACCESSIBILITY", "keyremap_enable", &enabled) >= 0 && enabled == 1 &&
                  sceRegMgrGetKeyBin("/CONFIG/ACCESSIBILITY", "keyremap_data", list, sizeof list) >= 0 && list[11] == 12 && list[12] == 11;
        fprintf(stderr, "khrevita: the system's button assignment: circle and cross %s\n", swapped ? "swapped" : "as they are");
    }
    return swapped;
}

/* The system's own choice, by the console's region: the button that opens an app on its home screen. (With the two swapped it is the other
 * one that is pressed for it.) */
int khr_host_confirm_is_cross(void)
{
    SceAppUtilInitParam init;
    SceAppUtilBootParam boot;
    int button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    memset(&init, 0, sizeof init);
    memset(&boot, 0, sizeof boot);
    sceAppUtilInit(&init, &boot); /* (fails when it was done already: no harm) */
    if (sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_ENTER_BUTTON, &button) < 0)
        button = SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS;
    return (button == SCE_SYSTEM_PARAM_ENTER_BUTTON_CROSS) != khr_host_buttons_swapped();
}

int khr_host_battery(KhrBattery *b)
{
    b->percent = scePowerGetBatteryLifePercent();
    b->remaining_mah = scePowerGetBatteryRemainCapacity();
    b->full_mah = scePowerGetBatteryFullCapacity();
    b->millivolts = scePowerGetBatteryVolt();
    b->on_charger = scePowerIsPowerOnline() != 0;
    return 1;
}

int khr_host_core_idle(unsigned long long idle_us[3])
{
    SceKernelSystemInfo info;
    int c;
    info.size = sizeof info;
    if (sceKernelGetSystemInfo(&info) < 0)
        return 0;
    for (c = 0; c < 3; c++)
        idle_us[c] = info.cpuInfo[c].idleClock;
    return 1;
}

/* How busy each core was since the last report (the kernel's idle clocks), the clocks in force and the battery. The
 * system tells the battery's charge in percent and mAh, its voltage and temperature, but no current: that is the
 * charge's fall over the time (docs/port/vita.md "Battery"). */
int khr_vita_display_report(char *text, unsigned int size); /* host/vita/video.c */
static void power_report(void)
{
    static unsigned long long idle_before[3], at_before;
    unsigned long long idle_now[3], now = khr_host_counter();
    const double us = (double)(now - at_before);
    if (khr_host_core_idle(idle_now)) {
        if (at_before)
            fprintf(stderr, "khrevita: power: cores busy %d%% %d%% %d%%; CPU %d MHz, bus %d, GPU %d, xbar %d; ",
                    (int)(100.5 - 100.0 * (double)(idle_now[0] - idle_before[0]) / us),
                    (int)(100.5 - 100.0 * (double)(idle_now[1] - idle_before[1]) / us),
                    (int)(100.5 - 100.0 * (double)(idle_now[2] - idle_before[2]) / us), scePowerGetArmClockFrequency(),
                    scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency());
        memcpy(idle_before, idle_now, sizeof idle_before);
        at_before = now;
    }
    fprintf(stderr, "battery %d%%, %d of %d mAh, %d mV, %d.%02d C, %s, %d s\n", scePowerGetBatteryLifePercent(),
            scePowerGetBatteryRemainCapacity(), scePowerGetBatteryFullCapacity(), scePowerGetBatteryVolt(),
            scePowerGetBatteryTemp() / 100, scePowerGetBatteryTemp() % 100,
            scePowerIsPowerOnline() ? (scePowerIsBatteryCharging() ? "charging" : "on the charger") : "on battery",
            (int)(now / 1000000));
    {
        char text[160];
        khr_power_report(text, sizeof text);
        fprintf(stderr, "khrevita: %s\n", text);
        khr_vita_display_report(text, sizeof text);
        fputs(text, stderr);
    }
}

/* The card's cache (runtime/khr_card.c): a block of its own, beside newlib's heap, and the thread that reads ahead, below
 * every other thread and on any core. */
void *khr_host_card_memory(unsigned int bytes)
{
    void *p = NULL;
    const SceUID b = sceKernelAllocMemBlock("khr card", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, (bytes + 0xfffu) & ~0xfffu, NULL);
    return b >= 0 && sceKernelGetMemBlockBase(b, &p) >= 0 ? p : NULL;
}

static void (*card_fn)(void);

static int card_entry(SceSize len, void *argp)
{
    (void)len;
    (void)argp;
    card_fn();
    return sceKernelExitDeleteThread(0);
}

int khr_host_card_thread(void (*fn)(void))
{
    SceUID t;
    if (!fn)
        return 1;
    card_fn = fn;
    t = sceKernelCreateThread("khr card", card_entry, 0x10000100 + 25, 0x4000, 0, 0, NULL);
    return t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0;
}

int khr_host_helper_thread(void (*fn)(void), int second)
{
    SceUID t;
    helper_fn[second] = fn;
    t = sceKernelCreateThread(second == 2 ? "khr 3d half" : second ? "khr 3d newer" : "khr 3d helper", helper_entry, second ? 0x10000100 + 13 - second : 0x10000100, 256 * 1024, 0,
                              second ? SCE_KERNEL_CPU_MASK_USER_ALL : SCE_KERNEL_CPU_MASK_USER_2, NULL);
    return t >= 0 && sceKernelStartThread(t, sizeof second, &second) >= 0;
}

/* The geometry engine (gfx/g3d_queue.h): on the first or the second core, whichever has nothing better to do, below the
 * priority of the game and the drawing. Tied to the second core with the render thread's priority it held the drawing up (13
 * pictures missed in 6.5 s of a field at 333 MHz); there below it, a drawing that fell behind starved it, and with it the
 * game. While the game waits for it, the game's core is free. The third core has the helper and the sound, and was at 86 to
 * 92 % when the engine might go there too. KHR_GEOMETRY_CORE=0-2: that core only, -1: any; KHR_GEOMETRY_PRIORITY=<n>: that
 * far below (n > 0) or above the render thread's (measuring). */
static void (*geometry_fn)(void);

static int geometry_entry(SceSize len, void *argp)
{
    (void)len;
    (void)argp;
    geometry_fn();
    return 0;
}

int khr_host_geometry_thread(void (*fn)(void))
{
    SceUID t;
    const int core = getenv("KHR_GEOMETRY_CORE") ? atoi(getenv("KHR_GEOMETRY_CORE")) : -2;
    const int lower = getenv("KHR_GEOMETRY_PRIORITY") ? atoi(getenv("KHR_GEOMETRY_PRIORITY")) : 10;
    geometry_fn = fn;
    t = sceKernelCreateThread("khr geometry", geometry_entry, 0x10000100 + lower, 256 * 1024, 0,
                              core == -1  ? SCE_KERNEL_CPU_MASK_USER_ALL
                              : core < 0 ? SCE_KERNEL_CPU_MASK_USER_0 | SCE_KERNEL_CPU_MASK_USER_1
                                         : SCE_KERNEL_CPU_MASK_USER_0 << core, NULL);
    return t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0;
}

void *khr_host_sem(int initial)
{
    SceUID s = sceKernelCreateSema("khr frame", 0, initial, 1, NULL);
    return s < 0 ? NULL : (void *)(intptr_t)s;
}

void khr_host_sem_post(void *sem)
{
    sceKernelSignalSema((SceUID)(intptr_t)sem, 1);
}

int khr_host_sem_wait(void *sem, unsigned int timeout_us)
{
    SceUInt t = timeout_us;
    return sceKernelWaitSema((SceUID)(intptr_t)sem, 1, timeout_us ? &t : NULL) < 0 ? -1 : 0;
}

/* The sound output: sceAudioOut's main port (48 kHz stereo), 256-frame buffers, fed by a thread of its
 * own on the third core (the game's thread is on the first, the render thread on the second), which
 * calls the runtime for each buffer (runtime/khr_sound.c: the driver brought up to now, then mixed).
 * sceAudioOutOutput blocks until the port takes the buffer, which paces the thread. KHR_SOUND_OUT=0: none;
 * KHR_SOUND_CORE=0-2 (default 2), -1 any. */
#define AUDIO_FRAMES 256
static int audio_port = -1;

static int audio_entry(SceSize len, void *argp)
{
    static short buf[2][AUDIO_FRAMES * 2];
    const int trace = getenv("KHR_TRACE_AUDIO") != NULL;
    int b = 0, errors = 0;
    (void)len;
    (void)argp;
    fprintf(stderr, "khrevita: audio thread affinity 0x%08x\n", (unsigned int)sceKernelGetThreadCpuAffinityMask(0));
    for (unsigned int n = 0;; n++) {
        int r;
        khr_sound_fill(buf[b], AUDIO_FRAMES);
        r = sceAudioOutOutput(audio_port, buf[b]);
        if ((r < 0 && errors++ < 10) || (trace && (n < 3 || n % 2000 == 0)))
            fprintf(stderr, "khrevita: audio buffer %u: 0x%08x\n", n, (unsigned int)r);
        if (r < 0)
            sceKernelDelayThread(AUDIO_FRAMES * 1000000 / 48000); /* the port refused it: keep the pace */
        b ^= 1;
    }
    return 0;
}

int khr_host_audio_open(unsigned int rate)
{
    SceUID t;
    const char *env = getenv("KHR_SOUND_OUT");
    const int core = getenv("KHR_SOUND_CORE") ? atoi(getenv("KHR_SOUND_CORE")) : 2;
    if ((env && *env && atoi(env) == 0) || rate != 48000)
        return 0;
    audio_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, AUDIO_FRAMES, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (audio_port < 0) {
        fprintf(stderr, "khrevita: no audio port (0x%08x)\n", (unsigned int)audio_port);
        return 0;
    }
    {
        int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
        sceAudioOutSetVolume(audio_port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
    }
    t = sceKernelCreateThread("khr audio", audio_entry, 64, 64 * 1024, 0,
                              core < 0 ? 0 : SCE_KERNEL_CPU_MASK_USER_0 << core, NULL);
    if (t < 0 || sceKernelStartThread(t, 0, NULL) < 0) {
        fprintf(stderr, "khrevita: no audio thread (0x%08x)\n", (unsigned int)t);
        sceAudioOutReleasePort(audio_port);
        audio_port = -1;
        return 0;
    }
    return 1;
}

/* Staged device runs (docs/port/vita.md): ux0:data/khrevita/stage.txt, one number, stops the start-up
 * after that stage and exits cleanly; no file (or 0) runs everything.
 *   1 main and the log; 2 + the runtime thread; 3 + vitaGL and 120 test frames; 4 + the ROM, the
 *   data, the stack pool and the context-stack probe; 5 (or none) + the game. */
static int stage_limit = 99;

/* crumbs.txt: one line per start-up phase, each written with sceIo and synced to the card before
 * the next step, so a run that takes the system down still says how far it got (log.txt goes
 * through newlib and may not reach the card). */
static void crumb(const char *fmt, ...)
{
    static int started;
    char line[256];
    int n;
    va_list ap;
    SceUID fd;
    n = snprintf(line, sizeof line, "%8llu ms ", (unsigned long long)sceKernelGetProcessTimeWide() / 1000ull);
    va_start(ap, fmt);
    n += vsnprintf(line + n, sizeof line - (size_t)n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof line - 2)
        n = (int)sizeof line - 2;
    line[n++] = '\n';
    fd = sceIoOpen(DIR "/crumbs.txt", SCE_O_WRONLY | SCE_O_CREAT | (started ? SCE_O_APPEND : SCE_O_TRUNC), 0666);
    started = 1;
    if (fd < 0)
        return;
    sceIoWrite(fd, line, (SceSize)n);
    sceIoSyncByFd(fd, 0);
    sceIoClose(fd);
}

static void read_stage_limit(void)
{
    char buf[16] = {0};
    SceUID fd = sceIoOpen(DIR "/stage.txt", SCE_O_RDONLY, 0);
    if (fd < 0)
        return;
    if (sceIoRead(fd, buf, sizeof buf - 1) > 0 && atoi(buf) > 0)
        stage_limit = atoi(buf);
    sceIoClose(fd);
}

/* the end of stage n: when it is the last one asked for, log, crumb and exit */
static void stage_done(int n, const char *what)
{
    crumb("stage %d done: %s", n, what);
    fprintf(stderr, "khrevita: stage %d done: %s\n", n, what);
    if (n >= stage_limit) {
        fprintf(stderr, "khrevita: stopping after stage %d (stage.txt)\n", n);
        fclose(stderr);
        crumb("exit after stage %d", n);
        sceKernelExitProcess(0);
    }
}

void khr_host_quit(void)
{
    khr_backup_flush();
    crumb("exit (menu)");
    fflush(stderr);
    sceKernelExitProcess(0);
}

/* The program again, for the game's soft reset and the menu's "Restart now". Its environment is not kept, so the
 * parameter goes through a file, taken away as it is read (restart_param). */
#define RESTART DIR "/restart.txt"
void khr_host_restart(int param)
{
    FILE *f = fopen(RESTART, "w");
    int r;
    khr_backup_flush();
    if (f) {
        fprintf(f, "%d\n", param);
        fclose(f);
    }
    crumb("restart (parameter %d)", param);
    fprintf(stderr, "khrevita: restart, parameter %d\n", param);
    fflush(stderr);
    r = sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
    fprintf(stderr, "khrevita: the program cannot be started again (0x%08x): leaving\n", (unsigned int)r); /* it does not return when it works */
    remove(RESTART);
    khr_host_quit();
}

/* The console's time zone, which the C library does not know (its local time was UTC): the game's clock and the backups' names go by it. */
static void time_zone(void)
{
    SceDateTime utc, local;
    SceRtcTick a, b;
    char zone[24];
    int west;
    if (sceRtcGetCurrentClockUtc(&utc) < 0 || sceRtcGetCurrentClockLocalTime(&local) < 0 || sceRtcGetTick(&utc, &a) < 0 || sceRtcGetTick(&local, &b) < 0)
        return;
    west = (int)(((long long)(a.tick - b.tick) + (a.tick >= b.tick ? 30000000 : -30000000)) / 60000000);
    snprintf(zone, sizeof zone, "KHR%c%d:%02d", west < 0 ? '-' : '+', abs(west) / 60, abs(west) % 60);
    setenv("TZ", zone, 0);
    tzset();
}

static void restart_param(void)
{
    char text[16];
    FILE *f = fopen(RESTART, "r");
    if (!f)
        return;
    if (fgets(text, sizeof text, f))
        setenv("KHR_RESET_PARAM", text, 1);
    fclose(f);
    remove(RESTART);
    /* env.txt is read again: a script goes on with the input it names for after the reset, as on Linux (it would play its
     * first one again, and reset again, for ever) */
    if (getenv("KHR_RESET_INPUT")) {
        setenv("KHR_INPUT", getenv("KHR_RESET_INPUT"), 1);
        unsetenv("KHR_RESET_INPUT");
    }
}

/* A fatal runtime error was logged (a context stack check, no room for a stack): end the process
 * cleanly, never by a fault, and never run on (khr_context.h). */
void khr_host_fatal(void)
{
    crumb("fatal runtime error");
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

/* The frame profile's report, written by a thread of its own: its writes to the card (stderr is unbuffered)
 * and the memory report (the heap and stack walks) took ~0.4 s on the render thread every 5 s, and every
 * VBlank in that time went undrawn. The vitaGL figure is left out here (vitaGL is not to be called beside the
 * render thread); the start-up reports have it. A report not yet written when the next comes is dropped. */
static char report_text[2560];
static volatile int report_pending;
static SceUID report_sema = -1;

static void report_handed(const char *text)
{
    if (report_pending)
        return;
    snprintf(report_text, sizeof report_text, "%s", text);
    report_pending = 1;
    sceKernelSignalSema(report_sema, 1);
}

static int report_thread(SceSize len, void *argp)
{
    (void)len;
    (void)argp;
    for (;;) {
        sceKernelWaitSema(report_sema, 1, NULL);
        fputs(report_text, stderr);
        {
            const int was = gl_up;
            power_report();
            gl_up = 0; /* no vitaGL call from this thread */
            memory_report();
            gl_up = was;
        }
        report_pending = 0;
    }
    return 0;
}

static void report_thread_start(void)
{
    SceUID t;
    report_sema = sceKernelCreateSema("khr report", 0, 0, 1, NULL);
    if (report_sema < 0)
        return;
    t = sceKernelCreateThread("khr report", report_thread, 0x10000100 + 20, 0x4000, 0, 0, NULL);
    if (t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0)
        khr_prof_report_writer(report_handed);
}

static void load_env(void)
{
    static char line[16384]; /* a play test's list of warps (KHR_TELEPORT) is up to 3 KB: cut short, it warps wrong */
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
    unsigned long last = khr_frame_number();
    unsigned int still = 0, tick = 0;
    (void)len;
    (void)argp;
    /* checked every second; a frame shown resets the count. Every 30 s a line goes to crumbs.txt (synced
     * to the card), so a run that ends without a log line (the system closing or suspending the app)
     * still says until when it ran and how far it got. */
    for (;;) {
        sceKernelDelayThread(1000000u);
        khr_vita_stay_awake();
        if (++tick % 30 == 0)
            crumb("alive: frame %lu", khr_frame_number());
        if (khr_frame_number() != last || khr_gl_compiling || khr_menu_active()) {
            /* a frame shown, or the shader compiler at work (seconds a program, render/khr_glcache.h) */
            last = khr_frame_number();
            still = 0;
            continue;
        }
        if (++still < seconds)
            continue;
        crumb("watchdog: no frame for %u s (frame %lu)", seconds, last);
        fprintf(stderr, "khrevita: watchdog: no frame for %u s (frame %lu): %s\n", seconds, last,
                core ? "faulting for a core dump" : "exiting");
        if (core)
            *(volatile int *)0 = 0;
        fprintf(stderr, "khrevita: exit (watchdog)\n");
        sceKernelExitProcess(2);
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

static double bench_ms(void)
{
    return (double)khr_host_counter() * 1000.0 / (double)khr_host_counter_hz();
}

/* KHR_G3D_BENCH=<recording>[,<reps>] (env.txt): the geometry engine replays a recorded command stream
 * (KHR_G3D_RECORD on Linux, gfx/g3d.h) in plain C and with NEON, checks that both build the same lists and
 * times them, and the renderer's CPU work on the same lists is timed too (khr_gl3d_bench). */
static void g3d_bench(const char *spec)
{
    char path[256];
    const char *comma = strchr(spec, ',');
    const int reps = comma ? atoi(comma + 1) : 5;
    uint32_t size;
    void *data;
    snprintf(path, sizeof path, "%.*s", comma ? (int)(comma - spec) : (int)strlen(spec), spec);
    data = khr_g3d_bench_load(path, &size);
    if (!data) {
        fprintf(stderr, "khrevita: bench: cannot read %s\n", path);
        return;
    }
    fprintf(stderr, "khrevita: bench %s (%u bytes), CPU %d MHz\n", path, (unsigned)size, scePowerGetArmClockFrequency());
    khr_g3d_bench(data, size, reps, bench_ms, stderr, khr_gl3d_bench_list, NULL);
    khr_gl3d_bench_report(stderr);
    free(data);
}

/* KHR_CLOCK_PROBE=1 (env.txt): what the system grants for each clock an application can ask for, read back, and a
 * loop's time to confirm the CPU's; then the CPU's low steps again after the bus, the GPU and its crossbar were asked
 * down first. Stock values only. The app ends after it. */
static void clock_probe(void)
{
    static const int cpu[] = {41, 83, 111, 166, 222, 266, 333, 366, 444}, bus[] = {55, 83, 111, 166, 222};
    static const int gpu[] = {41, 55, 83, 111, 166, 222}, xbar[] = {83, 111, 166};
    int i, r, low;
    for (low = 0; low < 2; low++) {
        if (low) {
            scePowerSetGpuClockFrequency(111);
            scePowerSetGpuXbarClockFrequency(111);
            scePowerSetBusClockFrequency(111);
            fprintf(stderr, "khrevita: clocks: GPU, crossbar and bus asked down to 111 first: %d %d %d\n",
                    scePowerGetGpuClockFrequency(), scePowerGetGpuXbarClockFrequency(), scePowerGetBusClockFrequency());
        }
        for (i = 0; i < (int)(sizeof cpu / sizeof cpu[0]); i++) {
            volatile unsigned int k;
            unsigned long long t;
            r = scePowerSetArmClockFrequency(cpu[i]);
            sceKernelDelayThread(50000);
            t = khr_host_counter();
            for (k = 0; k < 1000000; k++)
                ;
            t = khr_host_counter() - t;
            fprintf(stderr, "khrevita: clocks: CPU %d asked (0x%x), %d granted, a loop %u us, bus %d\n", cpu[i], (unsigned int)r,
                    scePowerGetArmClockFrequency(), (unsigned int)t, scePowerGetBusClockFrequency());
        }
    }
    for (i = 0; i < 5; i++) {
        r = scePowerSetBusClockFrequency(bus[i]);
        fprintf(stderr, "khrevita: clocks: bus %d asked (0x%x), %d granted\n", bus[i], (unsigned int)r, scePowerGetBusClockFrequency());
    }
    for (i = 0; i < 6; i++) {
        r = scePowerSetGpuClockFrequency(gpu[i]);
        fprintf(stderr, "khrevita: clocks: GPU %d asked (0x%x), %d granted\n", gpu[i], (unsigned int)r, scePowerGetGpuClockFrequency());
    }
    for (i = 0; i < 3; i++) {
        r = scePowerSetGpuXbarClockFrequency(xbar[i]);
        fprintf(stderr, "khrevita: clocks: crossbar %d asked (0x%x), %d granted\n", xbar[i], (unsigned int)r,
                scePowerGetGpuXbarClockFrequency());
    }
    khr_host_set_clocks(444, 222, 222, 166);
}

static int there(const char *path)
{
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

/* The game's code and revision in the ROM's header: 1 the US Re:coded, 0 another file, -1 no file */
static int right_rom(const char *path)
{
    unsigned char head[0x20] = {0};
    const SceUID f = sceIoOpen(path, SCE_O_RDONLY, 0);
    int n;
    if (f < 0)
        return -1;
    n = sceIoRead(f, head, sizeof head);
    sceIoClose(f);
    return n == (int)sizeof head && memcmp(head + 0x0c, "BK9E", 4) == 0 && head[0x1e] == 0;
}

/* The ROM: rom.nds, else any .nds file in the folder that is the game. `*other`: there was one, but of another game. */
static const char *find_rom(int *other)
{
    static char path[sizeof DIR + 1 + sizeof((SceIoDirent *)0)->d_name];
    SceIoDirent e;
    const int first = right_rom(DIR "/rom.nds");
    SceUID d;
    *other = first == 0;
    if (first == 1)
        return DIR "/rom.nds";
    if ((d = sceIoDopen(DIR)) < 0)
        return NULL;
    for (memset(&e, 0, sizeof e); sceIoDread(d, &e) > 0; memset(&e, 0, sizeof e)) {
        const size_t n = strlen(e.d_name);
        if (n < 5 || strcasecmp(e.d_name + n - 4, ".nds") != 0)
            continue;
        snprintf(path, sizeof path, "%s/%s", DIR, e.d_name);
        if (right_rom(path) == 1) {
            sceIoDclose(d);
            return path;
        }
        *other = 1;
    }
    sceIoDclose(d);
    return NULL;
}

/* What a new player can have wrong, said on the screen: the ROM missing or another one, or no shader compiler on the console (needed as long
 * as the package has no compiled shaders; vitaShaRK looks for it in these two places). The ROM to play. */
static const char *check_files(void)
{
    const char *rom = getenv("KHR_ROM");
    int other = 0;
    if (!rom)
        rom = find_rom(&other);
    else if (right_rom(rom) != 1)
        other = right_rom(rom) == 0, rom = NULL;
    if (!rom && other)
        khr_vita_cannot_start("This is another game", "The .nds file has to be the US version of Re:coded (BK9E, revision 0).");
    if (!rom)
        khr_vita_cannot_start("No game found", "Put your own dump of the US game (.nds) in ux0:data/khrevita/, then start again.");
    fprintf(stderr, "khrevita: ROM %s\n", rom);
    if (!there("app0:shaders") && !there("ur0:data/libshacccg.suprx") && !there("ur0:data/external/libshacccg.suprx"))
        khr_vita_cannot_start("The shader compiler is missing", "libshacccg.suprx has to be in ur0:data/. The README says how to get it.");
    return rom;
}

static int runtime_thread(SceSize len, void *argp)
{
    const char *rom;
    khr_host_context *probe;
    (void)len;
    (void)argp;
    crumb("runtime thread");
    fprintf(stderr, "khrevita: runtime thread affinity 0x%08x\n", (unsigned int)sceKernelGetThreadCpuAffinityMask(0));
    {
        SceKernelThreadInfo info;
        unsigned long sp;
        info.size = sizeof info;
        __asm__ volatile("mov %0, sp" : "=r"(sp));
        if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) >= 0)
            fprintf(stderr, "khrevita: runtime thread stack %p, %d KiB, sp 0x%08lx\n", info.stack,
                    info.stackSize / 1024, sp);
    }
    memory_report();
    stage_done(2, "runtime thread");
    setenv("KHR_SAVE", DIR "/recoded.sav", 0);
    setenv("KHR_PROF", "1", 0);
    setenv("KHR_SHADER_CACHE", DIR "/shaders", 0); /* compiled programs (render/khr_glcache.c) */
    setenv("KHR_SHADERS_SHIPPED", "app0:shaders", 0); /* the package's, made with tools/vita_shaders.py */
    load_env();
    time_zone();
    restart_param();
    /* the watchdog guards test runs (a script given); a hand-played game never exits by itself */
    if (getenv("KHR_INPUT"))
        setenv("KHR_WATCHDOG", "30", 0);
    khr_settings_load(getenv("KHR_SETTINGS") ? getenv("KHR_SETTINGS") : DIR "/settings.txt"); /* the settings menu's choices (docs/port/layouts.md) */
    /* the most the system offers, for the start; then the power mode's (render/khr_power.c; KHR_VITA_CLOCKS) */
    khr_host_set_clocks(444, 222, 222, 166);
    fprintf(stderr, "khrevita: Vita build, CPU %d MHz, bus %d MHz, GPU %d MHz\n", scePowerGetArmClockFrequency(),
            scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency());
    rom = check_files();
    khr_prof_report_hook(memory_report);
    report_thread_start();
    memory_report();
    crumb("clocks set, env read; vitaGL init");
    if (khr_host_video_init() != 0) {
        fprintf(stderr, "khrevita: no display\n");
        return 1;
    }
    gl_up = 1;
    crumb("vitaGL up");
    fprintf(stderr, "khrevita: display up\n");
    memory_report();
    if (getenv("KHR_CLOCK_PROBE")) {
        clock_probe();
        khr_host_quit();
    }
    if (getenv("KHR_G3D_BENCH")) { /* a recorded 3D command stream measured, then exit (no game) */
        g3d_bench(getenv("KHR_G3D_BENCH"));
        khr_host_quit();
    }
    if (stage_limit <= 3) {
        /* 120 frames of a test picture through the same present path as the game's */
        static unsigned int test[256 * 384];
        int f, i;
        for (f = 0; f < 120; f++) {
            for (i = 0; i < 256 * 384; i++)
                test[i] = (unsigned int)(((i & 255) << 16) | ((i >> 8) + f) << 8 | (unsigned int)(f * 2)) & 0xffffffu;
            khr_host_present(test, 256, 384);
        }
        crumb("120 test frames shown");
        memory_report();
        khr_vita_shader_check(crumb);
        memory_report();
    }
    stage_done(3, "vitaGL and test frames");
    khr_io_init();
    khr_placed_init();
    fprintf(stderr, "khrevita: placed data in\n");
    khr_code_tables_init();
    khr_shared_init(rom);
    khr_reset_init();
    sceIoMkdir(DIR "/mods", 0777);
    khr_mods_folder = DIR "/mods";
    khr_mods_tex_folder = DIR "/textures"; /* made by mods/khr_mods_texmake.c when there is something to keep */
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
    stage_done(4, "ROM, data, stack pool, context-stack probe");
    crumb("calling the game's main");
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_host_context_switch(khr_host_context_current(), khr_host_context_create(game_entry, 0, 1024 * 1024));
    return 0;
}

int main(int argc, char **argv)
{
    SceUID t;
    (void)argc;
    (void)argv;
    sceIoMkdir(DIR, 0777);
    read_stage_limit();
    crumb("main (stage limit %d)", stage_limit);
    {
        /* stderr to the log; freopen on stderr kept only the first write */
        FILE *log = fopen(DIR "/log.txt", "w");
        if (!log)
            return 1;
        setvbuf(log, 0, _IONBF, 0);
        stderr = log;
    }
    fprintf(stderr, "khrevita: main (stage limit %d)\n", stage_limit);
    fflush(stderr);
    memory_report();
    stage_done(1, "main and the log");
    t = sceKernelCreateThread("khrevita", runtime_thread, 0x10000100, RUNTIME_STACK, 0, SCE_KERNEL_CPU_MASK_USER_0, NULL);
    crumb("runtime thread made (0x%08x)", (unsigned int)t);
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
