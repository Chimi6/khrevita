/* The right stick's pushes (render/khr_shortcuts.c): one action a push, by the settings; and the stick as the camera. */
#include <stdio.h>
#include <string.h>

#include "khr_runtime.h"
#include "../render/khr_layout.h"
#include "../render/khr_menu.h"
#include "../render/khr_power.h"
#include "../render/khr_shortcuts.h"

static int failed;
#define CHECK(c) ((c) ? (void)0 : (void)(failed++, printf("line %d: %s\n", __LINE__, #c)))

/* the display and its settings, as little of them as it asks for */
static int swap, view, minimap = 1, bottom = 1, both, dark, fps, power;
static char set_key[32], set_value[32], noted[64];
static const char *file_key = "", *file_value; /* one more, as if from the file */
const char *khr_setting(const char *key, const char *otherwise)
{
    return !strcmp(key, set_key) ? set_value : !strcmp(key, file_key) ? file_value : otherwise;
}
void khr_setting_set(const char *key, const char *value)
{
    snprintf(set_key, sizeof set_key, "%s", key);
    snprintf(set_value, sizeof set_value, "%s", value);
}
int khr_layout_swap(void) { return swap; }
void khr_layout_set_swap(int on) { swap = on; }
int khr_layout_shows_both(void) { return both; }
static int kind, side, full;
int khr_layout_kind(void) { return kind; }
int khr_layout_menus(void) { return side; }
void khr_layout_set_menus(int m) { side = m; }
const char *khr_layout_menus_title(int m) { return m == KHR_MENUS_ONE ? "One screen" : m == KHR_MENUS_SIDE ? "Side by side" : "Big and small"; }
int khr_layout_full(void) { return full; }
void khr_layout_set_full(int on) { full = on; }
int khr_layout_lower_dark(void) { return dark; }
int khr_layout_view(void) { return view; }
void khr_layout_cycle(int dir) { view = (view + dir) % KHR_VIEW_COUNT; }
const char *khr_layout_view_title(int v) { return v == KHR_VIEW_43 ? "4:3" : "?"; }
int khr_layout_minimap(void) { return minimap; }
void khr_layout_set_minimap(int on) { minimap = on; }
int khr_layout_bottom(void) { return bottom; }
void khr_layout_set_bottom(int on) { bottom = on; }
void khr_menu_toggle_fps(void) { fps = !fps; }
void khr_menu_note(const char *text) { snprintf(noted, sizeof noted, "%s", text); }
static int smooth, automatic = 1, saver, muted, interp = 1;
int khr_layout_smooth(void) { return smooth; }
void khr_layout_set_smooth(int on) { smooth = on; }
int khr_layout_auto(void) { return automatic; }
void khr_layout_set_auto(int on) { automatic = on; }
int khr_power_native_rate(void) { return saver; }
int khr_menu_interp(void) { return interp; }
static int camera_setting;
void khr_setting_set_int(const char *key, int value)
{
    CHECK(!strcmp(key, "interp") || !strcmp(key, "stick_camera"));
    *(!strcmp(key, "interp") ? &interp : &camera_setting) = value;
}
int khr_setting_int(const char *key, int otherwise) { return !strcmp(key, "stick_camera") ? camera_setting : otherwise; }
int khr_console_confirm_is_cross(void) { return 1; }
static int photos;
void khr_photo_request(void) { photos++; }
/* the game's side of the stick as the camera */
int khr_stick_camera(unsigned int *mask, int *turn_step, int *height_step, int *turn_timer);
int khr_stick_camera_climb(int climb);
int khr_stick_camera_height(int games, int now);
void khr_stick_aim(int *x, int *y, int *step);

/* One VBlank with the right stick there and those keys: the action, as the display asks for it. */
static unsigned int own;
static int vblank(int rx, int ry, unsigned int raw)
{
    static unsigned int held;
    khr_sticks.rx = rx;
    khr_sticks.ry = ry;
    raw |= khr_stick_flick(rx, ry, &held);
    own = khr_shortcuts_own(raw);
    return khr_shortcuts_push(own | (raw & KHR_KEY_SELECT));
}

