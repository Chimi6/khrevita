/* The hot keys and the buttons (khr_shortcuts.h). Our own code. */
#include "khr_shortcuts.h"

#include <stdio.h>
#include <string.h>

#include "khr_layout.h"
#include "khr_menu.h"
#include "khr_photo.h"
#include "khr_power.h"
#include "khr_runtime.h"

static const char *const names[KHR_ACT_COUNT] = {"none", "swap", "view", "minimap", "fps", "power", "full", "speed",
                                                "filter", "interp", "layout", "menus", "mute", "tree", "photo"};
static const char *const titles[KHR_ACT_COUNT] = {"Nothing",        "Swap screens", "Next view",
                                                  "Minimap",        "FPS counter",  "Power mode", "Full screen", "Speed 2x",
                                                  "Smooth / crisp", "Interpolation", "Layout mode", "Game menus", "Mute sound", "Map / tree", "Photo mode"};
static const char *const keys_of[KHR_FLICK_COUNT] = {"stick_up", "stick_down", "stick_left", "stick_right",
                                                   "select_up", "select_down", "select_left", "select_right"};
static const int defaults[KHR_FLICK_COUNT] = {KHR_ACT_SWAP, KHR_ACT_MINIMAP, KHR_ACT_FULL, KHR_ACT_VIEW,
                                              KHR_ACT_SPEED, KHR_ACT_FPS, KHR_ACT_TREE, KHR_ACT_POWER};
static const unsigned int bits[KHR_FLICK_SELECT] = {KHR_KEY_RS_UP, KHR_KEY_RS_DOWN, KHR_KEY_RS_LEFT, KHR_KEY_RS_RIGHT};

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

/* --- The right stick as the camera --- */
KhrSticks khr_sticks;

#define DPAD (KHR_KEY_UP | KHR_KEY_DOWN | KHR_KEY_LEFT | KHR_KEY_RIGHT)
enum { STICK_REST = 24, STICK_FULL = 116 }; /* of 128: nothing up to the first, everything from the second on */
static int camera_on = -1;    /* the setting; -1: not read yet */
static int stick_hot;         /* this push of the stick is a hot key's (or was under way as a menu closed), not the camera's */
static float turn_x, turn_y;  /* what the stick asks of the camera, -1 to 1 */

int khr_stick_camera_on(void)
{
    if (camera_on < 0)
        camera_on = khr_setting_int("stick_camera", 0) != 0;
    return camera_on;
}

void khr_stick_camera_set(int on)
{
    camera_on = on != 0;
    khr_setting_set_int("stick_camera", camera_on);
}

void khr_stick_camera_rest(void)
{
    stick_hot = 1;
    turn_x = turn_y = 0;
}

void khr_stick_shape(int x, int y, float *fx, float *fy)
{
    const float r = __builtin_sqrtf((float)(x * x + y * y));
    float t, k;
    *fx = *fy = 0;
    if (r <= STICK_REST)
        return;
    t = (r - STICK_REST) / (STICK_FULL - STICK_REST);
    t = t > 1 ? 1 : t;
    k = t * (0.35f + 0.65f * t) / r; /* a small push turns slowly, and the way to full speed is even */
    *fx = (float)x * k;
    *fy = (float)y * k;
}

