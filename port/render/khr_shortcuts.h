/* Shortcuts on the right stick (docs/port/layouts.md "Shortcuts"): four directions, each with an action of the player's
 * choice (settings menu > Display > Shortcuts). Our own code. */
#ifndef KHR_SHORTCUTS_H
#define KHR_SHORTCUTS_H

enum { KHR_ACT_NONE, KHR_ACT_SWAP, KHR_ACT_VIEW, KHR_ACT_MINIMAP, KHR_ACT_FPS, KHR_ACT_POWER, KHR_ACT_FULL, KHR_ACT_COUNT };
enum { KHR_FLICK_UP, KHR_FLICK_DOWN, KHR_FLICK_LEFT, KHR_FLICK_RIGHT, KHR_FLICK_COUNT };

/* The hosts: a right stick at (x, y), -128 to 127 with y down, as one KHR_KEY_RS_* bit or 0. `held`: the last answer for
 * that stick. A direction starts well out of the centre and lasts until the stick is back near it. */
unsigned int khr_stick_flick(int x, int y, unsigned int *held);

/* Once per VBlank of the game (not with the settings menu open), the host's keys: the action (KHR_ACT_*) a new push asks for,
 * or KHR_ACT_NONE. One a push, whatever the stick does until it is back in the centre. */
int khr_shortcuts_push(unsigned int keys);
/* The action done, with a note on the screen. While nothing is being drawn. */
void khr_shortcuts_do(int action);

/* The setting of a direction (KHR_FLICK_*). */
int khr_shortcuts_action(int flick);
void khr_shortcuts_set_action(int flick, int action);
const char *khr_shortcuts_title(int action);

#endif
