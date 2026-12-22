/* Host memory for the OS arenas whose DS bounds are plain main-RAM addresses
 * (OS_GetInitArenaLo/Hi, patched to ask here). The main arena keeps its DS
 * size: from the end of the ARM9 static image (0x020d9c20) to 0x023e0000. The
 * ITCM arena ends where the ITCM does (the end of khr_hw_itcm); its start,
 * 0x01fffec0, is redirected like any ITCM address. */
#include "khr_hw.h"
#include "../mods/khr_mods.h"

#include <stdio.h>

#define MAIN_ARENA_LO 0x020d9c20u
#define MAIN_ARENA_HI 0x023e0000u

/* With mods' files the arena is larger, for what they add (the game's default heap takes what the arena has). */
#define MODS_MORE 0x400000u

static unsigned char main_arena[MAIN_ARENA_HI - MAIN_ARENA_LO + MODS_MORE] __attribute__((aligned(32)));

static unsigned int arena_size(void)
{
    return MAIN_ARENA_HI - MAIN_ARENA_LO + (khr_mods_rom ? MODS_MORE : 0);
}

void *khr_arena_bound(int arena, int hi)
{
    switch (arena) {
    case 0:
        return hi ? main_arena + arena_size() : main_arena;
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
    fwrite(main_arena, 1, arena_size(), f);
    fclose(f);
}

/* func_020257c4, a script machine's buffer (its size at +0x634, what it is for at +0x638, the buffer at +0x63c), which
 * a script is read into whole and, when it is compressed, unchecked: larger by what mods may add to a script. */
void *func_0202a178(unsigned int size); /* NNSi_FndAllocFromDefaultHeap */

void func_020257c4(unsigned char *vm, unsigned int size, unsigned int param)
{
    if (khr_mods_rom)
        size += KHR_MODS_SCRIPT_MORE;
    *(unsigned int *)(vm + 0x634) = size;
    *(void **)(vm + 0x63c) = func_0202a178(size);
    *(unsigned int *)(vm + 0x638) = param;
}
