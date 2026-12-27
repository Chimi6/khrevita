/* The Vita's buttons in the game's texts and pictures (khr_icons.h). Our own code and drawings.
 *
 * Texts: the fonts have a character for each button. As one is drawn (the patch of G2D_DrawCharGlyph) its picture is replaced by ours.
 * Pictures: the HUD's button discs are two 8x8 tiles above two more, its small yellow letters a tile or two, the prompts of the finish commands and the turn battles 32x32 textures. They are
 * found in VRAM, where every layout and HUD size takes them from: what was written since the last VBlank is looked through for a word each of
 * them has in its frame, and what has it is compared by checksum. Only the letter's dots are then drawn over. Nothing of the game's is kept
 * here but those checksums, and the original of each in memory while the game runs, from which the others are made. */
#include "khr_icons.h"

#include <stdlib.h>
#include <string.h>

#include "../gpu/vram_map.h"
#include "../mods/khr_mods.h"
#include "khr_hw.h"
#include "khr_runtime.h"
#include "khr_shortcuts.h"

enum { DS_A, DS_B, DS_X, DS_Y, DS_L, DS_R };
enum { ICONS = KHR_BUTTONS }; /* circle, cross, triangle, square, L, R: the order of khr_buttons_* */

/* --- The drawings --- */
#define SMALL 5
static const char *const small[ICONS][SMALL] = { /* beside a word, and L and R on the HUD's discs */
    {".###.", "#...#", "#...#", "#...#", ".###."}, {"#...#", ".#.#.", "..#..", ".#.#.", "#...#"},
    {"..#..", ".#.#.", ".#.#.", "#...#", "#####"}, {"#####", "#...#", "#...#", "#...#", "#####"},
    {"##...", "##...", "##...", "##...", "#####"}, {"####.", "##.##", "####.", "##.#.", "##.##"}};
static const char *const narrow[ICONS][SMALL] = { /* for the small "L" beside its "+" */
    {".##.", "#..#", "#..#", "#..#", ".##."}, {"#..#", "#..#", ".##.", "#..#", "#..#"}, {".##.", ".##.", "#..#", "#..#", "####"},
    {"####", "#..#", "#..#", "#..#", "####"}, {"#...", "#...", "#...", "#...", "####"}, {"###.", "#..#", "###.", "#.#.", "#..#"}};
#define MIDDLE 7
static const char *const middle[4][MIDDLE] = { /* the HUD's discs */
    {"..###..", ".#...#.", "#.....#", "#.....#", "#.....#", ".#...#.", "..###.."},
    {"#.....#", ".#...#.", "..#.#..", "...#...", "..#.#..", ".#...#.", "#.....#"},
    {"...#...", "..#.#..", "..#.#..", ".#...#.", ".#...#.", "#.....#", "#######"},
    {"#######", "#.....#", "#.....#", "#.....#", "#.....#", "#.....#", "#######"}};
#define GLYPH 9
static const char *const glyphs[ICONS][GLYPH] = { /* in texts */
    {"...###...", ".#######.", ".##...##.", "##.....##", "##.....##", "##.....##", ".##...##.", ".#######.", "...###..."},
    {"##.....##", "###...###", ".###.###.", "..#####..", "...###...", "..#####..", ".###.###.", "###...###", "##.....##"},
    {"....#....", "...###...", "...###...", "..##.##..", "..##.##..", ".##...##.", ".##...##.", "#########", "#########"},
    {"#########", "#########", "##.....##", "##.....##", "##.....##", "##.....##", "##.....##", "#########", "#########"},
    {"..#######", ".########", "##..#####", "##..#####", "##..#####", "##..#####", "##.....##", "#########", "#########"},
    {"#######..", "########.", "##....###", "##.##..##", "##....###", "##.##.###", "##.##..##", "#########", "#########"}};
