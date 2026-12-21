/* Debug traces of game state that the port cannot see from outside.
 *
 * KHR_TRACE_SCRIPT=1: every command the script VM (ScriptVm_RunFrame) runs, on stderr, as
 *     SCR <frame> <vm> <group>:<index> <handler> <operand words...>
 * with "(no table)" for a command whose group has no handler table installed (the VM skips
 * it). Event scripts, the field session's script and the battle scripts all run here. The
 * hook is the named patch port/patches/arm9/ScriptVm_RunFrame_02025b18.patch. */
#define _GNU_SOURCE
#include "khr_runtime.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

void khr_trace_script(void *vm, const unsigned char *cmd, void *handler, int has_table)
{
    static int on = -1;
    if (on < 0)
        on = getenv("KHR_TRACE_SCRIPT") != NULL;
    if (!on)
        return;
    Dl_info info;
    const char *name = !has_table ? "(no table)"
                       : (handler && dladdr(handler, &info) && info.dli_sname) ? info.dli_sname : "?";
    unsigned int words = *(const unsigned short *)(cmd + 2) & 0x7ff;
    fprintf(stderr, "SCR %lu %p %02x:%02x %s", khr_frame_number(), vm, cmd[0], cmd[1], name);
    for (unsigned int i = 1; i < words && i < 48; i++)
        fprintf(stderr, " %08x", ((const unsigned int *)cmd)[i]);
    fputc('\n', stderr);
}

/* KHR_TRACE_PLAYER=N: every N frames, in a field, on stderr:
 *     POS <frame> <x> <y> <z> up <dx> <dz>
 * the player's position (actor 0 of the field manager g_manager_020a049c, as
 * func_ov001_0206dc4c reads it: the actor slot + 0xbc) in world units, and the camera's view
 * direction on the ground (g_cameraManager_020c34e0's vector +0x14 minus +0x20, the two
 * GetParticleDriftDirection subtracts, normalised): UP walks along (dx, dz), RIGHT along (-dz, dx).
 * KHR_TRACE_ACTORS=1 adds PLR <player slot> <its position> (host addresses, for KHR_WATCH) and
 * the actor registry's slots (people, blocks, objects) as
 *     ACT <index> <x> <y> <z> <host address of the position, for KHR_WATCH>
 * (func_02036240's node, position at +0xa8; slots are not cleared when an object goes). Meant
 * for writing input scripts: where a walk took Sora, where the people stand. */
