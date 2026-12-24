/* Shortcuts on the right stick (khr_shortcuts.h). Our own code. */
#include "khr_shortcuts.h"

#include <stdio.h>
#include <string.h>

#include "khr_layout.h"
#include "khr_menu.h"
#include "khr_power.h"
#include "khr_runtime.h"

static const char *const names[KHR_ACT_COUNT] = {"none", "swap", "view", "minimap", "fps", "power", "full"};
static const char *const titles[KHR_ACT_COUNT] = {"Nothing",        "Swap screens", "Next view",
                                                  "Minimap on/off", "FPS counter",  "Power mode", "Full screen"};
static const char *const keys_of[KHR_FLICK_COUNT] = {"stick_up", "stick_down", "stick_left", "stick_right"};
static const int defaults[KHR_FLICK_COUNT] = {KHR_ACT_SWAP, KHR_ACT_MINIMAP, KHR_ACT_FULL, KHR_ACT_VIEW};
static const unsigned int bits[KHR_FLICK_COUNT] = {KHR_KEY_RS_UP, KHR_KEY_RS_DOWN, KHR_KEY_RS_LEFT, KHR_KEY_RS_RIGHT};

unsigned int khr_stick_flick(int x, int y, unsigned int *held)
{
    const int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, d2 = x * x + y * y;
    if (d2 < 40 * 40)
        *held = 0;
    else if (!*held && d2 > 88 * 88) { /* a slanted push means neither direction: it waits */
        if (ax * 3 > ay * 4)
            *held = x < 0 ? KHR_KEY_RS_LEFT : KHR_KEY_RS_RIGHT;
        else if (ay * 3 > ax * 4)
            *held = y < 0 ? KHR_KEY_RS_UP : KHR_KEY_RS_DOWN;
    }
    return *held;
}

int khr_shortcuts_push(unsigned int keys)
{
    static int out; /* pushed, not back in the centre yet */
    int i;
    keys &= KHR_KEYS_RS;
    if (!keys || out) {
        out = keys != 0;
        return KHR_ACT_NONE;
    }
    out = 1;
    for (i = 0; !(keys & bits[i]); i++)
        ;
    return khr_shortcuts_action(i);
}

int khr_shortcuts_action(int flick)
{
    const char *v = khr_setting(keys_of[flick], "");
    int i;
    for (i = 0; i < KHR_ACT_COUNT; i++)
        if (!strcmp(v, names[i]))
            return i;
    return defaults[flick];
}

void khr_shortcuts_set_action(int flick, int action)
{
    khr_setting_set(keys_of[flick], names[action]);
}

const char *khr_shortcuts_title(int action)
{
    return titles[action];
}

void khr_shortcuts_do(int action)
{
    char s[48];
    switch (action) {
    case KHR_ACT_SWAP:
        if (khr_layout_kind() == KHR_LAYOUT_MOVIE) {
            khr_menu_note("The other screen is dark");
            break;
        }
        khr_layout_set_swap(!khr_layout_swap());
        if (khr_layout_shows_both())
            khr_menu_note(khr_layout_swap() ? "Screens swapped" : "Screens swapped back");
        else if (khr_layout_swap() && khr_layout_lower_dark())
            khr_menu_note("Bottom screen (dark right now)");
        else
            khr_menu_note(khr_layout_swap() ? "Bottom screen" : "Top screen");
        break;
    case KHR_ACT_FULL:
        if (khr_layout_kind() == KHR_LAYOUT_OTHER) { /* a field: nothing beside or over it */
            const int on = khr_layout_minimap() && khr_layout_bottom();
            if (khr_layout_view() == KHR_VIEW_43SIDE) {
                khr_menu_note("No full screen in this view");
                break;
            }
            khr_layout_set_minimap(!on);
            if (!khr_layout_bottom())
                khr_layout_set_bottom(1);
            khr_menu_note(on ? "Full screen" : "Minimap on");
            break;
        }
        khr_layout_set_full(!khr_layout_full());
        khr_menu_note(khr_layout_full() ? "Full screen" : khr_layout_kind() == KHR_LAYOUT_MOVIE ? "Whole picture" : "Both screens");
        break;
    case KHR_ACT_VIEW:
        if (khr_layout_kind() == KHR_LAYOUT_MENUS) {
            khr_layout_set_full(0);
            khr_layout_set_menus_side(!khr_layout_menus_side());
            khr_menu_note(khr_layout_menus_side() ? "Side by side" : "Big and small");
            break;
        }
        if (khr_layout_kind() == KHR_LAYOUT_MOVIE) {
            khr_shortcuts_do(KHR_ACT_FULL);
            break;
        }
        khr_layout_cycle(1);
        khr_menu_note(khr_layout_view_title(khr_layout_view()));
        break;
    case KHR_ACT_MINIMAP: {
        const int on = !(khr_layout_minimap() && khr_layout_bottom());
        if (khr_layout_view() == KHR_VIEW_43SIDE) { /* the whole bottom screen is there already */
            khr_menu_note("No minimap in this view");
            break;
        }
        khr_layout_set_minimap(on);
        if (on && !khr_layout_bottom())
            khr_layout_set_bottom(1);
        khr_menu_note(on ? "Minimap on" : "Minimap off");
        break;
    }
    case KHR_ACT_FPS: khr_menu_toggle_fps(); break; /* (it shows by itself) */
    case KHR_ACT_POWER:
        khr_power_set_mode((khr_power_mode() + 1) % KHR_POWER_COUNT);
        snprintf(s, sizeof s, "Power: %s", khr_power_title(khr_power_mode()));
        khr_menu_note(s);
        break;
    default: break;
    }
}
