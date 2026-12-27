/* The port's own settings menu (khr_menu.h; the design in docs/port/layouts.md "Settings menu"). Start and
 * Select together open it on the Vita (F2 on Linux); the game waits, its picture behind the menu, which shows
 * display changes as they are made. Pages: the main one (Resume, Display, Overlays, Sound, Performance, Mods, Quit
 * game), Display with Overlays (with the minimap box moved over the picture), Controls (hot keys, buttons), Sound (volumes), Performance,
 * Extras (with the save's backups), Mods (each on or off; what a change waits for) and the questions before quitting, restarting and going
 * back to a backup. The
 * menu is drawn in software into a 960x544 picture of its own (fonts: render/khr_font.h, from Noto Sans),
 * sent to a texture when it changes and laid over the presented picture; the same picture goes over the
 * software one-screen view in dumps. Also the fps counter (khr_menu_set_fps) and
 * the shortcuts' notes (khr_menu_note). Our own code. */
#include "khr_menu.h"

#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_font.h"
#include "khr_icons.h"
#include "khr_layout.h"
#include "../mods/khr_mods.h"
#include "khr_photo.h"
#include "khr_power.h"
#include "khr_runtime.h"
#include "../runtime/khr_online.h"
#include "../runtime/khr_saves.h"
#include "khr_shortcuts.h"

#define CW 960
#define CH 544

/* --- Pages and items ---------------------------------------------------------------------------------- */

enum { PAGE_MAIN, PAGE_DISPLAY, PAGE_OVERLAYS, PAGE_PERF, PAGE_QUIT, PAGE_MOVE, PAGE_SOUND, PAGE_MODS, PAGE_RESTART,
       PAGE_SHORTCUTS, PAGE_EXTRAS, PAGE_CONTROLS, PAGE_BUTTONS, PAGE_SAVES, PAGE_GO_BACK, PAGE_CHEATS, PAGE_HUD, PAGE_ONLINE, PAGE_COUNT };

enum {
    IT_RESUME, IT_DISPLAY, IT_CONTROLS, IT_OVERLAYS, IT_SOUND, IT_PERF, IT_EXTRAS, IT_MODS, IT_QUIT, /* main */
    IT_NAME, IT_MESSAGE, IT_LETTERS, IT_TAG_WIFI, IT_ONLINE, IT_SPEED, IT_PHOTO, IT_SAVES, /* extras */
    IT_TAG_ONLINE, IT_SERVER, IT_ROOM, IT_FORGET, IT_TRUST,               /* Tag Mode online */
    IT_SHORTCUTS, IT_BUTTONS, IT_STICK_CAMERA, IT_CONFIRM, IT_ICONS,      /* controls */
    IT_BUTTON, IT_BUTTON_LAST = IT_BUTTON + KHR_BUTTONS - 1, IT_BUTTONS_RESET, /* buttons */
    IT_NO_SAVES, IT_SAVE, IT_SAVE_LAST = IT_SAVE + KHR_SAVES - 1,         /* save backups */
    IT_KEEP, IT_GO_BACK,                                                  /* going back to one */
    IT_MODE, IT_VIEW, IT_FILTER, IT_SWAP, IT_MENUS, IT_HUDS, /* display */
    IT_HUD, IT_HUD_SIZE, IT_TALK_SIZE,                                    /* HUD and text */
    IT_STICK, IT_STICK_LAST = IT_STICK + KHR_FLICK_COUNT - 1,             /* hot keys: a direction each */
    IT_MINIMAP, IT_MOVE, IT_RESET,                                        /* overlays */
    IT_POWER, IT_INTERP, IT_FPS,                                                 /* performance */
    IT_NO, IT_YES,                                                        /* quit */
    IT_VOLUME, IT_VOLUME_MUSIC, IT_VOLUME_SFX,                            /* sound */
    IT_STAY, IT_AGAIN,                                                    /* restart */
    IT_CHEAT, IT_CHEAT_LAST = IT_CHEAT + KHR_CHEATS - 1,                  /* cheats */
    IT_CHEATS, IT_NO_MODS, IT_RESTART, IT_MOD,                                       /* mods: IT_MOD + n, the last */
};

#define ROWS 8 /* the most rows a page shows (the Mods page scrolls, at seven) */
static const int page_items[PAGE_COUNT][ROWS + 1] = {
    {IT_RESUME, IT_DISPLAY, IT_CONTROLS, IT_SOUND, IT_PERF, IT_EXTRAS, IT_MODS, IT_QUIT, -1},
    {IT_MODE, IT_VIEW, IT_HUDS, IT_OVERLAYS, IT_MENUS, IT_SWAP, IT_FILTER, -1},
    {IT_MINIMAP, IT_MOVE, IT_RESET, -1},
    {IT_POWER, IT_INTERP, IT_FPS, -1},
    {IT_NO, IT_YES, -1},
    {-1},
    {IT_VOLUME, IT_VOLUME_MUSIC, IT_VOLUME_SFX, -1},
    {IT_CHEATS, IT_NO_MODS, -1}, /* or the mods there are, and the restart when one waits for it: item_at */
    {IT_STAY, IT_AGAIN, -1},
    {IT_STICK + KHR_FLICK_UP, IT_STICK + KHR_FLICK_DOWN, IT_STICK + KHR_FLICK_LEFT, IT_STICK + KHR_FLICK_RIGHT,
     IT_STICK + KHR_FLICK_SELECT + KHR_FLICK_UP, IT_STICK + KHR_FLICK_SELECT + KHR_FLICK_DOWN, IT_STICK + KHR_FLICK_SELECT + KHR_FLICK_LEFT,
     IT_STICK + KHR_FLICK_SELECT + KHR_FLICK_RIGHT, -1},
    {IT_NAME, IT_MESSAGE, IT_LETTERS, IT_TAG_WIFI, IT_ONLINE, IT_SPEED, IT_PHOTO, IT_SAVES, -1},
    {IT_STICK_CAMERA, IT_SHORTCUTS, IT_BUTTONS, IT_CONFIRM, IT_ICONS, -1},
    {IT_BUTTON, IT_BUTTON + 1, IT_BUTTON + 2, IT_BUTTON + 3, IT_BUTTON + 4, IT_BUTTON + 5, IT_BUTTONS_RESET, -1},
    {IT_NO_SAVES, -1}, /* or the backups there are: item_at */
    {IT_KEEP, IT_GO_BACK, -1},
    {IT_CHEAT, IT_CHEAT + 1, IT_CHEAT + 2, IT_CHEAT + 3, IT_CHEAT + 4, IT_CHEAT + 5, -1},
    {IT_HUD, IT_HUD_SIZE, IT_TALK_SIZE, -1},
    {IT_TAG_ONLINE, IT_SERVER, IT_ROOM, IT_FORGET, IT_TRUST, -1},
};
static const char *const page_titles[PAGE_COUNT] = {"Settings", "Display", "Minimap", "Performance", "Quit game",
                                                    "Move minimap", "Sound", "Mods", "Restart", "Hot keys", "Extras", "Controls", "Buttons",
                                                    "Save backups", "Go back", "Cheats", "HUD and text", "Tag Mode online"};

static volatile int active;
static int page, sel[PAGE_COUNT], quit_now;
static volatile unsigned int version = 1; /* moves on whenever what is shown changes */

/* A shortcut's note, until that VBlank */
static char note[40];
static unsigned long note_until;
static volatile unsigned int note_version;

/* The Avatar Menu's Tag Mode with nobody near (runtime/khr_shared.c): seconds a letter, 0 the DS's own odds */
enum { LETTERS = 3 };
static const int letters_seconds[LETTERS] = {0, 300, 60};
static int letters_choice(void)
{
    const int s = khr_tag_letters();
    return s <= 0 ? 0 : s > 90 ? 1 : 2;
}

/* The text being typed, and for which item; what was wrong with the last one. */
static int typing;
static char typed[KHR_TEXT_MAX];
static const char *typing_trouble;

int khr_menu_typing(void)
{
    return typing != 0;
}

/* What can be typed: the setting, the row's name, the keyboard's title and the most letters */
static const struct {
    int item, most;
    const char *key, *label, *title;
} lines[] = {{IT_SERVER, 95, "tag_server", "Server", "Server address"},
             {IT_ROOM, 63, "tag_password", "Password", "Room password"},
             {IT_NAME, KHR_OWNER_NAME, "player_name", "Avatar name", "Avatar name"},
             {IT_MESSAGE, KHR_OWNER_MESSAGE, "player_message", "Avatar note", "Avatar note"}};

static int line_of(int item) /* -1: nothing to type there */
{
    int i;
    for (i = 0; i < (int)(sizeof lines / sizeof *lines); i++)
        if (lines[i].item == item)
            return i;
    return -1;
}

static void type(int item)
{
    const int l = line_of(item);
    const char *was = khr_setting(lines[l].key, "");
    size_t n = 0;
    typing = item;
    typing_trouble = NULL;
    for (; *was && n < (size_t)lines[l].most; was++) /* (settings.txt may have letters that the keyboard does not give) */
        if (*was >= 32 && *was < 127)
            typed[n++] = *was;
    typed[n] = 0;
    khr_host_text_start(lines[l].title, typed, lines[l].most, item == IT_SERVER);
}