void khr_trace_player(void)
{
    static int every = -1;
    extern unsigned char *g_manager_020a049c, *g_cameraManager_020c34e0, *g_actorRegistry_0206083c;
    const unsigned char *mgr, *slot, *cam, *reg;
    const int *pos;
    int i;
    if (every < 0) {
        const char *env = getenv("KHR_TRACE_PLAYER");
        every = env ? atoi(env) : 0;
    }
    if (every <= 0 || khr_frame_number() % (unsigned long)every)
        return;
    mgr = g_manager_020a049c;
    if (!mgr || *(const int *)(mgr + 0x7c) < 1 || !(slot = *(unsigned char *const *)(mgr + 8)))
        return;
    pos = (const int *)(slot + 0xbc);
    fprintf(stderr, "POS %lu %.1f %.1f %.1f", khr_frame_number(), pos[0] / 4096.0, pos[1] / 4096.0,
            pos[2] / 4096.0);
    if ((cam = g_cameraManager_020c34e0)) {
        double fx = (*(const int *)(cam + 0x14) - *(const int *)(cam + 0x20)) / 4096.0;
        double fz = (*(const int *)(cam + 0x1c) - *(const int *)(cam + 0x28)) / 4096.0;
        double n = __builtin_sqrt(fx * fx + fz * fz);
        if (n > 0)
            fprintf(stderr, " up %+.2f %+.2f", fx / n, fz / n);
    }
    fputc('\n', stderr);
    {
        /* KHR_PROBE_FLOOR=<frame>: at that frame, the floor height under a grid of points round
         * the player (QueryStageFloor_020983a0: a ray 14 units down from y + 13), as
         *     FLR <x> <z> <floor y>     (y -1 where the ray finds nothing)
         * for working out a room's levels when writing a walk. */
        static long probe = -2;
        if (probe == -2) {
            const char *env = getenv("KHR_PROBE_FLOOR");
            probe = env ? atol(env) : -1;
        }
        if (probe >= 0 && khr_frame_number() >= (unsigned long)probe) {
            extern int QueryStageFloor_020983a0(int *position, int *floorPoint);
            int px = pos[0] >> 12, pz = pos[2] >> 12, x, z;
            probe = -1;
            for (z = pz - 70; z <= pz + 10; z++)
                for (x = px - 16; x <= px + 20; x++) {
                    int p[3] = {x << 12, pos[1] + (13 << 12), z << 12}, f[3] = {0, 0, 0};
                    int ok = QueryStageFloor_020983a0(p, f);
                    fprintf(stderr, "FLR %d %d %.1f\n", x, z, ok ? f[1] / 4096.0 : -1.0);
                }
        }
    }
    extern unsigned char *g_stageManager_020a0508;
    if (!getenv("KHR_TRACE_ACTORS"))
        return;
    fprintf(stderr, "PLR %p %p\n", (const void *)slot, (const void *)(slot + 0xbc));
    {
        /* the field's scene objects (func_ov001_0207f08c's list): type (def + 0x7d; 2 is a
         * portal, IsPointNearPortal_02064e2c) and position (+0x40) */
        extern unsigned char *data_ov001_020a04d8;
        const unsigned char *obj = data_ov001_020a04d8 ? *(unsigned char *const *)(data_ov001_020a04d8 + 8) : NULL;
        for (i = 0; obj && i < 256; obj = *(unsigned char *const *)(obj + 4), i++) {
            const unsigned char *def = *(unsigned char *const *)(obj + 8);
            pos = (const int *)(obj + 0x40);
            fprintf(stderr, "OBJ %d type %d %.1f %.1f %.1f %p\n", i, def ? def[0x7d] : -1,
                    pos[0] / 4096.0, pos[1] / 4096.0, pos[2] / 4096.0, (const void *)obj);
        }
    }
    {
        /* the stage actors (enemies and other battle actors, GetStageActor_0209c040: 64 of
         * 0x3c8 bytes from g_stageManager_020a0508 + 0x4b14), position at +0x2c0 */
        for (i = 0; g_stageManager_020a0508 && i < 64; i++) {
            const unsigned char *a = g_stageManager_020a0508 + 0x4b14 + i * 0x3c8;
            pos = (const int *)(a + 0x2c0);
            if (pos[0] | pos[1] | pos[2])
                fprintf(stderr, "STG %d %.1f %.1f %.1f %08x %p\n", i + 1, pos[0] / 4096.0,
                        pos[1] / 4096.0, pos[2] / 4096.0, *(const unsigned int *)a, (const void *)a);
        }
    }
    if (g_stageManager_020a0508) {
        /* the stage's spawn events (UpdateStageEventSpawns_02099c28): enemies spawn when the
         * player comes within the event's radius of its position (state 2: waiting or live;
         * 7: done) */
        extern unsigned char *GetLargeTableEntry_0209c30c(unsigned int index);
        const unsigned char *events = *(unsigned char *const *)(g_stageManager_020a0508 + 0x208);
        unsigned int n = *(const unsigned short *)(g_stageManager_020a0508 + 0x18de8);
        for (i = 0; events && i < (int)n && i < 64; i++) {
            const unsigned char *ev = events + i * 0x28;
            const unsigned char *par = GetLargeTableEntry_0209c30c(*(const unsigned short *)ev);
            if (!par)
                continue;
            pos = (const int *)(par + 0x18);
            fprintf(stderr, "SPW %d state %u flags %02x lives %d live %u at %.1f %.1f %.1f r %.1f/%.1f\n",
                    i, *(const unsigned short *)(ev + 2), ev[9], (signed char)ev[8],
                    *(const unsigned short *)(ev + 6), pos[0] / 4096.0, pos[1] / 4096.0,
                    pos[2] / 4096.0, pos[3] / 4096.0, pos[4] / 4096.0);
        }
    }
    if (!(reg = g_actorRegistry_0206083c))
        return;
    for (i = 0; i < 96; i++) {
        if (!(slot = *(unsigned char *const *)(reg + 0x20 + i * 4)))
            continue;
        pos = (const int *)(slot + 0x10 + 0xa8);
        if (pos[0] | pos[1] | pos[2])
            fprintf(stderr, "ACT %d %.1f %.1f %.1f %p\n", i, pos[0] / 4096.0, pos[1] / 4096.0,
                    pos[2] / 4096.0, (const void *)pos);
    }
}

/* KHR_TRACE_TRIGGERS=1: the field session's event triggers (ov001's queue data_ov001_020a0478,
 * filled by the field script's 02:06/02:08/02:47 commands, with an event bound by 02:0a), on
 * stderr whenever one changes:
 *     TRG <frame> <id> cfg <config> fired <0|1> on <enable bit> set <bit set> <event name>
 * The enable bit is session bit id * 2 + 0x331f (SetupEventTriggerNode_02069370); a trigger whose
 * bit is 0 does not run its event. Meant for finding why a story event does not start. */
void khr_trace_triggers(void)
{
    static int on = -1;
    static unsigned int seen[512];
    extern unsigned char *g_manager_020a049c, *data_ov001_020a0478;
    extern unsigned int ReadSessionPackedBits_02064574(int bit, unsigned int count);
    const unsigned char *queue, *node;
    if (on < 0)
        on = getenv("KHR_TRACE_TRIGGERS") != NULL;
    if (!on || !g_manager_020a049c || !(queue = data_ov001_020a0478))
        return;
    for (node = *(unsigned char *const *)(queue + 0x34); node;
         node = *(unsigned char *const *)(node + 4)) {
        unsigned int id = *(const unsigned short *)(node + 0x50), sig, bit;
        if (id >= 512)
            continue;
        bit = id * 2 + 0x331f;
        sig = 0x80000000u | node[0x53] | (unsigned int)node[0x18] << 8 |
              ReadSessionPackedBits_02064574(bit, 1) << 16 | ReadSessionPackedBits_02064574(bit + 1, 1) << 17;
        if (sig == seen[id])
            continue;
        seen[id] = sig;
        fprintf(stderr, "TRG %lu %#x cfg %u fired %u on %u set %u %.20s\n", khr_frame_number(), id,
                node[0x53], node[0x18], (sig >> 16) & 1, (sig >> 17) & 1,
                (node[0x53] & 2) ? (const char *)node + 0x38 + 0xc : "");
    }
}
