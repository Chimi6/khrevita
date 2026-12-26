/* One-screen layouts (render/khr_layout.c): the shipped rules choose the menus' layouts by the game's state, the parts of the
 * screens they ask for, what they draw in software and where a touch lands on each. Run in the repository's folder. Our own code. */
#include <stdio.h>
#include <string.h>

#include "../render/khr_gl2d.h"
#include "../render/khr_glcache.h"
#include "../render/khr_hud.h"
#include "../render/khr_layout.h"
#include "khr_hw.h"

unsigned char khr_hw_io[KHR_IO_SIZE], data_0205a8c0[4], data_02056e90[4];
unsigned int data_020569cc[4];
int data_0205a924[0x240 / 4];                       /* the camera: its place and target from 0x218 on */
static unsigned char session[0x2880];
unsigned char *data_0205fe0c;                      /* the game's options at 0x2878 */
static unsigned int stage_camera;
unsigned int *data_ov021_020b56a0 = &stage_camera; /* 1: the side-scrolling one */
int khr_hud_edges, khr_hud_message;
static const KhrHudPlan hud_plan;
const KhrHudPlan *volatile khr_hud_now = &hud_plan;
volatile uint32_t khr_hud_notice[KHR_HUD_ROWS];
static unsigned char status[32], state[0xca00], *status_at = status;
unsigned char *data_ov039_020bea00 = state;
unsigned char *data_ov034_020c0f80[2];
unsigned char *data_020603c8[4];
unsigned char *data_ov013_02074ce0[8];
static unsigned char tag_state[4], sector_state[0x300];
unsigned char *data_ov015_0207e960 = tag_state;
static int there[128];
static const char *menus = "one";

int khr_gl2d_take_changed(int e, unsigned int mask, int box[4]) { (void)e; (void)mask; (void)box; return 0; }
void khr_prof_count(int what, unsigned long n) { (void)what; (void)n; }
int khr_gl2d_columns(int e) { (void)e; return 0; }
void khr_gl2d_lay(const float *v, int smooth, int w, int h) { (void)v; (void)smooth; (void)w; (void)h; }
unsigned int khr_gl2d_part(int e, unsigned int mask) { (void)e; (void)mask; return 0; }
unsigned int khr_gl2d_screen(int e, int *w, int *h) { (void)e; (void)w; (void)h; return 0; }
void khr_gl2d_set_pixels(int e, const uint32_t *p) { (void)e; (void)p; }
int khr_gl2d_split(int e) { (void)e; return 0; }
void khr_menu_draw_gl(unsigned int prog, int o, int t, const int k[4]) { (void)prog; (void)o; (void)t; (void)k; }
GLuint khr_gl_program(const char *n, const char *const *v, const char *const *f, const char *const *a)
{
    (void)n; (void)v; (void)f; (void)a;
    return 0;
}
int khr_movie_shown(void) { return 0; }
int khr_overlay_there(int id) { return there[id]; }
static int new_note;
int khr_note_reading(void) { return new_note; }
unsigned int khr_overlay_loaded(int id) { return (unsigned int)there[id]; }
int khr_overlay_newer(int a, int b) { return there[a] > there[b]; }
const char *khr_setting(const char *key, const char *otherwise) { return strcmp(key, "menus") ? otherwise : menus; }
int khr_setting_int(const char *key, int otherwise) { (void)key; return otherwise; }
void khr_setting_set(const char *key, const char *value) { (void)key; (void)value; }
void khr_setting_set_int(const char *key, int value) { (void)key; (void)value; }
unsigned long khr_frame_number(void) { return 0; }

static int failed;
#define CHECK(c) ((c) ? 0 : (failed++, fprintf(stderr, "layout_test: line %d: %s\n", __LINE__, #c)))

static void frames(int n)
{
    while (n--) {
        khr_layout_update();
        if (!khr_layout_frozen())
            khr_layout_latch();
    }
}

static int slide(int x, int y, int held)
{
    int dx = -1, dy = -1;
    return khr_layout_touch(x, y, held, &dx, &dy) ? dx * 1000 + dy : -1;
}

static int touch(int x, int y)
{
    return slide(x, y, 0);
}

static void scene(int overlay, int menu)
{
    int i;
    for (i = 0; i < 128; i++)
        there[i] = i == 39 || i == 73;
    there[overlay] = 1;
    memcpy(state + 0xc994, &menu, sizeof menu);
}