void khr_menu_step(void)
{
    static char now[KHR_TEXT_MAX];
    int state;
    if (!typing)
        return;
    state = khr_host_text(now);
    if (strcmp(now, typed) != 0) {
        snprintf(typed, sizeof typed, "%s", now);
        version++;
    }
    if (state == KHR_TEXT_TYPING)
        return;
    if (state == KHR_TEXT_DONE && typing == IT_SERVER && !khr_online_set_server(typed))
        typing_trouble = "That is no address. Like example.org, or 203.0.113.7:27260.";
    if (state == KHR_TEXT_DONE && typing == IT_ROOM)
        khr_online_set_password(typed);
    if (state == KHR_TEXT_DONE && (typing == IT_NAME || typing == IT_MESSAGE)) {
        khr_setting_set(lines[line_of(typing)].key, typed);
        khr_owner_changed();
    }
    if (state == KHR_TEXT_FAILED)
        typing_trouble = "The keyboard did not open. Set it in settings.txt instead.";
    memset(typed, 0, sizeof typed);
    memset(now, 0, sizeof now);
    typing = 0;
    version++;
}

static int minimap_on(void)
{
    return khr_layout_minimap() && khr_layout_bottom();
}

static int text_width(const KhrFont *f, const char *s);
#define PANEL_W 452

static int is_question(int p)
{
    return p == PAGE_QUIT || p == PAGE_RESTART || p == PAGE_GO_BACK;
}

static int item_count(int p)
{
    int n = 0;
    if (p == PAGE_SAVES && khr_saves_count())
        return khr_saves_count();
    if (p == PAGE_MODS && khr_mods_count())
        return 1 + khr_mods_count() + khr_mods_restart();
    while (page_items[p][n] >= 0)
        n++;
    return n;
}

static int item_at(int p, int i)
{
    if (p == PAGE_SAVES && khr_saves_count())
        return IT_SAVE + i;
    if (p == PAGE_MODS && khr_mods_count())
        return i == 0 ? IT_CHEATS : i <= khr_mods_count() ? IT_MOD + i - 1 : IT_RESTART;
    return page_items[p][i];
}

static int interp_setting(void)
{
    return khr_setting_int("interp", 1) != 0;
}

/* The fps counter: off or in a corner (an older file's 1, "on", is the top right). */
enum { FPS_OFF, FPS_TOP_RIGHT, FPS_TOP_LEFT, FPS_BOTTOM_RIGHT, FPS_BOTTOM_LEFT, FPS_COUNT };
static const char *const fps_titles[FPS_COUNT] = {"Off", "Top right", "Top left", "Bottom right", "Bottom left"};

static int fps_setting(void)
{
    const int v = khr_setting_int("fps", 0);
    return v >= 0 && v < FPS_COUNT ? v : FPS_OFF;
}

void khr_menu_toggle_fps(void)
{
    static int corner = FPS_TOP_RIGHT;
    const int now = fps_setting();
    if (now != FPS_OFF)
        corner = now;
    khr_setting_set_int("fps", now != FPS_OFF ? FPS_OFF : corner);
    version++;
}

int khr_menu_interp(void)
{
    return interp_setting();
}

/* Which button confirms on the console (cross in America and Europe, circle in Japan), or KHR_CONFIRM=cross|circle. */
static int console_confirm_is_cross(void)
{
    static int cross = -1;
    if (cross < 0) {
        const char *env = getenv("KHR_CONFIRM");
        cross = env ? !strcmp(env, "cross") : khr_host_confirm_is_cross();
    }
    return cross;
}

/* In this menu: as on the console, unless cross was chosen for the game. (Circle is what the game has at first: it says nothing of the menu.) */
int khr_menu_confirm_is_cross(void)
{
    return khr_confirm() == KHR_CONFIRM_CROSS || console_confirm_is_cross();
}

int khr_menu_active(void)
{
    return active;
}

void khr_menu_open(void)
{
    active = 1;
    note_until = 0;
    page = PAGE_MAIN;
    memset(sel, 0, sizeof sel);
    version++;
    fprintf(stderr, "khrevita: settings menu open (frame %lu)\n", khr_frame_number());
}

static void close_menu(void)
{
    active = 0;
    khr_layout_preview_field(0);
    version++;
    khr_mods_apply();
    khr_icons_changed(); /* (a mod's pictures come before ours) */
    fprintf(stderr, "khrevita: settings menu closed\n");
}

int khr_menu_quit_chosen(void)
{
    return quit_now;
}

static void go(int p)
{
    typing_trouble = NULL;
    if (p == PAGE_MODS && page == PAGE_MAIN)
        khr_mods_look();
    if (p == PAGE_SAVES && page == PAGE_EXTRAS) {
        khr_backup_look();
        sel[p] = 0;
    }
    page = p;
    khr_layout_preview_field(p == PAGE_MOVE || p == PAGE_OVERLAYS);
    if (is_question(p))
        sel[p] = 0; /* No first */
}

/* the settings.txt key of a volume item (0-100, in steps of 10; runtime/khr_sound.c reads them) */
static const char *volume_key(int item)
{
    return item == IT_VOLUME ? "volume" : item == IT_VOLUME_MUSIC ? "volume_music" : "volume_sfx";
}

/* an item's value changed by `dir` (+1 / -1); 0 when it has none */
static int change(int item, int dir)
{
    if (item >= IT_MOD) {
        khr_mods_toggle(item - IT_MOD);
        return 1;
    }
    if (item >= IT_CHEAT && item <= IT_CHEAT_LAST) {
        khr_cheat_toggle(item - IT_CHEAT);
        return 1;
    }
    if (item >= IT_STICK && item <= IT_STICK_LAST) {
        const int i = item - IT_STICK;
        khr_shortcuts_set_action(i, (khr_shortcuts_action(i) + KHR_ACT_COUNT + dir) % KHR_ACT_COUNT);
        return 1;
    }
    if (item >= IT_BUTTON && item <= IT_BUTTON_LAST) {
        const int i = item - IT_BUTTON;
        khr_buttons_set_press(i, (khr_buttons_press(i) + KHR_PRESSES + dir) % KHR_PRESSES);
        return 1;
    }
    switch (item) {
    case IT_STICK_CAMERA: khr_stick_camera_set(!khr_stick_camera_on()); return 1;
    case IT_CONFIRM: khr_confirm_set((khr_confirm() + KHR_CONFIRM_COUNT + dir) % KHR_CONFIRM_COUNT); return 1;
    case IT_ICONS: khr_icons_set(!khr_icons_on()); return 1;
    case IT_SPEED: khr_fast_play_set(!khr_fast_play()); return 1;
    case IT_MODE: khr_layout_set_auto(!khr_layout_auto()); return 1;
    case IT_VIEW: khr_layout_set_view((khr_layout_view() + KHR_VIEW_COUNT + dir) % KHR_VIEW_COUNT); return 1;
    case IT_LETTERS: {
        const int now = letters_choice();
        khr_setting_set_int("tag_letters", letters_seconds[(now + LETTERS + dir) % LETTERS]);
        return 1;
    }
    case IT_TAG_WIFI: khr_setting_set_int("tag_wifi", !khr_tag_wifi()); return 1;
    case IT_TAG_ONLINE: khr_setting_set_int("tag_online", !khr_setting_int("tag_online", 0)); return 1;
    case IT_FILTER: khr_layout_set_smooth(!khr_layout_smooth()); return 1;
    case IT_HUD: khr_layout_set_hud_edges(!khr_layout_hud_edges()); return 1;
    case IT_HUD_SIZE:
        if (khr_layout_view() != KHR_VIEW_WIDE || !khr_layout_hud_edges())
            return 0;
        khr_layout_set_hud_size((khr_layout_hud_size() + 3 + dir) % 3);
        return 1;
    case IT_TALK_SIZE: khr_layout_set_talk_size(!khr_layout_talk_size()); return 1;
    case IT_SWAP: khr_layout_set_sides(!khr_layout_sides()); return 1;
    case IT_MENUS: khr_layout_set_menus((khr_layout_menus() + KHR_MENUS_COUNT + dir) % KHR_MENUS_COUNT); return 1;
    case IT_MINIMAP: {
        /* always, but in talks, never */
        const int now = !minimap_on() ? 2 : khr_layout_talk_hides() ? 1 : 0, next = (now + 3 + (dir < 0 ? -1 : 1)) % 3, on = next != 2;
        if (khr_layout_view() == KHR_VIEW_43SIDE)
            return 0;
        khr_layout_set_minimap(on);
        if (on)
            khr_layout_set_talk_hides(next == 1);
        if (on)
            khr_layout_set_bottom(1);
        return 1;
    }
    case IT_POWER: khr_power_set_mode((khr_power_mode() + KHR_POWER_COUNT + dir) % KHR_POWER_COUNT); return 1;
    case IT_INTERP:
        if (khr_power_native_rate())
            return 0;
        khr_setting_set_int("interp", !interp_setting());
        return 1;
    case IT_FPS: khr_setting_set_int("fps", (fps_setting() + FPS_COUNT + dir) % FPS_COUNT); return 1;
    case IT_VOLUME:
    case IT_VOLUME_MUSIC:
    case IT_VOLUME_SFX: {
        const char *key = volume_key(item);
        int v = khr_setting_int(key, 100) + dir * 10;
        khr_setting_set_int(key, v < 0 ? 0 : v > 100 ? 100 : v);
        khr_sound_volumes();
        return 1;
    }
    default: return 0;
    }
}

