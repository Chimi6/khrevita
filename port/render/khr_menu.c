/* The port's own settings menu (khr_menu.h): a placeholder until the designed one comes (docs/port/layouts.md,
 * "Settings"). Start and Select pressed together open it on the Vita (F2 on Linux); the game waits while it
 * is open. Items: resume, display mode, the bottom screen's overlay, the layout (by the rules or locked),
 * quit (asked again). Text in a 5x7 font of our own, drawn into a texture over the picture. Our own code. */
#include "khr_menu.h"

#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_layout.h"
#include "khr_runtime.h"

/* --- State (the game's thread changes it, the drawing reads it) ------------------------------------ */

enum { ITEM_RESUME, ITEM_DISPLAY, ITEM_OVERLAY, ITEM_LAYOUT, ITEM_QUIT, ITEM_COUNT };

static volatile int active, quit_asked, selected;
static volatile unsigned int version = 1; /* moves on whenever what is shown changes */
static int quit_now;

int khr_menu_active(void)
{
    return active;
}

void khr_menu_open(void)
{
    active = 1;
    quit_asked = 0;
    selected = ITEM_RESUME;
    version++;
    fprintf(stderr, "khrevita: settings menu open (frame %lu)\n", khr_frame_number());
}

static void close_menu(void)
{
    active = 0;
    version++;
    fprintf(stderr, "khrevita: settings menu closed\n");
}

int khr_menu_quit_chosen(void)
{
    return quit_now;
}

static void change(int item, int dir)
{
    switch (item) {
    case ITEM_DISPLAY:
        khr_layout_set_display((khr_layout_display() + KHR_DISPLAY_COUNT + dir) % KHR_DISPLAY_COUNT);
        break;
    case ITEM_OVERLAY:
        khr_layout_set_overlay(!khr_layout_overlay());
        break;
    case ITEM_LAYOUT:
        khr_layout_cycle(dir);
        break;
    }
}

void khr_menu_keys(unsigned int pressed)
{
    if (!active)
        return;
    if (quit_asked) {
        if (pressed & KHR_KEY_A) {
            quit_now = 1;
            fprintf(stderr, "khrevita: quit chosen in the settings menu\n");
        } else if (pressed & (KHR_KEY_B | KHR_KEY_START)) {
            quit_asked = 0;
        }
        version++;
        return;
    }
    if (pressed & KHR_KEY_UP)
        selected = (selected + ITEM_COUNT - 1) % ITEM_COUNT;
    if (pressed & KHR_KEY_DOWN)
        selected = (selected + 1) % ITEM_COUNT;
    if (pressed & KHR_KEY_LEFT)
        change(selected, -1);
    if (pressed & KHR_KEY_RIGHT)
        change(selected, 1);
    if (pressed & KHR_KEY_A) {
        if (selected == ITEM_RESUME)
            close_menu();
        else if (selected == ITEM_QUIT)
            quit_asked = 1;
        else
            change(selected, 1);
    }
    if (pressed & (KHR_KEY_B | KHR_KEY_START))
        close_menu();
    version++;
}

/* --- Text ------------------------------------------------------------------------------------------ */

