/* Developer switches that reach a place without its story (docs/port/input_scripts.md "Going to a room").
 *   KHR_GOTO=<frame>:<area>,<entry>[+...]        from that frame on, as soon as a field runs, its session is asked for
 *                                                another area as ScriptCmd_RequestAreaChange_02065920 asks
 *                                                (,<mode>[,<step>[,<event>]] as well: the progress block, 1 a replay, 2 a
 *                                                later visit, 3 Score Attack)
 *   KHR_GOTO=<frame>:0,<room>[,<door>[,<step>[,<event>]]][+...]  the same for a room of the area it is in, as a door asks, at
 *                                                a step of the area's story (session bits 0x3300, 8 wide) and with an
 *                                                event (0x361d, 8 wide): an area's room 40 or 98 shows that one and
 *                                                goes on from it; a step or event of -1 is left as it is
 *   KHR_SETBITS=<frame>:<bit>[/<width>]=<value>[+...]  session bits (ReadSessionPackedBits_02064574's numbers) then
 * The area is the number of a mi/mi/<area> script file (100 Destiny Islands ... 800; <n>01 the later visits), the entry
 * one of the scripts in it. The game never makes some of these states: a bug seen in one needs a second look. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    unsigned long frame;
    int a, b, c, d, e;
} Step;

static int going; /* a KHR_GOTO step has been taken */
static int leaving; /* another area has been asked for and its session has not begun yet */
static int asked; /* a room has been asked for and Sora is not in it yet */
static int placed; /* its script has given him a place (command 02:10) */

static int parse(const char *var, const char *format, Step *out, int max)
{
    const char *p = getenv(var);
    int n = 0;
    while (p && *p) {
        int used = 0;
        Step s = {0, 0, 1, 0, -1, -1};
        if (*format == 'g') {
            sscanf(p, "%lu:%d,%d%n", &s.frame, &s.a, &s.b, &used);
            if (used && p[used] == ',') {
                int more = 0;
                sscanf(p + used, ",%d%n", &s.c, &more);
                used += more;
                more = 0;
                sscanf(p + used, ",%d%n", &s.d, &more);
                used += more;
                more = 0;
                sscanf(p + used, ",%d%n", &s.e, &more);
                used += more;
            }
        } else {
            if (sscanf(p, "%lu:%i/%d=%i%n", &s.frame, &s.a, &s.b, &s.c, &used) != 4) {
                used = 0;
                s.b = 1;
                sscanf(p, "%lu:%i=%i%n", &s.frame, &s.a, &s.c, &used);
            }
        }
        if (!used || n == max || (p[used] && p[used] != '+')) {
            fprintf(stderr, "khrevita: %s: cannot read '%s'\n", var, p);
            exit(2);
        }
        out[n++] = s;
        p += used + (p[used] == '+');
    }
    return n;
}

void khr_goto_vblank(void)
{
    extern unsigned char *data_ov001_020a0460, data_02060850[];
    extern void ConfigureFieldTracks_0206317c(int area, int entry, unsigned char param, int mode);
    extern void SaveSessionCheckpoint_02064364(unsigned int flags);
    extern void WriteSessionPackedBits_0206459c(int bit, unsigned int width, unsigned int value);
    static Step to[32], bits[64];
    static int to_count = -1, bit_count, area;
    const unsigned long now = khr_frame_number();
    unsigned char *s;
    int i;
    if (to_count < 0) {
        to_count = parse("KHR_GOTO", "g", to, 32);
        bit_count = parse("KHR_SETBITS", "b", bits, 64);
    }
    if (!to_count && !bit_count)
        return;
    s = data_ov001_020a0460;
    /* +0x1c: the session's phase (data_ov001_0209e680): 2 its script loads the room, 4 the field runs, 8 an event's script */
    /* +0x214 bit 18: its screen is still dark (StepBrightnessFadeIn_0206a290 clears it); the first step waits for that */
    if (!s || *(const int *)(s + 0x1c) < 2)
        leaving = 0;
    if (!s || leaving || (!going && !(*(const unsigned int *)(s + 0x214) >> 18 & 1)) || *(const int *)(s + 0x1c) < 2)
        return;
    for (i = 0; i < bit_count; i++)
        if (bits[i].frame && now >= bits[i].frame) {
            bits[i].frame = 0;
            WriteSessionPackedBits_0206459c(bits[i].a, (unsigned int)bits[i].b, (unsigned int)bits[i].c);
        }
    if (*(const int *)(s + 0x1c) != 4)
        return;
    for (i = 0; i < to_count; i++) {
        if (!to[i].frame || now < to[i].frame || (!to[i].a && area && *(const short *)(s + 0x208) != area))
            continue;
        if (!to[i].a && *(const short *)(s + 0x20a) == to[i].b) {
            fprintf(stderr, "GOTO %lu in room %d\n", now, to[i].b);
            /* what a room's script does on the way in; without it a lost fight's "Retry" has nothing to go back to */
            SaveSessionCheckpoint_02064364(0x83);
            to[i].frame = 0;
            asked = 0;
            continue;
        }
        fprintf(stderr, "GOTO %lu %d,%d\n", now, to[i].a, to[i].b);
        going = 1;
        if (to[i].a) {
            leaving = 1;
            to[i].frame = 0;
            area = to[i].a; /* a room asked for next waits until that area runs */
            if (to[i].d >= 0) /* EnterSceneSlotAtSpawn_02064828: the step and event a new session starts with */
                data_02060850[5] = (unsigned char)to[i].d;
            if (to[i].e >= 0)
                data_02060850[6] = (unsigned char)to[i].e;
            /* the later visits run in their own progress block (PlayFieldTrackSet_02064810: mode 2) */
            ConfigureFieldTracks_0206317c(to[i].a, to[i].b, 1, to[i].c ? to[i].c : to[i].a % 100 == 1 ? 2 : -1);
        } else { /* what a door leaves (func_ov001_02063848): the door Sora comes out of and the next room */
            to[i].frame = now + 60; /* an opening event may come first: asked again until the room is there */
            if (to[i].d >= 0) /* the area's story step, which most room scripts look at */
                WriteSessionPackedBits_0206459c(0x3300, 8, (unsigned int)to[i].d);
            if (to[i].e >= 0)
                WriteSessionPackedBits_0206459c(0x361d, 8, (unsigned int)to[i].e);
            s[0x2744] = (unsigned char)(to[i].c ? to[i].c : 1);
            /* "an opening event is due": it lights the screen and lets Sora go (TryFinishIntroSequence_02088384). The room left
             * behind may have set it for an event that KHR_GOTO does not wait for; a door is never taken with it set, and a
             * room without an event would stay dark and Sora held. */
            WriteSessionPackedBits_0206459c(0x3309, 1, 0);
            asked = 1;
            placed = 0;
            s[0x2745] = (unsigned char)to[i].b;
        }
        break;
    }
}

