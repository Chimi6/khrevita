/* One-screen presentation (khr_layout.h). Our own code.
 *
 * A layout file (layouts/<name>.txt) holds lines:
 *   fill <rrggbb>                          the picture's ground (default black)
 *   shape <upper|lower> [<sx> <sy> <sw> <sh>] to <dx> <dy> <dw> <dh> [options]
 *       a rectangle of a DS screen (in its dots; all of it when left out) drawn into a rectangle of
 *       the 960x544 picture, in file order (later ones over earlier ones). Options: `fit` (the source's
 *       aspect kept, centred in the rectangle), `smooth` (linear filtering; nearest otherwise),
 *       `opacity <0-1>`, `key <rrggbb>` (up to 4: texels of that colour, compared in the DS's 5 bits
 *       a channel, are not drawn), `wide` (the upper screen's 3D drawn wider than the DS's: the
 *       rectangle's aspect gives how much; the 2D stays at its place in the middle), `only <layer>` and `without <layer>` (bg0 to bg3,
 *       obj: that layer of the screen by itself, or all the others, see-through where none of them shows), `slice <l> <t> <r> <b> <n>`
 *       (that many dots at the source's edges are drawn at n times their size, and only what is between them is stretched).
 *   if [<condition> ...] (the shapes after it are drawn while these hold, to the next `if`; alone: always), include <layout> (that
 *       file's lines), columns <x> <y0> <y1> (what stands between y0 and y1 at the two sides of x changes places with Swap screens)
 * layouts/rules.txt holds `rule <layout> [if <condition> ...]` lines, the first whose conditions all
 * hold choosing the layout. Conditions (`!` before one negates it): 3d-upper, 3d-lower (engine A shows
 * the 3D on that screen), playable, menu, world-select (the game's area state, KH Melon Mix's
 * 0x0205a8c0), one-menus (the setting of that name), overlay:<n> (that overlay of the game is loaded),
 * status:<n> (the menus' status page: 0 stats, 1 command deck, 2 abilities, 3 cheats, 4 overclocks), status-focus (its list has the buttons), cutscene (0x02056e90), pause (0x020569d0), always, never (a layout only chosen by hand:
 * F1 on Linux, a tap on the Vita's rear touch pad, or KHR_LAYOUT=<name>). docs/port/layouts.md has the details.
 * A new choice is taken once it has held for 8 frames, so that a frame or two of a transition does
 * not swap the picture. Files are looked for in $KHR_LAYOUTS, ux0:data/khrevita/layouts (the Vita, for
 * mods), app0:layouts (the Vita's package), then ./layouts; without any, both screens stacked. */
#include "khr_layout.h"

#include <GLES2/gl2.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "khr_gl2d.h"
#include "khr_menu.h"
#include "khr_glcache.h"
#include "../runtime/khr_prof.h"
#include "khr_hud.h"
#include "khr_hudsize.h"
#include "khr_hw.h"
#include "khr_runtime.h"

#define DS_W 256
#define DS_H 192
#define CW KHR_LAYOUT_W
#define CH KHR_LAYOUT_H

typedef struct {
    int lower;
    float sx, sy, sw, sh; /* source, DS dots */
    float dx, dy, dw, dh; /* destination, picture pixels */
    uint32_t key[4];      /* 5-bit channels: r | g << 8 | b << 16 */
    int nkeys;
    float opacity;
    int smooth, wide;
    int multiply;         /* its colours, by its first dot's (white paper, or as dark as it is just faded), times what lies there: a picture without its paper */
    unsigned char part;   /* the layers shown (KHR_LAYOUT_PARTS); 0: the whole screen */
    int ground;           /* `only`: a piece of the background, which takes no touch */
    int group;            /* its conditions (Layout.group; 0: none) */
    float split[3];       /* it stands in one of the two columns that Swap screens exchanges: `columns` as it was before it (x, y0, y1; x 0: none) */
    int overlay; /* the bottom screen over the picture: shown or hidden and placed by the settings */
} Shape;

typedef struct {
    int layout;
    int ncond;
    int cond[8], neg[8], arg[8]; /* arg: the overlay's number */
    int hide; /* `hide-overlays`: the layout drawn without its overlays (cutscenes) */
} Rule;

#define MAX_SHAPES 96
#define MAX_GROUPS 16
#define FEATHER_STEPS 16
typedef struct {
    char name[32];
    uint32_t fill;
    Shape shape[MAX_SHAPES];
    int nshapes;
    Rule group[MAX_GROUPS]; /* the `if` lines' conditions */
    int ngroups;            /* group 0 has none */
    float split[3];       /* `columns`, for the shapes after it (x 0: none) */
    float counter_x, counter_y; /* `counter`: where the fps counter goes instead of a top corner, its right end and top (0: the corner) */
    int designed; /* it takes the screens apart (or says so, with a line `designed`): one designed screen, which Swap screens leaves as it is */
} Layout;

enum { C_ALWAYS, C_3D_UPPER, C_3D_LOWER, C_PLAYABLE, C_MENU, C_WORLD, C_CUTSCENE, C_PAUSE, C_NEVER, C_MOVIE, C_TITLE, C_TITLE_MENU, C_ONE_MENUS, C_STATUS_FOCUS, C_LOWER_DARK, C_OVERLAY, C_STATUS, C_MENUS, C_RESULTS, C_TAG, C_SECTOR, C_COUNT };
static const char *const cond_names[C_COUNT] = {"always", "3d-upper", "3d-lower", "playable",
                                                "menu",   "world-select", "cutscene", "pause", "never", "movie", "title", "title-menu", "one-menus", "status-focus", "lower-dark", "overlay:",
                                                "status:", "menus:", "results:", "tag:", "sector:"};

#define MAX_LAYOUTS 64
#define MAX_RULES 64

static Layout layouts[MAX_LAYOUTS];
static int nlayouts;
static Rule rules[MAX_RULES];
static int nrules;
static int loaded;
/* What the scene asks for, and what is drawn: the first becomes the second as a frame is handed to the drawing (khr_layout_latch), so
 * that no frame is half of each when it is drawn on a thread of its own. */
typedef struct {
    int layout, hide;
    unsigned int groups; /* the groups of a layout's shapes that hold, a bit each */
} Scene;
static Scene now, drawn_scene;
static int frozen; /* VBlanks for which the picture stays as it is */
static int candidate, candidate_frames, forced = -1; /* candidate: layout * 2 + hide */
static char dir[256];

/* the game's camera aspect (fx32), which LoadDefaultProjectionValues_0202a7b4 takes (a port patch):
 * the DS's 4:3 unless the display widens the 3D (render/khr_display.c) */
unsigned int khr_projection_aspect = 0x1555;
static unsigned int wide_aspect; /* the wider one cameras may have been made with */

void khr_projection_set_columns(int cols)
{
    khr_projection_aspect = (unsigned int)(0x1555 * (DS_W + 2 * cols) / DS_W);
    if (cols)
        wide_aspect = khr_projection_aspect;
}

/* A camera takes its aspect as it is made; the field view may change after that (a shortcut, the menu), and its picture
 * would be squeezed until the next room. So each camera follows as it is used (the port patch of
 * camera_commit_projection_0202a814); one with an aspect of its own keeps it. */
void khr_projection_follow(int *aspect)
{
    if (*aspect == 0x1555 || (unsigned int)*aspect == wide_aspect)
        *aspect = (int)khr_projection_aspect;
}

/* Widescreen: the effect drawn at the DS screen's left and right edges over a field (the falling letters and blue squares; a flat model
 * under an orthographic projection of its own) belongs at the edges of the wider picture. Its w is made 4097 for 4096 here, with all
 * the rest in step, by which the 3D's drawing knows it (render/khr_gl3d.c, edge_x). */
void khr_projection_to_edges(int m[16])
{
    int i;
    if (khr_projection_aspect == 0x1555)
        return;
    for (i = 0; i < 16; i++)
        m[i] = (int)(((long long)m[i] * 4097 + 2048) >> 12);
}

KhrTouch khr_touch;

static void load(void);

/* The display settings (docs/port/layouts.md "Settings"). The layout named "field" is drawn in the variant of
 * the field view: wide (field.txt: the 3D widened), 43 (field43.txt: the DS's 4:3 centred, black bars each
 * side), 43side (field43side.txt: 4:3 at the left at full height, the whole bottom screen at the right) or
 * stretch (fieldstretch.txt: the 4:3 picture over the whole screen). Where the 3D cannot be widened (headless
 * runs, KHR_WIDE=0) wide shows as 43, so that no picture is ever stretched by accident. The bottom screen's
 * overlay box (`overlay` shapes: the minimap) is shown or hidden and placed by the settings; the layout mode
 * is auto (the rules pick per scene) or locked (the field view everywhere). */
static const char *const view_names[KHR_VIEW_COUNT] = {"wide", "43", "43side", "stretch"};
static const char *const view_files[KHR_VIEW_COUNT] = {"field", "field43", "field43side", "fieldstretch"};
static const char *const view_titles[KHR_VIEW_COUNT] = {"Widescreen", "4:3 centred", "4:3 + side screen",
                                                        "Stretch"};
static int variant[KHR_VIEW_COUNT]; /* the field layout's in each view (0: not found) */
static int field_index = -1;
/* "menu" (the game's menus) and "movie" have variants too: the menus as one designed screen where there is a layout for them (`menus=one`, the default; the rules with
 * `one-menus`, docs/port/one_screen_menus.md) and else side by side, side by side (`side`), big and small (`big`) or one screen alone (Full screen, for this run), a film whole or without its black bars (`movie=whole|full`). */
static int menu_index = -1, movie_index = -1, menu_big, menu_alone, movie_full;
static int menus = KHR_MENUS_BIG, one_screen, film_full;
static int title_index = -1, title_big; /* the title screen: side by side unless asked otherwise in this run */
static int view = -1, bottom_on, minimap_on, smooth_on, swap_on, auto_on;
static int preview_field; /* the settings menu shows the field view whatever the scene (moving the box) */
int khr_layout_can_widen = 1;
static int photo;         /* photo mode: the 3D alone (khr_layout_set_photo) */
static int lower_dark;    /* the game shows nothing on the bottom screen (khr_layout_settle) */
static int talk_hides;    /* the minimap goes while a message stands over the field (khr_hud_message) */
static float talk_fade = 1;
static float overlay_fade = 1; /* the bottom screen's overlays faded out where the game blanks that screen */

static void settings(void)
{
    const char *v;
    int i;
    if (view >= 0)
        return;
    /* older files: display=wide|43|stretch, overlay=1|0, layout=auto|<name> */
    v = khr_setting("view", khr_setting("display", "wide"));
    view = KHR_VIEW_WIDE;
    for (i = 0; i < KHR_VIEW_COUNT; i++)
        if (!strcmp(v, view_names[i]))
            view = i;
    bottom_on = strcmp(khr_setting("bottom", khr_setting_int("overlay", 1) ? "overlay" : "hidden"), "hidden") != 0;
    minimap_on = khr_setting_int("minimap", 1) != 0;
    smooth_on = !strcmp(khr_setting("filter", "sharp"), "smooth");
    talk_hides = khr_setting_int("minimap_talk", getenv("KHR_HEADLESS") != NULL) == 0; /* (headless pictures stay as they were) */
    khr_hud_edges = strcmp(khr_setting("hud", "edges"), "middle") != 0;
    v = khr_setting("hud_size", "normal");
    khr_hudsize_hud = !strcmp(v, "large") ? 1 : !strcmp(v, "xl") ? 2 : 0;
    khr_hudsize_talk = !strcmp(khr_setting("talk_text", "normal"), "large");
    swap_on = khr_setting_int("swap", 0) != 0;
    v = khr_setting("layout", "auto");
    auto_on = !strcmp(v, "auto");
    v = khr_setting("menus", getenv("KHR_HEADLESS") ? "big" : "one"); /* (headless pictures stay as they were) */
    menus = !strcmp(v, "side") ? KHR_MENUS_SIDE : !strcmp(v, "big") ? KHR_MENUS_BIG : KHR_MENUS_ONE;
    film_full = !strcmp(khr_setting("movie", "whole"), "full");
}