static void select_item(int item)
{
    if (item >= IT_SAVE && item <= IT_SAVE_LAST) {
        go(PAGE_GO_BACK);
        return;
    }
    switch (item) {
    case IT_CONTROLS: go(PAGE_CONTROLS); break;
    case IT_BUTTONS: go(PAGE_BUTTONS); break;
    case IT_BUTTONS_RESET: khr_buttons_reset(); break;
    case IT_SAVES: go(PAGE_SAVES); break;
    case IT_ONLINE: go(PAGE_ONLINE); break;
    case IT_SERVER:
    case IT_ROOM:
    case IT_NAME:
    case IT_MESSAGE: type(item); break;
    case IT_FORGET: khr_online_forget(); break;
    case IT_TRUST: khr_online_accept(); break;
    case IT_KEEP: go(PAGE_SAVES); break;
    case IT_GO_BACK:
        if (khr_backup_go_back(sel[PAGE_SAVES]))
            quit_now = 2; /* the game reads its save at the start only */
        else
            go(PAGE_SAVES);
        break;
    case IT_RESUME: close_menu(); break;
    case IT_PHOTO:
        close_menu();
        khr_photo_request();
        break;
    case IT_DISPLAY: go(PAGE_DISPLAY); break;
    case IT_SHORTCUTS: go(PAGE_SHORTCUTS); break;
    case IT_OVERLAYS: go(PAGE_OVERLAYS); break;
    case IT_HUDS: go(PAGE_HUD); break;
    case IT_SOUND: go(PAGE_SOUND); break;
    case IT_PERF: go(PAGE_PERF); break;
    case IT_EXTRAS: go(PAGE_EXTRAS); break;
    case IT_MODS: go(PAGE_MODS); break;
    case IT_CHEATS: go(PAGE_CHEATS); break;
    case IT_QUIT: go(PAGE_QUIT); break;
    case IT_MOVE:
        if (khr_layout_minimap() && khr_layout_bottom())
            go(PAGE_MOVE);
        break;
    case IT_RESET: khr_layout_overlay_reset(); break;
    case IT_NO: go(PAGE_MAIN); break;
    case IT_RESTART: go(PAGE_RESTART); break;
    case IT_STAY: go(PAGE_MODS); break;
    case IT_AGAIN:
        quit_now = 2;
        fprintf(stderr, "khrevita: restart chosen in the settings menu\n");
        break;
    case IT_YES:
        quit_now = 1;
        fprintf(stderr, "khrevita: quit chosen in the settings menu\n");
        break;
    default: change(item, 1); break;
    }
}

static void back(void)
{
    if (page == PAGE_MAIN)
        close_menu();
    else if (page == PAGE_MOVE)
        go(PAGE_OVERLAYS);
    else if (page == PAGE_RESTART || page == PAGE_CHEATS)
        go(PAGE_MODS);
    else if (page == PAGE_OVERLAYS || page == PAGE_HUD)
        go(PAGE_DISPLAY);
    else if (page == PAGE_SHORTCUTS || page == PAGE_BUTTONS)
        go(PAGE_CONTROLS);
    else if (page == PAGE_SAVES || page == PAGE_ONLINE)
        go(PAGE_EXTRAS);
    else if (page == PAGE_GO_BACK)
        go(PAGE_SAVES);
    else {
        static const int parent_item[PAGE_COUNT] = {[PAGE_DISPLAY] = 1, [PAGE_CONTROLS] = 2, [PAGE_SOUND] = 3, [PAGE_PERF] = 4, [PAGE_EXTRAS] = 5,
                                                    [PAGE_MODS] = 6, [PAGE_QUIT] = 7};
        sel[PAGE_MAIN] = parent_item[page];
        go(PAGE_MAIN);
    }
}

void khr_menu_keys(unsigned int pressed)
{
    const int n = item_count(page);
    pressed &= ~KHR_KEYS_RS;
    if (!active || !pressed || typing)
        return;
    typing_trouble = NULL;
    if (pressed & KHR_KEY_START) {
        close_menu();
        return;
    }
    if (page == PAGE_MOVE) {
        /* the D-pad moves the box over the live picture, 8 dots a press (with L or R held: 2) */
        const int step = 8;
        if (pressed & KHR_KEY_LEFT)
            khr_layout_overlay_move(-step, 0);
        if (pressed & KHR_KEY_RIGHT)
            khr_layout_overlay_move(step, 0);
        if (pressed & KHR_KEY_UP)
            khr_layout_overlay_move(0, -step);
        if (pressed & KHR_KEY_DOWN)
            khr_layout_overlay_move(0, step);
        if (pressed & (KHR_KEY_A | KHR_KEY_B))
            go(PAGE_OVERLAYS);
        version++;
        return;
    }
    if ((pressed & KHR_KEY_UP) && n)
        sel[page] = (sel[page] + n - 1) % n;
    if ((pressed & KHR_KEY_DOWN) && n)
        sel[page] = (sel[page] + 1) % n;
    if (n && (pressed & (KHR_KEY_LEFT | KHR_KEY_RIGHT))) {
        if (is_question(page))
            sel[page] = 1 - sel[page];
        else
            change(item_at(page, sel[page]), pressed & KHR_KEY_LEFT ? -1 : 1);
    }
    if (pressed & KHR_KEY_A) {
        if (n)
            select_item(item_at(page, sel[page]));
    } else if (pressed & KHR_KEY_B) {
        back();
    }
    version++;
}