#define LARGE_W 12
#define LARGE_H 11
static const char *const large[ICONS][LARGE_H] = { /* the prompts */
    {"....####....", "..########..", ".###....###.", ".##......##.", "##........##", "##........##", "##........##", ".##......##.",
     ".###....###.", "..########..", "....####...."},
    {"##........##", "###......###", ".###....###.", "..###..###..", "...######...", "....####....", "...######...", "..###..###..",
     ".###....###.", "###......###", "##........##"},
    {".....##.....", ".....##.....", "....####....", "....#..#....", "...##..##...", "...##..##...", "..##....##..", "..##....##..",
     ".##......##.", ".##########.", "############"},
    {".##########.", ".##########.", ".##......##.", ".##......##.", ".##......##.", ".##......##.", ".##......##.", ".##......##.",
     ".##......##.", ".##########.", ".##########."},
    {"..##........", "..##........", "..##........", "..##........", "..##........", "..##........", "..##........", "..##........",
     "..##........", "..########..", "..########.."},
    {"..#######...", "..########..", "..##....##..", "..##....##..", "..##....##..", "..########..", "..#######...", "..##..##....",
     "..##...##...", "..##....##..", "..##....##.."}};

/* --- The setting --- */
static int on = -1;

int khr_icons_on(void)
{
    if (on < 0) {
        const char *env = getenv("KHR_ICONS");
        on = strcmp(env && *env ? env : khr_headless() ? "ds" : khr_setting("button_icons", "vita"), "ds") != 0;
    }
    return on;
}

void khr_icons_set(int to)
{
    on = to != 0;
    khr_setting_set("button_icons", on ? "vita" : "ds");
}

/* What is shown for a button of the DS's: an icon, or -1: its letter stays. */
static int icon_of(int ds)
{
    const int by = khr_icons_on() ? khr_buttons_presser(ds) : -1;
    return ds >= DS_L && by == ds ? -1 : by;
}

static uint32_t checksum(const uint8_t *p, uint32_t n) /* CRC-32 */
{
    uint32_t c = ~0u;
    int k;
    while (n--)
        for (c ^= *p++, k = 0; k < 8; k++)
            c = c >> 1 ^ (0xedb88320u & -(c & 1));
    return ~c;
}

/* --- Texts --- */
static const struct {
    uint16_t c, ds;
    uint32_t sum[2]; /* the game's own, in its European and its Japanese fonts of 10 dots */
} letters[] = {{0x3349, DS_A, {0xb0fc3c89, 0x53544faf}}, {0x3314, DS_B, {0x14c7ed1e, 0x2c43b82f}}, {0x3322, DS_X, {0xd01ce06b, 0xf4606f48}},
               {0x334d, DS_Y, {0x2854e078, 0x5ef665dc}}, {0x3318, DS_L, {0x8984fdbd, 0x77116cdb}}, {0x3327, DS_R, {0x94ba9acb, 0x83ebd8c1}}};

const uint8_t *khr_icon_glyph(unsigned int c, const uint8_t *image, int width, int height, int depth)
{
    static uint8_t made[ICONS][13];
    int i, x, y, icon;
    uint32_t sum;
    if (c - 0x3314 > 0x334d - 0x3314 || width != 10 || height != 10 || depth != 1)
        return image;
    for (i = 0; i < 6 && letters[i].c != c; i++)
        ;
    if (i == 6 || (icon = icon_of(letters[i].ds)) < 0)
        return image;
    sum = checksum(image, 13);
    if (sum != letters[i].sum[0] && sum != letters[i].sum[1])
        return image;
    memset(made[icon], 0, sizeof made[icon]);
    for (y = 0; y < GLYPH; y++)
        for (x = 0; x < GLYPH; x++)
            if (glyphs[icon][y][x] == '#')
                made[icon][(y * 10 + x) >> 3] |= 0x80 >> ((y * 10 + x) & 7);
    return made[icon];
}

/* --- Pictures --- */
enum { TILE = 32, PIECE = 5 * TILE, PROMPT = 1024 };
/* A letter in a piece of the HUD's tiles: the upper or the lower half of a disc, the "L" of the command list's "L+", or a small yellow one of
 * its own with a dark edge, which begins at (x, y) of that tile and the next (`down`: the one below). */
