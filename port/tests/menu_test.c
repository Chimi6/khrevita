/* The settings menu's pages (render/khr_menu.c) without a screen: whatever the settings are, a row's words stand beside each other, a
 * description has room in its two lines, a page in the picture, and the D-pad reaches every row and every page's way back. */
#include <stdio.h>
#define fprintf(...) ((void)0) /* (what it says in the log) */
#include "../render/khr_menu.c"
#undef fprintf

static int failed;
#define CHECK(c, ...) ((c) ? (void)0 : (void)(failed++ < 40 && printf("line %d: ", __LINE__) && printf(__VA_ARGS__) && printf("\n")))

/* --- the settings, kept as the file would --- */
static struct {
    char key[32], value[64];
} kept[64];
static int nkept;
const char *khr_setting(const char *key, const char *otherwise)
{
    int i;
    for (i = 0; i < nkept; i++)
        if (!strcmp(kept[i].key, key))
            return kept[i].value;
    return otherwise;
}
void khr_setting_set(const char *key, const char *value)
{
    int i;
    for (i = 0; i < nkept && strcmp(kept[i].key, key); i++)
        ;
    nkept += i == nkept;
    snprintf(kept[i].key, sizeof kept[i].key, "%s", key);
    snprintf(kept[i].value, sizeof kept[i].value, "%s", value);
}
int khr_setting_int(const char *key, int otherwise)
{
    const char *v = khr_setting(key, NULL);
    return v ? atoi(v) : otherwise;
}
void khr_setting_set_int(const char *key, int value)
{
    char v[16];
    snprintf(v, sizeof v, "%d", value);
    khr_setting_set(key, v);
}

