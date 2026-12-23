/* Developer switches for play tests (docs/port/input_scripts.md "Cheats"): KHR_CHEAT, a comma-separated list, off
 * unless set. The runs look for port bugs, not for a fair fight.
 *   god     the player's side loses no HP; hits still land, react and are traced
 *   strong  the player's side does 50 times the damage
 *   clock   a hit fills the clock gauge a level (Overclock abilities, finish commands)
 *   sp      an SP prize in a system sector is worth a thousand times as much (the rewards that cost up to 310,000 SP)
 * Called from named patches at the game's damage code (port/patches/ov021/AddClampedHealth_020a75ec.patch,
 * ov021/ComputeAttackDamage_020ac6cc.patch, ov021/ApplyRewardByTier_020a7a40.patch, ov041/ResolveEntryHit_020c4d38.patch). Without the variable every
 * function returns its argument, so nothing changes. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CHEAT_GOD = 1, CHEAT_STRONG = 2, CHEAT_CLOCK = 4, CHEAT_SP = 8 };
#define STRONG_SCALE 50

static int cheats(void)
{
    static int set = -1;
    const char *p;
    if (set >= 0)
        return set;
    set = 0;
    for (p = getenv("KHR_CHEAT"); p != NULL && *p != 0;) {
        size_t n = strcspn(p, ",");
        if (n == 3 && strncmp(p, "god", n) == 0)
            set |= CHEAT_GOD;
        else if (n == 6 && strncmp(p, "strong", n) == 0)
            set |= CHEAT_STRONG;
        else if (n == 5 && strncmp(p, "clock", n) == 0)
            set |= CHEAT_CLOCK;
        else if (n == 2 && strncmp(p, "sp", n) == 0)
            set |= CHEAT_SP;
        else if (n != 0) {
            fprintf(stderr, "khrevita: KHR_CHEAT: unknown switch '%.*s' (god, strong, clock, sp)\n", (int)n, p);
            exit(2);
        }
        p += n;
        if (*p == ',')
            p++;
    }
    if (set)
        fprintf(stderr, "khrevita: cheats on:%s%s%s%s (not a fair play-through)\n", set & CHEAT_GOD ? " god" : "",
                set & CHEAT_STRONG ? " strong" : "", set & CHEAT_CLOCK ? " clock" : "",
                set & CHEAT_SP ? " sp" : "");
    return set;
}

/* A change to the player's HP (real-time modes): a loss is dropped. */
int khr_cheat_health_delta(int delta)
{
    return delta < 0 && (cheats() & CHEAT_GOD) ? 0 : delta;
}

/* The player's attack power (fx32, real-time modes). */
int khr_cheat_attack(int damage)
{
    if (!(cheats() & CHEAT_STRONG) || damage <= 0)
        return damage;
    return damage > 0x7fffffff / STRONG_SCALE ? 0x7fffffff : damage * STRONG_SCALE;
}

/* A hit's damage in the turn battles, whole HP. */
int khr_cheat_turn_damage(int damage, int target_is_enemy)
{
    if (!target_is_enemy)
        return cheats() & CHEAT_GOD ? 0 : damage;
    if (!(cheats() & CHEAT_STRONG) || damage <= 0)
        return damage;
    return damage > 9999 / STRONG_SCALE ? 9999 : damage * STRONG_SCALE;
}

/* Points for the clock gauge (AddGaugePoints_02073074, patch). */
int khr_cheat_clock(int points)
{
    return points > 0 && (cheats() & CHEAT_CLOCK) ? 0x283c : points;
}

/* An SP prize's worth (ApplyRewardByTier_020a7a40, patch). */
int khr_cheat_sp(int amount)
{
    return amount > 0 && (cheats() & CHEAT_SP) ? amount * 1000 : amount;
}