static int turned(unsigned int *mask, int *x, int *y)
{
    int timer = 7, r;
    *mask = 0x55;
    *x = *y = 0x4cd;
    r = khr_stick_camera(mask, x, y, &timer);
    CHECK(timer == (r ? 0 : 7));
    return r;
}

static void test_camera(void)
{
    unsigned int mask;
    int x, y, x2, y2, limit;
    /* off: everything as without it */
    vblank(0, 0, 0);
    CHECK(vblank(127, 0, 0) == KHR_ACT_VIEW && own == KHR_KEY_RS_RIGHT);
    CHECK(!turned(&mask, &x, &y) && mask == 0x55 && x == 0x4cd && y == 0x4cd);
    CHECK(khr_stick_camera_climb(100) == 100 && khr_stick_camera_height(1, 2) == 1);
    vblank(0, 0, 0);
    CHECK(vblank(0, 0, KHR_KEY_SELECT) == KHR_ACT_NONE && vblank(0, 0, KHR_KEY_SELECT | KHR_KEY_UP) == KHR_ACT_NONE && own == 0);
    vblank(0, 0, 0);
    khr_stick_camera_set(1);
    CHECK(camera_setting == 1);
    /* on: the stick alone turns, no hot key; the game's step at most, less for less */
    CHECK(vblank(127, 0, 0) == KHR_ACT_NONE && own == 0);
    CHECK(turned(&mask, &x, &y) && mask == 4 && x >= 0x4cd && x <= 0x4ce && y == 0x4cd);
    vblank(-70, 0, 0);
    CHECK(turned(&mask, &x2, &y2) && mask == 8 && x2 > 0 && x2 < x / 2);
    vblank(0, -127, 0);
    CHECK(turned(&mask, &x2, &y2) && mask == 2 && y2 >= 0x4cd && khr_stick_camera_climb(100) == 100);
    vblank(0, 70, 0);
    CHECK(turned(&mask, &x2, &y2) && mask == 1 && y2 < 0x4cd / 2 && khr_stick_camera_climb(100) < 50);
    vblank(80, 80, 0);
    CHECK(turned(&mask, &x2, &y2) && mask == 5);
    x2 = y2 = 0;
    limit = 100;
    khr_stick_aim(&x2, &y2, &limit); /* the sight: right and down */
    CHECK(x2 > 0 && y2 == -x2 && limit > 1 && limit < 100);
    vblank(10, -20, 0); /* near the centre: none */
    CHECK(!turned(&mask, &x, &y) && mask == 0x55 && khr_stick_camera_climb(100) == 100);
    x2 = 5;
    khr_stick_aim(&x2, &y2, &limit);
    CHECK(x2 == 5);
    CHECK(khr_stick_camera_height(1, 2) == 2);
    /* Select pressed as it turns: still the camera's, and no hot key until it was let go of */
    vblank(127, 0, 0);
    CHECK(vblank(127, 0, KHR_KEY_SELECT) == KHR_ACT_NONE && own == 0 && turned(&mask, &x, &y));
    /* Select first: the hot key, and no turn, also when Select is let go of before the stick */
    vblank(0, 0, KHR_KEY_SELECT);
    CHECK(vblank(60, 0, KHR_KEY_SELECT) == KHR_ACT_NONE && !turned(&mask, &x, &y));
    CHECK(vblank(0, -127, KHR_KEY_SELECT) == KHR_ACT_SPEED && own == KHR_KEY_RS_UP && !turned(&mask, &x, &y));
    CHECK(vblank(0, -127, 0) == KHR_ACT_NONE && !turned(&mask, &x, &y));
    vblank(0, 0, 0);
    /* the stick's four: Select + D-pad, which the game does not get */
    vblank(0, 0, KHR_KEY_SELECT);
    CHECK(vblank(0, 0, KHR_KEY_SELECT | KHR_KEY_RIGHT) == KHR_ACT_VIEW && own == KHR_KEY_RIGHT);
    CHECK(vblank(0, 0, KHR_KEY_SELECT | KHR_KEY_RIGHT) == KHR_ACT_NONE && own == KHR_KEY_RIGHT);
    CHECK(vblank(0, 0, KHR_KEY_RIGHT) == KHR_ACT_NONE && own == KHR_KEY_RIGHT);
    CHECK(vblank(0, 0, 0) == KHR_ACT_NONE && own == 0);
    /* not as Sora walks, by the D-pad or by the left stick */
    vblank(0, 0, KHR_KEY_UP);
    CHECK(vblank(0, 0, KHR_KEY_UP | KHR_KEY_SELECT) == KHR_ACT_NONE && own == 0);
    vblank(0, 0, KHR_KEY_SELECT);
    khr_sticks.lx = 100;
    CHECK(vblank(0, 0, KHR_KEY_RIGHT | KHR_KEY_SELECT) == KHR_ACT_NONE && own == 0);
    khr_sticks.lx = 0;
    vblank(0, 0, 0);
    /* a stick still held as a menu closes */
    vblank(127, 0, 0);
    khr_stick_camera_rest();
    vblank(127, 0, 0);
    CHECK(!turned(&mask, &x, &y));
    vblank(0, 0, 0);
    vblank(127, 0, 0);
    CHECK(turned(&mask, &x, &y));
    khr_stick_camera_set(0);
    vblank(0, 0, 0);
}

