/* One-screen presentation (render/khr_layout.c): the two DS screens placed in one 960x544 picture
 * (the Vita's screen) by text layout files under layouts/, chosen per scene by layouts/rules.txt
 * (docs/port/layouts.md). Our own code; the idea of shapes cut from either screen follows khdays-port's
 * compositions and KH Melon Mix's Re:coded plugin (docs/references.md). */
#ifndef KHR_LAYOUT_H_INCLUDED
#define KHR_LAYOUT_H_INCLUDED

#include <stdint.h>

#define KHR_LAYOUT_W 960
#define KHR_LAYOUT_H 544

/* Once per frame, before rendering: reads the scene (the game's state and the display registers) and
 * picks the layout its rules give (or KHR_LAYOUT=<name>, which overrides the rules). */
void khr_layout_update(void);

/* The active layout's name. */
const char *khr_layout_name(void);

/* Whether the active layout wants the upper screen's 3D wider than the DS's (`wide` in a shape): the
 * columns of DS dots each side of the DS's 256 (0 when not). */
int khr_layout_wide_columns(void);
/* The game is paused: its Pause box, or a scene's Continue / Skip */
int khr_layout_paused(void);
void khr_layout_set_middle_only(int on);
/* The game's cameras drawn that much wider from now on (0: the DS's 4:3). */
void khr_projection_set_columns(int cols);

/* The size for a sharper 3D on that screen (`lower` 1: the lower one), `cols` columns wider on each side: `level` 1 twice
 * the DS's, 2 one 3D pixel for each of the picture's. 0: the layout shows it no larger, or through a key or see-through. */
int khr_layout_sharp_size(int lower, int cols, int level, int *w, int *h);

/* Layouts that take the screens apart (`only`, `without`: docs/port/one_screen_menus.md): the sets of layers the active layout shows of
 * a DS screen by themselves (bit 0-3: BG0-BG3, 4: OBJ) into `masks`, and how many. In software their pictures (0xAARRGGBB, alpha 0 or
 * 255) are given before khr_layout_render; by GL they are khr_gl2d_part's. */
#define KHR_LAYOUT_PARTS 4
int khr_layout_parts(int lower, unsigned char masks[KHR_LAYOUT_PARTS]);
/* Whether it also shows that screen, or a piece of it, with all its layers. */
int khr_layout_shows_whole(int lower);
void khr_layout_set_part(int lower, unsigned int mask, const uint32_t *argb);

/* The active layout in software: `upper`, `lower` 256x192 (0x00RRGGBB) to `out`, 960x544. */
void khr_layout_render(const uint32_t *upper, const uint32_t *lower, uint32_t *out);

/* The active layout with GL ES 2 on the current drawable (`dw` x `dh`, the 960x544 picture scaled to fit,
 * its aspect kept), from the GPU compositor's screen textures (render/khr_gl2d.h); with `pixels` (both
 * screens stacked, the upper first) not NULL, those are put in the textures first. `upper_engine`:
 * the engine the DS shows on its upper screen. Returns 0 when GL could not be set up. */
int khr_layout_present_gl(int upper_engine, const uint32_t *pixels, int dw, int dh);

/* A layout that takes the screens apart is kept as a picture of its own size: each frame lays it down whole and has drawn again only where
 * something changed (docs/port/one_screen_menus.md "What it costs"). khr_layout_keeps: whether the active layout is drawn so, by GL; its screens
 * then come without their master brightness, which khr_layout_set_fade gives (each engine's: 0 none, 1 up, 2 down; 0-16). */
int khr_layout_keeps(void);
/* Whether a kept layout also puts the screens' fades on at the end. One that multiplies does not: two pictures fading to white and then
 * multiplied are not their product fading to white, so its screens come with their fades and are laid anew while they last. */
int khr_layout_fades(void);
void khr_layout_set_fade(int engine, int mode, int coefficient);
/* The place the layout keeps clear for the fps counter in a top corner: its right end and top; 0: it has none. */
int khr_layout_counter(int *right, int *top);
/* The menus' state goes with this VBlank (called by the port patch of ov039's ShutdownOverlay). */
void khr_layout_menus_leave(void);
/* Which menu shows, for the measurements of KHR_PROF: -1 none, else a number that changes with the menu and its page. */
int khr_layout_place(void);

/* The same drawn into a 960x544 target of its own and read back into `out` (0x00RRGGBB, rows top down):
 * the one-screen view as the host shows it, for frame dumps. 0 when GL could not be set up. */
int khr_layout_read_gl(int upper_engine, uint32_t *out);

/* A touch at (x, y) of the 960x544 picture to the DS's lower screen: 1 and the dot in (*dsx, *dsy)
 * when a shape of the lower screen shows there (the topmost one). `held`: the same touch goes on, and
 * stays with the shape it began on wherever it slides. */
int khr_layout_touch(int x, int y, int held, int *dsx, int *dsy);

