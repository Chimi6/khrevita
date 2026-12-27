/* Host entry for Linux (SDL2). Sets up crash reporting, the window (unless
 * KHR_HEADLESS=1; host/sdl2/video.c) and the runtime (shared work area from the ROM, register model,
 * VBlank clock), then call the game's main (arm9 `main`, renamed khr_game_main at
 * link time so the host owns `main`) and see how far boot gets.
 *
 * Usage: khrevita [rom.nds]   (or the KHR_ROM environment variable) */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <SDL.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include <unistd.h>

#include "khr_context.h"
#include "khr_runtime.h"
#include "../../mods/khr_mods.h"
#include "../../render/khr_power.h"
#include "stub_support.h"

#ifdef KHR_ASAN
#define KHR_MAIN_STACK (4096 * 1024) /* red zones make the frames larger */
#else
#define KHR_MAIN_STACK (1024 * 1024)
#endif

int khr_game_main(void);
void khr_placed_init(void); /* generated with the link stubs */
void khr_code_tables_init(void); /* runtime/khr_codetables.c */

/* The game's main runs on a context of its own, whose stack is below
 * 0x80000000 like every game thread's (host/linux/context_ucontext.c). */
void khr_watch_init(void); /* host/linux/watch.c: KHR_WATCH */
void khr_coverage_init(void); /* host/linux/coverage.c: KHR_COVERAGE */
void khr_sample_init(void); /* host/linux/sample.c: KHR_SAMPLE */

unsigned long long khr_host_counter(void)
{
    return SDL_GetPerformanceCounter();
}

unsigned long long khr_host_counter_hz(void)
{
    return SDL_GetPerformanceFrequency();
}

void khr_host_sleep_us(unsigned int us)
{
    struct timespec t = {(time_t)(us / 1000000u), (long)(us % 1000000u) * 1000L};
    nanosleep(&t, NULL);
}

void khr_host_sleep_ms(unsigned int ms)
{
    SDL_Delay(ms);
}

static void game_entry(void *arg)
{
    (void)arg;
    khr_game_main();
    fprintf(stderr, "khrevita: the game's main returned\n");
    exit(0);
}

/* No render thread here: SDL's GL context belongs to this thread (render/khr_display.c draws inline). */
int khr_host_set_clocks(int cpu, int bus, int gpu, int xbar)
{
    (void)cpu;
    (void)bus;
    (void)gpu;
    (void)xbar;
    return 0;
}

void khr_host_get_clocks(int mhz[4])
{
    mhz[0] = mhz[1] = mhz[2] = mhz[3] = 0;
}

int khr_host_confirm_is_cross(void)
{
    return 0;
}

int khr_host_buttons_swapped(void)
{
    return 0;
}

int khr_host_battery(KhrBattery *b)
{
    (void)b;
    return 0;
}

int khr_host_core_idle(unsigned long long idle_us[3])
{
    (void)idle_us;
    return 0;
}

void *khr_host_card_memory(unsigned int bytes)
{
    return malloc(bytes);
}

/* KHR_TEST_THREADS=<seed> (tests, docs/port/threads.md): the threads that only the Vita has (the drawing's, the 3D's helper, the card's reading
 * ahead) run here too, in a window (SDL_VIDEODRIVER=offscreen needs no screen), and whoever posts or takes a semaphore is held up at random: one time in eight for up to 3 ms, one in
 * 4,000 for up to a second. */
static unsigned int test_threads(void)
{
    static int seed = -1;
    if (seed < 0)
        seed = getenv("KHR_TEST_THREADS") ? atoi(getenv("KHR_TEST_THREADS")) : 0;
    return (unsigned int)seed;
}

static void test_delay(void)
{
    static unsigned int turn;
    unsigned int r;
    if (!test_threads())
        return;
    r = (__sync_add_and_fetch(&turn, 1) + test_threads() * 7919u) * 2654435761u;
    r ^= r >> 15;
    r *= 2246822519u;
    r ^= r >> 13;
    if (r % 4000 == 0)
        khr_host_sleep_ms((r >> 12) % 1000);
    else if (r % 8 == 0)
        khr_host_sleep_us((r >> 12) % 3000);
}

static int plain_entry(void *fn)
{
    ((void (*)(void))fn)();
    return 0;
}

int khr_video_gl_give(void); /* video.c */
void khr_video_gl_take(void);

static int render_entry(void *fn)
{
    khr_video_gl_take();
    ((void (*)(void))fn)();
    return 0;
}

int khr_host_render_thread(void (*fn)(void))
{
    return test_threads() && khr_video_gl_give() && SDL_CreateThread(render_entry, "render", (void *)fn) != NULL;
}

int khr_host_card_thread(void (*fn)(void))
{
    if (!test_threads())
        return 0;
    return !fn || SDL_CreateThread(plain_entry, "card", (void *)fn) != NULL;
}

int khr_host_helper_thread(void (*fn)(void), int second)
{
    return test_threads() && SDL_CreateThread(plain_entry, second ? "newer" : "helper", (void *)fn) != NULL;
}