/* KHR_HIT=<first>-<last>/<period>: every battle target takes a hit for a quarter of its HP, through the game's own
 * damage code (DispatchStageEventArg_020878d4 with the HitInfo that ApplyHitToTarget_020ac33c fills). For fights that the button
 * mash cannot win: in Hollow Bastion Sora has no Keyblade. Called once a field frame (RunFieldPhases_02061af4, patch):
 * the hit plays sounds and makes objects, which the VBlank interrupt must not. */
void khr_hit_targets(void)
{
    extern int GetStageEventTargetInfo_02087960(int id, void *info);
    extern int DispatchStageEventArg_020878d4(unsigned int id, int hit);
    extern unsigned char *g_stageManager_020a0508;
    static unsigned long first, last, period, next;
    const unsigned long now = khr_frame_number();
    static int on = -1;
    int id, n;
    if (on < 0) {
        const char *env = getenv("KHR_HIT");
        on = env && sscanf(env, "%lu-%lu/%lu", &first, &last, &period) == 3 && period > 0;
        if (env && *env && !on) {
            fprintf(stderr, "khrevita: KHR_HIT: cannot read '%s'\n", env);
            exit(2);
        }
    }
    if (!on || now < first || now > last || now < next || !g_stageManager_020a0508)
        return;
    next = now + period;
    n = *(const unsigned short *)(g_stageManager_020a0508 + 0x18de4);
    for (id = 1; id <= n; id++) {
        int info[9], hit[0x50 / 4];
        if (!GetStageEventTargetInfo_02087960(id, info) || info[5] <= 0)
            continue;
        memset(hit, 0, sizeof hit);
        hit[3] = (info[6] / 4 + 1) << 12; /* +0x0c damage */
        ((unsigned short *)hit)[0x28 / 2] = 1 << 8 | 1 << 11; /* piercing, physical */
        ((unsigned short *)hit)[0x2a / 2] = 1;
        memcpy((char *)hit + 0x34, info + 2, 12);
        fprintf(stderr, "HITALL %lu target %d hp %d/%d -> %d\n", now, id, info[5], info[6],
                DispatchStageEventArg_020878d4((unsigned int)id, (int)hit));
    }
}

/* ScriptCmd_SetSpawnPoint_020652c0 (debug-hook patch): a script gives the party a place in the session */
void khr_goto_place(void)
{
    placed = 1;
}

/* Where the party stands in the new room (GetMenuItemWorldMarker_02067fa4, a debug-hook patch: its marker "pentNN" is that
 * of the door Sora came by, or NULL). The story moves him in two ways: a door, and a script, which leaves the place in
 * the session (command 02:10; +0x2748, three positions, +0x276c, their angles).
 * KHR_GOTO always asks as a door does, so where the script gave a place that one is taken: in the wrong place he may
 * hang in the air, and an event waits for him to land (TryFinishIntroSequence_02088384). Without KHR_GOTO the marker is
 * returned as it is. */
void *khr_goto_marker(void *marker, int member)
{
    extern unsigned char *data_ov001_020a0460;
    extern char *FindWorldCollisionEntry_02036548(void *name);
    static int made[6]; /* two words, the position, the angle */
    const unsigned char *s = data_ov001_020a0460;
    char name[16], *m;
    int i;
    if (!going)
        return marker;
    if (asked && placed) {
        memcpy(made + 2, s + 0x2748 + member * 12, 12);
        made[5] = *(const unsigned short *)(s + 0x276c + member * 2);
        return made;
    }
    for (i = 0; !marker && i < 50; i++) { /* KHR_GOTO names no door: the first there is */
        snprintf(name, sizeof name, "pent%02d", i);
        if ((m = FindWorldCollisionEntry_02036548(name)) != NULL)
            marker = m;
    }
    if (!marker) {
        memset(made, 0, sizeof made);
        made[3] = 4096;
        marker = made;
    }
    return marker;
}