/* the label, value (NULL: none; a page arrow for the main page's entries) and one-line description */
static void item_text(int item, const char **label, const char **value, const char **desc, int *greyed)
{
    static char buf[64];
    const int v = khr_layout_view();
    *value = NULL;
    *greyed = 0;
    if (item >= IT_MOD) {
        *label = khr_mods_name(item - IT_MOD);
        *value = khr_mods_on(item - IT_MOD) ? "On" : "Off";
        *desc = khr_mods_info(item - IT_MOD);
        return;
    }
    if (item >= IT_CHEAT && item <= IT_CHEAT_LAST) {
        static const char *const cheats[KHR_CHEATS][2] = {
            {"No damage", "Hits still knock you about, but take no HP."},
            {"Strong attacks", "Your attacks do 50 times the damage."},
            {"Fast clock gauge", "Every hit you land fills the clock gauge."},
            {"Extra SP", "SP prizes in System Sectors are worth ten times as much."},
            {"EXP x4", "Every enemy gives four times the EXP."},
            {"Munny x10", "Munny you pick up is worth ten times as much."}};
        *label = cheats[item - IT_CHEAT][0];
        *value = khr_cheat_on(item - IT_CHEAT) ? "On" : "Off";
        *desc = cheats[item - IT_CHEAT][1];
        return;
    }
    if (item >= IT_STICK && item <= IT_STICK_LAST) {
        static const char *const labels[KHR_FLICK_COUNT] = {"Right stick up", "Right stick down", "Right stick left",
                                                            "Right stick right", "Select + up", "Select + down",
                                                            "Select + left", "Select + right"};
        static const char *const with_camera[KHR_FLICK_COUNT] = {"Select + pad up", "Select + pad down", "Select + pad left",
                                                                 "Select + pad right", "Select + stick up", "Select + stick down",
                                                                 "Select + stick left", "Select + stick right"};
        static const char *const descs[KHR_ACT_COUNT] = {
            "Does nothing.", "Fields: the bottom screen instead of the top one, and back.",
            "Goes round the field views: Widescreen, 4:3 centred, 4:3 + side screen, Stretch.",
            "Shows or hides the minimap box.", "Shows or hides the FPS counter.",
            "Goes round the power modes: Sharp Auto, Auto, Battery Saver, Max Performance.",
            "One screen alone, without what lies beside or over it.",
            "The game at twice its speed, and back. Films keep theirs.",
            "The filter: softens the DS's pixels, or keeps them crisp.",
            "60 fps interpolation on or off.",
            "Auto shows both screens in menus, Locked keeps the field view everywhere.",
            "The game's menus: one screen, side by side, or one big and one small.",
            "All sound off, and on again. Never stays off for the next start.",
            "Fields: the bottom screen shows the map, or the Overclock tree.",
            "Fields: the game stands still and a free camera looks round."};
        const int a = khr_shortcuts_action(item - IT_STICK);
        *label = (khr_stick_camera_on() ? with_camera : labels)[item - IT_STICK];
        *value = khr_shortcuts_title(a);
        *desc = descs[a];
        return;
    }
    if (item >= IT_BUTTON && item <= IT_BUTTON_LAST) {
        const char *missing = khr_buttons_missing();
        *label = khr_buttons_title(item - IT_BUTTON);
        *value = khr_buttons_press_title(khr_buttons_press(item - IT_BUTTON));
        snprintf(buf, sizeof buf, missing ? "No button presses %s now." : "The DS button it presses in the game.", missing);
        *desc = buf;
        return;
    }
    if (item >= IT_SAVE && item <= IT_SAVE_LAST) {
        *label = khr_saves_title(item - IT_SAVE);
        *desc = "Your save as it was until then. Select to go back to it.";
        return;
    }
    switch (item) {
    case IT_RESUME: *label = "Resume"; *desc = "Back to the game."; break;
    case IT_DISPLAY: *label = "Display"; *desc = "How the two DS screens fill the Vita's screen."; break;
    case IT_HUDS: *label = "HUD and text"; *desc = "Where the commands and health stand, and how large they are."; break;
    case IT_OVERLAYS: *label = "Minimap"; *desc = "The map box over the field: show, hide or move it."; break;
    case IT_EXTRAS: *label = "Extras"; *desc = "Avatar letters, game speed, photo mode and save backups."; break;
    case IT_TAG_WIFI:
        *label = "Tag Mode Wi-Fi";
        *value = khr_tag_wifi() ? "On" : "Off";
        *desc = khr_tag_wifi() ? "Tag Mode swaps avatars with other players on the same Wi-Fi." : "Tag Mode does not use the local network.";
        break;
    case IT_ONLINE: *label = "Tag Mode online"; *desc = "Swap avatars with friends far away, over a server one of you runs."; break;
    case IT_TAG_ONLINE: {
        const int on = khr_setting_int("tag_online", 0) != 0;
        *label = "Online";
        *value = on ? "On" : "Off";
        *desc = !on                     ? "Tag Mode does not use a server."
                : !khr_online_on()      ? "Set the server and the room password first."
                : *khr_online_status() ? khr_online_status()
                                        : "Tag Mode asks the server for other players' avatars.";
        break;
    }
    case IT_SERVER:
    case IT_ROOM:
    case IT_NAME:
    case IT_MESSAGE: {
        const char *set = khr_setting(lines[line_of(item)].key, "");
        const int room = PANEL_W - 32 - 54 - 12;
        size_t from = 0, k;
        *label = lines[line_of(item)].label;
        if (item == IT_NAME && !*set)
            set = "Sora";
        if (typing == item)
            snprintf(buf, sizeof buf, "%.61s_", strlen(typed) > 60 ? typed + strlen(typed) - 60 : typed);
        else if (item == IT_ROOM || !*set)
            snprintf(buf, sizeof buf, "%s", *set ? "Set" : "Not set");
        else {
            for (k = 0; *set && k + 1 < sizeof buf; set++)
                if ((*set & 0xc0) != 0x80) /* one '?' for each letter the font has not */
                    buf[k++] = *set >= 32 && *set < 127 ? *set : '?';
            buf[k] = 0;
        }
        while (buf[from] && text_width(&khr_font_item, buf + from) > room - text_width(&khr_font_item, *label))
            from++;
        if (from) /* a long one: its end, behind two dots */
            buf[from] = buf[from + 1] = '.';
        *value = buf + from;
        *desc = typing == item ? "Type it, then Enter. Escape: leave it as it was."
                : typing_trouble ? typing_trouble
                : item == IT_SERVER ? "The address the server's host gave you: a name or numbers."
                : item == IT_ROOM   ? "The room password the server's host gave you."
                : item == IT_NAME   ? "The name others see on your avatar. Shows the next time you open the Avatar Menu."
                                    : "What your avatar says to players you meet. Shows the next time you open the Avatar Menu.";
        break;
    }
    case IT_FORGET:
        *label = "Delete my card";
        *greyed = !*khr_setting("tag_server", "");
        *value = khr_online_forgetting() ? "Under way" : NULL;
        *desc = khr_online_forgetting() ? "The server is asked as you play on, until it has done it." : "Takes your avatar off the server, and turns this off.";
        break;
    case IT_TRUST:
        *label = "Trust the server anew";
        *greyed = !khr_online_is_another();
        *desc = *greyed ? "Only for when the server says it is another one than before." : "Only if its host told you that the server was set up anew.";
        break;
    case IT_LETTERS:
        *label = "Avatar letters";
        *value = letters_choice() == 0 ? "Original" : letters_choice() == 1 ? "Faster" : "Fast";
        *desc = letters_choice() == 0 ? "Tag Mode alone: a letter about every 40 minutes, as on a DS."
                : letters_choice() == 1 ? "Tag Mode finds a letter about every 5 minutes."
                                        : "Tag Mode finds a letter about every minute.";
        break;
    case IT_SOUND: *label = "Sound"; *desc = "The volume of everything, of the music and of the effects."; break;
    case IT_PERF: *label = "Performance"; *desc = "Battery use, smoother motion and the frame counter."; break;
    case IT_MODS: *label = "Mods"; *desc = "Cheats, and the mods you add."; break;
    case IT_CHEATS: *label = "Cheats"; *desc = "Built in and all off until you turn them on. No restart needed."; break;
    case IT_NO_MODS: *label = "No mods found"; *desc = "Each mod is a folder in the mods folder."; *greyed = 1; break;
    case IT_RESTART: *label = "Restart now"; *desc = "Starts khReVita again. Progress since your last save is lost."; break;
    case IT_STAY: *label = "No, keep playing"; *desc = "The change counts the next time you start khReVita."; break;
    case IT_AGAIN: *label = "Yes, restart"; *desc = "Unsaved progress is lost."; break;
    case IT_QUIT: *label = "Quit game"; *desc = "Close khReVita. Progress since your last save is lost."; break;
    case IT_MODE:
        *label = "Layout mode";
        *value = khr_layout_auto() ? "Auto" : "Locked";
        *desc = khr_layout_auto() ? "Fields use the field view; menus show both screens."
                                  : "The field view everywhere, menus and cutscenes too.";
        break;
    case IT_VIEW:
        *label = "Field view";
        *value = khr_layout_view_title(v);
        *desc = v == KHR_VIEW_WIDE    ? "The 3D fills the wide screen."
                : v == KHR_VIEW_43    ? "The DS's own shape in the middle, black bars at both sides."
                : v == KHR_VIEW_43SIDE ? "The DS's shape at the left, the bottom screen small at the right."
                                       : "The DS's picture stretched over the whole screen.";
        break;
    case IT_HUD:
        *label = "HUD";
        *value = khr_layout_hud_edges() ? "At the edges" : "In the middle";
        *desc = khr_layout_hud_edges() ? "Widescreen: commands and health in the corners." : "Widescreen: commands and health where the DS has them.";
        break;
    case IT_HUD_SIZE:
        *label = "HUD size";
        *greyed = v != KHR_VIEW_WIDE || !khr_layout_hud_edges();
        *value = khr_layout_hud_size() == 2 ? "Extra large" : khr_layout_hud_size() ? "Large" : "Normal";
        *desc = *greyed ? "For Widescreen with the HUD at the edges." : "Commands, health, gauges and the minimap, from their corners.";
        break;
    case IT_TALK_SIZE:
        *label = "Talk text";
        *value = khr_layout_talk_size() ? "Large" : "Normal";
        *desc = "The size of speech bubbles and messages.";
        break;
    case IT_FILTER:
        *label = "Filter";
        *value = khr_layout_smooth() ? "Smooth" : "Crisp";
        *desc = khr_layout_smooth() ? "Softens the DS's pixels when they are scaled up." : "Keeps the DS's pixels crisp.";
        break;
    case IT_SWAP:
        *label = "Swap screens";
        *value = khr_layout_sides() ? "On" : "Off";
        *desc = "In the game's menus the two screens change places.";
        break;
    case IT_MENUS:
        *label = "Game menus";
        *value = khr_layout_menus_title(khr_layout_menus());
        *desc = khr_layout_menus() == KHR_MENUS_ONE ? "Both screens' contents laid out as one."
                : khr_layout_menus() == KHR_MENUS_SIDE ? "Both screens at the same size." : "One screen large, the other beside it. Swap: a hot key.";
        break;
    case IT_CONTROLS: *label = "Controls"; *desc = "The right stick, the hot keys, the buttons and their icons."; break;
    case IT_SHORTCUTS: *label = "Hot keys"; *desc = khr_stick_camera_on() ? "Select held, and the D-pad or the right stick." : "The right stick, alone and with Select held."; break;
    case IT_BUTTONS: *label = "Buttons"; *desc = "Which DS button each of the Vita's presses."; break;
    case IT_BUTTONS_RESET: *label = "Reset buttons"; *desc = "Each button as it was at first. This menu's buttons never change."; break;
    case IT_STICK_CAMERA:
        *label = "Right stick";
        *value = khr_stick_camera_on() ? "Camera" : "Hot keys";
        *desc = khr_stick_camera_on() ? "Turns the camera in fields. Its four hot keys are on Select + D-pad now."
                                      : "Four hot keys, and four more with Select held.";
        break;
    case IT_CONFIRM: {
        const int by = khr_buttons_presser(0), back = khr_buttons_presser(1);
        *label = "Confirm button";
        *value = khr_confirm() == KHR_CONFIRM_CROSS ? "Western" : "Japanese";
        if (by >= 0 && back >= 0)
            snprintf(buf, sizeof buf, "%s confirms and %s goes back in the game.", khr_buttons_title(by), khr_buttons_title(back));
        else if (by >= 0)
            snprintf(buf, sizeof buf, "%s confirms in the game.", khr_buttons_title(by));
        *desc = by >= 0 ? buf : "No button confirms in the game now.";
        break;
    }
    case IT_ICONS:
        *label = "Button icons";
        *value = khr_icons_on() ? "Vita" : "DS";
        *desc = khr_icons_on() ? "The game shows the Vita's buttons. Words already on screen change later." : "The game shows the DS's A, B, X and Y. Words already on screen change later.";
        break;
    case IT_PHOTO: *label = "Photo mode"; *desc = "The game stands still, and a free camera looks round. Also to choose as a hot key."; break;
    case IT_SPEED:
        *label = "Game speed";
        *value = khr_fast_play() ? "2x" : "Normal";
        *desc = "Twice the speed, sound too. Also a hot key: hold Select, right stick up.";
        break;
    case IT_SAVES: *label = "Save backups"; *desc = "Go back to one of your last 8 saves."; break;
    case IT_NO_SAVES: *label = "No backups yet"; *desc = "One is kept each time you save over an older save."; *greyed = 1; break;
    case IT_KEEP: *label = "No, keep playing"; *desc = "Nothing changes."; break;
    case IT_GO_BACK: *label = "Yes, go back"; *desc = "The save you have now is kept as a backup too."; break;
    case IT_MINIMAP:
        *label = "Minimap";
        *value = !minimap_on() ? "Off" : khr_layout_talk_hides() ? "Not in talks" : "On";
        *greyed = v == KHR_VIEW_43SIDE;
        *desc = *greyed ? "4:3 + side screen shows the whole bottom screen already." : minimap_on() && khr_layout_talk_hides() ? "The map box steps aside while a message is shown."
                                                                                   : "The bottom screen's map box over the field.";
        break;
    case IT_MOVE:
        *label = "Move minimap";
        *greyed = !khr_layout_bottom() || !khr_layout_minimap() || v == KHR_VIEW_43SIDE;
        *desc = "Place the box with the D-pad over the picture.";
        break;
    case IT_RESET:
        *label = "Reset position";
        *desc = "Put the box back at the top right.";
        break;
    case IT_POWER: {
        const int m = khr_power_mode();
        *label = "Power";
        *value = khr_power_title(m);
        *desc = m == KHR_POWER_SHARP  ? "60 fps with the sharpest 3D."
                : m == KHR_POWER_AUTO ? "60 fps with sharp 3D. Best for most."
                : m == KHR_POWER_PERFORMANCE ? "Full speed all the time, for heavy mods. Uses the most battery."
                                      : "30 fps with sharp 3D. Saves battery.";
        break;
    }
    case IT_INTERP:
        *label = "60 fps interpolation";
        *greyed = khr_power_native_rate();
        *value = interp_setting() && !*greyed ? "On" : "Off";
        *desc = *greyed ? "Off in Battery Saver: it runs at 30 fps." : "Draws a frame between the game's own for smoother motion.";
        break;
    case IT_FPS:
        *label = "FPS counter";
        *value = fps_titles[fps_setting()];
        *desc = "Drawn and game frames a second, in a corner of the screen.";
        break;
    case IT_VOLUME:
    case IT_VOLUME_MUSIC:
    case IT_VOLUME_SFX:
        *label = item == IT_VOLUME ? "Master volume" : item == IT_VOLUME_MUSIC ? "Music" : "Effects and voices";
        snprintf(buf, sizeof buf, "%d%%", khr_setting_int(volume_key(item), 100));
        *value = buf;
        *desc = item == IT_VOLUME        ? "All of the game's sound."
                : item == IT_VOLUME_MUSIC ? "The background music, the jingles and the movies."
                                          : "Sound effects and the characters' voices.";
        greyed[0] = !khr_sound_active();
        break;
    case IT_NO: *label = "No, keep playing"; *desc = "Back to the settings."; break;
    case IT_YES: *label = "Yes, quit"; *desc = "Unsaved progress is lost."; break;
    default: *label = "?"; *desc = ""; break;
    }
    (void)buf;
}

