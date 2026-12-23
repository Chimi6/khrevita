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
#include <string.h>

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
/* KHR_TRACE_SCROLL=1 (with KHR_TRACE_PLAYER=N): in the side-scrolling stages, at every traced frame,
 *     SCROLL <frame> cam mode <m> locked <l> minX <x> maxX <x> (0x140) <bits> (0x144) <v> lock <ov030 +9> active <index>
 *     CTRG <index> state <s> flags <f> x <triggerX> y <triggerY> delay <d> mode <camera mode> b <paramB> c <paramC>
 * the camera's scroll range (ov042, func_ov042_020bd7a8 sets it; 0x7fffffff unset) and ov030's camera triggers
 * (UpdateCameraTriggers_020baccc: a trigger fires when the player crosses its x/y and may set or clear the range). */
static void khr_trace_scroll(void)
{
    extern unsigned char *data_ov042_020be5c0, *data_ov030_020bd000;
    static int on = -1;
    const unsigned char *cam = data_ov042_020be5c0, *ctx = data_ov030_020bd000;
    int i, n;
    if (on < 0)
        on = getenv("KHR_TRACE_SCROLL") != NULL;
    if (!on || !cam || !ctx)
        return;
#define W(p, o) (*(const int *)((p) + (o)))
    fprintf(stderr, "SCROLL %lu cam mode %d locked %d minX %.2f maxX %.2f (0x140) %x (0x144) %d lock %d active %d rail %.3f %.3f %.3f focus %.2f %.2f eye %.2f dir %.2f %.2f %.2f slide %d\n",
            khr_frame_number(), W(cam, 0x40), W(cam, 0x48), W(cam, 0xc4) / 4096.0, W(cam, 0xc8) / 4096.0, W(cam, 0x140),
            W(cam, 0x144), ctx[9], W(ctx, 0x50), W(cam, 0x11c) / 4096.0, W(cam, 0x120) / 4096.0, W(cam, 0x124) / 4096.0,
            W(cam, 0x94) / 4096.0, W(cam, 0x98) / 4096.0, W(cam, 0x70) / 4096.0, W(ctx, 0x24) / 4096.0, W(ctx, 0x28) / 4096.0,
            W(ctx, 0x2c) / 4096.0, W(cam, 0xd4));
    n = *(const unsigned char *const *)(ctx + 0x30) ? W(*(const unsigned char *const *)(ctx + 0x30), 0x2c) : 0;
    for (i = 0; i < n && i < 8; i++) {
        const unsigned char *t = *(const unsigned char *const *)(ctx + 0x34) + i * 0x50;
        fprintf(stderr, "CTRG %d state %u flags %x x %.2f y %.2f delay %d mode %d b %.2f c %.2f orbit %d %d %d\n", i,
                *(const unsigned short *)t, *(const unsigned short *)(t + 2), W(t, 4) / 4096.0, W(t, 8) / 4096.0,
                W(t, 0x10), W(t, 0x34), W(t, 0x48) / 4096.0, W(t, 0x4c) / 4096.0, W(t, 0x18), W(t, 0x1c), W(t, 0x20));
    }
#undef W
}

/* KHR_TELEPORT=<warp>[+<warp>...], a warp being <frame>:<x>,<y>,<z> or <frame>[-<last>/<period>]:enemy. At that traced
 * frame the player is put there (world units), or 1.4 units behind the nearest live enemy (a stage actor with a link
 * word; a guarded front blocks hits), every <period> frames up to <last>; "fight" for "enemy" does it only while the field
 * runs, not in an event, which may wait for him to stand (TryFinishIntroSequence_02088384). For reaching a place without its walk; runs that use it are not
 * play-throughs. Warps are independent of each other's order. */
static struct { unsigned long next, last, period; int enemy; double at[3]; } warp[1024];
static int warps = -1;
static int looking;    /* a live session's "state": warps wait for the next traced frame, as in a replay */