int khr_host_geometry_thread(void (*fn)(void))
{
    return SDL_CreateThread(plain_entry, "geometry", (void *)fn) != NULL;
}

void *khr_host_sem(int initial)
{
    return SDL_CreateSemaphore((Uint32)initial);
}

void khr_host_sem_post(void *sem)
{
    test_delay();
    /* (at most 1, as the Vita's: a second post before the wait is no second wake) */
    if (SDL_SemValue((SDL_sem *)sem) == 0)
        SDL_SemPost((SDL_sem *)sem);
}

int khr_host_sem_wait(void *sem, unsigned int timeout_us)
{
    test_delay();
    if (!timeout_us)
        return SDL_SemWait((SDL_sem *)sem) == 0 ? 0 : -1;
    return SDL_SemWaitTimeout((SDL_sem *)sem, (timeout_us + 999) / 1000) == 0 ? 0 : -1;
}

/* The sound output: SDL2 audio at `rate`, 512-frame buffers, its callback pulling from the runtime
 * (runtime/khr_sound.c). KHR_SOUND_OUT=0: none. */
static void audio_callback(void *userdata, Uint8 *stream, int len)
{
    (void)userdata;
    khr_sound_fill((short *)stream, (unsigned int)len / 4u);
}

int khr_host_audio_open(unsigned int rate)
{
    SDL_AudioSpec want, have;
    SDL_AudioDeviceID dev;
    const char *env = getenv("KHR_SOUND_OUT");
    if (env && *env && atoi(env) == 0)
        return 0;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "khrevita: no audio: %s\n", SDL_GetError());
        return 0;
    }
    SDL_zero(want);
    want.freq = (int)rate;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = audio_callback;
    dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!dev) {
        fprintf(stderr, "khrevita: no audio device: %s\n", SDL_GetError());
        return 0;
    }
    if (have.freq != want.freq || have.format != want.format || have.channels != 2)
        fprintf(stderr, "khrevita: audio device took %d Hz, format 0x%x, %d channels\n", have.freq, have.format,
                have.channels);
    SDL_PauseAudioDevice(dev, 0);
    return 1;
}

void khr_host_quit(void)
{
    exit(0);
}

/* The game's soft reset: this program again. A headless run ends here, unless KHR_RESET_INPUT names the input for the
 * time after the reset (the frames start at 0 again). */
static char **program_args;

void khr_host_restart(int param)
{
    const char *next = getenv("KHR_RESET_INPUT");
    char text[16];
    sigset_t none;
    if (khr_headless()) {
        if (!next || !*next)
            exit(0);
        setenv("KHR_INPUT", next, 1);
        unsetenv("KHR_RESET_INPUT");
        unsetenv("KHR_HOST_INPUT"); /* (the menu's restart may come from it) */
    }
    khr_backup_flush();
    snprintf(text, sizeof text, "%d", param);
    setenv("KHR_RESET_PARAM", text, 1);
    khr_mods_keep();
    fflush(NULL);
    SDL_Quit();
    closefrom(3);
    sigemptyset(&none);
    sigprocmask(SIG_SETMASK, &none, NULL);
    execv("/proc/self/exe", program_args);
    if (getenv("KHR_EMULATOR")) { /* under qemu-arm (docs/port/arm.md) the kernel cannot start the program by itself */
        char words[256], *with[24];
        int n = 0, i;
        snprintf(words, sizeof words, "%s", getenv("KHR_EMULATOR"));
        for (char *w = strtok(words, " "); w && n < 8; w = strtok(NULL, " "))
            with[n++] = w;
        for (i = 0; program_args[i] && n < 23; i++)
            with[n++] = program_args[i];
        with[n] = NULL;
        if (with[0])
            execvp(with[0], with);
    }
    perror("khrevita: restart");
    exit(1);
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : getenv("KHR_ROM");

    program_args = argv;
    setvbuf(stderr, 0, _IONBF, 0);
    if (!getenv("KHR_CORE")) {
        /* a stub abort per run would otherwise leave a core dump each time */
        struct rlimit none = {0, 0};
        setrlimit(RLIMIT_CORE, &none);
    }
    khr_install_crash_handler();
    khr_watch_init();
    khr_coverage_init();
    khr_sample_init();
    if (getenv("KHR_WATCHDOG"))
        alarm((unsigned)atoi(getenv("KHR_WATCHDOG")));
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "khrevita: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!khr_headless() && khr_host_video_init() != 0) {
        fprintf(stderr, "khrevita: no window (KHR_HEADLESS=1 runs without one)\n");
        return 1;
    }
    if (!rom)
        fprintf(stderr, "khrevita: no ROM given (argument or KHR_ROM): header left blank\n");
    khr_io_init();
    khr_placed_init();
    khr_code_tables_init();
    khr_shared_init(rom);
    khr_reset_init();
    khr_card_open(rom);
    khr_time_start();
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_host_context_switch(khr_host_context_current(),
                            khr_host_context_create(game_entry, 0, KHR_MAIN_STACK));
    return 0; /* not reached: game_entry exits */
}