/* --- Drawing into the menu's picture (straight RGBA) ----------------------------------------------- */

static uint8_t pic[CW * CH * 4] __attribute__((aligned(4)));
static int pic_x0 = CW, pic_y0 = CH, pic_x1, pic_y1; /* what is not clear */

static void mark(int x0, int y0, int x1, int y1)
{
    pic_x0 = x0 < pic_x0 ? x0 : pic_x0;
    pic_y0 = y0 < pic_y0 ? y0 : pic_y0;
    pic_x1 = x1 > pic_x1 ? x1 : pic_x1;
    pic_y1 = y1 > pic_y1 ? y1 : pic_y1;
}

static uint32_t inverse[256]; /* 2^24 / d, rounded up */

static void clear_pic(void)
{
    int y;
    if (!inverse[1])
        for (y = 1; y < 256; y++)
            inverse[y] = ((1u << 24) + (uint32_t)y - 1) / (uint32_t)y;
    if (pic_x1 > pic_x0)
        for (y = pic_y0; y < pic_y1; y++)
            memset(&pic[(y * CW + pic_x0) * 4], 0, (size_t)(pic_x1 - pic_x0) * 4);
    pic_x0 = CW;
    pic_y0 = CH;
    pic_x1 = pic_y1 = 0;
}

/* n / 255 for n up to 65,025, and n / d for n up to 65,025 and d 1 to 255, without a division: the Vita's CPU has none, and the menu's
 * picture took several hundred thousand (compared with the division for every n and d). */
#define BY_255(n) (((n) + 1 + ((n) >> 8)) >> 8)

static inline int divided(int n, int d)
{
    return (int)(((uint64_t)(uint32_t)n * inverse[d]) >> 24);
}

/* `rgb` at coverage `a` (0-255) over the pixel (source over, straight alpha) */
static inline void blend(int x, int y, uint32_t rgb, int a)
{
    uint8_t *p;
    int da, oa, r, g, b;
    if (x < 0 || y < 0 || x >= CW || y >= CH || a <= 0)
        return;
    p = &pic[(y * CW + x) * 4];
    da = p[3];
    r = (rgb >> 16) & 255;
    g = (rgb >> 8) & 255;
    b = rgb & 255;
    if (da == 0 || a == 255) { /* nothing under it, or nothing of it shows */
        p[0] = (uint8_t)r;
        p[1] = (uint8_t)g;
        p[2] = (uint8_t)b;
        p[3] = (uint8_t)a;
        return;
    }
    if (da == 255) {
        const int under = 255 - a;
        r = r * a + p[0] * under;
        g = g * a + p[1] * under;
        b = b * a + p[2] * under;
        p[0] = (uint8_t)BY_255(r);
        p[1] = (uint8_t)BY_255(g);
        p[2] = (uint8_t)BY_255(b);
        return;
    }
    {
        const int under = da * (255 - a);
        oa = a + BY_255(under);
        /* (p * da * (255 - a) is over 65,025: its division by 255 in two steps would round otherwise) */
        r = r * a + (int)(((uint64_t)(uint32_t)(p[0] * under) * 0x80808081u) >> 39);
        g = g * a + (int)(((uint64_t)(uint32_t)(p[1] * under) * 0x80808081u) >> 39);
        b = b * a + (int)(((uint64_t)(uint32_t)(p[2] * under) * 0x80808081u) >> 39);
        p[0] = (uint8_t)divided(r, oa);
        p[1] = (uint8_t)divided(g, oa);
        p[2] = (uint8_t)divided(b, oa);
        p[3] = (uint8_t)oa;
    }
}

static uint32_t mix(uint32_t a, uint32_t b, int t) /* t 0-256 */
{
    uint32_t r = 0;
    int s;
    for (s = 0; s < 24; s += 8)
        r |= (uint32_t)((((a >> s) & 255) * (256 - t) + ((b >> s) & 255) * t) >> 8) << s;
    return r;
}

/* blend() along a row, x0 to x1: what lies under it is mostly one colour too, so each result is worked out once and kept for as long as the
 * pixel under it stays the same (the panels are 200,000 pixels: one by one they took the Vita 0.18 s at each press) */
static void blend_row(int x0, int x1, int y, uint32_t rgb, int a)
{
    uint32_t *p, *end, under, over;
    x0 = x0 < 0 ? 0 : x0;
    x1 = x1 > CW ? CW : x1;
    if (x0 >= x1 || y < 0 || y >= CH || a <= 0)
        return;
    p = (uint32_t *)(void *)&pic[(y * CW + x0) * 4];
    end = p + (x1 - x0);
    while (p < end) {
        under = *p;
        blend(x1 - (int)(end - p), y, rgb, a);
        over = *p++;
        while (p < end && *p == under)
            *p++ = over;
    }
}

/* a rounded rectangle: vertical gradient top->bottom, `alpha`, an outline of `edge` (0: none) */
static void panel(int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom, int alpha, uint32_t edge,
                  int edge_alpha)
{
    const int inner = r > 2 ? r : 2;
    int px, py;
    mark(x, y, x + w, y + h);
    for (py = 0; py < h; py++) {
        const uint32_t c = mix(top, bottom, py * 256 / (h > 1 ? h - 1 : 1));
        for (px = 0; px < w; px++) {
            if (px == inner && w - inner > px) { /* between the corners and inside the outline's sides: one colour */
                const int outline = edge_alpha && (py < 2 || py >= h - 2);
                blend_row(x + px, x + w - inner, y + py, outline ? edge : c, outline ? edge_alpha : alpha);
                px = w - inner - 1;
                continue;
            }
            /* distance outside the rounded corner, for a soft edge */
            int dx = px < r ? r - px : px >= w - r ? px - (w - r - 1) : 0;
            int dy = py < r ? r - py : py >= h - r ? py - (h - r - 1) : 0;
            int cov = 255, d2 = dx * dx + dy * dy;
            int on_edge;
            if (dx && dy) {
                if (d2 > r * r)
                    continue;
                if (d2 > (r - 1) * (r - 1))
                    cov = 128;
            }
            on_edge = edge_alpha && (px < 2 || py < 2 || px >= w - 2 || py >= h - 2 ||
                                     (dx && dy && d2 > (r - 2) * (r - 2)));
            if (on_edge)
                blend(x + px, y + py, edge, edge_alpha * cov / 255);
            else
                blend(x + px, y + py, c, alpha * cov / 255);
        }
    }
}