static int add_warps(const char *p)
{
    while (p && *p) {
        char what[8] = "";
        int n = warps, used = 0, ok;
        if (n == (int)(sizeof warp / sizeof *warp)) {
            fprintf(stderr, "khrevita: KHR_TELEPORT: more than %d warps\n", n);
            return 0;
        }
        memset(&warp[n], 0, sizeof warp[n]);
        ok = sscanf(p, "%lu:%lf,%lf,%lf%n", &warp[n].next, &warp[n].at[0], &warp[n].at[1], &warp[n].at[2], &used) == 4;
        if (!ok) {
            used = 0;
            ok = (sscanf(p, "%lu-%lu/%lu:%5[a-z]%n", &warp[n].next, &warp[n].last, &warp[n].period, what, &used) == 4 ||
                  (used = 0, sscanf(p, "%lu:%5[a-z]%n", &warp[n].next, what, &used) == 2)) && (!strcmp(what, "enemy") || !strcmp(what, "fight"));
            warp[n].enemy = 1 + (what[0] == 'f');
        }
        if (!ok || !used || (p[used] && p[used] != '+')) {
            fprintf(stderr, "khrevita: KHR_TELEPORT: cannot read '%s'\n", p);
            return 0;
        }
        p += used + (p[used] == '+');
        warps++;
    }
    return 1;
}

static void read_warps(void)
{
    if (warps < 0) {
        warps = 0;
        if (!add_warps(getenv("KHR_TELEPORT")))
            exit(2);
    }
}

/* A live session's "teleport": a warp as KHR_TELEPORT writes it, done when a replay with that line would do it. */
void khr_trace_teleport(const char *spec)
{
    read_warps();
    add_warps(spec);
}

static void teleport(int *pos)
{
    extern unsigned char *g_stageManager_020a0508, *data_ov001_020a0460;
    unsigned long now = khr_frame_number();
    int i, j;
    read_warps();
    if (looking)
        return;
    for (i = 0; i < warps; i++) {
        if (!warp[i].next || now < warp[i].next)
            continue;
        warp[i].next = warp[i].period && now + warp[i].period <= warp[i].last ? now + warp[i].period : 0;
        if (warp[i].enemy == 2 && (!data_ov001_020a0460 || *(const int *)(data_ov001_020a0460 + 0x1c) != 4))
            continue;
        if (warp[i].enemy) {
            const int *best = NULL;
            double least = 0;
            for (j = 0; g_stageManager_020a0508 && j < 64; j++) {
                const unsigned char *a = g_stageManager_020a0508 + 0x4b14 + j * 0x3c8;
                const int *q = (const int *)(a + 0x2c0);
                double x = (q[0] - pos[0]) / 4096.0, y = (q[1] - pos[1]) / 4096.0, z = (q[2] - pos[2]) / 4096.0;
                if (!*(const unsigned int *)a || !(q[0] | q[1] | q[2]))
                    continue;
                if (!best || x * x + y * y + z * z < least)
                    best = q, least = x * x + y * y + z * z;
            }
            if (!best)
                continue;
            warp[i].at[0] = best[0] / 4096.0;
            warp[i].at[1] = best[1] / 4096.0 + 0.2;
            warp[i].at[2] = best[2] / 4096.0;
            {
                /* behind it: its facing (x, z) is at +0xac and +0xb4 of the stage actor, 0x2c0 before its position */
                const int *face = (const int *)((const unsigned char *)best - 0x2c0 + 0xac);
                double fx = face[0] / 4096.0, fz = face[2] / 4096.0, len = __builtin_sqrt(fx * fx + fz * fz);
                warp[i].at[0] -= len > 0.1 ? fx / len * 1.4 : 0;
                warp[i].at[2] -= len > 0.1 ? fz / len * 1.4 : 1.4;
            }
        }
        for (j = 0; j < 3; j++)
            pos[j] = (int)(warp[i].at[j] * 4096);
        if (!getenv("KHR_TRACE_QUIET"))
            fprintf(stderr, "WARP %lu %.1f %.1f %.1f\n", now, warp[i].at[0], warp[i].at[1], warp[i].at[2]);
    }
}

/* The floor heights under a grid (QueryStageFloor_020983a0: a ray 14 units down from y0), all in fx32. */
static void probe_grid(int x0, int x1, int z0, int z1, int step, int y0, int plain)
{
    extern int QueryStageFloor_020983a0(int *position, int *floorPoint);
    int x, z;
    for (z = z0; z <= z1; z += step)
        for (x = x0; x <= x1; x += step) {
            int p[3] = {x, y0, z}, f[3] = {0, 0, 0};
            int ok = QueryStageFloor_020983a0(p, f);
            if (plain)
                fprintf(stderr, "FLR %d %d %.1f %lu\n", x >> 12, z >> 12, ok ? f[1] / 4096.0 : -1.0,
                        khr_frame_number());
            else
                fprintf(stderr, "FLR %g %g %.2f %lu %g\n", x / 4096.0, z / 4096.0, ok ? f[1] / 4096.0 : -1.0,
                        khr_frame_number(), y0 / 4096.0);
        }
}