static const char font_chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:.-/?<>()!+,";
static const unsigned char font[][7] = {
    {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11}, {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E},
    {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F}, {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F}, {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E}, {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
    {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11}, {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11}, {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D}, {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E}, {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E}, {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A}, {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
    {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E}, {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F}, {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02}, {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E}, {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E}, {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
    {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00}, {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00},
    {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04}, {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02},
    {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08}, {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02},
    {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08}, {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00}, {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08},
};

#define PW 280 /* the panel, in its own dots (drawn at twice that over the 960x544 picture) */
#define PH 150
static uint8_t panel[PW * PH * 4];

static void text(int x, int y, const char *s, uint32_t rgb)
{
    for (; *s; s++, x += 6) {
        const char c = (char)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
        const char *at = c == ' ' ? NULL : strchr(font_chars, c);
        int r, b;
        if (!at)
            continue;
        for (r = 0; r < 7; r++)
            for (b = 0; b < 5; b++)
                if ((font[at - font_chars][r] >> (4 - b)) & 1) {
                    const int px = x + b, py = y + r;
                    uint8_t *p = &panel[(py * PW + px) * 4];
                    if (px < 0 || py < 0 || px >= PW || py >= PH)
                        continue;
                    p[0] = (uint8_t)(rgb >> 16);
                    p[1] = (uint8_t)(rgb >> 8);
                    p[2] = (uint8_t)rgb;
                }
    }
}

static void render_panel(void)
{
    char line[64];
    const char *locked = khr_layout_locked();
    int i, y;
    for (i = 0; i < PW * PH; i++) {
        const int x = i % PW, yy = i / PW, edge = x < 2 || yy < 2 || x >= PW - 2 || yy >= PH - 2;
        panel[i * 4 + 0] = edge ? 120 : 16;
        panel[i * 4 + 1] = edge ? 140 : 20;
        panel[i * 4 + 2] = edge ? 200 : 40;
        panel[i * 4 + 3] = 255;
    }
    text(12, 10, "KHREVITA SETTINGS", 0xffd860);
    for (i = 0; i < ITEM_COUNT; i++) {
        const uint32_t c = i == selected ? 0xffffff : 0x9098b0;
        y = 30 + i * 16;
        switch (i) {
        case ITEM_RESUME: snprintf(line, sizeof line, "RESUME"); break;
        case ITEM_DISPLAY: snprintf(line, sizeof line, "DISPLAY: < %s >", khr_layout_display_title(khr_layout_display())); break;
        case ITEM_OVERLAY: snprintf(line, sizeof line, "BOTTOM SCREEN BOX: %s", khr_layout_overlay() ? "ON" : "OFF"); break;
        case ITEM_LAYOUT: snprintf(line, sizeof line, "LAYOUT: < %s >", locked ? locked : "AUTO"); break;
        default: snprintf(line, sizeof line, "QUIT GAME"); break;
        }
        if (i == selected)
            text(4, y, ">", 0xffd860);
        text(14, y, line, c);
    }
    if (quit_asked)
        text(12, 118, "QUIT? CIRCLE: YES  CROSS: NO", 0xff8070);
    else
        text(12, 118, "UP/DOWN, LEFT/RIGHT, CIRCLE", 0x707890);
    text(12, 132, "CROSS OR START: BACK", 0x707890);
}

/* --- Drawing --------------------------------------------------------------------------------------- */

void khr_menu_draw_gl(unsigned int prog, int u_opacity, int u_tex, const int u_key[4])
{
    static GLuint tex;
    static unsigned int drawn;
    float v[16];
    const float x0 = (480.0f - PW) / 480.0f, y0 = (float)PH / 272.0f;
    int k;
    if (!active)
        return;
    if (!tex) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        drawn = 0;
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    if (drawn != version) {
        drawn = version;
        render_panel();
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, PW, PH, 0, GL_RGBA, GL_UNSIGNED_BYTE, panel);
    }
    /* centred, two of the picture's pixels a panel dot */
    v[0] = -x0; v[1] = y0; v[2] = 0; v[3] = 0;
    v[4] = x0; v[5] = y0; v[6] = 1; v[7] = 0;
    v[8] = -x0; v[9] = -y0; v[10] = 0; v[11] = 1;
    v[12] = x0; v[13] = -y0; v[14] = 1; v[15] = 1;
    glUseProgram(prog);
    glUniform1i(u_tex, 0);
    for (k = 0; k < 4; k++)
        glUniform4f(u_key[k], 0, 0, 0, 0);
    glUniform1f(u_opacity, 0.94f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    glDisable(GL_BLEND);
}

/* The software picture (frame dumps without GL): the panel over `out` (960x544, 0x00RRGGBB). */
void khr_menu_render(uint32_t *out)
{
    int x, y;
    if (!active)
        return;
    render_panel();
    for (y = 0; y < PH * 2; y++)
        for (x = 0; x < PW * 2; x++) {
            const uint8_t *p = &panel[((y / 2) * PW + x / 2) * 4];
            out[(272 - PH + y) * 960 + 480 - PW + x] = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
        }
}