enum { UPPER, LOWER, HEAD, YELLOW, YELLOW_L };
typedef struct {
    uint8_t ds, kind, tile, down, x, y;
} Letter;
/* Tiles that lie one after the other in the HUD's sheets, with the letters among them. */
static const struct {
    uint32_t sum;
    uint8_t tiles, count;
    Letter letter[2];
} pieces[] = {{0x2c535198, 2, 1, {{DS_X, UPPER}}}, {0x1a520ba9, 2, 1, {{DS_X, UPPER}}},
              {0x100a624f, 2, 1, {{DS_X, LOWER}}}, {0x78eb4c3e, 2, 1, {{DS_X, LOWER}}},
              {0x4620c256, 2, 1, {{DS_A, UPPER}}}, {0x3114d2e3, 2, 1, {{DS_A, LOWER}}},
              {0xafc03c8d, 2, 1, {{DS_L, HEAD}}},
              {0xcb608f58, 4, 2, {{DS_L, YELLOW_L, 0, 0, 0, 1}, {DS_B, YELLOW, 3, 0, 1, 1}}},
              {0x0fc485fb, 3, 1, {{DS_B, YELLOW, 0, 0, 6, 1}}},
              {0x8f06e396, 5, 2, {{DS_X, YELLOW, 0, 0, 5, 1}, {DS_A, YELLOW, 2, 1, 1, 5}}},
              {0xb6e16705, 2, 1, {{DS_Y, YELLOW, 1, 0, 0, 1}}}};
/* Textures of 32x32 texels, a byte each. `texels`: the number mods know it by (khr_mods.h). */
static const struct {
    uint32_t sum, texels;
    uint8_t ds, kind;
} prompts[] = {{0x82d6f1e8, 0x466d053d, DS_A, 0}, {0xd971eb1a, 0x1dca1fcf, DS_B, 0}, {0x453bca9f, 0x81803e4a, DS_X, 0}, {0x5d6efbd6, 0x99d50f03, DS_Y, 0},
               {0xa4262284, 0x45e06904, DS_Y, 1}, {0x848207ce, 0x65444c4e, DS_Y, 2}, {0xacd72f63, 0x4d1164e3, DS_A, 1}, {0xd270b6b9, 0x33b6fd39, DS_A, 2}};
enum { PIECES = sizeof pieces / sizeof *pieces, PROMPTS = sizeof prompts / sizeof *prompts };

static uint8_t piece_was[PIECES][PIECE], prompt_was[PROMPTS][PROMPT]; /* the originals, once seen */
static uint8_t piece_seen[PIECES], prompt_seen[PROMPTS];
static int touched; /* something of ours is in VRAM */

static void dot4(uint8_t *tiles, int down, int x, int y, int colour)
{
    uint8_t *p = tiles + (down ? y >> 3 : x >> 3) * TILE + (y & 7) * 4 + ((x & 7) >> 1);
    *p = (uint8_t)(x & 1 ? (*p & 0x0f) | colour << 4 : (*p & 0xf0) | colour);
}

static int small_dot(const char *const (*set)[SMALL], int icon, int x, int y)
{
    return x >= 0 && y >= 0 && y < SMALL && x < (int)strlen(set[icon][y]) && set[icon][y][x] == '#';
}

static void draw_letter(uint8_t *to, const Letter *l, int icon)
{
    static const uint8_t from[9] = {5, 4, 3, 3, 3, 3, 3, 4, 5}; /* the disc's rows, 3 to 11 of 16; as far from 14 at the right */
    int x, y;
    if (l->kind == HEAD) {
        for (y = 0; y < SMALL; y++)
            for (x = 0; x < 6; x++)
                dot4(to, 0, x, y + 2, small_dot(small, icon, x, y) ? 6 : 1);
    } else if (l->kind == YELLOW || l->kind == YELLOW_L) {
        const char *const (*set)[SMALL] = l->kind == YELLOW ? small : narrow;
        const int right = l->kind == YELLOW_L ? 4 : l->x > 3 ? 16 : 8;
        for (y = 0; y < (l->down ? 16 : 8); y++)
            for (x = 0; x < right; x++) {
                const int u = x - l->x, v = y - l->y;
                const int edge = small_dot(set, icon, u - 1, v) || small_dot(set, icon, u + 1, v) || small_dot(set, icon, u, v - 1) || small_dot(set, icon, u, v + 1);
                dot4(to + l->tile * TILE, l->down, x, y, small_dot(set, icon, u, v) ? 6 : edge);
            }
    } else {
        for (y = l->kind == UPPER ? 3 : 8; y < (l->kind == UPPER ? 8 : 12); y++)
            for (x = from[y - 3]; x <= 14 - from[y - 3]; x++) {
                const int set = icon < 4 ? x >= 4 && x < 4 + MIDDLE && y >= 4 && y < 4 + MIDDLE && middle[icon][y - 4][x - 4] == '#' : small_dot(small, icon, x - 5, y - 5);
                dot4(to, 0, x, y & 7, set ? 3 : 1);
            }
    }
}

