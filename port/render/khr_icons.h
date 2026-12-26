/* The Vita's buttons where the game shows the DS's (docs/port/layouts.md "Button icons"; settings menu > Controls). The game's letters A, B, X and
 * Y (L and R when another button presses them) become the symbol of the button that really presses them, by the settings of the buttons. The
 * symbols are ours, drawn over the game's own pictures in memory; a picture that is not the game's own (a mod's) is left alone. */
#ifndef KHR_ICONS_H
#define KHR_ICONS_H

#include <stdint.h>

/* The setting `button_icons`: the Vita's (the default) or the DS's. A run without a window has the DS's, unless KHR_ICONS=vita; KHR_ICONS=ds or
 * vita goes before the setting. */
int khr_icons_on(void);
void khr_icons_set(int on);

/* A character about to be drawn: its picture in the font, or ours (`height` rows of `width` dots, `depth` bits each, without gaps). */
const uint8_t *khr_icon_glyph(unsigned int c, const uint8_t *image, int width, int height, int depth);

/* The pictures in VRAM: those written since the last call are looked at, all of them after a change of the settings. The game's thread, before
 * the picture's memory is taken. */
void khr_icons_vram(void);
/* The mods may have changed: all of VRAM is looked at again. */
void khr_icons_changed(void);

#endif
