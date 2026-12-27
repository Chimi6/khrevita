/* The Vita's buttons for the DS's: which button presses what, with every choice of the button that confirms (render/khr_shortcuts.c), and the
 * pictures drawn over (render/khr_icons.c). The pictures are made up here, with the checksums of the game's own. */
#include <stdio.h>

#include "../render/khr_shortcuts.c"
#include "../render/khr_icons.c"

static int failed;
#define CHECK(c) ((c) ? (void)0 : (void)(failed++, printf("line %d: %s\n", __LINE__, #c)))

/* --- the settings, kept as the file would --- */
static struct {
    char key[32], value[32];
} kept[32];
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
int khr_setting_int(const char *key, int otherwise) { return (void)key, otherwise; }
void khr_setting_set_int(const char *key, int value) { (void)key, (void)value; }

/* --- the rest of the port --- */
unsigned char khr_hw_vram[KHR_VRAM_SIZE] __attribute__((aligned(8)));
unsigned int khr_vram_grain_write[KHR_VRAM_GRAINS], khr_vram_writes;
void khr_vram_written(const volatile void *dst, unsigned long size)
{
    const uint32_t at = (uint32_t)((const volatile unsigned char *)dst - khr_hw_vram);
    uint32_t g;
    khr_vram_writes++;
    for (g = at >> 10; g <= (at + size - 1) >> 10; g++)
        khr_vram_grain_write[g] = khr_vram_writes;
}
static int headless, swapped;
int khr_host_buttons_swapped(void) { return swapped; }
static uint32_t modded;
int khr_headless(void) { return headless; }
int khr_mods_tex_has(uint32_t texels) { return texels == modded; }
int khr_layout_swap(void) { return 0; }
void khr_layout_set_swap(int v) { (void)v; }
int khr_layout_shows_both(void) { return 0; }
int khr_layout_kind(void) { return 0; }
int khr_layout_menus(void) { return 0; }
void khr_layout_set_menus(int v) { (void)v; }
const char *khr_layout_menus_title(int v) { return (void)v, ""; }
int khr_layout_full(void) { return 0; }
void khr_layout_set_full(int v) { (void)v; }
int khr_layout_lower_dark(void) { return 0; }
int khr_layout_view(void) { return 0; }
void khr_layout_cycle(int v) { (void)v; }
const char *khr_layout_view_title(int v) { return (void)v, ""; }
int khr_layout_minimap(void) { return 0; }
void khr_layout_set_minimap(int v) { (void)v; }
int khr_layout_bottom(void) { return 0; }
void khr_layout_set_bottom(int v) { (void)v; }
int khr_layout_smooth(void) { return 0; }
void khr_layout_set_smooth(int v) { (void)v; }
int khr_layout_auto(void) { return 0; }
void khr_layout_set_auto(int v) { (void)v; }
int khr_overlay_there(int n) { return (void)n, 0; }
void khr_menu_toggle_fps(void) {}
void khr_menu_note(const char *s) { (void)s; }
int khr_menu_interp(void) { return 0; }
int khr_power_native_rate(void) { return 0; }
int khr_power_mode(void) { return 0; }
void khr_power_set_mode(int v) { (void)v; }
const char *khr_power_title(int v) { return (void)v, ""; }
void khr_sound_mute(int v) { (void)v; }
int khr_sound_muted(void) { return 0; }
void khr_photo_request(void) {}

/* The program started again, with the settings as they are. */
static void restart(void)
{
    press[0] = confirm = on = -1;
}

/* The button that presses each of the DS's: "0123" for circle, cross, triangle, square as A, B, X, Y; '-' none. */
static int pressed_by(const char *want)
{
    int i;
    for (i = 0; want[i]; i++)
        if (khr_buttons_presser(i) != (want[i] == '-' ? -1 : want[i] - '0'))
            return 0;
    return 1;
}