int main(int argc, char **argv)
{
    static uint32_t upper[256 * 192], lower[256 * 192], part[256 * 192], out[KHR_LAYOUT_W * KHR_LAYOUT_H];
    unsigned char m[KHR_LAYOUT_PARTS];
    int i, x, y, w, h;
    memcpy(state + 0xc99c, &status_at, sizeof status_at);
    khr_hw_io[0x305] = 0x80;
    data_0205a8c0[0] = 2;
    there[39] = there[73] = 1;
    for (i = 0; i < 256 * 192; i++)
        upper[i] = lower[i] = 0xff202020u;

    if (argc > 1) { /* the setting is read once, at the start: "side" and "big" have none of the designed screens */
        menus = argv[1];
        for (i = 74; i <= 80; i++) {
            scene(i, 0);
            frames(20);
            CHECK(khr_layout_parts(0, m) == 0 && khr_layout_parts(1, m) == 0);
        }
        CHECK(khr_layout_menus() == (strcmp(menus, "side") ? KHR_MENUS_BIG : KHR_MENUS_SIDE));
        khr_layout_set_menus(KHR_MENUS_ONE); /* and choosing One screen changes them at once */
        frames(1);
        CHECK(khr_layout_parts(0, m) > 0);
        return failed != 0;
    }
    CHECK(khr_layout_menus() == KHR_MENUS_ONE);

    scene(83, 3); /* a menu without a designed screen: side by side, the whole lower screen takes touch */
    frames(20);
    CHECK(khr_layout_parts(0, m) == 0 && khr_layout_parts(1, m) == 0);
    for (i = 0; i < KHR_LAYOUT_W && touch(i, 272) < 0; i++)
        ;
    CHECK(i >= 480 && i < 500);
    there[83] = 0;

    /* the main menu, the save point's and the save screen: the status page's dots at twice their size, its hints below, the numbers at
     * the left; none on the ground, the list or the slots, which are the upper screen's */
    for (i = 0; i < 3; i++) {
        scene(i == 2 ? 80 : 74, i == 1);
        frames(20);
        CHECK(khr_layout_parts(0, m) == 2 && m[0] == 8 && m[1] == 23);
        CHECK(khr_layout_parts(1, m) == 2 && m[0] == 8 && m[1] == 23);
        CHECK(touch(448, 52) == 0);
        CHECK(touch(448 + 2 * 180, 52 + 2 * 10) == 180010);
        CHECK(touch(632 + 2 * 30, 362 + 2 * 20) == 122176);
        CHECK(touch(2 * 40, 456 + 2 * 10) == 40158);
        CHECK(touch(200, 200) == -1 && touch(500, 500) == -1 && touch(2, 60) == -1);
        /* a slide goes on outside the piece it began on, to the screen's edge; a new touch there does not */
        CHECK(touch(460, 100) == 6024 && slide(300, 100, 1) == 24 && slide(700, 500, 1) == 126191 && touch(300, 100) == -1);
        /* one that began on the ground picks up what it slides onto */
        CHECK(slide(200, 200, 0) == -1 && slide(448, 52, 0) == 0);
    }

    /* software: without the parts the ordinary menu; with them the ground and what lies over it, black dots of the layers included */
    khr_layout_render(upper, lower, out);
    CHECK(out[300 * 960 + 300] == 0x202020 && out[950] == 0);
    for (i = 0; i < 256 * 192; i++)
        part[i] = 0xff00ff00u;
    khr_layout_set_part(0, 8, part);
    khr_layout_set_part(1, 8, part);
    memset(part, 0, sizeof part);
    khr_layout_set_part(0, 23, part);
    part[100 * 256 + 100] = 0xff000000u;
    khr_layout_set_part(1, 23, part);
    khr_layout_render(upper, lower, out);
    CHECK(out[300 * 960 + 300] == 0x00ff00 && out[(52 + 200) * 960 + 448 + 200] == 0 && out[(52 + 202) * 960 + 448 + 200] == 0x00ff00);
    for (i = 0; i < KHR_LAYOUT_W * KHR_LAYOUT_H && out[i] != 0x202020; i++)
        ;
    CHECK(i == KHR_LAYOUT_W * KHR_LAYOUT_H);

    status[0x14] = 1; /* the list has the buttons: the bar at the bottom is its description; the picture waits while the game draws it */
    status[0] = 2;
    khr_layout_update();
    CHECK(!khr_layout_frozen()); /* (both screens dark: nobody sees it) */
    khr_hw_io[2] = 1;
    status[0] = 3;
    khr_layout_update();
    CHECK(khr_layout_frozen());
    frames(6);
    CHECK(!khr_layout_frozen());
    khr_hw_io[2] = 0;
    CHECK(touch(24 + 2 * 100, 456 + 2 * 10) == 100160);
    status[0] = 4; /* the Overclocks, at three times the size */
    frames(6);
    CHECK(touch(24 + 3 * 100, 460 + 3 * 10) == 100174);
    status[0x14] = 0; /* their hints without the buttons, at the right */
    frames(6);
    CHECK(touch(788 + 2 * 20, 468 + 2 * 10) == 20174);
    status[0] = 0;

    /* the three matrices: the board is the lower screen, whole, on every page of the status, which is the upper screen's here */
    khr_hw_io[0x305] = 0;
    for (i = 75; i <= 77; i++) {
        for (status[0] = 0; status[0] < 5; status[0]++) {
            scene(i, 0);
            frames(20);
            CHECK(khr_layout_parts(0, m) == 2 && khr_layout_parts(1, m) == 0);
            CHECK(touch(0, 0) == 0 && touch(2 * 200 + 1, 2 * 100 + 1) == 200100 && touch(511, 383) == 255191);
            CHECK(touch(600, 100) == -1 && touch(300, 450) == -1);
            CHECK(touch(500, 100) == 250050 && slide(700, 100, 1) == 255050 && slide(500, 500, 1) == 250191);
        }
    }
    status[0] = 0;
    frames(6);

    /* the screens swapped: the two columns change places, the touch with them */
    khr_layout_set_swap(1);
    frames(2);
    CHECK(touch(448, 0) == 0 && touch(448 + 2 * 200, 200) == 200100 && touch(100, 100) == -1);
    khr_layout_set_swap(0);

    status_at = NULL; /* no status page */
    memcpy(state + 0xc99c, &status_at, sizeof status_at);
    khr_hw_io[0x305] = 0x80;
    scene(74, 0);
    frames(20);
    CHECK(touch(632 + 2 * 30, 362 + 2 * 20) == 122176);

    /* photo mode shows the field's 3D by itself, whatever lies over it: no touch lands on the lower screen */
    khr_layout_set_photo(1);
    frames(2);
    CHECK(khr_layout_parts(0, m) == 0 && khr_layout_parts(1, m) == 0);
    CHECK(!khr_layout_screen_view(1, &x, &y, &w, &h) && khr_layout_screen_view(0, &x, &y, &w, &h));
    khr_layout_set_photo(0);
    frames(2);
    CHECK(khr_layout_parts(0, m) == 2 && khr_layout_parts(1, m) == 2); /* and the menu is as it was */

    /* the game's own options for its camera: bit 5 turns up and down round, bit 6 left and right */
    CHECK(khr_camera_inverted() == 0);
    data_0205fe0c = session;
    CHECK(khr_camera_inverted() == 0);
    session[0x2878] = 0x9f;
    CHECK(khr_camera_inverted() == 0);
    session[0x2878] = 1 << 5;
    CHECK(khr_camera_inverted() == 1);
    session[0x2878] = 1 << 6;
    CHECK(khr_camera_inverted() == 2);
    data_0205a924[0x218 / 4] = 3 * 4096;
    data_0205a924[0x218 / 4 + 8] = 4 * 4096;
    CHECK(khr_camera_look() == 5 * 4096);

    /* The other menus: pieces of the lower screen take a touch where they are, their grounds and the upper screen's pieces none. */
    status_at = status;
    memcpy(state + 0xc99c, &status_at, sizeof status_at);
    scene(85, 0); /* the shop */
    frames(20);
    CHECK(touch(728 + 2 * 10, 132 + 2 * 10) == 26034 && touch(714 + 2 * 50, 218 + 2 * 50) == 170074);
    CHECK(touch(300, 200) == -1 && touch(400, 480) == -1);
    scene(79, 0); /* config, and the quest list: the status page at the right */
    frames(20);
    CHECK(touch(448 + 2 * 180, 52 + 2 * 10) == 180010 && touch(200, 200) == -1);
    scene(78, 0);
    frames(20);
    CHECK(touch(448 + 2 * 180, 52 + 2 * 10) == 180010 && touch(200, 200) == -1);
    scene(81, 0); /* the tutorials: the text and its page number */
    frames(20);
    CHECK(touch(488 + 2 * 100, 104 + 2 * 50) == 114071 && touch(780 + 2 * 20, 52 + 2 * 5) == 190005 && touch(200, 200) == -1);
    scene(86, 0); /* Select a World: the records */
    data_0205a8c0[0] = 3;
    frames(20);
    CHECK(touch(476 + 2 * 100, 96 + 2 * 50) == 114070 && touch(200, 200) == -1);
    data_0205a8c0[0] = 2;

    /* the Avatar Menu, Customize Avatar */
    scene(2, 0);
    frames(20);
    CHECK(touch(200, 100) == 80040 && touch(24 + 3 * 50, 424 + 3 * 10) == 50170 && touch(700, 200) == -1 && touch(10, 500) == -1);
    scene(14, 0);
    frames(20);
    CHECK(touch(250, 32 + 250) == 100100 && touch(700, 250) == -1 && touch(10, 10) == -1);

    /* Tag Mode: its settings, the sky, the scratch card, where every dot of the card can be reached and a drag goes dot by dot */
    scene(15, 0);
    tag_state[0] = 1;
    frames(20);
    CHECK(touch(320 + 250, 250) == 100100 && touch(100, 250) == -1);
    tag_state[0] = 3;
    frames(6);
    CHECK(touch(234 + 284, 284) == 100100 && touch(100, 250) == -1);
    tag_state[0] = 5;
    frames(6);
    CHECK(touch(100, 250) == -1 && touch(500, 500) == -1);
    for (i = 0; i < 256; i++)
        CHECK(touch(384 + (i * 9 + 4) / 4, (i % 192 * 9 + 4) / 4) == i * 1000 + i % 192);
    CHECK(touch(384 + 9, 9) == 4004);
    for (i = 393; i < 960; i++) {
        const int d = slide(i, 9, 1) - slide(i - 1 < 393 ? 393 : i - 1, 9, 1);
        CHECK(d == 0 || d == 1000);
    }
    CHECK(slide(200, 9, 1) == 4); /* outside the card: its edge */
    new_note = 1; /* a friend's new note: the letter large, the other screen beside it to be touched */
    frames(6);
    CHECK(touch(640 + 125, 152 + 125) == 100100 && touch(300, 300) == -1);
    new_note = 0;

    /* the Avatar Sector: the floors, a tenth one, a floor's challenge */
    scene(13, 0);
    data_ov013_02074ce0[0] = sector_state;
    for (i = 0; i < 2; i++) {
        sector_state[0x2f0] = i ? 99 : 0;
        frames(20);
        CHECK(touch(234 + 284, 284) == 100100 && touch(100, 250) == -1);
    }
    khr_layout_set_swap(1); /* each page has its own two columns */
    frames(2);
    CHECK(touch(284, 284) == 100100 && touch(800, 250) == -1);
    khr_layout_set_swap(0);
    sector_state[0] = 6;
    frames(6);
    CHECK(touch(300, 300) == -1 && touch(726 + 85, 284) == 30100);
    khr_layout_set_swap(1);
    frames(2);
    CHECK(touch(85, 284) == 30100 && touch(300, 300) == -1);
    khr_layout_set_swap(0);
    /* an included layout under "if" is there only while that holds (the avatar's card, over the challenge) */
    CHECK(khr_layout_parts(0, m) == 0);

    /* the menus' state is given back some frames before their overlay goes: whatever comes to lie there is not taken for theirs */
    scene(79, 0);
    frames(20);
    {
        static unsigned char kept[sizeof state];
        const int place = khr_layout_place();
        memcpy(kept, state, sizeof state);
        CHECK(place >= 0);
        khr_layout_menus_leave();
        memset(state, 0x11, sizeof state);
        CHECK(khr_layout_place() >> 8 == place >> 8);
        frames(8);
        CHECK(khr_layout_place() >> 8 == place >> 8);
        memcpy(state, kept, sizeof state);
        there[39]++; /* opened again: another load */
        CHECK(khr_layout_place() == place);
    }

    if (!failed)
        printf("layout_test: ok\n");
    return failed != 0;
}