static void draw_piece(uint8_t *to, int n, int icon, int second)
{
    memcpy(to, piece_was[n], (size_t)pieces[n].tiles * TILE);
    if (icon >= 0)
        draw_letter(to, &pieces[n].letter[0], icon);
    if (second >= 0)
        draw_letter(to, &pieces[n].letter[1], second);
}

static int large_dot(int icon, int x, int y)
{
    return x >= 0 && x < LARGE_W && y >= 0 && y < LARGE_H && large[icon][y][x] == '#';
}

static void draw_prompt(uint8_t *to, int n, int icon)
{
    /* the face without the letter, a colour a row, and the symbol's; of the dark button and the light one */
    static const uint8_t face[2][LARGE_H] = {{15, 14, 13, 13, 12, 11, 10, 10, 9, 9, 9}, {10, 10, 10, 9, 9, 8, 8, 7, 7, 6, 6}};
    const int kind = prompts[n].kind, top = kind ? 9 : 10, keep = kind ? 0xe0 : 0xf8; /* (the bits that say how solid it is) */
    int x, y;
    memcpy(to, prompt_was[n], PROMPT);
    if (icon < 0)
        return;
    for (y = -1; y <= LARGE_H; y++)
        for (x = -1; x <= LARGE_W; x++) {
            uint8_t *p = to + (y + top) * 32 + x + 10;
            const int inside = x >= 0 && x < LARGE_W && y >= 0 && y < LARGE_H;
            int colour;
            if (large_dot(icon, x, y))
                colour = kind == 0 ? 3 : kind == 1 ? 26 : 16;
            else if (kind == 1 && (large_dot(icon, x - 1, y) || large_dot(icon, x + 1, y) || large_dot(icon, x, y - 1) || large_dot(icon, x, y + 1)))
                colour = 0; /* the dark button's symbol has an edge, as its letter has */
            else if (inside)
                colour = kind ? face[kind - 1][y] : 5;
            else
                continue;
            *p = (uint8_t)((*p & keep) | colour);
        }
}

/* What may be piece (or prompt) n: 0 it is not, 1 it is, as it should be now or made so. */
static int piece(uint8_t *at, int n)
{
    const uint32_t size = pieces[n].tiles * (uint32_t)TILE;
    const Letter *l = pieces[n].letter;
    uint8_t now[PIECE], other[PIECE];
    int i, k;
    if (!piece_seen[n]) {
        if (checksum(at, size) != pieces[n].sum)
            return 0;
        memcpy(piece_was[n], at, size);
        piece_seen[n] = 1;
    }
    draw_piece(now, n, icon_of(l[0].ds), pieces[n].count > 1 ? icon_of(l[1].ds) : -1);
    if (!memcmp(at, now, size))
        return 1;
    for (i = -1; i < ICONS; i++)
        for (k = -1; k < (pieces[n].count > 1 ? ICONS : 0); k++) {
            draw_piece(other, n, i, k);
            if (!memcmp(at, other, size)) {
                memcpy(at, now, size);
                khr_vram_written(at, size);
                touched = 1;
                return 1;
            }
        }
    return 0;
}

static int prompt(uint8_t *at, int n)
{
    static uint8_t now[PROMPT], other[PROMPT];
    int i;
    if (!prompt_seen[n]) {
        if (checksum(at, PROMPT) != prompts[n].sum)
            return 0;
        memcpy(prompt_was[n], at, PROMPT);
        prompt_seen[n] = 1;
    }
    draw_prompt(now, n, khr_mods_tex_has(prompts[n].texels) ? -1 : icon_of(prompts[n].ds));
    if (!memcmp(at, now, PROMPT))
        return 1;
    for (i = -1; i < ICONS; i++) {
        draw_prompt(other, n, i);
        if (!memcmp(at, other, PROMPT)) {
            memcpy(at, now, PROMPT);
            khr_vram_written(at, PROMPT);
            touched = 1;
            return 1;
        }
    }
    return 0;
}