unsigned int khr_shortcuts_own(unsigned int raw)
{
    static unsigned int pad_last;
    static int pad_hot;
    const int left_out = khr_sticks.lx * khr_sticks.lx + khr_sticks.ly * khr_sticks.ly > 40 * 40;
    const unsigned int pad = raw & DPAD;
    if (!khr_stick_camera_on()) {
        pad_last = pad;
        pad_hot = 0;
        turn_x = turn_y = 0;
        return raw & KHR_KEYS_RS;
    }
    /* what a push is, it is from its start on: a hot key's with Select held, else the camera's, so that neither becomes the other halfway */
    if (khr_sticks.rx * khr_sticks.rx + khr_sticks.ry * khr_sticks.ry <= STICK_REST * STICK_REST)
        stick_hot = (raw & KHR_KEY_SELECT) != 0;
    khr_stick_shape(stick_hot ? 0 : khr_sticks.rx, stick_hot ? 0 : khr_sticks.ry, &turn_x, &turn_y);
    /* the D-pad's: pressed while Select is held. Not the left stick, which gives the same keys: Sora may be walking as Select is pressed */
    if (!pad)
        pad_hot = 0;
    else if (!pad_last && (raw & KHR_KEY_SELECT) && !left_out)
        pad_hot = 1;
    pad_last = pad;
    return (stick_hot ? raw & KHR_KEYS_RS : 0) | (pad_hot ? pad : 0);
}

/* What the game's follow camera asks once a frame of its own, 30 a second (the port patch of Camera_UpdateFollowInput_020c3b5c): `mask` is which
 * ways it turns, as a drag over the touch screen or the D-pad with R held set it (1 the camera up, 2 down, 4 the view right, 8 left, before the
 * game's inverted axes), the steps how far this time, at first the game's own by its speed setting. The stick gives a part of those. 1: it turns. */
static float asked = 1; /* how much of the way up or down the stick asks for (khr_stick_camera_climb) */
int khr_stick_camera(unsigned int *mask, int *turn_step, int *height_step, int *turn_timer)
{
    const float ax = turn_x < 0 ? -turn_x : turn_x, ay = turn_y < 0 ? -turn_y : turn_y;
    asked = 1;
    if (camera_on <= 0 || (ax == 0 && ay == 0))
        return 0;
    /* (a push to one side is never quite level: a tenth of the other way is none) */
    *mask = 0;
    if (ax > 0.1f * ay) {
        *mask |= turn_x > 0 ? 4 : 8;
        *turn_step = (int)((float)*turn_step * ax) + 1;
    }
    if (ay > 0.1f * ax) {
        *mask |= turn_y > 0 ? 1 : 2;
        *height_step = (int)((float)*height_step * ay) + 1;
        asked = ay;
    }
    *turn_timer = 0; /* (the game eases into its own turning as Sora walks sideways: not into this) */
    return 1;
}

/* The aiming view of a finish command (the port patch of UpdateOrbitCameraInput_020c3530): the way to go, x right and y up in 1/4096, as the
 * D-pad gave it, and how far this time. */
void khr_stick_aim(int *x, int *y, int *step)
{
    const float ax = turn_x < 0 ? -turn_x : turn_x, ay = turn_y < 0 ? -turn_y : turn_y;
    if (camera_on <= 0 || (ax == 0 && ay == 0))
        return;
    *x = ax > 0.1f * ay ? (int)(turn_x * 4096.0f) : 0;
    *y = ay > 0.1f * ax ? (int)(turn_y * -4096.0f) : 0;
    *step = (int)((float)*step * (ax > ay ? ax : ay)) + 1;
}

/* Up and down the game adds a tenth of the height to each step: as much of it as of the step. */
int khr_stick_camera_climb(int climb)
{
    return (int)((float)climb * asked);
}

/* As Sora walks the game's camera goes back to its own height (Camera_UpdateManualTurn_020c4668): not from where the stick has put it. */
int khr_stick_camera_height(int games, int now)
{
    return camera_on > 0 ? now : games;
}