static int text_width(const KhrFont *f, const char *s)
{
    int w8 = 0;
    for (; *s; s++)
        if (*s >= 32 && *s < 127)
            w8 += f->glyph[*s - 32].adv8;
    return (w8 + 7) / 8;
}

/* text with its top at y (the font's line box); returns the width */
static int text(const KhrFont *f, int x, int y, const char *s, uint32_t rgb, int alpha)
{
    int pen8 = x * 8, gx, gy;
    const int x_start = x;
    for (; *s; s++) {
        const KhrGlyph *g;
        if (*s < 32 || *s >= 127)
            continue;
        g = &f->glyph[*s - 32];
        for (gy = 0; gy < f->height; gy++)
            for (gx = 0; gx < g->w; gx++) {
                const int sx = g->x + gx;
                const uint8_t b = f->bits[(gy * ((f->width + 1) / 2)) + sx / 2];
                const int a = ((sx & 1) ? b >> 4 : b & 15) * 17;
                if (a)
                    blend(pen8 / 8 + g->off + gx, y + gy, rgb, a * alpha / 255);
            }
        pen8 += g->adv8;
    }
    mark(x_start - 4, y, pen8 / 8 + 4, y + f->height);
    return (pen8 + 7) / 8 - x_start;
}

/* text in at most two lines of `w` dots, broken at spaces */
static void wrapped(const KhrFont *f, int x, int y, int w, const char *s, uint32_t rgb)
{
    char line[160];
    const char *brk = NULL, *p;
    if (text_width(f, s) <= w) {
        text(f, x, y, s, rgb, 255);
        return;
    }
    for (p = s; *p; p++) {
        if (*p == ' ') {
            snprintf(line, sizeof line, "%.*s", (int)(p - s), s);
            if (text_width(f, line) > w)
                break;
            brk = p;
        }
    }
    if (!brk) {
        text(f, x, y, s, rgb, 255);
        return;
    }
    snprintf(line, sizeof line, "%.*s", (int)(brk - s), s);
    text(f, x, y, line, rgb, 255);
    text(f, x, y + f->height, brk + 1, rgb, 255);
}

/* a filled or ring circle, for the button glyphs */
static void circle(int cx, int cy, int r, int ring, uint32_t rgb)
{
    int x, y;
    mark(cx - r - 1, cy - r - 1, cx + r + 2, cy + r + 2);
    for (y = -r - 1; y <= r + 1; y++)
        for (x = -r - 1; x <= r + 1; x++) {
            const float d = (float)(x * x + y * y);
            const float rr = (float)r;
            float cov = rr + 0.5f - __builtin_sqrtf(d);
            if (ring) {
                const float in = __builtin_sqrtf(d) - (rr - (float)ring) + 0.5f;
                cov = cov < in ? cov : in;
            }
            if (cov > 0)
                blend(cx + x, cy + y, rgb, cov >= 1 ? 255 : (int)(cov * 255));
        }
}

static void line_aa(float x0, float y0, float x1, float y1, float width, uint32_t rgb)
{
    const int minx = (int)(x0 < x1 ? x0 : x1) - 3, maxx = (int)(x0 > x1 ? x0 : x1) + 3;
    const int miny = (int)(y0 < y1 ? y0 : y1) - 3, maxy = (int)(y0 > y1 ? y0 : y1) + 3;
    const float dx = x1 - x0, dy = y1 - y0, len2 = dx * dx + dy * dy;
    int x, y;
    mark(minx, miny, maxx + 1, maxy + 1);
    for (y = miny; y <= maxy; y++)
        for (x = minx; x <= maxx; x++) {
            float t = ((x - x0) * dx + (y - y0) * dy) / len2, px, py, d, cov;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            px = x0 + t * dx - x;
            py = y0 + t * dy - y;
            d = __builtin_sqrtf(px * px + py * py);
            cov = width / 2 + 0.5f - d;
            if (cov > 0)
                blend(x, y, rgb, cov >= 1 ? 255 : (int)(cov * 255));
        }
}

/* a small solid triangle pointing left (-1) or right (+1) */
static void arrow(int cx, int cy, int dir, uint32_t rgb)
{
    int x, y;
    mark(cx - 7, cy - 8, cx + 8, cy + 9);
    for (y = -6; y <= 6; y++)
        for (x = -5; x <= 5; x++) {
            const int along = dir > 0 ? x + 5 : 5 - x; /* 0 at the base, 10 at the tip */
            const int half = 6 - (along * 6) / 10;
            if (y >= -half && y <= half)
                blend(cx + x, cy + y, rgb, 255);
        }
}

/* the Vita's button glyphs: circle (red ring), cross (blue), D-pad left/right arrows. `which`: 'o' the button that confirms, 'x' the one
 * that goes back, as circle and cross are in Japan; elsewhere the two change places */
static int button(int x, int y, char which)
{
    if (khr_menu_confirm_is_cross() && which != '<')
        which = which == 'o' ? 'x' : 'o';
    if (which == 'o') {
        circle(x + 10, y + 10, 10, 0, 0x1a1f3a);
        circle(x + 10, y + 10, 10, 2, 0xd0d8f0);
        circle(x + 10, y + 10, 5, 2, 0xff6a6a);
        return 22;
    }
    if (which == 'x') {
        circle(x + 10, y + 10, 10, 0, 0x1a1f3a);
        circle(x + 10, y + 10, 10, 2, 0xd0d8f0);
        line_aa((float)x + 6, (float)y + 6, (float)x + 14, (float)y + 14, 2.2f, 0x7ab0ff);
        line_aa((float)x + 14, (float)y + 6, (float)x + 6, (float)y + 14, 2.2f, 0x7ab0ff);
        return 22;
    }
    arrow(x + 5, y + 10, -1, 0xd0d8f0);
    arrow(x + 19, y + 10, 1, 0xd0d8f0);
    return 26;
}

/* Kingdom Hearts menus: deep blue panels with a light edge, a bright bar for the chosen command. */
#define PANEL_X 36
#define PANEL_Y 36
#define ROW_H 44
#define GOLD 0xffe08a
#define WHITE 0xffffff
#define SOFT 0xb8c6ee
#define GREY 0x6a7598