#define BANKS_AT 0x100000u /* in khr_hw_vram: before it the engines' ranges with the tiles, then the banks with the textures */

/* A word of each piece where no letter is. */
static int may_be(const uint32_t *w, int n)
{
    switch (n) {
    case 0: case 1: return w[2] == 0x999999a0;
    case 2: case 3: return w[4] == 0x999999a0;
    case 4: return w[2] == 0xdddddde0;
    case 5: return w[4] == 0xdddddde0;
    case 6: return w[8] == 0x17777777 && w[0] == 0x77777777;
    case 7: return w[15] == 0x01666661 && w[16 + 7] == 0x16666610;
    case 8: return w[16 + 3] == 0x00000161 && w[16 + 7] == 0x01666661;
    case 9: return w[32] == 0x00166661 && w[32 + 3] == 0x00000161;
    default: return w[4] == 0x77211111 && w[5] == 0x77533333;
    }
}

static void look_tiles(uint32_t from, uint32_t to)
{
    uint32_t at;
    int n;
    from = from >= PIECE - TILE ? from - (PIECE - TILE) : 0; /* (a piece may begin before) */
    to = to > BANKS_AT - PIECE ? BANKS_AT - PIECE + 1 : to;
    for (at = from; at < to; at += TILE) {
        const uint32_t *w = (const uint32_t *)(khr_hw_vram + at);
        /* (most tiles are none of them: a few words say so) */
        if (w[2] == 0x999999a0 || w[4] == 0x999999a0 || w[2] == 0xdddddde0 || w[4] == 0xdddddde0 || w[8] == 0x17777777 || w[15] == 0x01666661 ||
            w[16 + 7] == 0x01666661 || w[32] == 0x00166661 || w[4] == 0x77211111)
            for (n = 0; n < PIECES && !(may_be(w, n) && piece(khr_hw_vram + at, n)); n++)
                ;
    }
}

static void look_textures(uint32_t from, uint32_t to)
{
    uint32_t at;
    int n;
    from = from >= BANKS_AT + PROMPT ? from - PROMPT + 8 : BANKS_AT;
    to = to > KHR_VRAM_SIZE - PROMPT ? KHR_VRAM_SIZE - PROMPT + 1 : to;
    for (at = from; at < to; at += 8) {
        const uint8_t *p = khr_hw_vram + at;
        const uint32_t ring = *(const uint32_t *)(p + 8 * 32 + 8), edge = *(const uint32_t *)(p + 4 * 32 + 8);
        if (ring == 0xfffcfaf8 || edge == 0x68482828 || edge == 0x60402020)
            for (n = 0; n < PROMPTS && !prompt(khr_hw_vram + at, n); n++)
                ;
    }
}

static int all = 1; /* look at all of it */

void khr_icons_changed(void)
{
    all = 1;
}

void khr_icons_vram(void)
{
    static unsigned int seen[KHR_VRAM_GRAINS], writes;
    static int shown = -1;
    int now = khr_icons_on(), i;
    uint32_t g, end;
    if (!now && !touched)
        return;
    for (i = 0; i < ICONS; i++)
        now = now * 8 + icon_of(i) + 1;
    all |= now != shown;
    shown = now;
    if (!all && writes == khr_vram_writes)
        return;
    for (g = 0; g < KHR_VRAM_GRAINS; g = end) { /* (each run of what was written) */
        const int textures = g >= BANKS_AT >> KHR_VRAM_GRAIN_SHIFT;
        const uint32_t limit = textures ? KHR_VRAM_GRAINS : BANKS_AT >> KHR_VRAM_GRAIN_SHIFT;
        for (end = g; end < limit && (all || seen[end] != khr_vram_grain_write[end]); end++)
            ;
        if (end > g)
            (textures ? look_textures : look_tiles)(g << KHR_VRAM_GRAIN_SHIFT, end << KHR_VRAM_GRAIN_SHIFT);
        else
            end++;
    }
    memcpy(seen, khr_vram_grain_write, sizeof seen); /* (what was drawn just now too) */
    writes = khr_vram_writes;
    all = 0;
}