/* the layout drawn for layout `i`: the field layout's variant for the field view */
static int effective(int i)
{
    int m;
    settings();
    if (i == title_index && i > 0)
        return one_screen && menu_alone > 0 ? menu_alone : title_big && menu_big > 0 ? menu_big : i;
    if (i > 0 && layouts[i].designed)
        return one_screen && menu_alone > 0 ? menu_alone : i;
    if (i == menu_index && i > 0)
        return one_screen && menu_alone > 0 ? menu_alone : menus == KHR_MENUS_BIG && menu_big > 0 ? menu_big : i;
    if (i == movie_index && i > 0)
        return film_full && movie_full > 0 ? movie_full : i;
    if (i != field_index || field_index < 0)
        return i;
    m = (view == KHR_VIEW_WIDE && !khr_layout_can_widen) || (photo && view == KHR_VIEW_43SIDE) ? KHR_VIEW_43 : view;
    return variant[m] > 0 ? variant[m] : i;
}

static int shown_index(void);
static const Layout *cur(void)
{
    return &layouts[effective(shown_index())];
}

static const char *overlay_key(const Layout *l, char *key, size_t n)
{
    snprintf(key, n, "overlay_pos_%s", l->name);
    return key;
}

static int field_swap; /* the bottom screen instead of the top one where a field shows one alone: for this run, every start shows the top one */

/* A layout with one screen alone (a box over it aside). */
static int alone(const Layout *l)
{
    int i, upper = 0, lower = 0;
    if (l == &layouts[menu_alone]) /* the menus' own swap */
        return 0;
    for (i = 0; i < l->nshapes; i++) {
        upper |= !l->shape[i].lower && !l->shape[i].overlay;
        lower |= l->shape[i].lower && !l->shape[i].overlay;
    }
    return !(upper && lower);
}

/* Whether the screens change places in that layout. Not in a field view while the bottom screen is dark (an event has
 * blanked it: the picture would be black), nor while the menu shows the overlay box to place it. */
static int swapped(const Layout *l)
{
    int i;
    if (preview_field || photo || l->designed || khr_layout_kind() == KHR_LAYOUT_MOVIE || !(alone(l) ? field_swap : swap_on))
        return 0;
    if (lower_dark && field_index > 0)
        for (i = 0; i < KHR_VIEW_COUNT; i++)
            if (l == &layouts[variant[i]])
                return 0;
    return 1;
}

/* a shape as drawn: the settings applied (the filter, the screens swapped, the overlay's place and whether
 * it shows) */
static int shape_placed(const Layout *l, const Shape *in, Shape *out)
{
    *out = *in;
    if (in->group && !((drawn_scene.groups >> in->group) & 1))
        return 0;
    if (in->split[0] > 0 && swap_on && in->dy >= in->split[1] && in->dy + in->dh <= in->split[2]) {
        /* a designed screen's two columns change places (a dot or some may stand over the line between them) */
        const float over = 24;
        if (in->dx + in->dw <= in->split[0] + over)
            out->dx += CW - in->split[0];
        else if (in->dx >= in->split[0] - over)
            out->dx -= in->split[0];
    }
    if (!in->overlay && !in->nkeys)
        out->smooth = smooth_on;
    if (swapped(l)) {
        /* the other screen in the same place, whole: at its aspect (the lower screen has no wide 3D), or stretched where
         * the layout stretches its own. Nothing goes over it: the overlay box would hide a part of the lower screen. */
        const float off = in->dw * in->sh - in->dh * in->sw; /* 0: the shape keeps its source's aspect */
        const int keeps = in->wide || (off < 0 ? -off : off) < 0.01f * in->dh * in->sw;
        if (in->overlay)
            return 0;
        out->lower = !in->lower;
        out->sx = out->sy = 0;
        out->sw = DS_W;
        out->sh = DS_H;
        out->wide = 0;
        if (keeps && in->dw * DS_H != in->dh * DS_W) {
            const float w = in->dh * DS_W / DS_H < in->dw ? in->dh * DS_W / DS_H : in->dw;
            const float h = w * DS_H / DS_W;
            out->dx = in->dx + (in->dw - w) / 2;
            out->dy = in->dy + (in->dh - h) / 2;
            out->dw = w;
            out->dh = h;
        }
    }
    if (!in->overlay)
        return 1;
    if (photo || !bottom_on || !minimap_on || drawn_scene.hide || overlay_fade <= 0.0f)
        return 0;
    {
        char key[64];
        const char *pos;
        if ((pos = khr_setting(overlay_key(l, key, sizeof key), NULL)) && strchr(pos, ',')) {
            out->dx = (float)atof(pos);
            out->dy = (float)atof(strchr(pos, ',') + 1);
        }
    }
    if (talk_hides && !preview_field) {
        if (talk_fade <= 0.0f)
            return 0;
        out->opacity *= talk_fade;
    }
    out->opacity *= overlay_fade;
    return 1;
}

/* The minimap's box grown with the HUD (Widescreen). */
static void box_larger(const Layout *l, Shape *s)
{
    char key[64];
    const char *pos = khr_setting(overlay_key(l, key, sizeof key), NULL);
    if (khr_hudsize_hud && khr_hud_edges && l == &layouts[variant[KHR_VIEW_WIDE]])
        khr_hudsize_map(&s->dx, &s->dy, &s->dw, &s->dh, !(pos && strchr(pos, ',')), CW, CH);
}

static int shape_drawn(const Layout *l, const Shape *in, Shape *out)
{
    const int shown = shape_placed(l, in, out);
    if (in->overlay && !khr_hud_now->size.map_small)
        box_larger(l, out); /* (its place, also while it is hidden) */
    return shown;
}

int khr_layout_view(void)
{
    settings();
    return view;
}

const char *khr_layout_view_title(int v)
{
    return v >= 0 && v < KHR_VIEW_COUNT ? view_titles[v] : "?";
}

void khr_layout_set_view(int v)
{
    settings();
    if (v < 0 || v >= KHR_VIEW_COUNT)
        return;
    view = v;
    khr_setting_set("view", view_names[v]);
    fprintf(stderr, "khrevita: field view %s\n", view_titles[v]);
}

int khr_layout_bottom(void)
{
    settings();
    return bottom_on;
}

void khr_layout_set_bottom(int on)
{
    settings();
    bottom_on = on != 0;
    khr_setting_set("bottom", bottom_on ? "overlay" : "hidden");
    fprintf(stderr, "khrevita: bottom screen %s\n", bottom_on ? "overlay" : "hidden");
}

int khr_layout_minimap(void)
{
    settings();
    return minimap_on;
}

void khr_layout_set_minimap(int on)
{
    settings();
    minimap_on = on != 0;
    khr_setting_set_int("minimap", minimap_on);
}

int khr_layout_smooth(void)
{
    settings();
    return smooth_on;
}

void khr_layout_set_smooth(int on)
{
    settings();
    smooth_on = on != 0;
    khr_setting_set("filter", smooth_on ? "smooth" : "sharp");
}

int khr_layout_talk_hides(void)
{
    settings();
    return talk_hides;
}

void khr_layout_set_talk_hides(int on)
{
    settings();
    talk_hides = on != 0;
    khr_setting_set_int("minimap_talk", !talk_hides);
}

int khr_layout_hud_edges(void)
{
    settings();
    return khr_hud_edges;
}

void khr_layout_set_hud_edges(int on)
{
    settings();
    khr_hud_edges = on != 0;
    khr_setting_set("hud", khr_hud_edges ? "edges" : "middle");
}

int khr_layout_hud_size(void)
{
    settings();
    return khr_hudsize_hud;
}

void khr_layout_set_hud_size(int size)
{
    static const char *const names[3] = {"normal", "large", "xl"};
    settings();
    khr_hudsize_hud = size < 0 || size > 2 ? 0 : size;
    khr_setting_set("hud_size", names[khr_hudsize_hud]);
}

int khr_layout_talk_size(void)
{
    settings();
    return khr_hudsize_talk;
}

void khr_layout_set_talk_size(int size)
{
    settings();
    khr_hudsize_talk = size != 0;
    khr_setting_set("talk_text", khr_hudsize_talk ? "large" : "normal");
}

int khr_layout_swap(void)
{
    settings();
    return alone(cur()) ? field_swap : swap_on;
}

void khr_layout_set_swap(int on)
{
    settings();
    if (alone(cur()))
        field_swap = on != 0;
    else
        khr_layout_set_sides(on);
}

int khr_layout_kind(void)
{
    const int i = shown_index();
    return i > 0 && (i == menu_index || i == title_index || layouts[i].designed) ? KHR_LAYOUT_MENUS : i == movie_index && i > 0 ? KHR_LAYOUT_MOVIE : KHR_LAYOUT_OTHER;
}

int khr_layout_menus(void)
{
    settings();
    return title_index > 0 && shown_index() == title_index ? (title_big ? KHR_MENUS_BIG : KHR_MENUS_SIDE) : menus;
}

const char *khr_layout_menus_title(int m)
{
    static const char *const titles[KHR_MENUS_COUNT] = {"One screen", "Side by side", "Big and small"};
    return m >= 0 && m < KHR_MENUS_COUNT ? titles[m] : "?";
}

static void choose_now(void);

void khr_layout_set_menus(int m)
{
    static const char *const names[KHR_MENUS_COUNT] = {"one", "side", "big"};
    settings();
    if (m < 0 || m >= KHR_MENUS_COUNT)
        return;
    menus = m;
    title_big = m == KHR_MENUS_BIG;
    khr_setting_set("menus", names[m]);
    choose_now(); /* the settings menu shows it behind itself, with the game standing still */
}

int khr_layout_full(void)
{
    settings();
    return khr_layout_kind() == KHR_LAYOUT_MOVIE ? film_full : one_screen;
}

void khr_layout_set_full(int on)
{
    settings();
    if (khr_layout_kind() == KHR_LAYOUT_MOVIE) {
        film_full = on != 0;
        khr_setting_set("movie", film_full ? "full" : "whole");
    } else {
        one_screen = on != 0;
    }
}

int khr_layout_sides(void)
{
    settings();
    return swap_on;
}

void khr_layout_set_sides(int on)
{
    settings();
    swap_on = on != 0;
    khr_setting_set_int("swap", swap_on);
}

int khr_layout_lower_dark(void)
{
    return lower_dark;
}

void khr_layout_settle(void)
{
    lower_dark = overlay_fade <= 0.0f;
}

int khr_layout_auto(void)
{
    settings();
    return auto_on;
}

void khr_layout_set_auto(int on)
{
    settings();
    auto_on = on != 0;
    khr_setting_set("layout", auto_on ? "auto" : "locked");
}

void khr_layout_preview_field(int on)
{
    preview_field = on;
}

/* The overlay box of the field view now shown: its layout and shape (NULL when it has none). */
static const Shape *field_overlay(const Layout **lp)
{
    int i;
    const Layout *l;
    if (!loaded)
        load();
    l = &layouts[effective(field_index > 0 ? field_index : 0)];
    for (i = 0; i < l->nshapes; i++)
        if (l->shape[i].overlay) {
            *lp = l;
            return &l->shape[i];
        }
    return NULL;
}

int khr_layout_overlay_box(int *x, int *y, int *w, int *h)
{
    const Layout *l;
    const Shape *s = field_overlay(&l);
    Shape d;
    int was = bottom_on, was_min = minimap_on, was_hide = drawn_scene.hide;
    float was_fade = overlay_fade;
    if (!s)
        return 0;
    bottom_on = minimap_on = 1;
    drawn_scene.hide = 0;
    overlay_fade = 1;
    shape_drawn(l, s, &d);
    bottom_on = was;
    minimap_on = was_min;
    drawn_scene.hide = was_hide;
    overlay_fade = was_fade;
    *x = (int)d.dx;
    *y = (int)d.dy;
    *w = (int)d.dw;
    *h = (int)d.dh;
    return 1;
}

void khr_layout_overlay_move(int dx, int dy)
{
    const Layout *l;
    char key[64], v[32];
    int x, y, w, h;
    if (!khr_layout_overlay_box(&x, &y, &w, &h))
        return;
    { /* (what is kept is the normal size's place) */
        const Shape *s = field_overlay(&l);
        const char *pos = khr_setting(overlay_key(l, key, sizeof key), NULL);
        const int own = !(pos && strchr(pos, ','));
        x = (int)(own ? s->dx : (float)atof(pos));
        y = (int)(own ? s->dy : (float)atof(strchr(pos, ',') + 1));
        w = (int)s->dw;
        h = (int)s->dh;
    }
    x += dx;
    y += dy;
    x = x < 0 ? 0 : x > CW - w ? CW - w : x;
    y = y < 0 ? 0 : y > CH - h ? CH - h : y;
    snprintf(v, sizeof v, "%d,%d", x, y);
    khr_setting_set(overlay_key(l, key, sizeof key), v);
}

