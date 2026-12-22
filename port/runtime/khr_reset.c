/* The console's soft reset (OS_ResetSystem, func_02004a60): the save menu's "Title Screen" and one kind of movie end
 * with it. The ARM9 leaves a parameter for the next boot at 0x02fffc20 (-2: go to the title, InitSceneSystem_020254f4),
 * waits for the ARM7 and jumps to the reloaded program from OSi_DoResetSystem. Here the host starts the program afresh
 * with that parameter, so no state of the old run can remain. Without a host routine for it the program ends. */
#include "khr_hw.h"
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* host/sdl2/main.c has the real one */
__attribute__((weak)) void khr_host_restart(int param)
{
    fprintf(stderr, "khrevita: the game reset the console (parameter %d): no restart on this host, leaving\n", param);
    khr_host_quit();
}

void OSi_DoResetSystem_01ff8310(void)
{
    int param;
    memcpy(&param, khr_hw_shared + 0xc20, sizeof param);
    fprintf(stderr, "khrevita: soft reset at frame %lu, parameter %d\n", khr_frame_number(), param);
    khr_host_restart(param);
    exit(0);
}

/* After khr_shared_init: what the run before this one left (KHR_RESET_PARAM, set by khr_host_restart). */
void khr_reset_init(void)
{
    const char *env = getenv("KHR_RESET_PARAM");
    int param = env ? atoi(env) : 0;
    memcpy(khr_hw_shared + 0xc20, &param, sizeof param);
}
