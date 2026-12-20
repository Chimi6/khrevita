/* Overlays. Every overlay's code is linked into the program at once, so loading
 * one reads nothing: what the DS load leaves that the game can see is the
 * overlay's data, so FS_LoadOverlay re-initialises the overlay's data image
 * (initial .data and .rodata copied, .bss cleared; link.py's module images) and
 * FS_UnloadOverlay does nothing. The functions below replace the game's
 * (the port's definitions win at link time over the C units of the same name).
 *
 * Not done yet: an overlay's static initialisers (its .sinit table) are not
 * run, and nothing tracks which overlays share an address range. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

int khr_module_init(const char *module); /* generated with the link stubs */

int khr_overlay_load(unsigned int id)
{
    char name[8];
    snprintf(name, sizeof name, "ov%03u", id);
    if (getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: load overlay %s\n", name);
    if (khr_module_init(name) != 0 && getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: overlay %s has no data image\n", name);
    khr_romfill_overlay(id);
    return 1;
}

/* FS_LoadOverlay(MIProcessor target, FSOverlayID id): TRUE on success. */
int func_0200bd64(unsigned int target, unsigned int id)
{
    (void)target;
    return khr_overlay_load(id);
}

/* FS_UnloadOverlay(MIProcessor target, FSOverlayID id). */
int func_0200bdb8(unsigned int target, unsigned int id)
{
    (void)target;
    if (getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: unload overlay ov%03u\n", id);
    return 1;
}