void khr_layout_overlay_reset(void)
{
    const Layout *l;
    char key[64];
    if (!field_overlay(&l))
        return;
    khr_setting_set(overlay_key(l, key, sizeof key), "");
}

static int cond_holds(int c);
int khr_layout_hud_room(KhrHudRoom *room)
{
    const Layout *l;
    int i, k;
    if (!loaded)
        load();
    l = cur();
    if (swapped(l) || !(cond_holds(C_PLAYABLE) || cond_holds(C_CUTSCENE))) /* (a menu may be put together as a talk scene is) */
        return 0;
    for (i = 0; i < l->nshapes && (l->shape[i].lower || l->shape[i].overlay); i++)
        ;
    if (i == l->nshapes || l->shape[i].sw != DS_W || l->shape[i].sh != DS_H || l->shape[i].nkeys || l->shape[i].opacity < 1.0f)
        return 0;
    room->w = l->shape[i].dw;
    room->h = l->shape[i].dh;
    /* the box counts while it is only faded out: the HUD's size does not follow a message */
    for (k = 0; k < l->nshapes && !l->shape[k].overlay; k++)
        ;
    room->has_map = k < l->nshapes && bottom_on && minimap_on && !drawn_scene.hide;
    room->has_box = room->has_map && overlay_fade > 0.0f && !talk_hides;
    if (room->has_map) {
        char key[64];
        const char *pos = khr_setting(overlay_key(l, key, sizeof key), NULL);
        Shape box = l->shape[k];
        int larger;
        if (pos && strchr(pos, ',')) {
            box.dx = (float)atof(pos);
            box.dy = (float)atof(strchr(pos, ',') + 1);
        }
        for (larger = 0; larger < 2; larger++) {
            KhrRect *r = larger ? &room->map : &room->map_normal;
            if (larger)
                box_larger(l, &box);
            r->x0 = box.dx - l->shape[i].dx;
            r->y0 = box.dy - l->shape[i].dy;
            r->x1 = r->x0 + box.dw;
            r->y1 = r->y0 + box.dh;
        }
    }
    return 1;
}

int khr_layout_screen_view(int lower, int *x, int *y, int *w, int *h)
{
    const Layout *l;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    int i;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        Shape s;
        if (!shape_drawn(l, &l->shape[i], &s) || s.lower != lower)
            continue;
        if (s.wide)
            return *x = 0, *y = 0, *w = DS_W, *h = DS_H, 1;
        x0 = s.sx < x0 ? s.sx : x0;
        y0 = s.sy < y0 ? s.sy : y0;
        x1 = s.sx + s.sw > x1 ? s.sx + s.sw : x1;
        y1 = s.sy + s.sh > y1 ? s.sy + s.sh : y1;
    }
    if (x1 <= x0)
        return 0;
    /* a dot more each side (filtering reads beyond the edge) */
    *x = (int)x0 - 1 < 0 ? 0 : (int)x0 - 1;
    *y = (int)y0 - 1 < 0 ? 0 : (int)y0 - 1;
    *w = ((int)(x1 + 1.999f) > DS_W ? DS_W : (int)(x1 + 1.999f)) - *x;
    *h = ((int)(y1 + 1.999f) > DS_H ? DS_H : (int)(y1 + 1.999f)) - *y;
    return 1;
}

unsigned int khr_layout_look(void)
{
    const Layout *l;
    unsigned int h = 2166136261u;
    int i, k;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        Shape s;
        float v[6];
        const unsigned char *b = (const unsigned char *)v;
        const int on = shape_drawn(l, &l->shape[i], &s);
        v[0] = on ? s.dx : -1;
        v[1] = on ? s.dy : -1;
        v[2] = on ? s.dw : -1;
        v[3] = on ? s.dh : -1;
        v[4] = on ? s.opacity : -1;
        v[5] = (float)(on ? s.lower : -1) + 4.0f * (float)khr_layout_smooth();
        for (k = 0; k < (int)sizeof v; k++)
            h = (h ^ b[k]) * 16777619u;
    }
    return h;
}

int khr_layout_overlay_shown(int *x, int *y, int *w, int *h)
{
    const Layout *l;
    int i;
    if (!loaded)
        load();
    l = cur();
    for (i = l->nshapes - 1; i >= 0; i--) {
        Shape s;
        if (!l->shape[i].overlay || !shape_drawn(l, &l->shape[i], &s))
            continue;
        *x = (int)s.dx;
        *y = (int)s.dy;
        *w = (int)s.dw;
        *h = (int)s.dh;
        return 1;
    }
    return 0;
}

int khr_layout_screen_overlay_only(int lower)
{
    const Layout *l;
    int i, any = 0;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        Shape s;
        if (!shape_drawn(l, &l->shape[i], &s) || s.lower != lower)
            continue;
        if (!s.overlay)
            return 0;
        any = 1;
    }
    return any;
}

int khr_layout_shows_both(void)
{
    int x, y, w, h;
    return khr_layout_screen_view(0, &x, &y, &w, &h) && !khr_layout_screen_overlay_only(0) &&
           khr_layout_screen_view(1, &x, &y, &w, &h) && !khr_layout_screen_overlay_only(1);
}

static const char *const builtin_stacked = "shape upper to 299 0 362 272\nshape lower to 299 272 362 272\n";

/* --- Files ---------------------------------------------------------------------- */

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *text;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    text = malloc((size_t)n + 1);
    if (!text) {
        fclose(f);
        return NULL;
    }
    n = (long)fread(text, 1, (size_t)n, f);
    text[n < 0 ? 0 : n] = 0;
    fclose(f);
    return text;
}

static uint32_t key5(unsigned long rgb)
{
    return (uint32_t)(((rgb >> 16) & 255) >> 3) | (uint32_t)(((rgb >> 8) & 255) >> 3) << 8 |
           (uint32_t)((rgb & 255) >> 3) << 16;
}

static const char *const layer_names[5] = {"bg0", "bg1", "bg2", "bg3", "obj"};

static void parse_shape(Layout *l, char *args, const char *where)
{
    Shape *s;
    char *tok, *save = NULL;
    float v[8], cut[5], feather = 0;
    int nv = 0, to = 0, k;
    if (l->nshapes == MAX_SHAPES) {
        fprintf(stderr, "khrevita: layout %s: more than %d shapes\n", where, MAX_SHAPES);
        return;
    }
    s = &l->shape[l->nshapes];
    memset(s, 0, sizeof *s);
    s->opacity = 1;
    s->sw = DS_W;
    s->sh = DS_H;
    tok = strtok_r(args, " \t", &save);
    if (!tok || (strcmp(tok, "upper") && strcmp(tok, "lower"))) {
        fprintf(stderr, "khrevita: layout %s: a shape needs upper or lower\n", where);
        return;
    }
    s->lower = !strcmp(tok, "lower");
    while ((tok = strtok_r(NULL, " \t", &save))) {
        if (!strcmp(tok, "to")) {
            if (nv == 4) {
                s->sx = v[0];
                s->sy = v[1];
                s->sw = v[2];
                s->sh = v[3];
            } else if (nv != 0) {
                fprintf(stderr, "khrevita: layout %s: a source needs 4 numbers\n", where);
                return;
            }
            nv = 0;
            to |= 1;
        } else if (!strcmp(tok, "fit")) {
            to |= 2;
        } else if (!strcmp(tok, "smooth")) {
            s->smooth = 1;
        } else if (!strcmp(tok, "wide")) {
            s->wide = 1;
        } else if (!strcmp(tok, "overlay")) {
            s->overlay = 1;
        } else if (!strcmp(tok, "only") || !strcmp(tok, "without")) {
            const int only = !strcmp(tok, "only");
            tok = strtok_r(NULL, " \t", &save);
            for (k = 0; k < 5 && (!tok || strcmp(tok, layer_names[k])); k++)
                ;
            if (k == 5) {
                fprintf(stderr, "khrevita: layout %s: only and without need a layer (bg0 to bg3, obj)\n", where);
                return;
            }
            s->part = (unsigned char)(only ? 1 << k : 31 & ~(1 << k));
            s->ground = only;
        } else if (!strcmp(tok, "slice")) {
            for (k = 0; k < 5 && (tok = strtok_r(NULL, " \t", &save)); k++)
                cut[k] = (float)atof(tok);
            if (k < 5) {
                fprintf(stderr, "khrevita: layout %s: slice needs 5 numbers\n", where);
                return;
            }
            to |= 4;
        } else if (!strcmp(tok, "multiply")) {
            s->multiply = 1;
        } else if (!strcmp(tok, "feather") && (tok = strtok_r(NULL, " \t", &save))) {
            feather = (float)atof(tok);
        } else if (!strcmp(tok, "opacity") && (tok = strtok_r(NULL, " \t", &save))) {
            s->opacity = (float)atof(tok);
        } else if (!strcmp(tok, "key") && (tok = strtok_r(NULL, " \t", &save))) {
            if (s->nkeys < 4)
                s->key[s->nkeys++] = key5(strtoul(tok[0] == '#' ? tok + 1 : tok, NULL, 16));
        } else if (nv < 4) {
            v[nv++] = (float)atof(tok);
            if ((to & 1) && nv == 4) {
                s->dx = v[0];
                s->dy = v[1];
                s->dw = v[2];
                s->dh = v[3];
            }
        }
    }
    if (!(to & 1) || s->dw == 0 || s->dh == 0) {
        fprintf(stderr, "khrevita: layout %s: a shape needs `to <x> <y> <w> <h>`\n", where);
        return;
    }
    if (to & 2) { /* fit: the source's aspect, centred */
        float w, h;
        w = s->dw;
        h = s->dw * s->sh / s->sw;
        if (h > s->dh) {
            h = s->dh;
            w = s->dh * s->sw / s->sh;
        }
        s->dx += (s->dw - w) / 2;
        s->dy += (s->dh - h) / 2;
        s->dw = w;
        s->dh = h;
    }
    if (to & 4) { /* nine shapes of it */
        const Shape all = *s;
        const float n = cut[4], x[4] = {0, cut[0], all.sw - cut[2], all.sw}, y[4] = {0, cut[1], all.sh - cut[3], all.sh};
        const float u[4] = {0, cut[0] * n, all.dw - cut[2] * n, all.dw}, w[4] = {0, cut[1] * n, all.dh - cut[3] * n, all.dh};
        for (k = 0; k < 9; k++) {
            const int i = k % 3, j = k / 3;
            if (x[i + 1] <= x[i] || y[j + 1] <= y[j] || u[i + 1] <= u[i] || w[j + 1] <= w[j])
                continue;
            if (l->nshapes == MAX_SHAPES) {
                fprintf(stderr, "khrevita: layout %s: more than %d shapes\n", where, MAX_SHAPES);
                return;
            }
            s = &l->shape[l->nshapes++];
            *s = all;
            s->sx = all.sx + x[i];
            s->sy = all.sy + y[j];
            s->sw = x[i + 1] - x[i];
            s->sh = y[j + 1] - y[j];
            s->dx = all.dx + u[i];
            s->dy = all.dy + w[j];
            s->dw = u[i + 1] - u[i];
            s->dh = w[j + 1] - w[j];
        }
        return;
    }
    if (feather > 0 && feather < s->sw && l->nshapes + FEATHER_STEPS < MAX_SHAPES) { /* its left edge comes in by steps */
        const Shape all = *s;
        const float each = feather / FEATHER_STEPS, n = all.dw / all.sw;
        for (k = 0; k < FEATHER_STEPS; k++) {
            s = &l->shape[l->nshapes++];
            *s = all;
            s->sx = all.sx + (float)k * each;
            s->sw = each;
            s->dx = all.dx + (float)k * each * n;
            s->dw = each * n;
            s->opacity = all.opacity * ((float)k + 0.5f) / FEATHER_STEPS;
        }
        s = &l->shape[l->nshapes];
        *s = all;
        s->sx += feather;
        s->sw -= feather;
        s->dx += feather * n;
        s->dw -= feather * n;
    }
    l->nshapes++;
}

