/* Host entry for Linux (SDL2). Bring-up stage: no window yet; set up crash
 * reporting, then call the game's main (arm9 `main`, renamed khr_game_main at link
 * time so the host owns `main`) and see how far boot gets. */
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>

#include "stub_support.h"

int khr_game_main(void);

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    setvbuf(stderr, 0, _IONBF, 0);
    if (!getenv("KHR_CORE")) {
        /* a stub abort per run would otherwise leave a core dump each time */
        struct rlimit none = {0, 0};
        setrlimit(RLIMIT_CORE, &none);
    }
    khr_install_crash_handler();
    if (SDL_Init(SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "khrevita: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    fprintf(stderr, "khrevita: calling the game's main\n");
    khr_game_main();
    fprintf(stderr, "khrevita: the game's main returned\n");
    SDL_Quit();
    return 0;
}
