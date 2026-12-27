/* The port's own settings menu (render/khr_menu.c, docs/port/layouts.md "Settings menu"): opened with Start and
 * Select together on the Vita (F2 on Linux); the game waits while it is open (render/khr_display.c). */
#ifndef KHR_MENU_H
#define KHR_MENU_H

#include <stdint.h>

int khr_menu_active(void);
void khr_menu_open(void);
/* DS buttons newly pressed (KHR_KEY_*) while the menu is open */
void khr_menu_keys(unsigned int pressed);
/* Cross confirms and circle goes back in the menu (its glyphs follow); else the other way round */
int khr_menu_confirm_is_cross(void);
int khr_host_confirm_is_cross(void); /* the console's setting */
int khr_host_buttons_swapped(void); /* the Vita's: circle and cross swapped for every app; khr_host_poll gives the button really pressed all the same */
/* A line of text typed by the player: the Vita's own keyboard dialog, the keyboard on Linux. khr_menu_step, once a poll of the
 * open menu, takes it up; while khr_menu_typing the buttons are the keyboard's and the picture has to be presented each time. */
enum { KHR_TEXT_NONE, KHR_TEXT_TYPING, KHR_TEXT_DONE, KHR_TEXT_CANCELLED, KHR_TEXT_FAILED };
#define KHR_TEXT_MAX 96
void khr_host_text_start(const char *title, const char *text, int most, int address); /* at most `most` characters */
int khr_host_text(char out[KHR_TEXT_MAX]); /* how it stands; the text so far, or in the end */
void khr_menu_step(void);
int khr_menu_typing(void);
/* "Quit game" was chosen and confirmed: 1; "Restart now" (mods): 2 */
int khr_menu_quit_chosen(void);
/* The panel over the picture with the layout program (render/khr_layout.c), when open. */
void khr_menu_draw_gl(unsigned int prog, int u_opacity, int u_tex, const int u_key[4]);
void khr_menu_render(uint32_t *out);
/* A picture of its own, before the game's first (960x544, bytes R, G, B, A): two lines and a bar, `done` of `total`. */
void khr_menu_notice(uint32_t *out, int stride, const char *title, const char *line, int done, int total);
/* The fps counter's figures (drawn frames and the game's own a second), shown when the `fps` setting is on. */
void khr_menu_set_fps(int drawn, int game, int film); /* film: a film's own pictures a second, -1 without one */
/* The counter off, or on again in the corner it had last. */
void khr_menu_toggle_fps(void);
/* A few words at the bottom of the picture for about a second (what a shortcut did). While nothing is being drawn. */
void khr_menu_note(const char *text);
/* Photo mode's line of help in place of the notes, the counter and the rest: 0 as ever, or nothing at all over the picture. */
enum { KHR_MENU_PHOTO_HELP = 1, KHR_MENU_PHOTO_BARE = 2 };
void khr_menu_photo(int state);
/* A number that changes when the menu, a note or the counter would be drawn otherwise. */
unsigned int khr_menu_look(void);
/* The `interp` setting: 60 fps interpolation on (default) or off. */
int khr_menu_interp(void);

#endif