/* A condition, `!` before it negating it, for rule `r` */
static void parse_cond(Rule *r, const char *tok, const char *where)
{
    int neg = 0, c;
    if (*tok == '!') {
        neg = 1;
        tok++;
    }
    for (c = 0; c < C_COUNT && (c >= C_OVERLAY ? strncmp(tok, cond_names[c], strlen(cond_names[c])) : strcmp(tok, cond_names[c])); c++)
        ;
    if (c == C_COUNT || r->ncond == 8) {
        fprintf(stderr, "khrevita: %s: unknown condition %s\n", where, tok);
        return;
    }
    r->cond[r->ncond] = c;
    r->arg[r->ncond] = c >= C_OVERLAY ? atoi(tok + strlen(cond_names[c])) & 255 : 0;
    r->neg[r->ncond++] = neg;
}

static char *read_layout(const char *name, char *path, size_t n)
{
    snprintf(path, n, "%s/%s.txt", dir, name);
    return dir[0] ? read_file(path) : NULL;
}

static void parse_layout(Layout *l, char *text, const char *where)
{
    static int depth, group; /* (an included file's shapes belong to the `if` it stands under) */
    const int outer = group;
    char *line, *save = NULL;
    if (l->ngroups == 0) {
        l->ngroups = 1;
        group = 0;
    }
    for (line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *hash = strchr(line, '#'), *cr = strchr(line, '\r');
        if (cr)
            *cr = 0;
        /* a '#' starts a comment unless it is a colour's */
        while (hash && hash > line && hash[-1] != ' ' && hash[-1] != '\t')
            hash = strchr(hash + 1, '#');
        if (hash && (hash == line || hash[1] == ' ' || hash[1] == 0 || !strchr("0123456789abcdefABCDEF", hash[1])))
            *hash = 0;
        while (*line == ' ' || *line == '\t')
            line++;
        if (!strncmp(line, "shape ", 6)) {
            int i = l->nshapes;
            parse_shape(l, line + 6, where);
            for (; i < l->nshapes; i++) {
                l->shape[i].group = group;
                memcpy(l->shape[i].split, l->split, sizeof l->split);
                l->designed |= l->shape[i].part != 0;
            }
        } else if (!strncmp(line, "if", 2) && (line[2] == 0 || line[2] == ' ')) { /* the shapes from here to the next `if` */
            char *tok, *s2 = NULL;
            group = 0;
            for (tok = strtok_r(line + 2, " \t", &s2); tok; tok = strtok_r(NULL, " \t", &s2)) {
                if (!group) {
                    if (l->ngroups == MAX_GROUPS) {
                        fprintf(stderr, "khrevita: layout %s: more than %d if lines\n", where, MAX_GROUPS - 1);
                        break;
                    }
                    group = l->ngroups++;
                    memset(&l->group[group], 0, sizeof l->group[group]);
                }
                parse_cond(&l->group[group], tok, where);
            }
        } else if (!strncmp(line, "include ", 8)) {
            char path[320], name[32], *more;
            if (sscanf(line + 8, "%31s", name) == 1 && depth < 4 && (more = read_layout(name, path, sizeof path))) {
                depth++;
                parse_layout(l, more, path);
                depth--;
                free(more);
            } else {
                fprintf(stderr, "khrevita: layout %s: cannot include %s\n", where, line + 8);
            }
        } else if (!strncmp(line, "columns ", 8)) {
            if (sscanf(line + 8, "%f %f %f", &l->split[0], &l->split[1], &l->split[2]) != 3)
                l->split[0] = 0;
        } else if (!strncmp(line, "counter ", 8))
            sscanf(line + 8, "%f %f", &l->counter_x, &l->counter_y);
        else if (!strcmp(line, "designed"))
            l->designed = 1;
        else if (!strncmp(line, "fill ", 5))
            l->fill = (uint32_t)strtoul(line + 5 + (line[5] == '#'), NULL, 16);
        else if (*line)
            fprintf(stderr, "khrevita: layout %s: unknown line \"%s\"\n", where, line);
    }
    group = outer;
}

static int layout_index(const char *name)
{
    char path[320], *text;
    int i;
    for (i = 0; i < nlayouts; i++)
        if (!strcmp(layouts[i].name, name))
            return i;
    if (nlayouts == MAX_LAYOUTS)
        return 0;
    if (!(text = read_layout(name, path, sizeof path))) {
        fprintf(stderr, "khrevita: layout %s not found: both screens stacked instead\n", path);
        return 0;
    }
    memset(&layouts[nlayouts], 0, sizeof layouts[nlayouts]);
    snprintf(layouts[nlayouts].name, sizeof layouts[nlayouts].name, "%s", name);
    parse_layout(&layouts[nlayouts], text, path);
    free(text);
    return nlayouts++;
}

static void load(void)
{
    static const char *const dirs[] = {"ux0:data/khrevita/layouts", "app0:layouts", "layouts"};
    char path[320], *text = NULL, *line, *save = NULL;
    const char *env = getenv("KHR_LAYOUTS");
    size_t i;
    loaded = 1;
    /* layout 0: both screens stacked, built in */
    memset(&layouts[0], 0, sizeof layouts[0]);
    snprintf(layouts[0].name, sizeof layouts[0].name, "stacked-builtin");
    {
        char *copy = strdup(builtin_stacked);
        parse_layout(&layouts[0], copy, "built-in");
        free(copy);
    }
    nlayouts = 1;
    if (env && *env) {
        snprintf(dir, sizeof dir, "%s", env);
        snprintf(path, sizeof path, "%s/rules.txt", dir);
        text = read_file(path);
    }
    for (i = 0; !text && i < sizeof dirs / sizeof dirs[0]; i++) {
        snprintf(dir, sizeof dir, "%s", dirs[i]);
        snprintf(path, sizeof path, "%s/rules.txt", dir);
        text = read_file(path);
    }
    if (!text) {
        dir[0] = 0;
        fprintf(stderr, "khrevita: no layouts/rules.txt: both screens stacked\n");
        return;
    }
    fprintf(stderr, "khrevita: layouts from %s\n", dir);
    for (line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *tok, *s2 = NULL;
        Rule *r;
        if (strchr(line, '#'))
            *strchr(line, '#') = 0;
        tok = strtok_r(line, " \t\r", &s2);
        if (!tok)
            continue;
        if (strcmp(tok, "rule") || !(tok = strtok_r(NULL, " \t\r", &s2)) || nrules == MAX_RULES) {
            fprintf(stderr, "khrevita: layouts/rules.txt: not a rule: %s\n", line);
            continue;
        }
        r = &rules[nrules];
        memset(r, 0, sizeof *r);
        {
            char name[32];
            snprintf(name, sizeof name, "%s", tok);
            r->layout = layout_index(name);
        }
        while ((tok = strtok_r(NULL, " \t\r", &s2))) {
            if (!strcmp(tok, "if"))
                continue;
            if (!strcmp(tok, "hide-overlays")) {
                r->hide = 1;
                continue;
            }
            parse_cond(r, tok, "layouts/rules.txt");
        }
        nrules++;
    }
    free(text);
    for (i = 0; i < (size_t)nlayouts; i++)
        if (!strcmp(layouts[i].name, "field"))
            field_index = (int)i;
        else if (!strcmp(layouts[i].name, "menu"))
            menu_index = (int)i;
        else if (!strcmp(layouts[i].name, "title"))
            title_index = (int)i;
        else if (!strcmp(layouts[i].name, "movie"))
            movie_index = (int)i;
    if (menu_index > 0) {
        menu_big = layout_index("menubig");
        menu_alone = layout_index("menufull");
    }
    if (movie_index > 0)
        movie_full = layout_index("moviefull");
    if (field_index > 0)
        for (i = 0; i < KHR_VIEW_COUNT; i++)
            variant[i] = i == 0 ? field_index : layout_index(view_files[i]);
    if ((env = getenv("KHR_LAYOUT")) && *env)
        forced = layout_index(env); /* by hand, for tests */
}

/* --- Scenes ---------------------------------------------------------------------- */

/* The game's state bytes (DS addresses from KH Melon Mix's Re:coded plugin, US) */
extern unsigned char data_0205a8c0[]; /* the area: 4 playable, 3 world selection, 1-2 menus */
extern unsigned char data_02056e90[]; /* 3: a cutscene */
extern unsigned int data_020569cc[];  /* +4 (0x020569d0): 1 paused */

static uint32_t io32(uint32_t off)
{
    return *(volatile uint32_t *)(khr_hw_io + off);
}

int khr_layout_paused(void)
{
    return ((const unsigned char *)data_020569cc)[4] == 1;
}

extern unsigned char *data_ov039_020bea00; /* the menus' state */

/* The menus give their state back some VBlanks before their overlay goes (ShutdownOverlay, a port patch): from then on it is not read
 * any more, as something else may lie there. The menu that was open counts until the overlay goes. */
static unsigned int menus_left; /* the load of the overlay that has done so (khr_overlay_loaded) */
static int menus_left_mode;

/* Which of its menus the game has open (InitOverlayState: the main menu 0, the save point's 1, CONTINUE, the shop, ...); -1: none */
static int menus_mode(void)
{
    if (!khr_overlay_there(39) || !data_ov039_020bea00)
        return -1;
    return khr_overlay_loaded(39) == menus_left ? menus_left_mode : *(const int *)(data_ov039_020bea00 + 0xc994);
}

void khr_layout_menus_leave(void)
{
    const int mode = menus_mode();
    menus_left_mode = mode;
    menus_left = khr_overlay_loaded(39);
}

extern unsigned char *data_ov034_020c0f80[2]; /* the screen after a system sector's floor: its parameters and its state */

extern unsigned char *data_020603c8[]; /* the game's tasks (Obj_UpdateAll); 3: the first, each with the next at 0xc */

/* The title's phase (EnterPanelPhase): 6 is its menu, the logos and notices come before it */
static int title_menu(void)
{
    const unsigned char *task = khr_overlay_there(0) ? data_020603c8[3] : NULL;
    int n;
    for (n = 0; task && n < 64; n++, task = *(unsigned char *const *)(task + 0xc))
        if (*(const unsigned int *)(task + 0x24) == 0x66ec) { /* the title's, by the size of its state (Data_ov000_02063860) */
            const unsigned char *state = *(unsigned char *const *)(task + 0x20);
            return state && *(const int *)(state + 0x2c) == 6;
        }
    return 0;
}

/* What that screen shows (SetResultsMode): 0 and 1 the wager for the next floor, 2 how the challenge ended, 3 the rewards, 4 and 5 its questions;
 * -1: it is not there. It sets the next one and then mostly fades the present one out: `results_shown` follows in the
 * dark, or after a few VBlanks (with the picture standing still) where no fade comes. */
static int results_mode(void)
{
    return khr_overlay_there(34) && data_ov034_020c0f80[1] ? *(const int *)(data_ov034_020c0f80[1] + 0x6bc8) : -1;
}

extern unsigned char *data_ov015_0207e960; /* Tag Mode's state (InitPanelState); its first byte: which of its steps runs */

/* What Tag Mode shows: 0 the floor code and challenge to choose, and saving before it starts, 1 the sky, 2 a letter with its scratch card, 3 a letter with a new note (khr_note.c); -1: it is not there */
static int tag_mode(void)
{
    static const signed char page[8] = {0, 0, 1, 1, 1, 2, 1, 0};
    const signed char step = (signed char)(khr_overlay_there(15) && data_ov015_0207e960 ? data_ov015_0207e960[0] : -1);
    return step < 0 || step >= 8 ? -1 : page[step] == 2 && khr_note_reading() ? 3 : page[step];
}

extern unsigned char *data_ov013_02074ce0[8]; /* the Avatar Sector's state (InitPanelScene); its first byte: which of its steps runs */

/* What the Avatar Sector shows: 0 the list of floors, 1 a floor's challenge before it (step 6) or what it brought (7), 2 the list on a tenth
 * floor, which is nobody's; -1: it is not there */