/* --- the rest of the port, as much of it as the menu asks --- */
#define SWITCH(name, set, at_first) \
    static int name##_ = at_first; \
    int name(void) { return name##_; } \
    void set(int v) { name##_ = v; }
SWITCH(khr_layout_auto, khr_layout_set_auto, 1)
SWITCH(khr_layout_view, khr_layout_set_view, 0)
SWITCH(khr_layout_bottom, khr_layout_set_bottom, 1)
SWITCH(khr_layout_minimap, khr_layout_set_minimap, 1)
SWITCH(khr_layout_talk_hides, khr_layout_set_talk_hides, 1)
SWITCH(khr_layout_hud_edges, khr_layout_set_hud_edges, 1)
SWITCH(khr_layout_hud_size, khr_layout_set_hud_size, 0)
SWITCH(khr_layout_talk_size, khr_layout_set_talk_size, 0)
SWITCH(khr_layout_smooth, khr_layout_set_smooth, 0)
SWITCH(khr_layout_sides, khr_layout_set_sides, 0)
SWITCH(khr_layout_menus, khr_layout_set_menus, 0)
SWITCH(khr_layout_swap, khr_layout_set_swap, 0)
SWITCH(khr_layout_full, khr_layout_set_full, 0)
SWITCH(khr_power_mode, khr_power_set_mode, 0)
const char *khr_layout_view_title(int v) { return ((const char *[]){"Widescreen", "4:3 centred", "4:3 + side screen", "Stretch"})[v]; }
const char *khr_layout_menus_title(int m) { return ((const char *[]){"One screen", "Side by side", "Big and small"})[m]; }
const char *khr_power_title(int m) { return ((const char *[]){"Sharp Auto", "Auto", "Battery Saver", "Max Performance"})[m]; }
int khr_power_native_rate(void) { return khr_power_mode_ == KHR_POWER_SAVER; }
void khr_layout_preview_field(int on) { (void)on; }
void khr_layout_overlay_reset(void) {}
void khr_layout_overlay_move(int dx, int dy) { (void)dx, (void)dy; }
int khr_layout_overlay_box(int *x, int *y, int *w, int *h) { return *x = 700, *y = 20, *w = 200, *h = 160, 1; }
int khr_layout_overlay_shown(int *x, int *y, int *w, int *h) { return khr_layout_overlay_box(x, y, w, h); }
int khr_layout_counter(int *right, int *top) { (void)right, (void)top; return 0; }
int khr_layout_kind(void) { return KHR_LAYOUT_OTHER; }
int khr_layout_shows_both(void) { return 0; }
int khr_layout_lower_dark(void) { return 0; }
void khr_layout_cycle(int dir) { (void)dir; }
int khr_overlay_there(int n) { (void)n; return 0; }
static int photos, muted;
void khr_photo_request(void) { photos++; }
void khr_sound_mute(int on) { muted = on; }
int khr_sound_muted(void) { return muted; }
int khr_sound_active(void) { return 1; }
void khr_sound_volumes(void) {}
int khr_speed(void) { return 1; }
unsigned long khr_frame_number(void) { return 1000; }
unsigned long long khr_host_counter(void) { return 0; }
unsigned long long khr_host_counter_hz(void) { return 1; }
int khr_host_confirm_is_cross(void) { return 1; }
int khr_host_buttons_swapped(void) { return 0; }
SWITCH(khr_icons_on, khr_icons_set, 1)
void khr_icons_changed(void) {}
int khr_tag_letters(void) { return khr_setting_int("tag_letters", 0); }
static int owner_changes;
void khr_owner_changed(void) { owner_changes++; }
int khr_tag_wifi(void) { return khr_setting_int("tag_wifi", 1); }
/* Tag Mode online: whatever stands there, and a keyboard that types at random */
#include "../runtime/khr_online.h"
static const char *status = "";
static int another, forgetting, text_state;
static char text_now[KHR_TEXT_MAX];
static size_t text_most;
int khr_online_on(void) { return *khr_setting("tag_server", "") && *khr_setting("tag_password", ""); }
int khr_online_set_server(const char *s) { return strlen(s) > 3 ? khr_setting_set("tag_server", s), 1 : 0; }
void khr_online_set_password(const char *s) { khr_setting_set("tag_password", s); }
void khr_online_forget(void) { forgetting = !forgetting; }
int khr_online_forgetting(void) { return forgetting; }
int khr_online_is_another(void) { return another; }
void khr_online_accept(void) { another = !another; }
const char *khr_online_status(void) { return status; }
void khr_host_text_start(const char *title, const char *text, int most, int address)
{
    (void)title, (void)address;
    text_most = (size_t)most;
    CHECK(strlen(text) <= text_most, "%s: %d letters to begin with, %d have room", title, (int)strlen(text), most);
    snprintf(text_now, sizeof text_now, "%s", text);
    text_state = KHR_TEXT_TYPING;
}
int khr_host_text(char out[KHR_TEXT_MAX]) { return memcpy(out, text_now, KHR_TEXT_MAX), text_state; }

static int cheats, mods_there, mods_are_on, saves_there;
int khr_cheat_on(int n) { return cheats >> n & 1; }
void khr_cheat_toggle(int n) { cheats ^= 1 << n; }
int khr_mods_count(void) { return mods_there; }
const char *khr_mods_name(int i) { return i % 3 == 0 ? "A mod whose name is a good deal longer than a row" : i % 3 == 1 ? "\xe3\x82\xbd\xe3\x83\xa9" : "Mod"; }
const char *khr_mods_info(int i) { return i ? "A mod" : "Every texture of every world in eight times its size, and what else fits into two..."; }
int khr_mods_on(int i) { return mods_are_on >> i & 1; }
void khr_mods_toggle(int i) { mods_are_on ^= 1 << i; }
const char *khr_mods_when(int i) { return khr_mods_on(i) ? "Works as soon as you close this menu." : NULL; }
int khr_mods_restart(void) { return mods_are_on & 1; }
void khr_mods_look(void) {}
void khr_mods_apply(void) {}
int khr_saves_count(void) { return saves_there; }
const char *khr_saves_title(int i) { (void)i; return "2026-12-24 23:59, 99 h 59 min, Lv 99"; }
int khr_backup_look(void) { return saves_there; }
int khr_backup_go_back(int i) { (void)i; return 0; }

/* --- the page that is open --- */

/* The width of the second of `wrapped`'s two lines, 0: all is in the first. */
static int second_line(const KhrFont *f, int w, const char *s)
{
    char line[200];
    const char *p, *cut = NULL;
    if (text_width(f, s) <= w)
        return 0;
    for (p = s; *p; p++)
        if (*p == ' ') {
            snprintf(line, sizeof line, "%.*s", (int)(p - s), s);
            if (text_width(f, line) > w)
                break;
            cut = p;
        }
    return text_width(f, cut ? cut + 1 : s);
}

static void look_at_page(void)
{
    const int n = item_count(page);
    int i;
    CHECK(page == PAGE_MOVE || (n > 0 && sel[page] >= 0 && sel[page] < n), "%s: row %d of %d", page_titles[page], sel[page], n);
    for (i = 0; i < n; i++) {
        const int it = item_at(page, i);
        const char *label, *value, *desc;
        int greyed;
        item_text(it, &label, &value, &desc, &greyed);
        CHECK(*label != '?' && *desc, "%s, row %d: no words", page_titles[page], i);
        if (it < IT_MOD) { /* (a mod's name is cut to its room) */
            const int arrows = value && line_of(it) < 0 && it != IT_FORGET && it != IT_TRUST; /* one stands before the value */
            const int room = PANEL_W - 32 - text_width(&khr_font_item, label) - (value ? 54 + text_width(&khr_font_item, value) : 38);
            CHECK(room >= (arrows ? 22 : 8), "%s: %d dots between \"%s\" and \"%s\"", page_titles[page], room, label, value ? value : "");
        }
        CHECK(second_line(&khr_font_small, PANEL_W - 48, desc) <= PANEL_W - 48, "%s, %s: more than two lines: %s", page_titles[page], label, desc);
    }
}

/* Drawn: all of it is inside the picture (a shadow or an edge aside). */
static void draw_page(void)
{
    render();
    CHECK(pic_x0 >= 0 && pic_y0 >= 0 && pic_x1 <= CW && pic_y1 <= CH, "%s: drawn from %d,%d to %d,%d", page_titles[page], pic_x0, pic_y0, pic_x1, pic_y1);
}

static unsigned int dice = 1;
static unsigned int throw_(unsigned int n)
{
    dice ^= dice << 13;
    dice ^= dice >> 17;
    dice ^= dice << 5;
    return dice % n;
}

int main(void)
{
    static const unsigned int keys[] = {KHR_KEY_UP, KHR_KEY_DOWN, KHR_KEY_DOWN, KHR_KEY_LEFT, KHR_KEY_RIGHT, KHR_KEY_A, KHR_KEY_A, KHR_KEY_B};
    static int seen[PAGE_COUNT][16];
    static const char *const said[] = {"", "Connected.", "Connecting...", "The server did not take the password.", "The server's host has blocked you.",
                                       "This is not the server you met here before. Ask its host.", "The console has no random numbers to give."};
    int i, k, p, opened = 0;
    for (i = 0; i < 200000; i++) { /* a player who presses anything: every page with every value */
        if (!khr_menu_active()) {
            mods_there = (int)throw_(3) * 5;
            saves_there = throw_(2) ? KHR_SAVES : 0;
            mods_are_on = 0;
            khr_menu_open();
            opened++;
        }
        status = said[throw_(sizeof said / sizeof *said)];
        if (khr_menu_typing()) {
            const size_t n = strlen(text_now);
            if (throw_(8) && n < text_most)
                text_now[n] = "aW.7m"[throw_(5)], text_now[n + 1] = 0;
            else
                text_state = 2 + (int)throw_(3); /* done, left as it was, no keyboard */
        }
        p = page;
        k = khr_menu_typing();
        khr_menu_keys(keys[throw_(sizeof keys / sizeof *keys)]);
        CHECK(!k || (khr_menu_active() && page == p), "a button did something while a text was typed");
        khr_menu_step();
        quit_now = 0; /* (chosen: the program would end) */
        if (!khr_menu_active())
            continue;
        look_at_page();
        if (page != PAGE_MOVE && sel[page] < 16)
            seen[page][sel[page]] = 1;
        if (i % 400 == 0)
            draw_page();
    }
    mods_there = 10;
    mods_are_on = 1;
    saves_there = KHR_SAVES;
    for (p = 0; p < PAGE_COUNT; p++)
        for (k = 0; k < item_count(p) && k < 12; k++)
            CHECK(seen[p][k], "%s: row %d was never reached", page_titles[p], k);
    CHECK(owner_changes > 10 && strlen(khr_setting("player_name", "")) <= KHR_OWNER_NAME, "the avatar's name or note was typed %d times", owner_changes);
    CHECK(opened > 100 && photos > 10, "opened %d times, photo mode asked for %d times", opened, photos);
    /* from every page the button that goes back leads out */
    for (p = 0; p < PAGE_COUNT; p++) {
        if (!khr_menu_active())
            khr_menu_open();
        go(p);
        draw_page();
        for (k = 0; k < 6 && khr_menu_active(); k++)
            khr_menu_keys(KHR_KEY_B);
        CHECK(!khr_menu_active(), "%s: no way out", page_titles[p]);
    }
    /* the line of help and the notes */
    khr_menu_photo(KHR_MENU_PHOTO_HELP);
    draw_page();
    CHECK(help_width() <= HELP_W, "photo mode's line of help is %d wide", help_width());
    khr_menu_photo(0);
    if (!failed)
        printf("menu_test: all right\n");
    return failed != 0;
}