static void render_menu(void)
{
    const int n = item_count(page), question = is_question(page);
    const int most = page == PAGE_MODS ? 7 : ROWS;
    const int shown = n > most ? most : n;
    const int first = sel[page] < most ? 0 : sel[page] - most + 1; /* the first row shown */
    const int row_h = shown > 7 ? 40 : ROW_H, rows_h = shown * row_h;
    const int ph = 72 + (question ? 56 : 0) + rows_h + 14 + 62 + 44;
    const int px = PANEL_X, py = shown > 7 ? 14 : PANEL_Y;
    const char *label, *value, *desc;
    int i, greyed, y, x;
    /* the page's panel */
    panel(px + 6, py + 8, PANEL_W, ph, 14, 0x000000, 0x000000, 90, 0, 0); /* shadow */
    panel(px, py, PANEL_W, ph, 14, 0x15307a, 0x081544, 236, 0x8fb8ff, 255);
    panel(px + 2, py + 2, PANEL_W - 4, 58, 12, 0x2c58b8, 0x15307a, 200, 0, 0); /* title band */
    text(&khr_font_small, px + 24, py + 4, page == PAGE_MAIN ? "khReVita" : "Settings", SOFT, 255);
    text(&khr_font_title, px + 22, py + 21, page_titles[page], WHITE, 255);
    if (n > most) { /* where in the list */
        char at[32];
        snprintf(at, sizeof at, "%d / %d", sel[page] + 1, n);
        text(&khr_font_small, px + PANEL_W - 24 - text_width(&khr_font_small, at), py + 28, at, SOFT, 255);
    }
    y = py + 72;
    if (question) {
        text(&khr_font_item, px + 28, y, page == PAGE_QUIT ? "Quit Kingdom Hearts Re:coded?" : page == PAGE_GO_BACK ? khr_saves_title(sel[PAGE_SAVES]) : "Restart khReVita now?", GOLD, 255);
        text(&khr_font_small, px + 28, y + 28, page == PAGE_GO_BACK ? "Go back to this save? The game starts again." : "Progress since your last save will be lost.", SOFT, 255);
        y += 56;
    }
    for (i = first; i < first + shown; i++, y += row_h) {
        const int it = item_at(page, i);
        const int chosen = i == sel[page];
        item_text(it, &label, &value, &desc, &greyed);
        if (chosen) {
            /* the command bar: bright at the left, fading out, with a light edge */
            panel(px + 14, y + 2, PANEL_W - 28, row_h - 4, 8, 0x4f8cff, 0x2a5ad8, 230, 0xdfeaff, 255);
            panel(px + 16, y + 4, PANEL_W - 32, (row_h - 8) / 2, 6, 0x8ab4ff, 0x4f8cff, 90, 0, 0);
        }
        x = px + 32;
        if (it >= IT_MOD) { /* a mod's name may be long, and in letters the font has not */
            static char name[64];
            size_t c, k = 0;
            for (c = 0; label[c] && k + 1 < sizeof name; c++)
                if ((label[c] & 0xc0) != 0x80) /* one '?' for each such letter */
                    name[k++] = label[c] >= 32 && label[c] < 127 ? label[c] : '?';
            name[k] = 0;
            while (k > 1 && text_width(&khr_font_item, name) > PANEL_W - 170) {
                name[--k] = 0;
                name[k - 1] = '.';
            }
            label = name;
        }
        text(&khr_font_item, x, y + (row_h - 28) / 2, label, greyed ? (chosen ? 0xaebbdd : GREY) : chosen ? WHITE : SOFT, 255);
        if (it >= IT_MOD) { /* a box, ticked or not */
            const int bx = px + PANEL_W - 60, by = y + row_h / 2 - 11;
            panel(bx, by, 22, 22, 4, 0x0a1440, 0x0a1440, 255, chosen ? WHITE : SOFT, 255);
            if (khr_mods_on(it - IT_MOD)) {
                line_aa((float)bx + 5, (float)by + 11, (float)bx + 9, (float)by + 16, 3.0f, GOLD);
                line_aa((float)bx + 9, (float)by + 16, (float)bx + 17, (float)by + 6, 3.0f, GOLD);
            }
        } else if (value) {
            const int vw = text_width(&khr_font_item, value);
            const int vx = px + PANEL_W - 54 - vw;
            text(&khr_font_item, vx, y + (row_h - 28) / 2, value, greyed ? GREY : chosen ? GOLD : 0xe6ecff, 255);
            if (chosen && !greyed && line_of(it) < 0 && it != IT_FORGET && it != IT_TRUST) {
                arrow(vx - 14, y + row_h / 2, -1, GOLD);
                arrow(px + PANEL_W - 38, y + row_h / 2, 1, GOLD);
            }
        } else if (it == IT_RESTART || it == IT_CHEATS || it == IT_SHORTCUTS || it == IT_BUTTONS || it == IT_SAVES || it == IT_PHOTO || it == IT_ONLINE || it == IT_OVERLAYS || it == IT_HUDS || (page == PAGE_MAIN && it != IT_RESUME && it != IT_QUIT)) {
            arrow(px + PANEL_W - 38, y + row_h / 2, 1, chosen ? WHITE : SOFT);
        }
    }
    /* the chosen item's description, then the button legend */
    y += 14;
    panel(px + 14, y, PANEL_W - 28, 2, 0, 0x8fb8ff, 0x8fb8ff, 120, 0, 0);
    if (n) {
        const int it = item_at(page, sel[page]);
        const char *when = it >= IT_MOD ? khr_mods_when(it - IT_MOD) : NULL; /* a change of it, and when it counts */
        item_text(it, &label, &value, &desc, &greyed);
        wrapped(&khr_font_small, px + 24, y + 10, PANEL_W - 48, when ? when : desc, when ? GOLD : 0xe6ecff);
    }
    y += 62;
    x = px + 24;
    x += button(x, y + 4, 'o') + 6;
    x += text(&khr_font_small, x, y + 4, page == PAGE_MAIN ? "Select" : page == PAGE_MODS && item_at(page, sel[page]) >= IT_MOD ? "On / off" : "Select / change", SOFT, 255) + 18;
    x += button(x, y + 4, 'x') + 6;
    x += text(&khr_font_small, x, y + 4, page == PAGE_MAIN ? "Resume" : "Back", SOFT, 255) + 18;
    if (page != PAGE_MAIN && page != PAGE_MODS && !question) {
        x += button(x, y + 4, '<') + 6;
        text(&khr_font_small, x, y + 4, "Change", SOFT, 255);
    }
}

/* moving the minimap: only a bar at the bottom and a frame round the box, so the picture shows */
static void render_move(void)
{
    int bx, by, bw, bh, x;
    if (khr_layout_overlay_box(&bx, &by, &bw, &bh)) {
        panel(bx - 4, by - 4, bw + 8, bh + 8, 6, 0, 0, 0, GOLD, 255);
        panel(bx - 2, by - 2, bw + 4, bh + 4, 4, 0, 0, 0, 0x15307a, 200);
    }
    panel(220, CH - 74, 520, 52, 12, 0x15307a, 0x081544, 236, 0x8fb8ff, 255);
    x = 244;
    x += text(&khr_font_item, x, CH - 64, "Move minimap", WHITE, 255) + 22;
    x += button(x, CH - 60, '<') + 4;
    x += text(&khr_font_small, x, CH - 60, "D-pad", SOFT, 255) + 16;
    x += button(x, CH - 60, 'o') + 6;
    text(&khr_font_small, x, CH - 60, "Done", SOFT, 255);
}

/* --- The fps counter ---------------------------------------------------------------------------------- */

static volatile int fps_drawn, fps_game, fps_film = -1;
static volatile unsigned int fps_version;

void khr_menu_set_fps(int drawn, int game, int film)
{
    if (film >= 13 && film <= 17)
        film = 15; /* every film of the game has 14.985 a second: a whole second holds one more or less */
    if (film >= 0 && film == fps_film)
        return; /* how often the screen is drawn meanwhile says nothing about a film */
    if (drawn != fps_drawn || game != fps_game || film != fps_film) {
        fps_film = film;
        fps_drawn = drawn;
        fps_game = game;
        fps_version++;
    }
}

static volatile int photo; /* photo mode: KHR_MENU_PHOTO_* */
void khr_menu_photo(int state)
{
    photo = state;
    note_until = 0;
}

static int fps_shown(void) /* the corner */
{
    static int corner = -1, last_version = -1;
    if (last_version != (int)version || corner < 0) { /* the setting read again after the menu changed it */
        corner = fps_setting();
        last_version = (int)version;
    }
    return photo ? FPS_OFF : corner;
}

static int note_shown(void)
{
    return !active && khr_frame_number() < note_until;
}

void khr_menu_note(const char *text)
{
    snprintf(note, sizeof note, "%s", text);
    note_until = khr_frame_number() + 75 * (unsigned)khr_speed(); /* 1.25 s */
    note_version++;
    fprintf(stderr, "khrevita: frame %lu: note \"%s\"\n", khr_frame_number(), note);
}

/* "2x", "3x" or "4x" in a corner for as long as the game is sped up */
enum { SPEED_W = 48, SPEED_H = 28 };
static int speed_shown(void)
{
    return !active && !photo && khr_speed() > 1;
}

unsigned int khr_menu_look(void)
{
    return (unsigned int)photo * 0x2000u + (speed_shown() ? 0x8000u : 0) + (active || fps_shown() ? version * 65536u : 0) + (fps_shown() ? fps_version + 1u : 0) +
           (note_shown() ? 0x10000000u + note_version * 0x1000000u : 0);
}

enum { FPS_W = 200, FPS_H = 28, FPS_EDGE = 8 };

/* Where the counter goes (`w` wide): its corner, or, where the minimap's box is, just below it (above it in the
 * bottom corners), or beside it when there is no room. */
static void fps_place(int w, int *x, int *y)
{
    const int corner = fps_shown(), right = corner == FPS_TOP_RIGHT || corner == FPS_BOTTOM_RIGHT;
    const int top = corner == FPS_TOP_RIGHT || corner == FPS_TOP_LEFT;
    int bx, by, bw, bh;
    *x = right ? CW - FPS_EDGE - w : FPS_EDGE;
    *y = top ? FPS_EDGE : CH - FPS_EDGE - FPS_H;
    if (top && khr_layout_counter(&bx, &by)) { /* a menu as one screen has words in its corners */
        *x = bx - w;
        *y = by;
        return;
    }
    if (!khr_layout_overlay_shown(&bx, &by, &bw, &bh) || *x >= bx + bw + 4 || bx - 4 >= *x + w || *y >= by + bh + 4 ||
        by - 4 >= *y + FPS_H)
        return;
    if (top && by + bh + 4 + FPS_H <= CH)
        *y = by + bh + 4;
    else if (!top && by - 4 - FPS_H >= 0)
        *y = by - 4 - FPS_H;
    else
        *x = right ? bx - 4 - w : bx + bw + 4;
}

static int fps_text(char *s, size_t n)
{
    if (fps_film >= 0)
        snprintf(s, n, "movie %d fps", fps_film);
    else
        snprintf(s, n, "%d fps  (game %d)", fps_drawn, fps_game);
    return text_width(&khr_font_small, s) + 20;
}

static void render_fps(int x, int y)
{
    char s[48];
    const int w = fps_text(s, sizeof s);
    panel(x, y, w, FPS_H, 8, 0x081544, 0x081544, 170, 0, 0);
    const int good = fps_film >= 0 ? fps_film * 4 : fps_drawn; /* (a film's 15 are all it has) */
    text(&khr_font_small, x + 10, y + 4, s, good >= 55 ? 0x9cff9c : good >= 28 ? GOLD : 0xff9c9c, 255);
}

enum { NOTE_W = 320, NOTE_H = 40 };
#define HELP_TEXT "Left stick: move    Right stick: turn    L, R: down, up    Square: back    Triangle: hide this    "

static int note_width(void)
{
    const int w = text_width(&khr_font_item, note) + 44;
    return w > NOTE_W ? NOTE_W : w;
}