static int sector_page(void)
{
    const signed char step = (signed char)(khr_overlay_there(13) && data_ov013_02074ce0[0] ? data_ov013_02074ce0[0][0] : -1);
    return step < 0 ? -1 : step == 6 || step == 7 ? 1 : ((signed char)data_ov013_02074ce0[0][0x2f0] + 1) % 10 == 0 ? 2 : 0; /* 0x2f0: the row chosen */
}

static int results_shown = -1;
static float engine_shown(int b);
static int lower_black(void);

static void results_update(void)
{
    static int wait;
    const float up = engine_shown((*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) == 0);
    const int now = results_mode();
    if (now == results_shown || now < 0 || results_shown < 0 || (now <= 2 && results_shown <= 2) || /* (0 to 2 are drawn over each other) */
        up <= 0.0f || (up >= 1.0f && ++wait > 4)) {
        results_shown = now;
        wait = 0;
    } else if (up >= 1.0f && wait > 1)
        frozen = 2;
}

/* The menus' status page (overlay 73), as its InitStatusMenu lays it out: at 0 the page shown, at 0x14 whether its list has the buttons.
 * The menus' state (overlay 39) points to it, and has NULL there while it is not. */
static const unsigned char *status_menu(void)
{
    static const unsigned char over[] = { 82, 83, 86, 90, 92, 94, 96, 98, 100, 102 }; /* other menus' lower screens, which take its place: nobody unloads it */
    int i;
    if (menus_mode() < 0 || khr_overlay_loaded(39) == menus_left || !khr_overlay_there(73))
        return NULL;
    for (i = 0; i < (int)sizeof over; i++)
        if (khr_overlay_newer(over[i], 73))
            return NULL;
    return *(unsigned char *const *)(data_ov039_020bea00 + 0xc99c);
}

static int cond_holds(int c)
{
    const uint32_t a = io32(0);
    const int a3d = (a & 8) && (a & 0x100) && ((a >> 16) & 3) == 1;
    const int top_is_a = (*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0;
    switch (c) {
    case C_3D_UPPER: return a3d && top_is_a;
    case C_3D_LOWER: return a3d && !top_is_a;
    case C_PLAYABLE: return data_0205a8c0[0] == 4;
    case C_MENU: return data_0205a8c0[0] == 1 || data_0205a8c0[0] == 2;
    case C_WORLD: return data_0205a8c0[0] == 3;
    case C_CUTSCENE: return data_02056e90[0] == 3;
    case C_PAUSE: return khr_layout_paused();
    case C_NEVER: return 0;
    case C_MOVIE: return khr_movie_shown();
    case C_TITLE: return khr_overlay_there(0);
    case C_TITLE_MENU: return title_menu();
    case C_LOWER_DARK: return lower_black();
    case C_ONE_MENUS: return menus == KHR_MENUS_ONE;
    case C_STATUS_FOCUS: return status_menu() && *(const int *)(status_menu() + 0x14) != 0;
    case C_OVERLAY:
    case C_MENUS:
    case C_RESULTS:
    case C_TAG:
    case C_SECTOR:
    case C_STATUS: return 0; /* (each its own number: rule_cond) */
    default: return 1;
    }
}

extern int data_0205a924[]; /* the camera in use; its place, up and target at +0x218 */
int khr_camera_look(void)
{
    const int *at = data_0205a924 + 0x218 / 4;
    const double x = at[0] - at[6], y = at[1] - at[7], z = at[2] - at[8];
    return (int)__builtin_sqrt(x * x + y * y + z * z);
}

extern unsigned char *data_0205fe0c; /* the session's work; its options at 0x2878, as Camera_LoadOptionFlags_020c2ae0 reads them */
int khr_camera_inverted(void)
{
    return data_0205fe0c ? (data_0205fe0c[0x2878] >> 5) & 3 : 0;
}

extern unsigned int *data_ov021_020b56a0; /* which camera the stage has (func_ov021_020af738): 1 the side-scrolling one */
int khr_layout_in_field(void)
{
    if (((io32(0x350) >> 16) & 31) == 0 || !khr_overlay_there(21) || !data_ov021_020b56a0)
        return 0; /* (a see-through rear plane: people over a painted room) */
    if (getenv("KHR_TRACE_PHOTO"))
        fprintf(stderr, "khrevita: photo: camera %u\n", *data_ov021_020b56a0);
    /* (the camera's last: as a room goes its block is given back, and the others say so) */
    return cond_holds(C_3D_UPPER) && cond_holds(C_PLAYABLE) && !cond_holds(C_CUTSCENE) && !cond_holds(C_PAUSE) && !cond_holds(C_MOVIE) && *data_ov021_020b56a0 != 1;
}

void khr_layout_set_photo(int on)
{
    photo = on;
}

/* How much of the bottom screen shows (1 all, 0 none): 0 when its engine shows nothing (display off,
 * forced blank) or the game has faded it to black (master brightness or a darkening of every layer);
 * overlays of it fade with it rather than copy a black box over the picture. */
static float engine_shown(int b)
{
    const uint8_t *io = khr_hw_io + (b ? 0x1000 : 0);
    const uint32_t dispcnt = (uint32_t)io[0] | (uint32_t)io[1] << 8 | (uint32_t)io[2] << 16 | (uint32_t)io[3] << 24;
    const unsigned master = (unsigned)(io[0x6c] | io[0x6d] << 8), bldcnt = (unsigned)(io[0x50] | io[0x51] << 8);
    unsigned display = (dispcnt >> 16) & 3, f;
    float shown = 1;
    if (b)
        display &= 1;
    if (display == 0 || (dispcnt & 0x80))
        return 0;
    if ((master >> 14) == 2) {
        f = master & 31;
        shown = 1.0f - (float)(f > 16 ? 16 : f) / 16.0f;
    }
    if (((bldcnt >> 6) & 3) == 3 && (bldcnt & 0x3f) == 0x3f) {
        f = io[0x54] & 31;
        if (1.0f - (float)(f > 16 ? 16 : f) / 16.0f < shown)
            shown = 1.0f - (float)(f > 16 ? 16 : f) / 16.0f;
    }
    return shown;
}

static float lower_shown(void)
{
    return engine_shown((*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) != 0);
}

/* Whether the game leaves the lower screen black beside a lit upper one. While both are dark it is as it was: a fade says nothing about it. */
static int lower_black(void)
{
    static int dark;
    if (engine_shown((*(volatile uint16_t *)(khr_hw_io + 0x304) & 0x8000) == 0) > 0.0f)
        dark = lower_shown() <= 0.0f;
    return dark;
}

/* Condition `j` of rule `r`, before its `!`; `mask`: those without a number */
static int rule_cond(const Rule *r, int j, int mask)
{
    if (r->cond[j] == C_OVERLAY)
        return khr_overlay_there(r->arg[j]) != 0;
    if (r->cond[j] == C_MENUS)
        return menus_mode() == r->arg[j];
    if (r->cond[j] == C_RESULTS)
        return results_shown == r->arg[j];
    if (r->cond[j] == C_TAG)
        return tag_mode() == r->arg[j];
    if (r->cond[j] == C_SECTOR)
        return sector_page() == r->arg[j];
    if (r->cond[j] == C_STATUS)
        return status_menu() && status_menu()[0] == r->arg[j];
    return (mask >> r->cond[j]) & 1;
}

static int rule_holds(const Rule *r, int mask)
{
    int j;
    for (j = 0; j < r->ncond; j++)
        if (r->cond[j] != C_ALWAYS && rule_cond(r, j, mask) == r->neg[j])
            return 0;
    return 1;
}

static int cond_mask(void)
{
    int i, mask = 0;
    for (i = 1; i < C_OVERLAY; i++)
        mask |= cond_holds(i) << i;
    return mask;
}

/* What the rules choose for the game as it is now */
static Scene choose(int mask)
{
    Scene s = {0, 0, 0};
    int i;
    for (i = 0; i < nrules; i++)
        if (rule_holds(&rules[i], mask)) {
            s.layout = rules[i].layout;
            s.hide = rules[i].hide;
            break;
        }
    if (forced >= 0 || (!auto_on && field_index > 0)) {
        s.layout = forced >= 0 ? forced : field_index; /* locked: the field view everywhere */
        s.hide = 0;
    }
    return s;
}

static unsigned int groups_of(const Layout *l, int mask)
{
    unsigned int g = 1;
    int i;
    for (i = 1; i < l->ngroups; i++)
        g |= (unsigned int)rule_holds(&l->group[i], mask) << i;
    return g;
}

void khr_layout_latch(void)
{
    drawn_scene = now;
}

static void choose_now(void)
{
    const int mask = cond_mask();
    if (!loaded)
        return;
    now = choose(mask);
    now.groups = groups_of(&layouts[now.layout], mask);
    candidate = now.layout * 2 + now.hide;
    khr_layout_latch();
}

int khr_layout_frozen(void)
{
    return frozen > 0;
}

/* Whether a notice at the edge of the upper screen (khr_hud_notice) lies where the minimap is. */
static int notice_on_map(void)
{
    const Layout *l = cur();
    const int cols = khr_layout_wide_columns();
    const KhrHudPlan *plan = khr_hud_now;
    Shape upper, map;
    int i, r, c, have = 0;
    for (r = 0; r < KHR_HUD_ROWS && !khr_hud_notice[r]; r++)
        ;
    if (r == KHR_HUD_ROWS)
        return 0;
    for (i = 0; i < l->nshapes; i++)
        if (l->shape[i].overlay) {
            shape_drawn(l, &l->shape[i], &map); /* (its place, also while it is hidden) */
            have |= 1;
        } else if (!l->shape[i].lower) {
            shape_drawn(l, &l->shape[i], &upper);
            have |= 2;
        }
    if (have != 3 || upper.lower)
        return 0;
    for (; r < KHR_HUD_ROWS; r++) {
        const uint32_t cells = khr_hud_notice[r];
        const float dot_y = upper.dh / (float)upper.sh, y = upper.dy + (float)(8 * r - upper.sy) * dot_y;
        if (!cells || y >= map.dy + map.dh || y + 8 * dot_y <= map.dy)
            continue;
        for (c = 0; c < KHR_HUD_COLS; c++) {
            const float beside = upper.wide ? (float)cols : 0.0f, dot = upper.dw / ((float)upper.sw + 2 * beside);
            const float moved = !plan->on ? 0.0f : c < KHR_HUD_COLS / 2 ? -beside : beside;
            const float x = upper.dx + ((float)(8 * c - upper.sx) + beside + moved) * dot;
            if ((cells >> c & 1) && x < map.dx + map.dw && x + 8 * dot > map.dx)
                return 1;
        }
    }
    return 0;
}

void khr_layout_update(void)
{
    static int trace = -1, last_mask = -1, last_page = -1, last_menus = -1, was_dark;
    static unsigned long long last_there[2];
    unsigned long long there[2] = { 0, 0 };
    int mask;
    const int page = status_menu() ? status_menu()[0] : -1;
    Scene next;
    unsigned int groups;
    int i, hold, dark;
    if (!loaded)
        load();
    settings();
    results_update();
    mask = cond_mask();
    overlay_fade = lower_shown();
    { /* gone in 8 VBlanks; back when no message has stood there for 20 (between the pages of a talk) */
        static int quiet;
        quiet = khr_hud_message || (talk_hides && notice_on_map()) ? 0 : quiet < 20 ? quiet + 1 : 20;
        talk_fade += quiet < 20 ? -0.125f : 0.125f;
        talk_fade = talk_fade < 0 ? 0 : talk_fade > 1 ? 1 : talk_fade;
    }
    if (trace < 0)
        trace = getenv("KHR_TRACE_LAYOUT") != NULL;
    next = choose(mask);
    if (next.layout * 2 + next.hide == candidate) {
        candidate_frames++;
    } else {
        candidate = next.layout * 2 + next.hide;
        candidate_frames = 1;
    }
    /* How long a scene has to last: from one designed screen to another at once (both are drawn from the same parts), and also while
     * nothing is to be seen of the change; the menus come out of the dark sooner than 8 VBlanks after they are there, some in the
     * very frame that they come in (a floor's result in the Avatar Sector): so the frame before counts as well. */
    dark = engine_shown(0) <= 0.0f && engine_shown(1) <= 0.0f;
    hold = menus == KHR_MENUS_ONE && (dark || was_dark) ? 1 : layouts[now.layout].designed && layouts[next.layout].designed ? 2 : 8;
    was_dark = dark;
    if (frozen > 0)
        frozen--;
    if ((candidate_frames >= hold || forced >= 0 || !auto_on) &&
        now.layout * 2 + now.hide != candidate) {
        now = next;
        now.groups = groups_of(&layouts[now.layout], mask);
        if (trace)
            fprintf(stderr, "khrevita: frame %lu: layout %s%s\n", khr_frame_number(), layouts[now.layout].name,
                    now.hide ? " (no overlays)" : "");
    } else if ((groups = groups_of(&layouts[now.layout], mask)) != now.groups || (layouts[now.layout].designed && page != last_page)) {
        /* The status page turns, or its list gets the buttons: the game draws the new page over the old one in the next two
         * VBlanks. The picture before stays until that is done. */
        now.groups = groups;
        if (engine_shown(0) > 0.0f || engine_shown(1) > 0.0f) /* (in the dark nobody sees it, and the fade in waits for nothing) */
            frozen = 3;
        if (trace)
            fprintf(stderr, "khrevita: frame %lu: layout %s, groups %x\n", khr_frame_number(), layouts[now.layout].name, now.groups);
    }
    last_page = page;
    for (i = 0; trace && i < 128; i++)
        there[i >> 6] |= (unsigned long long)(khr_overlay_there(i) != 0) << (i & 63);
    if (trace && (mask != last_mask || menus_mode() != last_menus || there[0] != last_there[0] || there[1] != last_there[1])) {
        fprintf(stderr, "khrevita: frame %lu: scene", khr_frame_number());
        for (i = 1; i < C_COUNT; i++)
            if ((mask >> i) & 1)
                fprintf(stderr, " %s", cond_names[i]);
        fprintf(stderr, " (area %u, menus:%d, overlays", data_0205a8c0[0], menus_mode());
        for (i = 0; i < 128; i++)
            if ((there[i >> 6] >> (i & 63)) & 1)
                fprintf(stderr, " %d", i);
        fprintf(stderr, ")\n");
        last_there[0] = there[0];
        last_there[1] = there[1];
        last_mask = mask;
        last_menus = menus_mode();
    }
}

static int shown_index(void)
{
    return (preview_field || photo) && field_index > 0 ? field_index : drawn_scene.layout;
}

const char *khr_layout_name(void)
{
    if (!loaded)
        load();
    return cur()->name;
}

/* F1 on Linux: the next field view */
void khr_layout_cycle(int dir_)
{
    khr_layout_set_view((khr_layout_view() + KHR_VIEW_COUNT + dir_) % KHR_VIEW_COUNT);
}

/* Whether a `wide` shape shows only the DS's own columns, black at both sides, though it was drawn wider (set for each
 * frame by the thread that draws it). */
static int middle_only;
void khr_layout_set_middle_only(int on)
{
    middle_only = on;
}

int khr_layout_wide_columns(void)
{
    const Layout *l;
    int i;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++)
        if (!l->shape[i].lower && l->shape[i].wide) {
            /* the DS's dots the rectangle's width holds at the source's height, less the 256 */
            const float cols = l->shape[i].dw * (float)DS_H / l->shape[i].dh;
            int each = (int)((cols - DS_W) / 2);
            return each > 0 ? (each > 256 ? 256 : each) : 0;
        }
    return 0;
}

