/* The controls the player chooses (docs/port/layouts.md "Controls"; settings menu > Controls): the hot keys, four directions of the right stick
 * and four more with Select held, each with an action; and which DS button each of the console's presses. Our own code. */
#ifndef KHR_SHORTCUTS_H
#define KHR_SHORTCUTS_H

enum { KHR_ACT_NONE, KHR_ACT_SWAP, KHR_ACT_VIEW, KHR_ACT_MINIMAP, KHR_ACT_FPS, KHR_ACT_POWER, KHR_ACT_FULL, KHR_ACT_SPEED,
       KHR_ACT_FILTER, KHR_ACT_INTERP, KHR_ACT_LAYOUT, KHR_ACT_MENUS, KHR_ACT_MUTE, KHR_ACT_TREE, KHR_ACT_PHOTO, KHR_ACT_COUNT };
enum { KHR_FLICK_UP, KHR_FLICK_DOWN, KHR_FLICK_LEFT, KHR_FLICK_RIGHT, KHR_FLICK_SELECT, /* + the same four, Select held */
       KHR_FLICK_COUNT = 2 * KHR_FLICK_SELECT };

/* The hosts: a right stick at (x, y), -128 to 127 with y down, as one KHR_KEY_RS_* bit or 0. `held`: the last answer for
 * that stick. A direction starts well out of the centre and lasts until the stick is back near it. */
unsigned int khr_stick_flick(int x, int y, unsigned int *held);

/* The right stick as the camera (the setting `stick_camera`, off by default; docs/port/layouts.md "The right stick as the camera"). The
 * stick alone then turns the game's field camera by its analogue amount (patches of ov047's Camera_UpdateFollowInput and
 * Camera_UpdateManualTurn), its four hot keys go to Select + the D-pad, and the four with Select held stay. */
int khr_stick_camera_on(void);
void khr_stick_camera_set(int on);
/* A stick at (x, y), -128 to 127, as amounts from -1 to 1: nothing near the centre, all of it a little before the rim, fine in between. */
void khr_stick_shape(int x, int y, float *fx, float *fy);

/* Once per VBlank, before the rest: the keys of `raw` (the host's, as they are held) that are a hot key's and not the game's: the right stick's
 * directions, and with the stick as the camera the D-pad's of a push begun with Select held. Also what the stick turns the camera by. */
unsigned int khr_shortcuts_own(unsigned int raw);
/* From now on the stick turns nothing until it was let go of. */
void khr_stick_camera_rest(void);

/* Once per VBlank of the game (not with the settings menu open), those keys and Select as it is held: the action (KHR_ACT_*) a new push asks for,
 * or KHR_ACT_NONE. One a push, whatever the stick does until it is back in the centre. */
int khr_shortcuts_push(unsigned int keys);
/* The action done, with a note on the screen. While nothing is being drawn. */
void khr_shortcuts_do(int action);

/* The setting of a direction (KHR_FLICK_*). */
int khr_shortcuts_action(int flick);
void khr_shortcuts_set_action(int flick, int action);
const char *khr_shortcuts_title(int action);

/* The hot key for the map and the tree is a tap of the game's own button on the bottom screen: nonzero in the VBlanks it lasts, with where. */
int khr_shortcuts_tap(int *x, int *y);

/* The game at twice its speed: on until asked for again (not kept in the settings). */
int khr_fast_play(void);
void khr_fast_play_set(int on);

/* The console's buttons, named by the DS button in the same place (circle is KHR_KEY_A), and what each presses. */
enum { KHR_BUTTONS = 6, KHR_PRESSES = 9 };
/* The host's keys as the game gets them. */
unsigned int khr_buttons_map(unsigned int keys);
int khr_buttons_press(int button);                  /* 0 to KHR_PRESSES - 1, the button that confirms counted in */
void khr_buttons_set_press(int button, int press);
void khr_buttons_reset(void);
const char *khr_buttons_title(int button);          /* "Circle" */
const char *khr_buttons_press_title(int press);     /* "A", the last "Nothing" */
/* The button that presses this one of the DS's (0 to KHR_PRESSES - 1), the one in the same place if it does; -1: none. */
int khr_buttons_presser(int press);
/* The first of the DS's A, B, X, Y, L and R that no button presses, or NULL. */
const char *khr_buttons_missing(void);

/* Which button confirms in the game (the setting `confirm_button`): circle, as the DS's A lies; cross: the two trade what they press, whatever
 * that is. The menu calls them Japanese and Western. The settings of the buttons themselves stay as they are. */
enum { KHR_CONFIRM_CIRCLE, KHR_CONFIRM_CROSS, KHR_CONFIRM_COUNT };
int khr_confirm(void);
int khr_host_buttons_swapped(void); /* the Vita's: circle and cross swapped for every app; khr_host_poll gives the button really pressed all the same */
void khr_confirm_set(int c);

#endif
