/* Overlays. Every overlay's code is linked into the program at once, so loading
 * one reads nothing: what the DS load leaves that the game can see is the
 * overlay's data, so FS_LoadOverlay re-initialises the overlay's data image
 * (initial .data and .rodata copied, .bss cleared; link.py's module images) and
 * FS_UnloadOverlay does nothing. The functions below replace the game's
 * (the port's definitions win at link time over the C units of the same name).
 *
 * InitOverlayFromPair, LoadAndVerifyOverlay and StartOverlay (loads by hand) are
 * replaced the same way.
 *
 * Overlays that share an address range: each load is stamped, and a call the
 * link could not bind to one overlay (several loadable with the caller hold the
 * address) goes through a thunk that asks khr_overlay_pick for the overlay
 * loaded most recently (on the DS, the later load overwrote the earlier).
 *
 * Not done yet: an overlay's static initialisers (its .sinit table) are not
 * run. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>

int khr_module_init(const char *module); /* generated with the link stubs */

#define KHR_OVERLAYS 256
static unsigned int khr_overlay_stamp[KHR_OVERLAYS]; /* 0: not loaded */
static unsigned int khr_overlay_clock;

int khr_overlay_there(int id)
{
    return khr_overlay_stamp[id] != 0;
}

unsigned int khr_overlay_loaded(int id)
{
    return khr_overlay_stamp[id];
}

int khr_overlay_newer(int a, int b)
{
    return khr_overlay_stamp[a] > khr_overlay_stamp[b];
}

/* Called by the link's dispatch thunks (stubs.c): the index in ids[] of the
 * overlay loaded most recently, the first when none of them is. */
int khr_overlay_pick(const unsigned char *ids, int n, unsigned int address)
{
    int i, best = -1;
    for (i = 0; i < n; i++)
        if (khr_overlay_stamp[ids[i]] &&
            (best < 0 || khr_overlay_stamp[ids[i]] > khr_overlay_stamp[ids[best]]))
            best = i;
    if (best < 0) {
        fprintf(stderr, "khrevita: call to 0x%08x: none of its %d overlays is loaded; "
                        "taking ov%03u\n", address, n, ids[0]);
        best = 0;
    }
    if (getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: call to 0x%08x goes to ov%03u\n", address, ids[best]);
    return best;
}

int khr_overlay_load(unsigned int id)
{
    char name[8];
    if (id < KHR_OVERLAYS)
        khr_overlay_stamp[id] = ++khr_overlay_clock;
    snprintf(name, sizeof name, "ov%03u", id);
    if (getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: load overlay %s\n", name);
    if (khr_module_init(name) != 0 && getenv("KHR_TRACE_OVERLAYS"))
        fprintf(stderr, "khrevita: overlay %s has no data image\n", name);
    khr_romfill_overlay(id);
    khr_wm_overlay((int)id, 1);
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
    if (id < KHR_OVERLAYS)
        khr_overlay_stamp[id] = 0;
    khr_wm_overlay((int)id, 0);
    return 1;
}

/* The two routines that load an overlay's binary by hand from an FSOverlayInfo
 * (its id is the first word): InitOverlayFromPair (FS_LoadOverlayImage, used by
 * ov001's panel scene with a file of its own) and LoadAndVerifyOverlay
 * (FS_LoadOverlayImageAsync's synchronous half). On the DS they read the code
 * and data to the overlay's DS address and clear its .bss; natively the code is
 * linked, so they re-initialise the data image as FS_LoadOverlay does. The
 * file is initialised (closed), as after a completed read. */
extern void func_0200b394(void *file); /* FS_InitFile */

int InitOverlayFromPair_0200b9b0(unsigned int *overlay_info, void *file)
{
    func_0200b394(file);
    return khr_overlay_load(overlay_info[0]);
}

int LoadAndVerifyOverlay_0200ba34(unsigned int *overlay_info)
{
    return khr_overlay_load(overlay_info[0]);
}

/* StartOverlay (FS_StartOverlay), the second half of a load by hand: on the DS it
 * checks the overlay's digest, decompresses it in place, flushes the caches
 * and runs its .sinit table (DS addresses). Natively the code is linked and
 * the data image was set up at load; the .sinit table is not run (as for
 * FS_LoadOverlay). */
void StartOverlay_0200bb74(void *overlay_info)
{
    (void)overlay_info;
}