int khr_layout_sharp_size(int lower, int cols, int level, int *w, int *h)
{
    const Layout *l;
    const float span = (float)(DS_W + 2 * cols);
    float pw = 0, ph = 0;
    int i;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        Shape s;
        if (!shape_drawn(l, &l->shape[i], &s) || s.lower != lower)
            continue;
        if (s.nkeys || s.opacity < 1.0f || s.part || s.multiply)
            return 0;
        pw = s.dw * span / (s.wide ? span : s.sw) > pw ? s.dw * span / (s.wide ? span : s.sw) : pw;
        ph = s.dh * DS_H / s.sh > ph ? s.dh * DS_H / s.sh : ph;
    }
    if (level == 1) { /* twice the DS's, unless that is more than is shown */
        pw = pw > 2 * span ? 2 * span : pw;
        ph = ph > 2 * DS_H ? 2 * DS_H : ph;
    }
    if (pw < DS_W || ph < DS_H || pw > 2 * CW || ph > 2 * CH)
        return 0; /* shown no larger than the DS's own */
    *w = (int)(pw + 0.5f);
    *h = (int)(ph + 0.5f);
    return 1;
}

int khr_layout_parts(int lower, unsigned char masks[KHR_LAYOUT_PARTS])
{
    const Layout *l;
    int i, k, n = 0;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        const Shape *s = &l->shape[i];
        if (!s->part || s->lower != lower || (s->group && !((drawn_scene.groups >> s->group) & 1)))
            continue;
        for (k = 0; k < n && masks[k] != s->part; k++)
            ;
        if (k == n && n < KHR_LAYOUT_PARTS)
            masks[n++] = s->part;
    }
    return n;
}

int khr_layout_shows_whole(int lower)
{
    const Layout *l;
    int i;
    if (!loaded)
        load();
    l = cur();
    for (i = 0; i < l->nshapes; i++) {
        Shape s;
        if (shape_drawn(l, &l->shape[i], &s) && s.lower == lower && !s.part)
            return 1;
    }
    return 0;
}

/* The layout to draw: the menus' ordinary one for a picture whose parts are not there (the layout chosen while it was drawn, a screen
 * from the software engine). */
static const Layout *with_parts(const Layout *l, int (*there)(int lower, unsigned int mask))
{
    int i;
    for (i = 0; i < l->nshapes; i++)
        if (l->shape[i].part && (!l->shape[i].group || ((drawn_scene.groups >> l->shape[i].group) & 1)) && !there(l->shape[i].lower, l->shape[i].part))
            return &layouts[effective(menu_index > 0 ? menu_index : 0)];
    return l;
}

/* --- Software ---------------------------------------------------------------------- */

static int keyed(const Shape *s, uint32_t c)
{
    const uint32_t c5 = ((c >> 16) & 255) >> 3 | (((c >> 8) & 255) >> 3) << 8 | ((c & 255) >> 3) << 16;
    int k;
    for (k = 0; k < s->nkeys; k++)
        if (s->key[k] == c5)
            return 1;
    return 0;
}

static struct {
    unsigned int mask;
    uint32_t argb[DS_W * DS_H];
} soft_part[2][KHR_LAYOUT_PARTS];

void khr_layout_set_part(int lower, unsigned int mask, const uint32_t *argb)
{
    int i;
    for (i = 0; i < KHR_LAYOUT_PARTS && soft_part[lower][i].mask && soft_part[lower][i].mask != mask; i++)
        ;
    if (!argb) /* all of the screen's gone */
        for (i = 0; i < KHR_LAYOUT_PARTS; i++)
            soft_part[lower][i].mask = 0;
    else if (i < KHR_LAYOUT_PARTS) {
        soft_part[lower][i].mask = mask;
        memcpy(soft_part[lower][i].argb, argb, sizeof soft_part[lower][i].argb);
    }
}

static const uint32_t *soft_part_of(int lower, unsigned int mask)
{
    int i;
    for (i = 0; i < KHR_LAYOUT_PARTS; i++)
        if (soft_part[lower][i].mask == mask)
            return soft_part[lower][i].argb;
    return NULL;
}

static int soft_part_there(int lower, unsigned int mask)
{
    return soft_part_of(lower, mask) != NULL;
}

void khr_layout_render(const uint32_t *upper, const uint32_t *lower, uint32_t *out)
{
    const Layout *l;
    int i, x, y;
    if (!loaded)
        load();
    l = with_parts(cur(), soft_part_there);
    for (i = 0; i < CW * CH; i++)
        out[i] = l->fill;
    for (i = 0; i < l->nshapes; i++) {
        Shape drawn;
        const Shape *s = &drawn;
        if (!shape_drawn(l, &l->shape[i], &drawn))
            continue;
        const uint32_t *src = s->part ? soft_part_of(s->lower, s->part) : s->lower ? lower : upper;
        const int x0 = (int)(s->dx + 0.5f) < 0 ? 0 : (int)(s->dx + 0.5f);
        const int y0 = (int)(s->dy + 0.5f) < 0 ? 0 : (int)(s->dy + 0.5f);
        int x1 = (int)(s->dx + s->dw + 0.5f), y1 = (int)(s->dy + s->dh + 0.5f);
        const int alpha = (int)(s->opacity * 256 + 0.5f);
        x1 = x1 > CW ? CW : x1;
        y1 = y1 > CH ? CH : y1;
        for (y = y0; y < y1; y++) {
            int sy = (int)(s->sy + ((float)y + 0.5f - s->dy) * s->sh / s->dh);
            sy = sy < 0 ? 0 : sy >= DS_H ? DS_H - 1 : sy;
            for (x = x0; x < x1; x++) {
                int sx = (int)(s->sx + ((float)x + 0.5f - s->dx) * s->sw / s->dw);
                uint32_t c, *o = &out[y * CW + x];
                sx = sx < 0 ? 0 : sx >= DS_W ? DS_W - 1 : sx;
                c = src[sy * DS_W + sx];
                if ((s->part && !(c >> 24)) || (s->nkeys && keyed(s, c)))
                    continue;
                if (s->multiply) {
                    uint32_t r = 0;
                    int sh;
                    for (sh = 0; sh < 24; sh += 8) {
                        const uint32_t p = (src[(int)s->sy * DS_W + (int)s->sx] >> sh) & 255, a = (c >> sh) & 255;
                        r |= ((a >= p ? 255 : (a * 255 + p / 2) / p) * ((*o >> sh) & 255) + 127) / 255 << sh;
                    }
                    *o = r;
                } else if (alpha >= 256) {
                    *o = c & 0xffffff;
                } else {
                    uint32_t r = 0;
                    int sh;
                    for (sh = 0; sh < 24; sh += 8) {
                        const int a = (int)((c >> sh) & 255), b = (int)((*o >> sh) & 255);
                        r |= (uint32_t)((a * alpha + b * (256 - alpha)) >> 8) << sh;
                    }
                    *o = r;
                }
            }
        }
    }
}

int khr_layout_touch(int x, int y, int held, int *dsx, int *dsy)
{
    static const Layout *from;
    static int piece;
    const Layout *l;
    Shape s;
    float px, py;
    if (!loaded)
        load();
    l = cur();
    /* A finger that slides goes on in the piece it began on, outside its rectangle too (a scroll bar, a dial or the board pulled past
     * the edge), to the edge of the DS's screen. */
    if (!held || from != l || !shape_drawn(l, &l->shape[piece], &s) || !s.lower) {
        from = NULL;
        for (piece = l->nshapes - 1; piece >= 0; piece--)
            if (shape_drawn(l, &l->shape[piece], &s) && s.lower && !s.ground && x >= s.dx && y >= s.dy && x < s.dx + s.dw && y < s.dy + s.dh)
                break;
        if (piece < 0)
            return 0;
        from = l;
    }
    px = s.sx + ((float)x + 0.5f - s.dx) * s.sw / s.dw;
    py = s.sy + ((float)y + 0.5f - s.dy) * s.sh / s.dh;
    *dsx = px < 0.0f ? 0 : px > 255.0f ? 255 : (int)px;
    *dsy = py < 0.0f ? 0 : py > 191.0f ? 191 : (int)py;
    return 1;
}

/* --- GL ES 2 ---------------------------------------------------------------------- */

static const char *vs_source = "attribute vec4 a_pos;\n" /* clip x, y; texture u, v */
                               "varying vec2 v_uv;\n"
                               "void main() { v_uv = a_pos.zw; gl_Position = vec4(a_pos.xy, 0.0, 1.0); }\n";
/* keys compared in 5 bits a channel (the composed colour's top 5 bits are the DS's), with weights:
 * no branches (the Vita's shader compiler, docs/port/vita.md) */
static const char *fs_source =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_key0, u_key1, u_key2, u_key3;\n" /* rgb in 5 bits, w: in use */
    "uniform float u_opacity;\n"
    "varying vec2 v_uv;\n"
    "float hit(vec3 c, vec4 k) { return k.w * (1.0 - step(0.5, dot(abs(c - k.rgb), vec3(1.0)))); }\n"
    "void main() {\n"
    "    vec4 t = texture2D(u_tex, v_uv);\n"
    "    vec3 c5 = floor(t.rgb * 255.0 / 8.0 + 0.01);\n"
    "    float h = max(max(hit(c5, u_key0), hit(c5, u_key1)), max(hit(c5, u_key2), hit(c5, u_key3)));\n"
    "    gl_FragColor = vec4(t.rgb, t.a * u_opacity * (1.0 - h));\n"
    "}\n";

