/* Host entry for Linux (SDL2). Sets up crash reporting, the window (unless
 * KHR_HEADLESS=1; host/sdl2/video.c) and the runtime (shared work area from the ROM, register model,
 * VBlank clock), then call the game's main (arm9 `main`, renamed khr_game_main at
 * link time so the host owns `main`) and see how far boot gets.
 *
 * Usage: khrevita [rom.nds]   (or the KHR_ROM environment variable) */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>

#include "khr_context.h"
#include "khr_runtime.h"
#include "stub_support.h"

int khr_game_main(void);
void khr_placed_init(void); /* generated with the link stubs */
void khr_code_tables_init(void); /* runtime/khr_codetables.c */

/* The game's main runs on a context of its own, whose stack is below
 * 0x80000000 like every game thread's (host/linux/context_ucontext.c). */
void khr_watch_init(void); /* host/linux/watch.c: KHR_WATCH */

unsigned long long khr_host_counter(void)
{
    return SDL_GetPerformanceCounter();
}

unsigned long long khr_host_counter_hz(void)
{
    return SDL_GetPerformanceFrequency();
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
int khr_host_render_thread(void (*fn)(void))
{
    (void)fn;
    return 0;
}

void *khr_host_sem(int initial)
{
    (void)initial;
    return NULL;
}

void khr_host_sem_post(void *sem)
{
    (void)sem;
}

int khr_host_sem_wait(void *sem, unsigned int timeout_us)
{
    (void)sem;
    (void)timeout_us;
    return 0;
}

void khr_host_quit(void)
{
    exit(0);
}

int main(int argc, char **argv)
{
    const char *rom = argc > 1 ? argv[1] : getenv("KHR_ROM");

    setvbuf(stderr, 0, _IONBF, 0);
    if (!getenv("KHR_CORE")) {
        /* a stub abort per run would otherwise leave a core dump each time */
        struct rlimit none = {0, 0};
        setrlimit(RLIMIT_CORE, &none);
    }
    khr_install_crash_handler();
    khr_watch_init();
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
    khr_card_open(rom);
    khr_time_start();
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_host_context_switch(khr_host_context_current(),
                            khr_host_context_create(game_entry, 0, 1024 * 1024));
    return 0; /* not reached: game_entry exits */
}
