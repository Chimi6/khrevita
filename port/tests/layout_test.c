/* One-screen layouts (render/khr_layout.c): the shipped rules choose the save screen's layouts by the game's state, the parts of the
 * screens they ask for, what they draw in software and where a touch lands. Run in the repository's folder. Our own code. */
#include <stdio.h>
#include <string.h>

#include "../render/khr_gl2d.h"
#include "../render/khr_glcache.h"
#include "../render/khr_layout.h"
#include "khr_hw.h"

unsigned char khr_hw_io[KHR_IO_SIZE], data_0205a8c0[4], data_02056e90[4];
unsigned int data_020569cc[4];
int khr_hud_edges, khr_hud_message;
static unsigned char status[32], state[0xca00], *status_at = status;
unsigned char *data_ov039_020bea00 = state;
static int one_menus = 1, there[128];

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
const char *khr_setting(const char *key, const char *otherwise) { (void)key; return otherwise; }
int khr_setting_int(const char *key, int otherwise) { return strcmp(key, "one_menus") ? otherwise : one_menus; }
void khr_setting_set(const char *key, const char *value) { (void)key; (void)value; }
void khr_setting_set_int(const char *key, int value) { (void)key; (void)value; }
unsigned long khr_frame_number(void) { return 0; }

static int failed;
#define CHECK(c) ((c) ? 0 : (failed++, fprintf(stderr, "layout_test: line %d: %s\n", __LINE__, #c)))

static void frames(int n)
{
    while (n--)
        khr_layout_update();
}

static int touch(int x, int y)
{
    int dx = -1, dy = -1;
    return khr_layout_touch(x, y, &dx, &dy) ? dx * 1000 + dy : -1;
}

int main(int argc, char **argv)
{
    (void)argv;
    static uint32_t upper[256 * 192], lower[256 * 192], part[256 * 192], out[KHR_LAYOUT_W * KHR_LAYOUT_H];
    unsigned char m[KHR_LAYOUT_PARTS];
    int i;
    memcpy(state + 0xc99c, &status_at, sizeof status_at);
    khr_hw_io[0x305] = 0x80;
    data_0205a8c0[0] = 2;
    there[0] = there[39] = there[73] = 1;
    for (i = 0; i < 256 * 192; i++)
        upper[i] = lower[i] = 0xff202020u;

    if (argc > 1) { /* the setting off (it is read once, at the start): the save screen as ever */
        one_menus = 0;
        there[80] = 1;
        frames(20);
        CHECK(khr_layout_parts(0, m) == 0 && khr_layout_parts(1, m) == 0);
        return failed != 0;
    }
    frames(20); /* the main menu: nothing of a screen by itself */
    CHECK(khr_layout_parts(0, m) == 0 && khr_layout_parts(1, m) == 0);

    there[80] = 1; /* the save screen, once it has stood 8 frames, over the title too */
    frames(7);
    CHECK(khr_layout_parts(1, m) == 0);
    frames(2);
    CHECK(khr_layout_parts(0, m) == 2 && m[0] == 8 && m[1] == 23);
    CHECK(khr_layout_parts(1, m) == 2 && m[0] == 8 && m[1] == 23);

    /* touches: the status page's dots at twice their size, its hints below, the numbers at the left; none on the ground or the slots */
    CHECK(touch(448, 52) == 0);
    CHECK(touch(448 + 2 * 180, 52 + 2 * 10) == 180010);
    CHECK(touch(632 + 2 * 30, 362 + 2 * 20) == 122176);
    CHECK(touch(2 * 40, 456 + 2 * 10) == 40158);
    CHECK(touch(200, 200) == -1 && touch(500, 500) == -1 && touch(2, 60) == -1);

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

    status[0x14] = 1; /* the list has the buttons: the bar at the bottom is its description, at once */
    status[0] = 3;
    frames(2);
    CHECK(touch(24 + 2 * 100, 456 + 2 * 10) == 100160);
    status[0] = 4; /* the Overclocks, at three times the size */
    frames(2);
    CHECK(touch(24 + 3 * 100, 460 + 3 * 10) == 100174);
    status_at = NULL; /* no status page */
    memcpy(state + 0xc99c, &status_at, sizeof status_at);
    frames(2);
    CHECK(touch(632 + 2 * 30, 362 + 2 * 20) == 122176);

    if (!failed)
        printf("layout_test: ok\n");
    return failed != 0;
}