/* the same without keys (most shapes): one texture read a pixel of the 960x544 screen, where the keyed
 * program's comparisons cost the GPU several milliseconds a frame; the same colour when no key is in use */
static const char *fs_plain_source =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform float u_opacity;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 t = texture2D(u_tex, v_uv);\n"
    "    gl_FragColor = vec4(t.rgb, t.a * u_opacity);\n"
    "}\n";

/* `multiply`, for the blending GL_DST_COLOR, GL_ZERO: only the title's logo */
static const char *fs_multiply_source =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec2 u_paper;\n"
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec3 paper = max(texture2D(u_tex, u_paper).rgb, vec3(0.004));\n"
    "    gl_FragColor = vec4(min(texture2D(u_tex, v_uv).rgb / paper, vec3(1.0)), 1.0);\n"
    "}\n";

/* the picture kept, laid down with each engine's master brightness (its alpha: 0 where a dot is the upper screen's, 1 the lower's) */
static const char *fs_fade_source =
    "precision mediump float;\n"
    "uniform sampler2D u_tex;\n"
    "uniform vec4 u_fade;\n" /* up, down in sixteenths: the upper screen's, the lower's */
    "varying vec2 v_uv;\n"
    "void main() {\n"
    "    vec4 t = texture2D(u_tex, v_uv);\n"
    "    vec2 f = mix(u_fade.xy, u_fade.zw, step(0.5, t.a));\n"
    "    vec3 c = floor(t.rgb * 255.0 / 4.0 + 0.01);\n"
    "    c = c + floor((63.0 - c) * f.x);\n"
    "    c = c - floor(c * f.y);\n"
    "    gl_FragColor = vec4((c * 4.0 + floor(c / 16.0)) / 255.0, 1.0);\n"
    "}\n";

static int gl_state;
static GLuint gl_prog, gl_plain, gl_multiply, gl_fade;
static GLint u_fade, u_paper, u_key[4], u_opacity, u_tex, u_plain_opacity, u_plain_tex;

static int gl_setup(void)
{
    const char *const vs[] = {vs_source, NULL};
    const char *const fs[] = {fs_source, NULL};
    static const char *const attribs[] = {"a_pos", NULL};
    int i;
    gl_state = -1;
    gl_prog = khr_gl_program("layout", vs, fs, attribs);
    if (!gl_prog)
        return 0;
    for (i = 0; i < 4; i++) {
        char name[16];
        snprintf(name, sizeof name, "u_key%d", i);
        u_key[i] = glGetUniformLocation(gl_prog, name);
    }
    u_opacity = glGetUniformLocation(gl_prog, "u_opacity");
    u_tex = glGetUniformLocation(gl_prog, "u_tex");
    {
        const char *const fsp[] = {fs_plain_source, NULL};
        gl_plain = khr_gl_program("layout plain", vs, fsp, attribs); /* without it, the keyed program does all */
        u_plain_opacity = gl_plain ? glGetUniformLocation(gl_plain, "u_opacity") : -1;
        u_plain_tex = gl_plain ? glGetUniformLocation(gl_plain, "u_tex") : -1;
        if (gl_plain) {
            glUseProgram(gl_plain);
            glUniform1i(u_plain_tex, 0);
        }
    }
    { /* (all of them now, at the start: a program made on a console takes seconds) */
        const char *const fsm[] = {fs_multiply_source, NULL}, *const fsf[] = {fs_fade_source, NULL};
        gl_multiply = khr_gl_program("layout multiply", vs, fsm, attribs);
        if (gl_multiply) {
            glUseProgram(gl_multiply);
            glUniform1i(glGetUniformLocation(gl_multiply, "u_tex"), 0);
            u_paper = glGetUniformLocation(gl_multiply, "u_paper");
        }
        gl_fade = khr_gl_program("layout fade", vs, fsf, attribs);
        if (gl_fade) {
            glUseProgram(gl_fade);
            glUniform1i(glGetUniformLocation(gl_fade, "u_tex"), 0);
            u_fade = glGetUniformLocation(gl_fade, "u_fade");
        }
    }
    gl_state = 1;
    return 1;
}

static void draw(int upper_engine, GLuint fb, int dw, int dh);

int khr_layout_present_gl(int upper_engine, const uint32_t *pixels, int dw, int dh)
{
    if (!loaded)
        load();
    if (gl_state == 0)
        gl_setup();
    if (gl_state != 1)
        return 0;
    if (pixels) {
        khr_gl2d_set_pixels(upper_engine, pixels);
        khr_gl2d_set_pixels(1 - upper_engine, pixels + DS_W * DS_H);
    }
    draw(upper_engine, 0, dw, dh);
    return 1;
}

int khr_layout_read_gl(int upper_engine, uint32_t *out)
{
    static GLuint fb, tex;
    static uint8_t buf[CW * CH * 4];
    int x, y;
    if (!loaded)
        load();
    if (gl_state == 0)
        gl_setup();
    if (gl_state != 1)
        return 0;
    if (!fb) {
        glGenTextures(1, &tex);
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, CW, CH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glGenFramebuffers(1, &fb);
        glBindFramebuffer(GL_FRAMEBUFFER, fb);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    }
    draw(upper_engine, fb, CW, CH);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, CW, CH, GL_RGBA, GL_UNSIGNED_BYTE, buf);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    for (y = 0; y < CH; y++)
        for (x = 0; x < CW; x++) {
            const uint8_t *p = buf + ((size_t)(CH - 1 - y) * CW + (size_t)x) * 4;
            out[y * CW + x] = (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
        }
    return 1;
}

static int gl_upper; /* the engine on the upper screen (gl_part_there) */
static int gl_part_there(int lower, unsigned int mask)
{
    return khr_gl2d_part(lower ? 1 - gl_upper : gl_upper, mask) != 0;
}

/* --- The picture kept ----------------------------------------------------------------
 * A menu as one screen is several times the dots of the two DS screens, most of them blended, and the Vita's GPU could not put it together 60
 * times a second. Most of it stands still. So it is kept: a texture as large as the picture is shown, in which only the rectangles where a
 * screen or a part changed (khr_gl2d_take_changed) are put together again; what is presented is one opaque copy of it. The master brightness
 * is put on in that copy, so that a fade draws nothing anew. Its alpha says which screen each dot is from: they fade apart. */
enum { DIRTY = 6 }; /* rectangles apart; more become one with the nearest */
static struct {
    GLuint fbo, tex;
    int w, h;
    int failed;
    int n;                /* what is drawn in it: the shapes as drawn, their textures' engines */
    Shape shape[MAX_SHAPES];
    uint32_t fill;
    float dirty[DIRTY][4]; /* x0, y0, x1, y1 of the 960x544 picture still to be drawn */
    int ndirty;
} keep;
static int fades[2][2]; /* an engine's: mode, coefficient */

int khr_layout_fades(void)
{
    const Layout *l;
    int i;
    if (!khr_layout_keeps())
        return 0;
    l = cur();
    for (i = 0; i < l->nshapes; i++)
        if (l->shape[i].multiply)
            return 0;
    return 1;
}

int khr_layout_keeps(void)
{
    static int on = -1;
    if (on < 0)
        on = !getenv("KHR_LAYOUT_KEEP") || atoi(getenv("KHR_LAYOUT_KEEP")) != 0;
    if (!loaded)
        load();
    return on && cur()->designed && !keep.failed && (gl_state == 0 || (gl_state == 1 && gl_plain && gl_fade));
}

void khr_layout_set_fade(int engine, int mode, int coefficient)
{
    fades[engine & 1][0] = coefficient ? mode : 0;
    fades[engine & 1][1] = coefficient;
}

static void keep_dirty(float x0, float y0, float x1, float y1)
{
    int i, best = -1;
    float least = 0;
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > CW ? CW : x1;
    y1 = y1 > CH ? CH : y1;
    if (x1 <= x0 || y1 <= y0)
        return;
    for (;;) { /* one with every rectangle it would hardly be larger than */
        for (i = 0, best = -1; i < keep.ndirty; i++) {
            const float *d = keep.dirty[i];
            const float ux0 = d[0] < x0 ? d[0] : x0, uy0 = d[1] < y0 ? d[1] : y0, ux1 = d[2] > x1 ? d[2] : x1, uy1 = d[3] > y1 ? d[3] : y1;
            const float more = (ux1 - ux0) * (uy1 - uy0) - (d[2] - d[0]) * (d[3] - d[1]) - (x1 - x0) * (y1 - y0);
            if (best < 0 || more < least) {
                best = i;
                least = more;
            }
        }
        if (best < 0 || (least > 1000 && keep.ndirty < DIRTY))
            break;
        x0 = keep.dirty[best][0] < x0 ? keep.dirty[best][0] : x0;
        y0 = keep.dirty[best][1] < y0 ? keep.dirty[best][1] : y0;
        x1 = keep.dirty[best][2] > x1 ? keep.dirty[best][2] : x1;
        y1 = keep.dirty[best][3] > y1 ? keep.dirty[best][3] : y1;
        memcpy(keep.dirty[best], keep.dirty[--keep.ndirty], sizeof keep.dirty[0]);
    }
    keep.dirty[keep.ndirty][0] = x0;
    keep.dirty[keep.ndirty][1] = y0;
    keep.dirty[keep.ndirty][2] = x1;
    keep.dirty[keep.ndirty++][3] = y1;
}

static int keep_target(int w, int h)
{
    if (keep.fbo && keep.w == w && keep.h == h)
        return 1;
    if (keep.fbo) {
        glDeleteFramebuffers(1, &keep.fbo);
        glDeleteTextures(1, &keep.tex);
    }
    memset(&keep, 0, sizeof keep);
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &keep.tex);
    glBindTexture(GL_TEXTURE_2D, keep.tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &keep.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, keep.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, keep.tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        fprintf(stderr, "khrevita: no room for the menus' picture (%dx%d): drawn without it\n", w, h);
        glDeleteFramebuffers(1, &keep.fbo);
        glDeleteTextures(1, &keep.tex);
        memset(&keep, 0, sizeof keep);
        keep.failed = 1;
        return 0;
    }
    keep.w = w;
    keep.h = h;
    return 1;
}

/* One shape, on the target bound, cut to the dirty rectangle `d` (scissored) */
static void keep_shape(const Shape *s, GLuint tex, const float *d)
{
    const float x0 = s->dx / CW * 2 - 1, x1 = (s->dx + s->dw) / CW * 2 - 1;
    const float y0 = s->dy / CH * 2 - 1, y1 = (s->dy + s->dh) / CH * 2 - 1; /* rows top down, as the screens' textures */
    const float u0 = s->sx / DS_W, u1 = (s->sx + s->sw) / DS_W, t0 = s->sy / DS_H, t1 = (s->sy + s->sh) / DS_H;
    const float v[16] = {x0, y0, u0, t0, x1, y0, u1, t0, x0, y1, u0, t1, x1, y1, u1, t1};
    const int opaque = !s->multiply && s->opacity >= 1.0f && (!s->part || s->ground);
    const float w = (s->dx + s->dw < d[2] ? s->dx + s->dw : d[2]) - (s->dx > d[0] ? s->dx : d[0]);
    const float h = (s->dy + s->dh < d[3] ? s->dy + s->dh : d[3]) - (s->dy > d[1] ? s->dy : d[1]);
    const GLenum alpha = s->lower ? GL_ONE : GL_ZERO;
    if (w <= 0 || h <= 0)
        return;
    khr_prof_count(opaque ? KHR_COUNT_LAID_KPX : KHR_COUNT_BLENDED_KPX, (unsigned long)(w * h));
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->smooth ? GL_LINEAR : GL_NEAREST);
    if (s->multiply && gl_multiply) {
        glUseProgram(gl_multiply);
        glUniform2f(u_paper, u0 + 0.5f / DS_W, t0 + 0.5f / DS_H);
    } else {
        glUseProgram(gl_plain);
        glUniform1f(u_plain_opacity, opaque && !s->lower ? 0.0f : s->opacity); /* (opaque: only the alpha kept) */
    }
    if (opaque) {
        glDisable(GL_BLEND); /* (the Vita's GPU then never shades what lies under it) */
    } else {
        glEnable(GL_BLEND);
        if (s->multiply)
            glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
        else
            glBlendFuncSeparate(s->part ? GL_ONE : GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, alpha, GL_ONE_MINUS_SRC_ALPHA);
    }
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
}

