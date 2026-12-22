/* The state the oracle lines the port and an emulated DS up by (docs/port/oracle.md): KHR_TRACE_SYNC=<file>, a line per
 * VBlank with the same variables tools/oracle.py reads from the DS's main RAM:
 *   <frame> <scene> <pending scene> <session state> <room words> <event phase> <event script cursor> <player x y z>
 *   <camera eye x y z> <camera target x y z> <random seed> <HP> <SwapBuffers so far: one per turn of the main loop> <the 32-bit random state>
 * Hexadecimal words; "-" where the thing does not exist. The cursor is an offset into the main arena, which has the
 * same size and the same allocations on both sides. */
#include "khr_runtime.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "../gfx/g3d.h"

#define W(p, off) (*(const uint32_t *)((const unsigned char *)(p) + (off)))
#define P(p, off) (*(const unsigned char *const *)((const unsigned char *)(p) + (off)))

extern void *khr_arena_bound(int arena, int hi);

void khr_trace_sync(void)
{
    extern unsigned char g_sceneCtl_0205fdec[], data_020604d8[];
    extern unsigned char *data_ov001_020a0460, *data_ov001_020a04e0, *g_manager_020a049c, *g_cameraManager_020c34e0;
    static FILE *f;
    static int on = -1;
    const unsigned char *s, *slot = NULL, *e;
    int i;
    if (on < 0) {
        const char *path = getenv("KHR_TRACE_SYNC");
        on = path != NULL && (f = fopen(path, "w")) != NULL;
    }
    if (!on)
        return;
    fprintf(f, "%lu %x %x", khr_frame_number(), W(g_sceneCtl_0205fdec, 8), W(g_sceneCtl_0205fdec, 12));
    if ((s = data_ov001_020a0460) != NULL)
        fprintf(f, " %x %x", s[0x2808], W(s, 0x208));
    else
        fputs(" - -", f);
    if (s != NULL && (e = data_ov001_020a04e0) != NULL) {
        const uint32_t depth = W(e, 0x140 + 0x1c4);
        const unsigned char *cursor = depth < 4 ? P(e, 0x140 + 4 + depth * 0x70 + 0x10) : NULL;
        const uint32_t at = (uint32_t)(cursor - (const unsigned char *)khr_arena_bound(0, 0));
        fprintf(f, " %x %x", W(e, 0x30c), cursor ? at : 0);
    } else {
        fputs(" - -", f);
    }
    if (s != NULL && g_manager_020a049c != NULL && (int32_t)W(g_manager_020a049c, 0x7c) > 0)
        slot = P(g_manager_020a049c, 8);
    for (i = 0; i < 3; i++)
        if (slot)
            fprintf(f, " %x", W(slot, 0xbc + 4 * i));
        else
            fputs(" -", f);
    for (i = 0; i < 6; i++)
        if (slot && g_cameraManager_020c34e0)
            fprintf(f, " %x", W(g_cameraManager_020c34e0, 0x14 + 4 * i));
        else
            fputs(" -", f);
    fprintf(f, " %08x%08x", W(data_020604d8, 16), W(data_020604d8, 12));
    if (slot && P(slot, 0x1d4))
        fprintf(f, " %x", *(const uint16_t *)(P(slot, 0x1d4) + 2));
    else
        fputs(" -", f);
    fprintf(f, " %x %x\n", khr_g3d_swap_count(), W(data_020604d8, 0));
}