void khr_sound_mute(int on) { muted = on; }
int khr_sound_muted(void) { return muted; }
static int panel;
int khr_overlay_there(int id) { return id == panel; }
int khr_power_mode(void) { return power; }
void khr_power_set_mode(int m) { power = m; }
const char *khr_power_title(int m) { return m == 1 ? "Auto" : "?"; }

int main(void)
{
    unsigned int held = 0;
    int i;
    /* the stick: well out, one direction, until it is back near the centre */
    CHECK(khr_stick_flick(0, 0, &held) == 0 && khr_stick_flick(0, -80, &held) == 0);
    CHECK(khr_stick_flick(5, -120, &held) == KHR_KEY_RS_UP);
    CHECK(khr_stick_flick(120, 0, &held) == KHR_KEY_RS_UP && khr_stick_flick(0, -50, &held) == KHR_KEY_RS_UP);
    CHECK(khr_stick_flick(0, 20, &held) == 0 && khr_stick_flick(0, 60, &held) == 0); /* (the spring's swing back) */
    CHECK(khr_stick_flick(90, 90, &held) == 0); /* slanted: neither */
    CHECK(khr_stick_flick(127, 60, &held) == KHR_KEY_RS_RIGHT);
    held = 0;
    CHECK(khr_stick_flick(-128, -128, &held) == 0 && khr_stick_flick(-128, 0, &held) == KHR_KEY_RS_LEFT);
    held = 0;
    CHECK(khr_stick_flick(0, 127, &held) == KHR_KEY_RS_DOWN);

    /* one push, one action; the game's own buttons are none */
    CHECK(khr_shortcuts_push(KHR_KEY_A | KHR_KEY_UP) == KHR_ACT_NONE);
    CHECK(khr_shortcuts_push(KHR_KEY_A | KHR_KEY_RS_UP) == KHR_ACT_SWAP);
    for (i = 0; i < 100; i++)
        CHECK(khr_shortcuts_push(i & 1 ? KHR_KEY_RS_UP : KHR_KEY_RS_RIGHT) == KHR_ACT_NONE);
    CHECK(khr_shortcuts_push(0) == KHR_ACT_NONE && khr_shortcuts_push(KHR_KEY_RS_RIGHT) == KHR_ACT_VIEW);
    khr_shortcuts_push(0);
    CHECK(khr_shortcuts_push(KHR_KEY_RS_DOWN) == KHR_ACT_MINIMAP);
    khr_shortcuts_push(0);
    CHECK(khr_shortcuts_push(KHR_KEY_RS_LEFT) == KHR_ACT_FULL);
    khr_shortcuts_push(0);
    khr_shortcuts_set_action(KHR_FLICK_LEFT, KHR_ACT_POWER);
    CHECK(!strcmp(set_key, "stick_left") && !strcmp(set_value, "power") && khr_shortcuts_push(KHR_KEY_RS_LEFT) == KHR_ACT_POWER);
    khr_setting_set("stick_left", "something newer");
    CHECK(khr_shortcuts_action(KHR_FLICK_LEFT) == KHR_ACT_FULL);

    /* what they do and say */
    khr_shortcuts_do(KHR_ACT_SWAP);
    CHECK(swap && !strcmp(noted, "Bottom screen"));
    khr_shortcuts_do(KHR_ACT_SWAP);
    CHECK(!swap && !strcmp(noted, "Top screen"));
    both = 1;
    khr_shortcuts_do(KHR_ACT_SWAP);
    CHECK(swap && !strcmp(noted, "Screens swapped"));
    khr_shortcuts_do(KHR_ACT_VIEW);
    CHECK(view == KHR_VIEW_43 && !strcmp(noted, "4:3"));
    khr_shortcuts_do(KHR_ACT_MINIMAP);
    CHECK(!minimap && !strcmp(noted, "Minimap off"));
    bottom = 0;
    khr_shortcuts_do(KHR_ACT_MINIMAP);
    CHECK(minimap && bottom && !strcmp(noted, "Minimap on"));
    view = KHR_VIEW_43SIDE;
    khr_shortcuts_do(KHR_ACT_MINIMAP);
    CHECK(minimap && !strcmp(noted, "No minimap in this view"));
    khr_shortcuts_do(KHR_ACT_FULL);
    CHECK(minimap && !full && !strcmp(noted, "No full screen in this view"));
    view = KHR_VIEW_43;
    khr_shortcuts_do(KHR_ACT_FULL);
    CHECK(!minimap && !full && !strcmp(noted, "Full screen"));
    kind = KHR_LAYOUT_MENUS;
    khr_shortcuts_do(KHR_ACT_FULL);
    CHECK(full && !strcmp(noted, "Full screen"));
    khr_shortcuts_do(KHR_ACT_VIEW);
    CHECK(side == KHR_MENUS_SIDE && !full && view == KHR_VIEW_43 && !strcmp(noted, "Side by side"));
    kind = KHR_LAYOUT_MOVIE;
    khr_shortcuts_do(KHR_ACT_VIEW);
    CHECK(full && !strcmp(noted, "Full screen"));
    khr_shortcuts_do(KHR_ACT_SWAP);
    CHECK(!strcmp(noted, "The other screen is dark"));
    khr_shortcuts_do(KHR_ACT_FPS);
    khr_shortcuts_do(KHR_ACT_POWER);
    CHECK(fps && power == 1 && !strcmp(noted, "Power: Auto"));
    /* the map and the tree: a tap where the field has their button, once the bottom screen shows */
    {
        int x, y, n = 0;
        kind = KHR_LAYOUT_OTHER, view = KHR_VIEW_43, swap = 0, minimap = 0;
        khr_shortcuts_do(KHR_ACT_TREE);
        CHECK(!khr_shortcuts_tap(&x, &y) && !strcmp(noted, "No map here"));
        panel = 23;
        khr_shortcuts_do(KHR_ACT_TREE);
        CHECK(minimap && !khr_shortcuts_tap(&x, &y));
        khr_shortcuts_do(KHR_ACT_TREE);
        while (khr_shortcuts_tap(&x, &y))
            CHECK(x == 224 && y == 150 && ++n < 100);
        CHECK(n == 6);
        kind = KHR_LAYOUT_MENUS;
        khr_shortcuts_do(KHR_ACT_TREE);
        CHECK(!khr_shortcuts_tap(&x, &y));
        kind = KHR_LAYOUT_MOVIE;
    }
    /* with Select held: four more */
    khr_shortcuts_push(0);
    CHECK(khr_shortcuts_push(KHR_KEY_SELECT) == KHR_ACT_NONE && khr_shortcuts_push(KHR_KEY_SELECT | KHR_KEY_RS_UP) == KHR_ACT_SPEED);
    CHECK(khr_shortcuts_push(KHR_KEY_RS_UP) == KHR_ACT_NONE);
    khr_shortcuts_push(0);
    CHECK(khr_shortcuts_push(KHR_KEY_RS_UP) == KHR_ACT_SWAP);
    khr_shortcuts_set_action(KHR_FLICK_SELECT + KHR_FLICK_LEFT, KHR_ACT_VIEW);
    CHECK(!strcmp(set_key, "select_left") && khr_shortcuts_action(KHR_FLICK_SELECT + KHR_FLICK_LEFT) == KHR_ACT_VIEW);
    CHECK(khr_shortcuts_action(KHR_FLICK_LEFT) == KHR_ACT_FULL);
    khr_shortcuts_do(KHR_ACT_SPEED);
    CHECK(khr_fast_play() && !strcmp(noted, "Speed 2x"));
    khr_shortcuts_do(KHR_ACT_SPEED);
    CHECK(!khr_fast_play() && !strcmp(noted, "Normal speed"));
    for (i = 0; i < KHR_ACT_COUNT; i++) {
        CHECK(khr_shortcuts_title(i) != NULL);
        khr_shortcuts_set_action(KHR_FLICK_UP, i); /* kept by its name */
        CHECK(khr_shortcuts_action(KHR_FLICK_UP) == i);
    }
    khr_shortcuts_do(KHR_ACT_FILTER);
    CHECK(smooth && !strcmp(noted, "Filter: Smooth"));
    khr_shortcuts_do(KHR_ACT_FILTER);
    CHECK(!smooth && !strcmp(noted, "Filter: Crisp"));
    khr_shortcuts_do(KHR_ACT_INTERP);
    CHECK(!interp && !strcmp(noted, "60 fps interpolation off"));
    saver = 1;
    khr_shortcuts_do(KHR_ACT_INTERP);
    CHECK(!interp && !strcmp(noted, "30 fps in Battery Saver"));
    khr_shortcuts_do(KHR_ACT_LAYOUT);
    CHECK(!automatic && !strcmp(noted, "Layout: Locked"));
    i = side;
    khr_shortcuts_do(KHR_ACT_MENUS);
    CHECK(side == (i + 1) % KHR_MENUS_COUNT && !strncmp(noted, "Menus: ", 7));
    khr_shortcuts_do(KHR_ACT_MUTE);
    CHECK(muted && !strcmp(noted, "Sound off"));
    khr_shortcuts_do(KHR_ACT_MUTE);
    CHECK(!muted && !strcmp(noted, "Sound on"));

    khr_shortcuts_do(KHR_ACT_PHOTO);
    CHECK(photos == 1);

    khr_setting_set("nothing", "");
    test_camera();

    /* the buttons: L from the file as Start, the others the DS's own */
    file_key = "button_l", file_value = "start";
    CHECK(khr_buttons_map(KHR_KEY_L) == KHR_KEY_START && khr_buttons_map(KHR_KEY_A | KHR_KEY_UP | KHR_KEY_R) == (KHR_KEY_A | KHR_KEY_UP | KHR_KEY_R));
    CHECK(khr_buttons_missing() && !strcmp(khr_buttons_missing(), "L"));
    khr_buttons_set_press(0, 1); /* circle and cross the other way round */
    CHECK(!strcmp(set_key, "button_circle") && !strcmp(set_value, "b"));
    khr_buttons_set_press(1, 0);
    CHECK(khr_buttons_map(KHR_KEY_A) == KHR_KEY_B && khr_buttons_map(KHR_KEY_B) == KHR_KEY_A);
    CHECK(khr_buttons_map(KHR_KEY_A | KHR_KEY_B) == (KHR_KEY_A | KHR_KEY_B));
    khr_buttons_set_press(5, KHR_PRESSES - 1);
    CHECK(khr_buttons_map(KHR_KEY_R | KHR_KEY_START | KHR_KEY_RS_UP) == (KHR_KEY_START | KHR_KEY_RS_UP));
    khr_buttons_reset();
    CHECK(khr_buttons_missing() == NULL && khr_buttons_map(0xffffu) == 0xffffu);
    for (i = 0; i < KHR_BUTTONS; i++)
        CHECK(khr_buttons_map(1u << i) == 1u << i && khr_buttons_press(i) == i);
    printf(failed ? "shortcuts_test: %d failed\n" : "shortcuts_test: ok\n", failed);
    return failed != 0;
}