int khr_shortcuts_push(unsigned int keys)
{
    static int out; /* pushed, not back in the centre yet */
    int more = keys & KHR_KEY_SELECT ? KHR_FLICK_SELECT : 0;
    int i;
    if (camera_on > 0 && (keys & DPAD)) { /* the stick's own four, on the D-pad */
        keys = keys & KHR_KEY_UP ? KHR_KEY_RS_UP : keys & KHR_KEY_DOWN ? KHR_KEY_RS_DOWN : keys & KHR_KEY_LEFT ? KHR_KEY_RS_LEFT : KHR_KEY_RS_RIGHT;
        more = 0;
    } else if (camera_on > 0) {
        more = KHR_FLICK_SELECT; /* (Select may be let go of first) */
    }
    keys &= KHR_KEYS_RS;
    if (!keys || out) {
        out = keys != 0;
        return KHR_ACT_NONE;
    }
    out = 1;
    for (i = 0; !(keys & bits[i]); i++)
        ;
    return khr_shortcuts_action(i + more);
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

static int tap_left; /* VBlanks */
int khr_shortcuts_tap(int *x, int *y)
{
    if (tap_left <= 0)
        return 0;
    tap_left--;
    *x = 224; /* the middle of TREE and MAP: the same place in the map (ov023), the system sectors' board (ov024) and the tree (ov025) */
    *y = 150;
    return 1;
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
            khr_layout_set_menus((khr_layout_menus() + 1) % KHR_MENUS_COUNT);
            khr_menu_note(khr_layout_menus_title(khr_layout_menus()));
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
    case KHR_ACT_SPEED:
        khr_fast_play_set(!khr_fast_play());
        khr_menu_note(khr_fast_play() ? "Speed 2x" : "Normal speed");
        break;
    case KHR_ACT_FILTER:
        khr_layout_set_smooth(!khr_layout_smooth());
        khr_menu_note(khr_layout_smooth() ? "Filter: Smooth" : "Filter: Crisp");
        break;
    case KHR_ACT_INTERP:
        if (khr_power_native_rate()) {
            khr_menu_note("30 fps in Battery Saver");
            break;
        }
        khr_setting_set_int("interp", !khr_menu_interp());
        khr_menu_note(khr_menu_interp() ? "60 fps interpolation on" : "60 fps interpolation off");
        break;
    case KHR_ACT_LAYOUT:
        khr_layout_set_auto(!khr_layout_auto());
        khr_menu_note(khr_layout_auto() ? "Layout: Auto" : "Layout: Locked");
        break;
    case KHR_ACT_MENUS:
        khr_layout_set_menus((khr_layout_menus() + 1) % KHR_MENUS_COUNT);
        snprintf(s, sizeof s, "Menus: %s", khr_layout_menus_title(khr_layout_menus()));
        khr_menu_note(s);
        break;
    case KHR_ACT_TREE:
        if (khr_layout_kind() != KHR_LAYOUT_OTHER || !(khr_overlay_there(23) || khr_overlay_there(24) || khr_overlay_there(25))) {
            khr_menu_note("No map here");
            break;
        }
        if (!khr_layout_swap() && khr_layout_view() != KHR_VIEW_43SIDE && !(khr_layout_minimap() && khr_layout_bottom())) {
            khr_shortcuts_do(KHR_ACT_MINIMAP); /* out of sight: shown first, as it is */
            break;
        }
        tap_left = 6; /* (no note: the game answers with its sound, and in a talk it does not switch) */
        break;
    case KHR_ACT_PHOTO: khr_photo_request(); break;
    case KHR_ACT_MUTE:
        khr_sound_mute(!khr_sound_muted());
        khr_menu_note(khr_sound_muted() ? "Sound off" : "Sound on");
        break;
    default: break;
    }
}

static int fast_play;
int khr_fast_play(void)
{
    return fast_play;
}

void khr_fast_play_set(int on)
{
    fast_play = on != 0;
}