static int mesh_wanted; /* the live session's "mesh" (khr_live.c) */
static void trace_state(int actors);

void khr_trace_player(void)
{
    static int every = -1;
    khr_goto_vblank();
    if (every < 0) {
        const char *env = getenv("KHR_TRACE_PLAYER");
        every = env ? atoi(env) : 0;
    }
    if (every <= 0 || khr_frame_number() % (unsigned long)every)
        return;
    khr_trace_scroll();
    trace_state(getenv("KHR_TRACE_ACTORS") != NULL);
}

/* The turn battle's A or Y prompt is shown in this frame (UpdateTimedPressPanel_020c4474, patch). */
static unsigned long prompt_at;
static int prompt_kind;

void khr_trace_prompt(int guard)
{
    prompt_at = khr_frame_number();
    prompt_kind = guard ? 2 : 1;
}

void khr_trace_now(int mesh)
{
    extern unsigned char *data_ov001_020a0460;
    mesh_wanted = mesh;
    looking = 1;
    trace_state(1);
    looking = 0;
    mesh_wanted = 0;
    if (data_ov001_020a0460)
        fprintf(stderr, "FLD %d\n", *(const int *)(data_ov001_020a0460 + 0x1c));    /* the field session's state: 4 runs */
    if (data_ov001_020a0460 && *(const int *)(data_ov001_020a0460 + 0x1c) == 4) {
        /* the command deck as the screen shows it (InitFieldCommandMenu_0207723c): DCK <the chosen place> then for each place <command>:<reloaded>/<reload time>:<items left>:<flags, 1 to be used> */
        extern unsigned char *data_ov001_020a04b0[2];
        const unsigned char *menu = data_ov001_020a04b0[1], *e;
        int i, n = menu ? *(const int *)(menu + 0xd0) : 0;
        if (n > 0 && n <= 16 && (e = *(unsigned char *const *)(menu + 0xac))) {
            fprintf(stderr, "DCK %d", *(const int *)(menu + 0xec));
            for (i = 0; i < n; i++, e += 0x3c)
                fprintf(stderr, " %d:%u/%u:%d:%x", *(const int *)(e + 0xc), *(const unsigned int *)e, *(const unsigned int *)(e + 4), *(const unsigned short *)(e + 0x2a), *(const unsigned short *)(e + 0x28));
            fprintf(stderr, "\n");
        }
    }
    {
        /* a turn battle (ov041), as a player sees it: TBT state <s> entry <whose turn> prompt <0 none, 1 strike (A), 2 guard (Y): on the screen, not yet answered>, then
         * TBE <i> flags <f: 1 an enemy> hp <hp>/<max> for each fighter */
        extern unsigned char *gMovieContextState_020bc4e0, *g_manager_020a049c;
        const unsigned char *w, *e, *m = g_manager_020a049c;
        int i;
        if (data_ov001_020a0460 && gMovieContextState_020bc4e0 &&
            (!m || *(const int *)(m + 0x7c) < 1 || !*(unsigned char *const *)(m + 8)) &&
            (w = *(unsigned char *const *)(gMovieContextState_020bc4e0 + 0xb8)) && (e = *(unsigned char *const *)(w + 0x14)) &&
            w[0x18] <= 16) {
            fprintf(stderr, "TBT state %d entry %d prompt %d\n", w[6], w[0x1b], khr_frame_number() - prompt_at < 4 ? prompt_kind : 0);
            for (i = 0; i < w[0x18]; i++, e += 0x4b4)
                fprintf(stderr, "TBE %d flags %x hp %d/%d\n", i, *(const unsigned int *)(e + 8), *(const short *)(e + 0xdc),
                        *(const short *)(e + 0xde));
        }
    }
}

