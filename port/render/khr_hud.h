/* The HUD at the edges of the wider picture (Widescreen; docs/port/layouts.md "The HUD at the edges"): which parts of
 * engine A's 2D, and of the flat 3D drawn with it, move out with the edge they stand at. */
#ifndef KHR_HUD_H
#define KHR_HUD_H

#include <stdint.h>

#define KHR_HUD_ROWS 24 /* tiles of 8 dots */
#define KHR_HUD_COLS 32
enum { KHR_HUD_SHOWS = 1, KHR_HUD_TEXT = 2, KHR_HUD_NAME = 4, KHR_HUD_APART = 8 }; /* what a cell given to khr_hud_plan holds: anything; a message;
                                                                                    * white writing as a room's name is; (the plan's own mark) */
enum { KHR_HUD_NONE, KHR_HUD_STAYS, KHR_HUD_LEFT, KHR_HUD_RIGHT }; /* what becomes of it */

/* Parts drawn larger (khr_hudsize.h). */
#define KHR_HUD_MOVES 16
#define KHR_HUD_ZONES 8
typedef struct {
    float x0, y0, x1, y1; /* the dots of the 2D picture it is read from; none (x0 = x1) for the 3D's parts alone */
    float ax, ay, dx, dy; /* dot (x, y) stands at pixel (ax + x * dx, ay + y * dy) */
} KhrHudMove;
typedef struct {
    int map_small; /* the minimap's box stays at its normal size: a bubble needs the room */
    int n, scene, cols, blank_x, blank_y; /* blank: a dot with nothing on it */
    float w, h;                    /* the picture's pixels */
    int zone[KHR_HUD_ZONES];       /* the move + 1 of the 3D's parts: left top, left bottom, right top, notices, partners, right bottom, banner, found */
    KhrHudMove move[KHR_HUD_MOVES];
} KhrHudSizes;

typedef struct {
    int on;                                       /* 0: all in the middle */
    uint32_t look;                                /* the same for plans that move the 3D's parts alike; 0: none moved */
    uint8_t part[KHR_HUD_ROWS][KHR_HUD_COLS];     /* KHR_HUD_NONE to KHR_HUD_RIGHT */
    uint16_t left[KHR_HUD_ROWS], right[KHR_HUD_ROWS]; /* DS columns below `left` move left, from `right` on right (0, 256: none) */
    uint8_t under[KHR_HUD_ROWS];                  /* the row's part at the left passes under a message that stays: drawn apart from it */
    int covered;                                  /* a message lies across the whole top: over the counters, as on the DS */
    KhrHudSizes size;
} KhrHudPlan;

extern int khr_hud_edges;       /* the setting (khr_layout_set_hud_edges) */
extern const KhrHudPlan *volatile khr_hud_now; /* the picture's being drawn (never NULL); what it points at stays as it is for some pictures more */

extern int khr_hud_message; /* a message (a talk's balloon, a note) stands over the field */

/* A notice slid in from the left or right edge ("Gained a Level Up chip!"): its cells, a bit a column (the leftmost bit 0), 0 where none is. */
extern volatile uint32_t khr_hud_notice[KHR_HUD_ROWS];
void khr_hud_find_notice(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS]); /* (NULL: there is none) */

/* The plan for the next picture, from its cells (NULL: nothing moves). `room`, `tip`: for the parts drawn larger (khr_hudsize.h), or NULL. */
struct KhrHudRoom;
void khr_hud_set(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], const struct KhrHudRoom *room, int (*tip)(void *, int, int, int, int, float *, float *), void *ctx);

int khr_hud_trace(void); /* KHR_TRACE_HUD */

void khr_hud_plan(uint8_t cells[KHR_HUD_ROWS][KHR_HUD_COLS], KhrHudPlan *plan);

/* Where a flat 3D polygon of the HUD goes, from its bounds on the DS's screen. */
int khr_hud_polygon(const KhrHudPlan *plan, float x0, float y0, float x1, float y1, int textured);

#define KHR_HUD_COUNTERS 39 /* dots from the top the counters use: the points under a floor challenge's gauge, what they gain or lose under them
                               (one more, and "Obtained" would not fit between them and the commands at Large) */

#endif