/* The display settings (docs/port/layouts.md "Settings"), each kept in the settings file when set. */
/* F1 on Linux: the next (`dir` +1) or previous field view. */
void khr_layout_cycle(int dir);
/* The field view: the variant the field layout is drawn in. */
enum { KHR_VIEW_WIDE, KHR_VIEW_43, KHR_VIEW_43SIDE, KHR_VIEW_STRETCH, KHR_VIEW_COUNT };
int khr_layout_view(void);
void khr_layout_set_view(int view);
const char *khr_layout_view_title(int view);
/* The bottom screen in the field views without a place of its own: an overlay box (1) or hidden (0). */
int khr_layout_bottom(void);
void khr_layout_set_bottom(int on);
/* The minimap overlay (the bottom screen's box) on or off, its place moved or reset (the field view's). */
int khr_layout_minimap(void);
void khr_layout_set_minimap(int on);
int khr_layout_overlay_box(int *x, int *y, int *w, int *h);
void khr_layout_overlay_move(int dx, int dy);
void khr_layout_overlay_reset(void);
/* The screens filtered when scaled: sharp (0, nearest) or smooth (1, linear). */
int khr_layout_smooth(void);
void khr_layout_set_smooth(int on);
int khr_layout_talk_hides(void); /* the minimap goes while somebody talks */
void khr_layout_set_talk_hides(int on);
int khr_layout_hud_edges(void); /* Widescreen: the HUD at the picture's edges, or in the DS's middle */
void khr_layout_set_hud_edges(int on);
int khr_layout_hud_size(void); /* Widescreen: the HUD's size, 0 normal, 1 large, 2 extra large (khr_hudsize.h) */
void khr_layout_set_hud_size(int size);
int khr_layout_talk_size(void); /* the speech bubbles': 0 normal, 1 large */
void khr_layout_set_talk_size(int size);
/* The pixels the upper screen's shape fills and the minimap's box in them, for khr_hudsize_plan; 0: it is not shown whole. */
struct KhrHudRoom;
int khr_layout_hud_room(struct KhrHudRoom *room);
/* The two screens swapped, in what shows now: where one is alone (a field), the bottom one instead, as large as its shape allows, until the
 * program ends; where both are side by side, their places (khr_layout_sides, a setting that is kept). */
int khr_layout_swap(void);
void khr_layout_set_swap(int on);
int khr_layout_sides(void);
/* What shows: the game's menus, a film, or anything else (fields, the title) */
enum { KHR_LAYOUT_OTHER, KHR_LAYOUT_MENUS, KHR_LAYOUT_MOVIE };
int khr_layout_kind(void);
/* The menus: both screens side by side (1), or one big and one small */
enum { KHR_MENUS_ONE, KHR_MENUS_SIDE, KHR_MENUS_BIG, KHR_MENUS_COUNT };
int khr_layout_menus(void);
void khr_layout_set_menus(int m);
const char *khr_layout_menus_title(int m);

/* The layout the scene asks for is the one drawn from here on: called as a frame is handed over, when nothing is being drawn. */
void khr_layout_latch(void);
/* The picture before should stay (a page of a menu is half drawn): the frame of this VBlank is not drawn. */
int khr_layout_frozen(void);
/* Full screen: the menus' big screen alone (for this run), a film without its black bars (kept) */
int khr_layout_full(void);
void khr_layout_set_full(int on);
void khr_layout_set_sides(int on);
/* 1: the layout shown has both screens side by side (not one with a box over it). */
int khr_layout_shows_both(void);
/* 1: the game shows nothing on the bottom screen; a field view swapped to it shows the top one meanwhile. */
int khr_layout_lower_dark(void);
/* Before a frame is begun, with nothing being drawn: takes over whether the bottom screen is dark. */
void khr_layout_settle(void);
/* Layout mode: auto (1: the rules pick per scene) or locked (0: the field view everywhere). */
int khr_layout_auto(void);
void khr_layout_set_auto(int on);
/* While on, the field view is shown whatever the scene (the settings menu, moving the overlay box). */
void khr_layout_preview_field(int on);
/* Photo mode: the field view with the 3D's screen alone, nothing over or beside it. */
void khr_layout_set_photo(int on);
/* 1: a field or a battle in 3D is played: no menu, event, pause or film, nor one of the stages before a painted background. */
int khr_layout_in_field(void);
/* How far the game's camera is from what it looks at, in 1/4096. */
int khr_camera_look(void);
/* The game's own options for its camera: 1 up and down the other way round, 2 left and right. */
int khr_camera_inverted(void);
/* 0 where the 3D cannot be widened (headless runs, KHR_WIDE=0): the wide display mode shows as 4:3. */
extern int khr_layout_can_widen;
/* The part of a DS screen (`lower` 1: the lower one) the active layout shows, in its dots (with a dot
 * more each side); 0 when it shows none of it. */
int khr_layout_screen_view(int lower, int *x, int *y, int *w, int *h);
/* A number that changes when the same two screens would be presented otherwise (the layout, a setting, a fade). */
unsigned int khr_layout_look(void);
/* The overlay box as the active layout shows it now (screen pixels); 0: none. */
int khr_layout_overlay_shown(int *x, int *y, int *w, int *h);
/* 1 when the active layout shows that screen only in overlay boxes (it may be drawn at a lower rate). */
int khr_layout_screen_overlay_only(int lower);

#endif