void khr_trace_probe(double x0, double x1, double z0, double z1, double y, double step)
{
    extern unsigned char *g_manager_020a049c, *g_collisionWorld_0206083c;
    const unsigned char *w = g_collisionWorld_0206083c;
    /* between rooms and scenes there is no mesh to look under */
    if (g_manager_020a049c && w && *(const unsigned short *)(w + 2) && **(unsigned char *const *const *)(w + 4) &&
        step >= 0.0625)
        probe_grid((int)(x0 * 4096), (int)(x1 * 4096), (int)(z0 * 4096), (int)(z1 * 4096), (int)(step * 4096),
                   (int)(y * 4096), 0);
}

void khr_trace_warp(const double to[3])
{
    extern unsigned char *g_manager_020a049c;
    unsigned char *mgr = g_manager_020a049c, *slot;
    int i;
    if (!mgr || *(const int *)(mgr + 0x7c) < 1 || !(slot = *(unsigned char *const *)(mgr + 8)))
        return;
    for (i = 0; i < 3; i++)
        ((int *)(slot + 0xbc))[i] = (int)(to[i] * 4096);
}

static void trace_state(int actors)
{
    extern unsigned char *g_manager_020a049c, *g_cameraManager_020c34e0, *g_actorRegistry_0206083c;
    const unsigned char *mgr, *slot, *cam, *reg;
    const int *pos;
    int i;
    mgr = g_manager_020a049c;
    if (!mgr || *(const int *)(mgr + 0x7c) < 1 || !(slot = *(unsigned char *const *)(mgr + 8)))
        return;
    {
        /* KHR_TRACE_HP=1: the player's HP whenever it changes, as HPC <frame> <hp>/<max> (the party entry 0's stats,
         * GetBoundedEntryField_0206db5c: all damage, also falls into pits and crushes that bypass ApplyIncomingHit) */
        extern unsigned char *GetBoundedEntryField_0206db5c(int index);
        static int on = -1, last = -1;
        const unsigned char *e;
        if (on < 0)
            on = getenv("KHR_TRACE_HP") != NULL;
        if (on && (e = GetBoundedEntryField_0206db5c(0)) && *(unsigned char *const *)(e + 0x1d4)) {
            const unsigned short *st = *(const unsigned short *const *)(e + 0x1d4);
            if (st[1] != last)
                fprintf(stderr, "HPC %lu %u/%u\n", khr_frame_number(), st[1], st[2]);
            last = st[1];
        }
    }
    pos = (const int *)(slot + 0xbc);
    teleport((int *)(slot + 0xbc));
    {
        /* KHR_TRACE_QUIET=1: the warps are made, nothing is printed (each line holds the Vita up 22 to 35 ms) */
        static int quiet = -1;
        if (quiet < 0)
            quiet = getenv("KHR_TRACE_QUIET") && atoi(getenv("KHR_TRACE_QUIET")) != 0;
        if (quiet && !looking)
            return;
    }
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
         *     FLR <x> <z> <floor y> <frame>     (y -1 where the ray finds nothing)
         * for working out a room's levels when writing a walk. KHR_PROBE_BOX=x0,x1,z0,z1 sets the
         * grid in world units instead; KHR_PROBE_Y=<y> starts every ray at that height (y + 13 by
         * default), to see a level more than 14 units below the player; KHR_PROBE_REPEAT=1 probes at every
         * traced frame from that one on (blox that come and go: ghost blox). KHR_PROBE_Y may list start heights
         * (a,b,...: one grid each) and KHR_PROBE_STEP sets the grid step in units (0.5: half units); the lines then
         * read FLR <x> <z> <floor y> <frame> <start y> (tools/levelmap.py draws them). */
        static long probe = -2;
        if (probe == -2) {
            const char *env = getenv("KHR_PROBE_FLOOR");
            probe = env ? atol(env) : -1;
        }
        if (probe >= 0 && khr_frame_number() >= (unsigned long)probe) {
            int px = pos[0] >> 12, pz = pos[2] >> 12, n;
            int x0 = px - 16, x1 = px + 20, z0 = pz - 70, z1 = pz + 10;
            const char *box = getenv("KHR_PROBE_BOX");
            const char *top = getenv("KHR_PROBE_Y");
            const char *st = getenv("KHR_PROBE_STEP");
            int step = st ? (int)(atof(st) * 4096) : 4096;
            if (step < 256)
                step = 4096;
            if (!getenv("KHR_PROBE_REPEAT"))
                probe = -1;
            if (box)
                sscanf(box, "%d,%d,%d,%d", &x0, &x1, &z0, &z1);
            /* KHR_PROBE_Y may list several start heights (a,b,c): one grid each; the line then ends with the start */
            for (n = 0; n < 16; n++) {
                int y0 = pos[1] + (13 << 12);
                if (top) {
                    const char *t = top;
                    int k;
                    for (k = 0; k < n && t; k++)
                        t = (t = __builtin_strchr(t, ',')) ? t + 1 : NULL;
                    if (!t)
                        break;
                    y0 = (int)(atof(t) * 4096);
                } else if (n) {
                    break;
                }
                probe_grid(x0 << 12, x1 << 12, z0 << 12, z1 << 12, step, y0, step == 4096 && !top);
            }
        }
    }
    extern unsigned char *g_stageManager_020a0508;
    if (!actors)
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
         * 0x3c8 bytes from g_stageManager_020a0508 + 0x4b14), position at +0x2c0, facing (x, z) at +0xac and
         * +0xb4 (ApplyHitToEnemyGroup_020958f4's StageActor: a guarded front blocks hits from within it) */
        for (i = 0; g_stageManager_020a0508 && i < 64; i++) {
            const unsigned char *a = g_stageManager_020a0508 + 0x4b14 + i * 0x3c8;
            pos = (const int *)(a + 0x2c0);
            if (pos[0] | pos[1] | pos[2])
                fprintf(stderr, "STG %d %.1f %.1f %.1f %08x %p face %.2f %.2f\n", i + 1, pos[0] / 4096.0,
                        pos[1] / 4096.0, pos[2] / 4096.0, *(const unsigned int *)a, (const void *)a,
                        *(const int *)(a + 0xac) / 4096.0, *(const int *)(a + 0xb4) / 4096.0);
        }
    }
    if (g_stageManager_020a0508) {
        /* the live battle targets (GetStageEventTargetInfo_02087960), whether drawn or not, as
         *     TGT <id> <x> <y> <z> hp <hp>/<max> boss <0|1> locked <0|1: a shot> hidden <0|1> */
        extern int GetStageEventTargetInfo_02087960(int id, void *info);
        int id, n = *(const unsigned short *)(g_stageManager_020a0508 + 0x18de4);
        for (id = 1; id <= n; id++) {
            int info[9];
            if (GetStageEventTargetInfo_02087960(id, info) && info[5] > 0)
                fprintf(stderr, "TGT %d %.1f %.1f %.1f hp %d/%d boss %d locked %d hidden %d\n", id, info[2] / 4096.0,
                        info[3] / 4096.0, info[4] / 4096.0, info[5], info[6], info[0] >> 16 & 1, info[0] >> 17 & 1,
                        info[0] >> 19 & 1);
        }
    }
    {
        /* a system sector's floor: the session's buffer 10 (InitResultsScene's ResultsParams, ov024's BoardCursor), as
         *     SEC enemies <done>/<total> floor <n>/<count> room <current index> terminal <index> rooms <state...>
         *         challenge <rule> goal <n> progress <percent> <0|1 won> sp <n> */
        extern unsigned char *data_ov001_020a0460;
        extern int func_ov001_020646a4(int slot);
        extern unsigned char *func_ov001_0206468c(int slot);
        const unsigned char *f;
        if (data_ov001_020a0460 && func_ov001_020646a4(10) && (f = func_ov001_0206468c(10)))
            fprintf(stderr, "SEC enemies %d/%d floor %d/%d room %d terminal %d rooms %d %d %d %d %d %d challenge %d goal %d "
                            "progress %d %d sp %d\n", *(const short *)(f + 0x10), *(const short *)(f + 0x12), f[0x24],
                    f[0x25], (signed char)f[0x55], (signed char)f[0x28], f[0x56], f[0x57], f[0x58], f[0x59], f[0x5a],
                    f[0x5b], (signed char)f[0x26], *(const unsigned short *)(f + 0xc), (signed char)f[0x23],
                    *(const int *)(f + 0x78), *(const int *)f);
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
    {
        /* the stage collision mesh's named entries (GetWorldMeshNamedEntry_0203625c: mesh 0 of
         * g_collisionWorld_0206083c, 0x14 bytes each, count at mesh + 0x82), whenever they change, as
         *     MSH <index> name <12 bytes> kinds <4 bytes> [door <4 bytes>]
         * A wall face links to up to four of them; kind 1 in the list makes it a door
         * (UpdateTriggerWallContact_0206ce78: pushing against it for a moment changes room), 6 a
         * push-back, 7 a ladder. A door entry ("gateNN", opened by SyncDoorMeshState_020671e0)
         * points (+0x10) at its record: 0, the door taken in the next room, this door, the next
         * room (func_ov028_020bab00 hands bytes 1 and 3 to the room change). */
        extern unsigned char *g_collisionWorld_0206083c;
        static const unsigned char *last;
        static unsigned int lastsum;
        const unsigned char *mesh = g_collisionWorld_0206083c && *(const unsigned short *)(g_collisionWorld_0206083c + 2)
                                        ? **(unsigned char *const *const *)(g_collisionWorld_0206083c + 4) : NULL;
        unsigned int sum = 0, k;
        if (mesh) {
            const unsigned char *e = *(unsigned char *const *)(mesh + 0xac);
            unsigned int n = *(const unsigned short *)(mesh + 0x82);
            for (k = 0; e && k < n * 0x14 && k < 256 * 0x14; k++)
                sum = sum * 31 + e[k];
        }
        {
            /* KHR_DUMP_MESH=<frame>: once, at the first traced frame from that one, every face of the
             * stage collision mesh (all of them, not only the linked ones) as
             *     MFC <kind 0 quad, 1-2 triangles> <entry ids> n <nx ny nz> v <x y z>...
             * for drawing a room's walls from above (tools/meshmap.py) when a way is not found by walking */
            static long dump = -2;
            if (dump == -2)
                dump = getenv("KHR_DUMP_MESH") ? atol(getenv("KHR_DUMP_MESH")) : -1;
            if (mesh && (mesh_wanted || (dump >= 0 && khr_frame_number() >= (unsigned long)dump))) {
                if (!mesh_wanted)
                    dump = -1;
                for (k = 0; k < 3; k++) {
                    const unsigned char *f = *(unsigned char *const *)(mesh + 0xa0 + k * 4);
                    unsigned int nf = *(const unsigned short *)(mesh + 0x7c + k * 2), j, v;
                    unsigned int size = k ? 0x84 : 0x88, nv = k ? 3 : 4;
                    for (j = 0; f && j < nf; j++, f += size) {
                        const unsigned char *ids = f + 0x80;
                        fprintf(stderr, "MFC %u %02x %02x %02x %02x n %.2f %.2f %.2f v", k, ids[0], ids[1], ids[2],
                                ids[3], *(const short *)(f + 0x14) / 4096.0, *(const short *)(f + 0x16) / 4096.0,
                                *(const short *)(f + 0x18) / 4096.0);
                        for (v = 0; v < nv; v++)
                            fprintf(stderr, " %.2f %.2f %.2f", ((const int *)(f + 0x50))[v * 3] / 4096.0,
                                    ((const int *)(f + 0x50))[v * 3 + 1] / 4096.0,
                                    ((const int *)(f + 0x50))[v * 3 + 2] / 4096.0);
                        fputc('\n', stderr);
                    }
                }
            }
        }
        if (mesh && (mesh != last || sum != lastsum)) {
            const unsigned char *e = *(unsigned char *const *)(mesh + 0xac);
            unsigned int n = *(const unsigned short *)(mesh + 0x82);
            last = mesh;
            lastsum = sum;
            fprintf(stderr, "MSH frame %lu meshes %u\n", khr_frame_number(),
                    *(const unsigned short *)(g_collisionWorld_0206083c + 2));
            for (i = 0; e && i < (int)n && i < 256; i++, e += 0x14) {
                fprintf(stderr, "MSH %d name", i);
                for (k = 0; k < 12; k++)
                    fprintf(stderr, " %02x", e[k]);
                fprintf(stderr, " kinds %02x %02x %02x %02x", e[12], e[13], e[14], e[15]);
                if (*(const unsigned char *const *)(e + 16)) {
                    const unsigned char *r = *(const unsigned char *const *)(e + 16);
                    fprintf(stderr, " door %02x %02x %02x %02x", r[0], r[1], r[2], r[3]);
                }
                fputc('\n', stderr);
            }
            /* the faces that link to a named entry (links at face + 0x80, vertices from + 0x50;
             * quads of 0x88 bytes at mesh + 0xa0, count + 0x7c; triangles of 0x84 at + 0xa4 and
             * + 0xa8, counts + 0x7e and + 0x80), as  FCE <entry ids> centre <x y z> normal <x z>
             * (an entry in the first slot is the door check, the others push back) */
            for (k = 0; k < 3; k++) {
                const unsigned char *f = *(unsigned char *const *)(mesh + 0xa0 + k * 4);
                unsigned int nf = *(const unsigned short *)(mesh + 0x7c + k * 2), j, v;
                unsigned int size = k ? 0x84 : 0x88, nv = k ? 3 : 4;
                for (j = 0; f && j < nf; j++, f += size) {
                    const unsigned char *ids = f + 0x80;
                    double c[3] = {0, 0, 0};
                    if ((ids[0] & ids[1] & ids[2] & ids[3]) == 0xff)
                        continue;
                    for (v = 0; v < nv; v++)
                        for (n = 0; n < 3; n++)
                            c[n] += ((const int *)(f + 0x50))[v * 3 + n] / 4096.0 / nv;
                    fprintf(stderr, "FCE %02x %02x %02x %02x centre %.1f %.1f %.1f normal %.2f %.2f\n",
                            ids[0], ids[1], ids[2], ids[3], c[0], c[1], c[2],
                            *(const short *)(f + 0x14) / 4096.0, *(const short *)(f + 0x18) / 4096.0);
                }
            }
        }
    }
    {
        /* KHR_TRACE_FOBJ=<frame>: from that frame on, the field units' objects (ov001's entry pools, gFieldEntryPoolManager's table: pool + 0x3e
         * count, + 0x3c stride, + 0x40 entries; ov016's FieldObject when the stride is 0xec or more) as
         *     FOB <pool> <index> actor <id> mode <m> phase <p> state <s> flags <f> <x> <y> <z> pair <slot> <alongZ> <leader>
         *         links <below> <above>
         * (mode 9 slider blox, 12/13 and 14/15 the two pair blox kinds; state 1-3 a pair sliding together) */
        static int fobj = -1;
        extern unsigned char *gFieldEntryPoolManager_020a04dc;
        unsigned char *const *pools;
        if (fobj < 0)
            fobj = getenv("KHR_TRACE_FOBJ") ? atoi(getenv("KHR_TRACE_FOBJ")) : 0;
        if (fobj > 0 && khr_frame_number() >= (unsigned long)fobj && gFieldEntryPoolManager_020a04dc &&
            (pools = *(unsigned char *const *const *)gFieldEntryPoolManager_020a04dc)) {
            for (i = 0; i < 16; i++) {
                const unsigned char *pool = pools[i], *e;
                unsigned int n, stride, j;
                /* the table's slots past the live pools hold stale words: keep to the pool's own heap */
                if (!pool || (unsigned long)(pool - (const unsigned char *)pools) + 0x4000000ul > 0x8000000ul)
                    continue;
                n = *(const unsigned short *)(pool + 0x3e);
                stride = *(const unsigned short *)(pool + 0x3c);
                e = *(unsigned char *const *)(pool + 0x40);
                if (!e || (unsigned long)(e - pool) + 0x4000000ul > 0x8000000ul || n > 256 || stride < 0xec ||
                    stride > 0x400)
                    continue;
                for (j = 0; j < n; j++, e += stride) {
                    const int *p = (const int *)(e + 0x38);
                    unsigned int bits = *(const unsigned short *)(e + 0xe6);
                    fprintf(stderr, "FOB %d %u actor %u mode %u phase %u state %u flags %08x %.2f %.2f %.2f pair %u %u %u links %d %d\n",
                            i, j, e[0x32], e[0x77], e[0xbd] >> 4, e[0xbe] >> 4, *(const unsigned int *)(e + 0xc0), p[0] / 4096.0,
                            p[1] / 4096.0, p[2] / 4096.0, bits & 0x3fff, (bits >> 14) & 1, bits >> 15, *(const short *)(e + 0x90),
                            *(const short *)(e + 0x92));
                }
            }
        }
    }
    if (!(reg = g_actorRegistry_0206083c))
        return;
    /* a live session also gets every actor now in the world, LNK <x> <y> <z> (a labyrinth has more than 96) */
    for (i = 0xc; looking && i <= 0x14; i += 8)
    for (slot = *(unsigned char *const *)(reg + i); slot; slot = *(unsigned char *const *)slot) {
        pos = (const int *)(slot + 0x10 + 0xa8);
        fprintf(stderr, "LNK %.1f %.1f %.1f\n", pos[0] / 4096.0, pos[1] / 4096.0, pos[2] / 4096.0);
    }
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

/* KHR_FREECAM=<x>,<y>,<z>,<tx>,<ty>,<tz> (world units): from frame KHR_FREECAM_FROM (default 0) on, the camera
 * looks from (x, y, z) at (tx, ty, tz), called by camera_commit_projection_0202a814 (patch) before the view matrix
 * is built. For looking round a room (a system sector's blox, a ledge) while working out a route. The game's view
 * tests follow the camera, so a run with it plays differently from that frame on: not a play-through. */
void khr_freecam(void *pos, void *up, void *target)
{
    static int state = -1;
    static double v[6];
    static unsigned long from;
    int *p = pos, *u = up, *t = target, i;
    if (state < 0) {
        const char *env = getenv("KHR_FREECAM");
        const char *f = getenv("KHR_FREECAM_FROM");
        state = env && sscanf(env, "%lf,%lf,%lf,%lf,%lf,%lf", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) == 6;
        from = f ? strtoul(f, NULL, 10) : 0;
    }
    if (!state || khr_frame_number() < from)
        return;
    for (i = 0; i < 3; i++) {
        p[i] = (int)(v[i] * 4096);
        t[i] = (int)(v[3 + i] * 4096);
        u[i] = i == 1 ? 4096 : 0;
    }
}

/* KHR_TRACE_HITS=1: every hit an ov052 actor takes (ApplyIncomingHit_020ce2e8, patch), as
 *     HIT <frame> <actor> pl <player byte> type <stage type> at <x> <y> <z> hp <hp after>/<max> ret <0|1> flags <hit flags>
 *         result <result bits> dmg <damage>
 * ret 0 with no damage is a blocked hit (a guarded front, a recovery window, an invincible state). For fights whose
 * enemy HP is not on screen (the side-scrolling stages' large Heartless). */
void khr_trace_hit(void *actor, int hp, int max, int ret, unsigned int flags, unsigned int result, int damage)
{
    extern int *func_ov052_020ceb54(void *actor);
    static int on = -1;
    const unsigned char *a = actor;
    const int *p;
    if (on < 0)
        on = getenv("KHR_TRACE_HITS") != NULL;
    if (!on)
        return;
    p = func_ov052_020ceb54(actor);
    fprintf(stderr, "HIT %lu %p pl %u type %d at %.1f %.1f %.1f hp %d/%d ret %d flags %x result %x dmg %d\n",
            khr_frame_number(), actor, a[0x9b4], *(const int *)(a + 0x9c0), p[0] / 4096.0, p[1] / 4096.0,
            p[2] / 4096.0, hp, max, ret, flags, result, damage);
}

/* KHR_TRACE_HITS=1, the player's side (ApplyHitToTarget_020ac33c, patch): every strike on a stage event target, as
 *     STRIKE <frame> pl <player> target <event id> dmg <damage, fx32> blocked <0|1> result <bits> hp <width>/<height> at <x> <y> <z>
 * the target's info from GetStageEventTargetInfo_02087960 after the hit (width is its HP: 0 or less is defeated). */
void khr_trace_strike(int player, int id, int damage, int blocked, unsigned int result)
{
    extern int GetStageEventTargetInfo_02087960(int id, void *info);
    static int on = -1;
    int info[10] = {0};
    int ok;
    if (on < 0)
        on = getenv("KHR_TRACE_HITS") != NULL;
    if (!on)
        return;
    ok = GetStageEventTargetInfo_02087960(id, info);
    fprintf(stderr, "STRIKE %lu pl %d target %d dmg %.2f blocked %d result %x hp %d/%d at %.1f %.1f %.1f%s\n",
            khr_frame_number(), player, id, damage / 4096.0, blocked, result, info[5], info[6], info[2] / 4096.0,
            info[3] / 4096.0, info[4] / 4096.0, ok ? "" : " (no info)");
}
