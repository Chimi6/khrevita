/* The port's own settings menu (render/khr_menu.c, docs/port/layouts.md "Settings"): opened with Start and
 * Select together on the Vita (F2 on Linux); the game waits while it is open (render/khr_display.c). */
#ifndef KHR_MENU_H
#define KHR_MENU_H

#include <stdint.h>

int khr_menu_active(void);
void khr_menu_open(void);
/* DS buttons newly pressed (KHR_KEY_*) while the menu is open */
void khr_menu_keys(unsigned int pressed);
/* "Quit game" was chosen and confirmed */
int khr_menu_quit_chosen(void);
/* The panel over the picture with the layout program (render/khr_layout.c), when open. */
void khr_menu_draw_gl(unsigned int prog, int u_opacity, int u_tex, const int u_key[4]);
void khr_menu_render(uint32_t *out);

#endif