static int all_dark(int engine)
{
    return fades[engine][0] == 2 && fades[engine][1] >= 16;
}

/* Brings the picture kept up to date for layout `l`, `w` x `h` large; 0: it cannot be (drawn as any other layout then). */
static int keep_update(const Layout *l, int upper_engine, int w, int h)
{
    static Shape list[MAX_SHAPES];
    GLuint tex[MAX_SHAPES];
    int boxes[2][1 + KHR_GL2D_PARTS][4];
    unsigned int asked[2][1 + KHR_GL2D_PARTS];
    int nasked[2] = {0, 0}, i, k, n = 0, before;
    const int dark[2] = {all_dark(0), all_dark(1)};
    float area = 0;
    if (!keep_target(w, h))
        return 0;
    for (i = 0; i < l->nshapes; i++) {
        Shape *s = &list[n];
        int tw, th, engine;
        memset(s, 0, sizeof *s);
        if (!shape_drawn(l, &l->shape[i], s))
            continue;
        engine = s->lower ? 1 - upper_engine : upper_engine;
        if (s->nkeys || s->wide || s->overlay || (!s->part && (khr_gl2d_columns(engine) || khr_gl2d_split(engine))))
            return 0;
        /* What lies on the ground of a screen that is dark altogether is not there: the other's ground may show under it (khr_part_dark) */
        if (s->part && !s->ground && dark[engine] && !dark[1 - engine])
            continue;
        tex[n] = s->part ? khr_gl2d_part(engine, s->part) : khr_gl2d_screen(engine, &tw, &th);
        if (tex[n])
            n++;
    }
    before = keep.ndirty;
    if (n != keep.n || l->fill != keep.fill || memcmp(list, keep.shape, sizeof(Shape) * (size_t)n)) {
        memcpy(keep.shape, list, sizeof(Shape) * (size_t)n);
        keep.n = n;
        keep.fill = l->fill;
        keep.ndirty = 0;
        keep_dirty(0, 0, CW, CH);
        before = -1;
    }
    for (i = 0; i < n; i++) {
        const Shape *s = &list[i];
        const int e = s->lower ? 1 - upper_engine : upper_engine;
        const int *b;
        float x0, y0, x1, y1;
        for (k = 0; k < nasked[e] && asked[e][k] != s->part; k++)
            ;
        if (k == nasked[e]) {
            asked[e][nasked[e]++] = s->part;
            if (!khr_gl2d_take_changed(e, s->part, boxes[e][k]))
                memset(boxes[e][k], 0, sizeof boxes[e][k]);
        }
        b = boxes[e][k];
        x0 = (float)b[0] > s->sx ? (float)b[0] : s->sx;
        y0 = (float)b[1] > s->sy ? (float)b[1] : s->sy;
        x1 = (float)b[2] < s->sx + s->sw ? (float)b[2] : s->sx + s->sw;
        y1 = (float)b[3] < s->sy + s->sh ? (float)b[3] : s->sy + s->sh;
        if (x1 <= x0 || y1 <= y0)
            continue;
        {
            const float kx = s->dw / s->sw, ky = s->dh / s->sh, more = s->smooth ? 1.0f : 0.0f; /* (filtered: half a dot further) */
            keep_dirty(s->dx + (x0 - more - s->sx) * kx - 1, s->dy + (y0 - more - s->sy) * ky - 1, s->dx + (x1 + more - s->sx) * kx + 1,
                       s->dy + (y1 + more - s->sy) * ky + 1);
        }
    }
    for (i = 0; i < keep.ndirty; i++)
        area += (keep.dirty[i][2] - keep.dirty[i][0]) * (keep.dirty[i][3] - keep.dirty[i][1]);
    if (!keep.ndirty)
        return 1;
    /* A menu's page is made in the dark: the picture is put together the frame after its screens were drawn, not in the same one. */
    if (dark[0] && dark[1] && area > CW * CH / 5 && before != keep.ndirty)
        return 1;
    glBindFramebuffer(GL_FRAMEBUFFER, keep.fbo);
    glViewport(0, 0, w, h);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glEnable(GL_SCISSOR_TEST);
    for (k = 0; k < keep.ndirty; k++) {
        const float *d = keep.dirty[k];
        const int x0 = (int)(d[0] * (float)w / CW), y0 = (int)(d[1] * (float)h / CH);
        int x1 = (int)(d[2] * (float)w / CW) + 1, y1 = (int)(d[3] * (float)h / CH) + 1;
        x1 = x1 > w ? w : x1;
        y1 = y1 > h ? h : y1;
        glScissor(x0, y0, x1 - x0, y1 - y0);
        glClearColor((float)((l->fill >> 16) & 255) / 255.0f, (float)((l->fill >> 8) & 255) / 255.0f, (float)(l->fill & 255) / 255.0f, 0);
        glClear(GL_COLOR_BUFFER_BIT);
        for (i = 0; i < n; i++)
            keep_shape(&list[i], tex[i], d);
    }
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(0);
    keep.ndirty = 0;
    return 1;
}

/* ... and lays it down on the target and viewport bound */
static void keep_lay(int upper_engine)
{
    static const float v[16] = {-1, 1, 0, 0, 1, 1, 1, 0, -1, -1, 0, 1, 1, -1, 1, 1};
    const int *u = fades[upper_engine], *d = fades[1 - upper_engine];
    glDisable(GL_BLEND);
    if (all_dark(0) && all_dark(1)) {
        glEnable(GL_SCISSOR_TEST); /* (the caller's: the picture's place) */
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        return;
    }
    if (u[0] || d[0]) {
        glUseProgram(gl_fade);
        glUniform4f(u_fade, u[0] == 1 ? (float)u[1] / 16.0f : 0.0f, u[0] == 2 ? (float)u[1] / 16.0f : 0.0f,
                    d[0] == 1 ? (float)d[1] / 16.0f : 0.0f, d[0] == 2 ? (float)d[1] / 16.0f : 0.0f);
    } else {
        glUseProgram(gl_plain);
        glUniform1f(u_plain_opacity, 1.0f);
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, keep.tex);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    glDisableVertexAttribArray(0);
    khr_prof_count(KHR_COUNT_LAID_KPX, CW * CH);
}

int khr_layout_counter(int *x, int *y)
{
    const Layout *l;
    if (!loaded)
        load();
    l = cur();
    *x = (int)l->counter_x;
    *y = (int)l->counter_y;
    return l->counter_x > 0;
}

int khr_layout_place(void)
{
    const int m = menus_mode();
    const unsigned char *s = status_menu();
    if (m < 0)
        return -1;
    return m * 256 + (s ? 1 + s[0] : 0);
}

static void draw(int upper_engine, GLuint fb, int dw, int dh)
{
    const Layout *l;
    int kept = 0;
    int vw, vh, vx, vy, i;
    gl_upper = upper_engine;
    l = with_parts(cur(), gl_part_there);
    /* the 960x544 picture, as large as fits, its aspect kept */
    if ((long)dw * CH > (long)dh * CW) {
        vh = dh;
        vw = (int)((long)dh * CW / CH);
    } else {
        vw = dw;
        vh = (int)((long)dw * CH / CW);
    }
    vx = (dw - vw) / 2;
    vy = (dh - vh) / 2;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    if (l->designed && khr_layout_keeps())
        kept = keep_update(l, upper_engine, vw, vh);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (vw != dw || vh != dh) { /* black around the picture (the fill below covers it all otherwise) */
        glViewport(0, 0, dw, dh);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glViewport(vx, vy, vw, vh);
    glEnable(GL_SCISSOR_TEST);
    glScissor(vx, vy, vw, vh);
    if (kept) {
        glDisable(GL_SCISSOR_TEST);
        keep_lay(upper_engine);
        glUseProgram(gl_prog);
        glActiveTexture(GL_TEXTURE0);
        khr_menu_draw_gl(gl_prog, u_opacity, u_tex, u_key);
        return;
    }
    glClearColor((float)((l->fill >> 16) & 255) / 255.0f, (float)((l->fill >> 8) & 255) / 255.0f,
                 (float)(l->fill & 255) / 255.0f, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    glDisable(GL_SCISSOR_TEST);
    glUseProgram(gl_prog);
    glUniform1i(u_tex, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnableVertexAttribArray(0);
    for (i = 0; i < l->nshapes; i++) {
        Shape drawn;
        const Shape *s = &drawn;
        int engine;
        if (!shape_drawn(l, &l->shape[i], &drawn))
            continue;
        engine = s->lower ? 1 - upper_engine : upper_engine;
        int tw, th, k;
        const GLuint tex = s->part ? khr_gl2d_part(engine, s->part) : khr_gl2d_screen(engine, &tw, &th);
        const int cols = s->part ? 0 : khr_gl2d_columns(engine);
        float v[16];
        if (s->wide && middle_only && cols) { /* the middle in its place: as a shape of 256 dots */
            drawn.dx += drawn.dw * (float)cols / (float)(DS_W + 2 * cols);
            drawn.dw *= (float)DS_W / (float)(DS_W + 2 * cols);
            drawn.sx = 0;
            drawn.sw = DS_W;
            drawn.wide = 0;
        }
        const float x0 = s->dx / CW * 2 - 1, x1 = (s->dx + s->dw) / CW * 2 - 1;
        const float y0 = 1 - s->dy / CH * 2, y1 = 1 - (s->dy + s->dh) / CH * 2;
        const float span = (float)(DS_W + 2 * cols);
        const float u0 = s->wide ? 0.0f : (s->sx + (float)cols) / span;
        const float u1 = s->wide ? 1.0f : (s->sx + s->sw + (float)cols) / span;
        const float t0 = s->sy / DS_H, t1 = (s->sy + s->sh) / DS_H;
        if (!tex)
            continue;
        v[0] = x0; v[1] = y0; v[2] = u0; v[3] = t0;
        v[4] = x1; v[5] = y0; v[6] = u1; v[7] = t0;
        v[8] = x0; v[9] = y1; v[10] = u0; v[11] = t1;
        v[12] = x1; v[13] = y1; v[14] = u1; v[15] = t1;
        if (!s->part && !s->multiply && khr_gl2d_split(engine)) { /* the 3D at a size of its own, the 2D over it */
            glDisable(GL_BLEND);
            khr_gl2d_lay(v, s->smooth, (int)(s->dw * span * (float)vw / ((s->wide ? span : s->sw) * CW) + 0.5f),
                         (int)(s->dh * DS_H * (float)vh / (s->sh * CH) + 0.5f));
            glEnable(GL_BLEND);
            continue;
        }
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->smooth && !s->nkeys ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->smooth && !s->nkeys ? GL_LINEAR : GL_NEAREST);
        if (s->multiply && gl_multiply) {
            glUseProgram(gl_multiply);
            glUniform2f(u_paper, u0 + 0.5f / span, t0 + 0.5f / DS_H);
        } else if (!s->nkeys && gl_plain) {
            glUseProgram(gl_plain);
            glUniform1f(u_plain_opacity, s->opacity);
        } else {
            glUseProgram(gl_prog);
            for (k = 0; k < 4; k++)
                if (k < s->nkeys)
                    glUniform4f(u_key[k], (float)(s->key[k] & 255), (float)((s->key[k] >> 8) & 255),
                                (float)((s->key[k] >> 16) & 255), 1);
                else
                    glUniform4f(u_key[k], 0, 0, 0, 0);
            glUniform1f(u_opacity, s->opacity);
        }
        if (s->part) /* premultiplied */
            glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        else if (s->multiply)
            glBlendFunc(GL_DST_COLOR, GL_ZERO);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, v);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        if (s->part || s->multiply)
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        /* back to nearest for the compositor's own reads */
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glDisableVertexAttribArray(0);
    glDisable(GL_BLEND);
    khr_menu_draw_gl(gl_prog, u_opacity, u_tex, u_key);
}