static void test_mapping(void)
{
    int i;
    /* an old file, or none: as it always was */
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CIRCLE && pressed_by("012345"));
    CHECK(khr_buttons_map(KHR_KEY_A) == KHR_KEY_A && khr_buttons_map(KHR_KEY_B | KHR_KEY_UP) == (KHR_KEY_B | KHR_KEY_UP));
    /* cross */
    khr_confirm_set(KHR_CONFIRM_CROSS);
    CHECK(pressed_by("102345") && khr_buttons_map(KHR_KEY_A) == KHR_KEY_B && khr_buttons_map(KHR_KEY_B) == KHR_KEY_A);
    CHECK(khr_buttons_map(KHR_KEY_X | KHR_KEY_Y | KHR_KEY_L | KHR_KEY_R) == (KHR_KEY_X | KHR_KEY_Y | KHR_KEY_L | KHR_KEY_R));
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CROSS && !strcmp(khr_setting("confirm_button", ""), "cross") && nkept == 1);
    /* the buttons' own settings, from a file: each choice there and back leaves them alone */
    khr_setting_set("button_circle", "y");
    khr_setting_set("button_l", "start");
    khr_setting_set("button_r", "none");
    khr_setting_set("confirm_button", "circle");
    restart();
    i = nkept;
    CHECK(pressed_by("-123--"));
    khr_buttons_set_press(3, 0); /* square jumps no more: it confirms */
    CHECK(pressed_by("3120--") && khr_buttons_missing() && !strcmp(khr_buttons_missing(), "L"));
    khr_confirm_set(KHR_CONFIRM_CROSS);
    CHECK(pressed_by("3021--") && khr_buttons_press(1) == 3 && khr_buttons_press(0) == 1);
    khr_buttons_set_press(1, 5); /* the row that says cross is cross */
    CHECK(khr_buttons_map(KHR_KEY_B) == KHR_KEY_R && khr_buttons_press(1) == 5);
    khr_buttons_set_press(1, 3);
    khr_confirm_set(KHR_CONFIRM_CIRCLE);
    CHECK(!strcmp(khr_setting("button_circle", ""), "y") && !strcmp(khr_setting("button_l", ""), "start") && !strcmp(khr_setting("button_r", ""), "none"));
    CHECK(nkept == i + 1 && pressed_by("3120--"));
    /* reset: the buttons, not the choice */
    khr_confirm_set(KHR_CONFIRM_CROSS);
    khr_buttons_reset();
    CHECK(pressed_by("102345") && khr_confirm() == KHR_CONFIRM_CROSS);
    khr_setting_set("confirm_button", "nonsense");
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CIRCLE && pressed_by("012345"));
    /* circle and cross swapped by the system: cross confirms, as before the port knew, until something is chosen; what is chosen counts */
    swapped = 1;
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CROSS && pressed_by("102345") && khr_buttons_map(KHR_KEY_B) == KHR_KEY_A);
    khr_setting_set("confirm_button", "circle");
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CIRCLE && pressed_by("012345") && khr_buttons_map(KHR_KEY_A) == KHR_KEY_A);
    khr_setting_set("confirm_button", "cross");
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CROSS && pressed_by("102345"));
    swapped = 0;
    khr_setting_set("confirm_button", "nonsense");
    restart();
    CHECK(khr_confirm() == KHR_CONFIRM_CIRCLE);
}

/* Four bytes of `p` changed so that its checksum is `want` (it is linear in its bits). */
static void forge(uint8_t *p, uint32_t n, uint32_t at, uint32_t want)
{
    uint32_t col[32], bit[32], base, need, answer = 0;
    int i, k;
    memset(p + at, 0, 4);
    base = checksum(p, n);
    for (i = 0; i < 32; i++) {
        p[at + i / 8] = (uint8_t)(1 << i % 8);
        col[i] = checksum(p, n) ^ base;
        bit[i] = 1u << i;
        p[at + i / 8] = 0;
    }
    need = want ^ base;
    for (k = 0; k < 32; k++) {
        for (i = k; i < 32 && !(col[i] >> k & 1); i++)
            ;
        if (i == 32)
            continue;
        { const uint32_t c = col[i], b = bit[i]; col[i] = col[k], bit[i] = bit[k], col[k] = c, bit[k] = b; }
        for (i = 0; i < 32; i++)
            if (i != k && col[i] >> k & 1)
                col[i] ^= col[k], bit[i] ^= bit[k];
        if (need >> k & 1)
            need ^= col[k], answer ^= bit[k];
    }
    for (i = 0; i < 4; i++)
        p[at + i] = (uint8_t)(answer >> 8 * i);
    if (checksum(p, n) != want)
        failed++, printf("no picture with the checksum %08x\n", want);
}

static int glyph_is(const uint8_t *p, int icon)
{
    int x, y;
    if (!p)
        return 0;
    for (y = 0; y < 10; y++)
        for (x = 0; x < 10; x++)
            if ((p[(y * 10 + x) / 8] >> (7 - (y * 10 + x) % 8) & 1) != (y < 9 && x < 9 && glyphs[icon][y][x] == '#'))
                return 0;
    return 1;
}

