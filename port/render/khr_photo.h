/* Photo mode (docs/port/layouts.md "Photo mode"): the game stands still and a free camera looks round what it drew last. The game is not asked
 * to draw anything: its last 3D list keeps every polygon as it was sent, before clipping, and the cameras they were drawn with
 * (gfx/g3d.h), so the same polygons are put before another camera. Nothing of the game's memory is touched, and play goes on from exactly
 * where it stood. The loop and the drawing are render/khr_display.c's. Our own code. */
#ifndef KHR_PHOTO_H
#define KHR_PHOTO_H

#include "../gfx/g3d.h"

/* Asked for by a hot key or the settings menu: the game's thread takes it up at its next VBlank. */
void khr_photo_request(void);
int khr_photo_requested(void); /* 1 once for each request */

/* While not 0 everything counts as in view for the game (patches of func_ov021_020af738 and func_ov021_020af778): for the few frames before
 * photo mode stops it, so that the list has what lies beside and behind the camera too. */
extern int khr_view_all;

/* Where the free camera stands. */
typedef struct {
    int moved;          /* 0: where the game's stands, its picture as it was */
    double eye[3];      /* in the world's units */
    double yaw, pitch;  /* radians; 0, 0 looks along -z */
} KhrPhotoView;

/* Begins at `list`'s camera, which looks at something `look` units away (Sora): the camera stays round that. 0: the list has no view of a world. */
int khr_photo_begin(const KhrG3dList *list, double look);
/* The camera moved for `seconds`: amounts from -1 to 1, right, down (the stick's y) and up. */
void khr_photo_move(double seconds, double right, double back, double up, double turn_right, double turn_down);
void khr_photo_reset(void);
const KhrPhotoView *khr_photo_view(void);

/* `held` as `view` sees it, without what lies flat on the screen (the plates and counters of the HUD). Valid until the next call; NULL: no memory.
 * By the thread that draws. */
const KhrG3dList *khr_photo_list(const KhrG3dList *held, const KhrPhotoView *view);

/* Tests: KHR_PHOTO=<frame>:<polls>[+...] and a live session's "photo" (docs/port/input_scripts.md): photo mode at that frame, the camera moved
 * at random for so many polls, then left. */
int khr_photo_due(unsigned long frame); /* the polls, or 0 */
void khr_photo_add(const char *spec);

#endif
