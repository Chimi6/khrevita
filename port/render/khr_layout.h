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

/* The active layout in software: `upper`, `lower` 256x192 (0x00RRGGBB) to `out`, 960x544. */
void khr_layout_render(const uint32_t *upper, const uint32_t *lower, uint32_t *out);

/* The active layout with GL ES 2 on the current drawable (`dw` x `dh`, the 960x544 picture scaled to fit,
 * its aspect kept), from the GPU compositor's screen textures (render/khr_gl2d.h); with `pixels` (both
 * screens stacked, the upper first) not NULL, those are put in the textures first. `upper_engine`:
 * the engine the DS shows on its upper screen. Returns 0 when GL could not be set up. */
int khr_layout_present_gl(int upper_engine, const uint32_t *pixels, int dw, int dh);

/* The same drawn into a 960x544 target of its own and read back into `out` (0x00RRGGBB, rows top down):
 * the one-screen view as the host shows it, for frame dumps. 0 when GL could not be set up. */
int khr_layout_read_gl(int upper_engine, uint32_t *out);

/* A touch at (x, y) of the 960x544 picture to the DS's lower screen: 1 and the dot in (*dsx, *dsy)
 * when a shape of the lower screen shows there (the topmost one). */
int khr_layout_touch(int x, int y, int *dsx, int *dsy);

/* Cycles the layout override through the layouts the rules name (`dir` +1 or -1; back to the rules
 * after the last). */
void khr_layout_cycle(int dir);

/* Display modes for the field (the `display` setting, docs/port/layouts.md). */
enum { KHR_DISPLAY_WIDE, KHR_DISPLAY_43, KHR_DISPLAY_STRETCH, KHR_DISPLAY_COUNT };
int khr_layout_display(void);
void khr_layout_set_display(int mode); /* kept in the settings */
const char *khr_layout_display_title(int mode);
/* The bottom screen's overlays (shapes marked `overlay`) shown or hidden (kept in the settings). */
int khr_layout_overlay(void);
void khr_layout_set_overlay(int on);
/* The layout locked by hand (KHR_LAYOUT, the menu or khr_layout_cycle), NULL when the rules choose. */
const char *khr_layout_locked(void);
/* 0 where the 3D cannot be widened (headless runs, KHR_WIDE=0): the wide display mode shows as 4:3. */
extern int khr_layout_can_widen;
/* The part of a DS screen (`lower` 1: the lower one) the active layout shows, in its dots (with a dot
 * more each side); 0 when it shows none of it. */
int khr_layout_screen_view(int lower, int *x, int *y, int *w, int *h);

#endif