static void test_glyphs(void)
{
    uint8_t own[6][2][16];
    int i, k;
    memset(own, 0x5a, sizeof own);
    for (i = 0; i < 6; i++)
        for (k = 0; k < 2; k++)
            forge(own[i][k], 13, 4, letters[i].sum[k]);
    nkept = 0;
    headless = 1; /* a run without a window: the DS's */
    restart();
    CHECK(!khr_icons_on() && khr_icon_glyph(0x3349, own[0][0], 10, 10, 1) == own[0][0]);
    headless = 0;
    restart();
    CHECK(khr_icons_on());
    for (k = 0; k < 2; k++) {
        for (i = 0; i < 4; i++)
            CHECK(glyph_is(khr_icon_glyph(letters[i].c, own[i][k], 10, 10, 1), i));
        for (; i < 6; i++) /* L and R are L and R */
            CHECK(khr_icon_glyph(letters[i].c, own[i][k], 10, 10, 1) == own[i][k]);
    }
    khr_confirm_set(KHR_CONFIRM_CROSS);
    CHECK(glyph_is(khr_icon_glyph(0x3349, own[0][0], 10, 10, 1), 1) && glyph_is(khr_icon_glyph(0x3314, own[1][0], 10, 10, 1), 0));
    khr_confirm_set(KHR_CONFIRM_CIRCLE);
    khr_buttons_set_press(2, 4); /* triangle is L, L is X, square nothing */
    khr_buttons_set_press(4, 2);
    khr_buttons_set_press(3, 8);
    CHECK(glyph_is(khr_icon_glyph(0x3318, own[4][0], 10, 10, 1), 2) && glyph_is(khr_icon_glyph(0x3322, own[2][0], 10, 10, 1), 4));
    CHECK(khr_icon_glyph(0x334d, own[3][0], 10, 10, 1) == own[3][0]); /* nothing presses Y: its letter stays */
    khr_buttons_reset();
    /* another picture (a mod's), another font, another character: as they are */
    own[0][0][0] ^= 1;
    CHECK(khr_icon_glyph(0x3349, own[0][0], 10, 10, 1) == own[0][0]);
    CHECK(khr_icon_glyph(0x3349, own[0][1], 8, 8, 1) == own[0][1] && khr_icon_glyph(0x3349, own[0][1], 10, 10, 2) == own[0][1]);
    CHECK(khr_icon_glyph('A', own[0][1], 10, 10, 1) == own[0][1] && khr_icon_glyph(0xffff, own[0][1], 10, 10, 1) == own[0][1]);
    khr_icons_set(0);
    CHECK(khr_icon_glyph(0x3349, own[0][1], 10, 10, 1) == own[0][1] && !strcmp(khr_setting("button_icons", ""), "ds"));
    khr_icons_set(1);
}

static void put(uint32_t at, const uint8_t *p, uint32_t n)
{
    memcpy(khr_hw_vram + at, p, n);
    khr_vram_written(khr_hw_vram + at, n);
}

static int is(uint32_t at, const uint8_t *p, uint32_t n)
{
    return !memcmp(khr_hw_vram + at, p, n);
}

/* Which piece and letter, and how it looks with that icon in the first letter's place (-1: the letter). */
static void want_piece(uint8_t *to, int n, int icon, int second)
{
    draw_piece(to, n, icon, pieces[n].count > 1 ? second : -1);
}

