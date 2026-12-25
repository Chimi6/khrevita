/* Cheats: the player's, on the settings menu's Cheats page (Mods > Cheats; settings `cheat_<name>`, off unless chosen), and the play
 * tests' switches (docs/port/input_scripts.md "Cheats"): KHR_CHEAT, a comma-separated list. The tests look for port bugs, not for a fair fight.
 *   god     the player's side loses no HP; hits still land, react and are traced
 *   strong  the player's side does 50 times the damage
 *   clock   a hit fills the clock gauge a level (Overclock abilities, finish commands)
 *   sp      an SP prize in a system sector is worth a thousand times as much (the rewards that cost up to 310,000 SP); the player's, ten times
 * Called from named patches at the game's damage code (port/patches/ov021/AddClampedHealth_020a75ec.patch,
 * ov021/ComputeAttackDamage_020ac6cc.patch, ov021/ApplyRewardByTier_020a7a40.patch, ov041/ResolveEntryHit_020c4d38.patch). With none on every
 * function returns its argument, so nothing changes. */
#include "khr_runtime.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CHEAT_GOD = 1, CHEAT_STRONG = 2, CHEAT_CLOCK = 4, CHEAT_SP = 8, CHEAT_EXP = 16, CHEAT_MUNNY = 32 };
#define STRONG_SCALE 50

/* The player's: changed by the menu on the drawing's thread, read by the game's */
static const char *const keys[KHR_CHEATS] = {"cheat_god", "cheat_strong", "cheat_clock", "cheat_sp", "cheat_exp", "cheat_munny"};
static volatile int chosen = -1;

static int chosen_now(void)
{
    if (chosen < 0) {
        int i, set = 0;
        for (i = 0; i < KHR_CHEATS; ++i)
            set |= khr_setting_int(keys[i], 0) ? 1 << i : 0;
        chosen = set;
    }
    return chosen;
}

int khr_cheat_on(int i)
{
    return chosen_now() >> i & 1;
}

void khr_cheat_toggle(int i)
{
    chosen = chosen_now() ^ 1 << i;
    khr_setting_set_int(keys[i], khr_cheat_on(i));
    fprintf(stderr, "khrevita: %s %s\n", keys[i], khr_cheat_on(i) ? "on" : "off");
}

static int tests(void)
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

static int cheats(void)
{
    return tests() | chosen_now();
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

/* EXP won (AwardSlotLevelProgress_0206dfbc, patch) and a munny prize's worth (ApplyRewardByTier_020a7a40, patch) */
int khr_cheat_exp(int amount)
{
    return amount > 0 && (cheats() & CHEAT_EXP) ? amount * 4 : amount;
}

int khr_cheat_munny(int amount)
{
    return amount > 0 && (cheats() & CHEAT_MUNNY) ? amount * 10 : amount;
}

/* An SP prize's worth (ApplyRewardByTier_020a7a40, patch). */
int khr_cheat_sp(int amount)
{
    if (amount <= 0 || !(cheats() & CHEAT_SP))
        return amount;
    return amount * (tests() & CHEAT_SP ? 1000 : 10);
}
