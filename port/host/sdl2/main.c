/* Host entry for Linux (SDL2). Bring-up stage: no window yet; set up crash
 * reporting and the runtime (shared work area from the ROM, register model,
 * VBlank clock), then call the game's main (arm9 `main`, renamed khr_game_main at
 * link time so the host owns `main`) and see how far boot gets.
 *
 * Usage: khrevita [rom.nds]   (or the KHR_ROM environment variable) */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <unistd.h>

#include "khr_runtime.h"
#include "stub_support.h"

int khr_game_main(void);
void khr_placed_init(void); /* generated with the link stubs */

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
    if (getenv("KHR_WATCHDOG"))
        alarm((unsigned)atoi(getenv("KHR_WATCHDOG")));
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "khrevita: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    if (!rom)
        fprintf(stderr, "khrevita: no ROM given (argument or KHR_ROM): header left blank\n");
    khr_io_init();
    khr_placed_init();
    khr_shared_init(rom);
    khr_card_open(rom);
    khr_time_start();
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_game_main();
    fprintf(stderr, "khrevita: the game's main returned\n");
    SDL_Quit();
    return 0;
}