static void test_pictures(void)
{
    static uint8_t tiles[PIECES][PIECE], tex[PROMPTS][PROMPT], want[PROMPT], other[PIECE];
    static const uint32_t mark[3] = {0xfffcfaf8, 0x68482828, 0x60402020};
    /* the words of each piece's frame (khr_icons.c's may_be): where, what */
    static const uint32_t frame[PIECES][4] = {{2, 0x999999a0}, {2, 0x999999a0}, {4, 0x999999a0}, {4, 0x999999a0}, {2, 0xdddddde0}, {4, 0xdddddde0},
                                              {0, 0x77777777, 8, 0x17777777}, {15, 0x01666661, 23, 0x16666610}, {19, 0x161, 23, 0x01666661},
                                              {32, 0x00166661, 35, 0x161}, {4, 0x77211111, 5, 0x77533333}};
    int i, k;
#define SIZE(i) (pieces[i].tiles * (uint32_t)TILE)
#define AT(i) (0x4000 * (uint32_t)(i) + 1024 - 32) /* (across two of the pieces that writes are kept by) */
#define TEX(i) (BANKS_AT + 0x8000 * (uint32_t)(i) + 1024 - 8)
    nkept = 0;
    restart();
    for (i = 0; i < PIECES; i++) {
        memset(tiles[i], 0x22, PIECE);
        memcpy(tiles[i] + frame[i][0] * 4, &frame[i][1], 4);
        if (frame[i][3])
            memcpy(tiles[i] + frame[i][2] * 4, &frame[i][3], 4);
        forge(tiles[i], SIZE(i), i == 7 ? 40 : SIZE(i) - 4 - (i == 8 ? 28 : 0), pieces[i].sum);
        put(AT(i), tiles[i], SIZE(i));
    }
    for (i = 0; i < PROMPTS; i++) {
        memset(tex[i], 0x81, PROMPT);
        memcpy(tex[i] + (prompts[i].kind ? 136 : 264), &mark[prompts[i].kind], 4);
        forge(tex[i], PROMPT, 1000, prompts[i].sum);
        put(TEX(i), tex[i], PROMPT);
    }
    put(KHR_VRAM_SIZE - PROMPT, tex[3], PROMPT); /* the very end */
    memcpy(other, tiles[0], SIZE(0));
    other[40] ^= 1; /* a mod's */
    put(0x90000, other, SIZE(0));
    modded = prompts[2].texels;

    khr_icons_set(0);
    k = (int)khr_vram_writes;
    khr_icons_vram();
    CHECK(k == (int)khr_vram_writes); /* the DS's: nothing written */
    khr_icons_set(1);
    khr_icons_vram();
    for (i = 0; i < PIECES; i++) {
        const int icon = pieces[i].letter[0].ds == DS_L ? -1 : pieces[i].letter[0].ds;
        want_piece(want, i, icon, pieces[i].letter[1].ds);
        CHECK(is(AT(i), want, SIZE(i)) && (i == 6) == !memcmp(want, tiles[i], SIZE(i)));
        for (k = 0; k < 40; k++) /* the frame stays, by which it is found again */
            CHECK(!(k == (int)frame[i][0] || (frame[i][3] && k == (int)frame[i][2])) || !memcmp(want + k * 4, tiles[i] + k * 4, 4));
    }
    for (i = 0; i < PROMPTS; i++) {
        draw_prompt(want, i, i == 2 ? -1 : prompts[i].ds);
        CHECK(is(TEX(i), want, PROMPT) && (i == 2) == !memcmp(want, tex[i], PROMPT));
    }
    draw_prompt(want, 3, DS_Y);
    CHECK(is(KHR_VRAM_SIZE - PROMPT, want, PROMPT));
    CHECK(is(0x90000, other, SIZE(0)));
    /* nothing new: nothing done */
    k = (int)khr_vram_writes;
    khr_icons_vram();
    CHECK(k == (int)khr_vram_writes);
    /* cross confirms: A's become crosses at once, B's circles */
    khr_confirm_set(KHR_CONFIRM_CROSS);
    khr_icons_vram();
    want_piece(want, 4, 1, -1);
    CHECK(is(AT(4), want, SIZE(4)));
    want_piece(want, 9, 2, 1);
    CHECK(is(AT(9), want, SIZE(9)));
    want_piece(want, 7, -1, 0);
    CHECK(is(AT(7), want, SIZE(7)));
    draw_prompt(want, 1, 0);
    CHECK(is(TEX(1), want, PROMPT));
    /* L by triangle, and the mod gone */
    khr_buttons_set_press(2, 4);
    khr_buttons_set_press(4, 2);
    modded = 0;
    khr_icons_changed();
    khr_icons_vram();
    want_piece(want, 6, 2, -1);
    CHECK(is(AT(6), want, SIZE(6)) && memcmp(want, tiles[6], SIZE(6)));
    want_piece(want, 7, 2, 0);
    CHECK(is(AT(7), want, SIZE(7)));
    draw_prompt(want, 2, 4);
    CHECK(is(TEX(2), want, PROMPT));
    /* the game loads one again; one of an earlier setting comes back from elsewhere */
    put(AT(4), tiles[4], SIZE(4));
    want_piece(want, 0, 3, -1);
    put(AT(0), want, SIZE(0));
    khr_icons_vram();
    want_piece(want, 4, 1, -1);
    CHECK(is(AT(4), want, SIZE(4)));
    want_piece(want, 0, 4, -1);
    CHECK(is(AT(0), want, SIZE(0)));
    /* back to the DS's: every dot as it was */
    khr_icons_set(0);
    khr_icons_vram();
    for (i = 0; i < PIECES; i++)
        CHECK(is(AT(i), tiles[i], SIZE(i)));
    for (i = 0; i < PROMPTS; i++)
        CHECK(is(TEX(i), tex[i], PROMPT));
    CHECK(is(0x90000, other, SIZE(0)));
}

/* Every picture of each kind is another one. */
static void test_drawings(void)
{
    static uint8_t made[ICONS][PROMPT];
    int n, i, k;
    for (n = 0; n < PIECES + PROMPTS; n++) {
        for (i = 0; i < ICONS; i++) {
            memset(made[i], 0, PROMPT);
            if (n < PIECES)
                draw_letter(made[i], &pieces[n].letter[pieces[n].count - 1], i);
            else
                draw_prompt(made[i], n - PIECES, i);
            for (k = 0; k < i; k++)
                CHECK(memcmp(made[i], made[k], PROMPT));
        }
    }
}

int main(void)
{
    test_mapping();
    test_glyphs();
    test_pictures();
    test_drawings();
    printf(failed ? "icons_test: %d failed\n" : "icons_test: ok\n", failed);
    return failed != 0;
}