static void render_note(int x, int y)
{
    panel(x, y, note_width(), NOTE_H, 10, 0x15307a, 0x081544, 225, 0x8fb8ff, 255);
    text(&khr_font_item, x + 22, y + (NOTE_H - khr_font_item.height) / 2, note, WHITE, 255);
}

static void render_speed(int x, int y)
{
    panel(x, y, SPEED_W, SPEED_H, 8, 0x081544, 0x081544, 170, 0, 0);
    text(&khr_font_small, x + (SPEED_W - text_width(&khr_font_small, "2x")) / 2, y + 4, "2x", GOLD, 255);
}

/* what the buttons do, at the bottom */
enum { HELP_W = 840, HELP_H = 32 };
static int help_width(void)
{
    return text_width(&khr_font_small, HELP_TEXT) + 22 * 2 + 12 + text_width(&khr_font_small, "Leave") + 40;
}

static void render_help(int x, int y)
{
    panel(x, y, help_width(), HELP_H, 10, 0x15307a, 0x081544, 200, 0x8fb8ff, 200);
    x += 16;
    x += text(&khr_font_small, x, y + 6, HELP_TEXT, 0xe6ecff, 255) + 4;
    x += button(x, y + 6, 'o') + 2;
    x += button(x, y + 6, 'x') + 6;
    text(&khr_font_small, x, y + 6, "Leave", 0xe6ecff, 255);
}

static int speed_y(void) /* at the left edge; the bottom, but for the counter */
{
    return fps_shown() == FPS_BOTTOM_LEFT ? FPS_EDGE : CH - FPS_EDGE - SPEED_H;
}

static void render(void)
{
    clear_pic();
    if (active && page == PAGE_MOVE)
        render_move();
    else if (active)
        render_menu();
    if (note_shown())
        render_note((CW - note_width()) / 2, CH - NOTE_H - 12);
    if (photo == KHR_MENU_PHOTO_HELP)
        render_help((CW - help_width()) / 2, CH - HELP_H - 12);
    if (speed_shown())
        render_speed(FPS_EDGE, speed_y());
    if (fps_shown()) {
        char s[48];
        int x, y;
        fps_place(fps_text(s, sizeof s), &x, &y);
        render_fps(x, y);
    }
}

/* The counter and the notes, over the game: small textures of their own, drawn when their words change, and quads of
 * their size (the menu's picture is the whole screen, which would be blended over every frame). */
static void small_picture(GLuint *tex, int w, int h, void (*render_at)(int x, int y))
{
    static uint8_t rows[HELP_W * HELP_H * 4]; /* (the largest) */
    int k;
    if (!*tex) {
        glGenTextures(1, tex);
        glBindTexture(GL_TEXTURE_2D, *tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    clear_pic();
    render_at(0, 0);
    for (k = 0; k < h; k++)
        memcpy(&rows[k * w * 4], &pic[k * CW * 4], (size_t)w * 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rows);
}

/* the left `w` of the bound texture's `tw` columns at (x, y) of the screen */
static void small_quad(int x, int y, int w, int tw, int h, int u_opacity, int u_tex, const int u_key[4])
{
    float v[16];
    int k;
    for (k = 0; k < 4; k++) {
        const int px = x + (k & 1 ? w : 0), py = y + (k & 2 ? h : 0);
        v[4 * k] = 2.0f * (float)px / CW - 1.0f;
        v[4 * k + 1] = 1.0f - 2.0f * (float)py / CH;
        v[4 * k + 2] = k & 1 ? (float)w / (float)tw : 0.0f;
        v[4 * k + 3] = k & 2 ? 1.0f : 0.0f;
        glUniform4f(u_key[k], 0, 0, 0, 0);
    }
    glUniform1i(u_tex, 0);
    glUniform1f(u_opacity, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisable(GL_BLEND);
}

static void draw_fps_gl(int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    static unsigned int drawn;
    static int w;
    int x, y;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (!tex || drawn != fps_version) {
        char s[48];
        drawn = fps_version;
        w = fps_text(s, sizeof s);
        w = w > FPS_W ? FPS_W : w;
        small_picture(&tex, FPS_W, FPS_H, render_fps);
    }
    fps_place(w, &x, &y);
    small_quad(x, y, w, FPS_W, FPS_H, u_opacity, u_tex, u_key);
}

static void draw_note_gl(int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    static unsigned int drawn;
    const int w = note_width();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    if (!tex || drawn != note_version) {
        drawn = note_version;
        small_picture(&tex, NOTE_W, NOTE_H, render_note);
    }
    small_quad((CW - w) / 2, CH - NOTE_H - 12, w, NOTE_W, NOTE_H, u_opacity, u_tex, u_key);
}

static void draw_help_gl(int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    glActiveTexture(GL_TEXTURE0);
    if (!tex)
        small_picture(&tex, HELP_W, HELP_H, render_help);
    glBindTexture(GL_TEXTURE_2D, tex);
    small_quad((CW - help_width()) / 2, CH - HELP_H - 12, help_width(), HELP_W, HELP_H, u_opacity, u_tex, u_key);
}

static void draw_speed_gl(int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    glActiveTexture(GL_TEXTURE0);
    if (!tex)
        small_picture(&tex, SPEED_W, SPEED_H, render_speed);
    glBindTexture(GL_TEXTURE_2D, tex);
    small_quad(FPS_EDGE, speed_y(), SPEED_W, SPEED_W, SPEED_H, u_opacity, u_tex, u_key);
}

/* --- To the screen ---------------------------------------------------------------------------------- */

void khr_menu_draw_gl(unsigned int prog, int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    static unsigned int drawn, drawn_fps;
    static int empty = 1;
    static const float v[16] = {-1, 1, 0, 0, 1, 1, 1, 0, -1, -1, 0, 1, 1, -1, 1, 1};
    int k;
    if (!active && !fps_shown() && !note_shown() && !speed_shown() && photo != KHR_MENU_PHOTO_HELP)
        return;
    if (!active) {
        glUseProgram(prog);
        if (photo == KHR_MENU_PHOTO_HELP)
            draw_help_gl(u_opacity, u_tex, u_key);
        if (fps_shown())
            draw_fps_gl(u_opacity, u_tex, u_key);
        if (note_shown())
            draw_note_gl(u_opacity, u_tex, u_key);
        if (speed_shown())
            draw_speed_gl(u_opacity, u_tex, u_key);
        drawn = version - 1; /* the menu's picture shares the memory: made anew when it opens */
        return;
    }
    if (!tex) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, CW, CH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        drawn = 0;
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (drawn != version || drawn_fps != fps_version) {
        int y0, y1;
        drawn = version;
        drawn_fps = fps_version;
        y0 = pic_y0;
        y1 = pic_y1;
        {
            const unsigned long long t0 = khr_host_counter();
            render();
            if (getenv("KHR_TRACE_MENU"))
                fprintf(stderr, "khrevita: menu drawn in %.1f ms\n", (double)(khr_host_counter() - t0) * 1000.0 / (double)khr_host_counter_hz());
        }
        /* only the rows that were or are now drawn */
        y0 = pic_y0 < y0 ? pic_y0 : y0;
        y1 = pic_y1 > y1 ? pic_y1 : y1;
        empty = pic_x1 <= pic_x0;
        if (y1 > y0) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, CW, y1 - y0, GL_RGBA, GL_UNSIGNED_BYTE, &pic[y0 * CW * 4]);
        }
    }
    if (empty)
        return;
    glUseProgram(prog);
    glUniform1i(u_tex, 0);
    for (k = 0; k < 4; k++)
        glUniform4f(u_key[k], 0, 0, 0, 0);
    glUniform1f(u_opacity, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisable(GL_BLEND);
}

/* The software picture (frame dumps without GL): the menu over `out` (960x544, 0x00RRGGBB). */
void khr_menu_render(uint32_t *out)
{
    int i;
    if (!active && !fps_shown() && !note_shown() && !speed_shown())
        return;
    render();
    for (i = 0; i < CW * CH; i++) {
        const uint8_t *p = &pic[i * 4];
        if (p[3])
            out[i] = mix(out[i], (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2], p[3] * 256 / 255);
    }
}

void khr_menu_notice(uint32_t *out, int stride, const char *title, const char *line, int done, int total)
{
    const int w = 460, h = 128, x = (CW - w) / 2, y = (CH - h) / 2, bar = w - 56;
    const int full = total > 0 ? bar * (done < total ? done : total) / total : 0;
    int px, py;
    clear_pic();
    panel(x, y, w, h, 14, 0x15307a, 0x081544, 255, 0x8fb8ff, 255);
    text(&khr_font_item, x + 28, y + 18, title, WHITE, 255);
    wrapped(&khr_font_small, x + 28, y + 50, bar, line, SOFT);
    if (total > 0)
        panel(x + 28, y + 88, bar, 12, 6, 0x050c2c, 0x050c2c, 255, 0, 0);
    if (full >= 12)
        panel(x + 28, y + 88, full, 12, 6, 0x9cc4ff, 0x4a86e8, 255, 0, 0);
    for (py = 0; py < CH; py++)
        for (px = 0; px < CW; px++) {
            const uint8_t *p = &pic[(py * CW + px) * 4];
            out[py * stride + px] = 0xff000000u | (uint32_t)(p[2] * p[3] / 255) << 16 | (uint32_t)(p[1] * p[3] / 255) << 8 |
                                    (uint32_t)(p[0] * p[3] / 255);
        }
    clear_pic();
}
