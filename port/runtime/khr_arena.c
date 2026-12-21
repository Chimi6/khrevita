/* Host memory for the OS arenas whose DS bounds are plain main-RAM addresses
 * (OS_GetInitArenaLo/Hi, patched to ask here). The main arena keeps its DS
 * size: from the end of the ARM9 static image (0x020d9c20) to 0x023e0000. The
 * ITCM arena ends where the ITCM does (the end of khr_hw_itcm); its start,
 * 0x01fffec0, is redirected like any ITCM address. */
#include "khr_hw.h"

#include <stdio.h>

#define MAIN_ARENA_LO 0x020d9c20u
#define MAIN_ARENA_HI 0x023e0000u

static unsigned char main_arena[MAIN_ARENA_HI - MAIN_ARENA_LO] __attribute__((aligned(32)));

void *khr_arena_bound(int arena, int hi)
{
    switch (arena) {
    case 0:
        return hi ? main_arena + sizeof main_arena : main_arena;
    case 3:
        return hi ? khr_hw_itcm + KHR_ITCM_SIZE : KHR_HW(0x01fffec0u);
    }
    return 0;
}

/* KHR_DUMP_ARENA=1 (debugging): beside each dumped frame, arena_<N>.bin: the main arena's host
 * address (4 bytes) and its contents (game data: keep under build/). Two builds' dumps compare
 * word by word once the pointers into the arena are taken off its base. */
void khr_arena_dump(const char *path)
{
    FILE *f = fopen(path, "wb");
    unsigned int base = (unsigned int)(unsigned long)main_arena;
    if (!f)
        return;
    fwrite(&base, 4, 1, f);
    fwrite(main_arena, 1, sizeof main_arena, f);
    fclose(f);
}