/* --- The buttons --- */
static const unsigned int button_bit[KHR_BUTTONS] = {KHR_KEY_A, KHR_KEY_B, KHR_KEY_X, KHR_KEY_Y, KHR_KEY_L, KHR_KEY_R};
static const char *const button_titles[KHR_BUTTONS] = {"Circle", "Cross", "Triangle", "Square", "L", "R"};
static const char *const button_keys[KHR_BUTTONS] = {"button_circle", "button_cross", "button_triangle", "button_square", "button_l", "button_r"};
static const unsigned int press_bit[KHR_PRESSES] = {KHR_KEY_A, KHR_KEY_B, KHR_KEY_X, KHR_KEY_Y, KHR_KEY_L, KHR_KEY_R, KHR_KEY_START, KHR_KEY_SELECT, 0};
static const char *const press_names[KHR_PRESSES] = {"a", "b", "x", "y", "l", "r", "start", "select", "none"};
static const char *const press_titles[KHR_PRESSES] = {"A", "B", "X", "Y", "L", "R", "Start", "Select", "Nothing"};
static int press[KHR_BUTTONS] = {-1}; /* (-1: the settings not read yet) */

static void read_buttons(void)
{
    int i, k;
    for (i = KHR_BUTTONS - 1; i >= 0; i--) {
        const char *v = khr_setting(button_keys[i], "");
        press[i] = i; /* the DS's own */
        for (k = 0; k < KHR_PRESSES; k++)
            if (!strcmp(v, press_names[k]))
                press[i] = k;
    }
}

/* Which button confirms: with cross, circle and cross trade what they press. The settings of the two stay as they are. */
static const char *const confirm_names[KHR_CONFIRM_COUNT] = {"circle", "cross"};
static int confirm = -1; /* (-1: not read yet) */

int khr_confirm(void)
{
    if (confirm < 0) {
        const char *v = khr_setting("confirm_button", "");
        int i;
        /* (nothing chosen yet: who swapped the two for every app goes on confirming with cross, as before) */
        confirm = khr_host_buttons_swapped() ? KHR_CONFIRM_CROSS : KHR_CONFIRM_CIRCLE;
        for (i = 0; i < KHR_CONFIRM_COUNT; i++)
            if (!strcmp(v, confirm_names[i]))
                confirm = i;
    }
    return confirm;
}

void khr_confirm_set(int c)
{
    confirm = c;
    khr_setting_set("confirm_button", confirm_names[c]);
}

/* The button whose setting counts for this one. */
static int set_for(int button)
{
    return button < 2 && khr_confirm() == KHR_CONFIRM_CROSS ? 1 - button : button;
}

int khr_buttons_press(int button)
{
    if (press[0] < 0)
        read_buttons();
    return press[set_for(button)];
}

void khr_buttons_set_press(int button, int to)
{
    if (press[0] < 0)
        read_buttons();
    button = set_for(button);
    press[button] = to;
    khr_setting_set(button_keys[button], press_names[to]);
}

int khr_buttons_presser(int to)
{
    int i;
    if (to < KHR_BUTTONS && khr_buttons_press(to) == to)
        return to;
    for (i = 0; i < KHR_BUTTONS && khr_buttons_press(i) != to; i++)
        ;
    return i < KHR_BUTTONS ? i : -1;
}

void khr_buttons_reset(void)
{
    int i;
    if (press[0] < 0)
        read_buttons();
    for (i = 0; i < KHR_BUTTONS; i++)
        if (press[i] != i) {
            press[i] = i;
            khr_setting_set(button_keys[i], press_names[i]);
        }
}

unsigned int khr_buttons_map(unsigned int keys)
{
    unsigned int out = keys;
    int i;
    for (i = 0; i < KHR_BUTTONS; i++)
        out &= ~button_bit[i];
    for (i = 0; i < KHR_BUTTONS; i++)
        if (keys & button_bit[i])
            out |= press_bit[khr_buttons_press(i)];
    return out;
}

const char *khr_buttons_title(int button)
{
    return button_titles[button];
}

const char *khr_buttons_press_title(int p)
{
    return press_titles[p];
}

const char *khr_buttons_missing(void)
{
    int i, k;
    for (k = 0; k < KHR_BUTTONS; k++) {
        for (i = 0; i < KHR_BUTTONS && khr_buttons_press(i) != k; i++)
            ;
        if (i == KHR_BUTTONS)
            return press_titles[k];
    }
    return NULL;
}
