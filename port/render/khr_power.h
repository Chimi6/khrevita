/* Power modes (render/khr_power.c; settings menu > Performance): the clocks the Vita runs at, fixed or following
 * the work. Hosts without clocks to set (Linux) take the settings and do nothing. Our own code. */
#ifndef KHR_POWER_H
#define KHR_POWER_H

/* The four modes of the menu: two at 60 pictures a second and two at 30, each with its own 3D sharpness; all follow the work.
 * KHR_POWER_PERFORMANCE, the top clocks locked, is for measuring only (KHR_POWER=performance, the battery test). */
/* (after KHR_POWER_COUNT: not in the menu, for measuring: 30 at the DS's own size, and the clocks locked at the top) */
enum { KHR_POWER_SHARP, KHR_POWER_AUTO, KHR_POWER_SHARP_SAVER, KHR_POWER_COUNT, KHR_POWER_SAVER = KHR_POWER_COUNT, KHR_POWER_PERFORMANCE, KHR_POWER_ALL };

int khr_power_mode(void); /* the `power` setting */
void khr_power_set_mode(int mode);
void khr_power_use_mode(int mode); /* without keeping it in the settings */
void khr_power_use_clocks(int cpu, int gpu); /* these, whatever the mode; 0 0: the mode's again */
void khr_power_use_rate(int pictures);       /* 30: the game's own alone, 60; 0: the mode's again */
const char *khr_power_title(int mode);

/* The 3D's sharpness (docs/port/render.md "Sharper 3D"): 0 the DS's own size, 1 twice that, 2 the screen's. It goes with the
 * power mode; KHR_SHARP=<0-2> or <width>x<height> for a run (measuring). khr_sharp_use: another, -1 back to the mode's. */
enum { KHR_SHARP_ORIGINAL, KHR_SHARP_TWICE, KHR_SHARP_SCREEN, KHR_SHARP_COUNT };
int khr_sharp(void);
void khr_sharp_use(int level);
/* The size of the 3D picture: 1 and it, or 0 for the DS's own. `lower`: the 3D is on the lower screen. */
int khr_sharp_size(int level, int lower, int cols, int *w, int *h);

/* 1: no pictures between the game's own, and only its own are shown (the two battery savers). */
int khr_power_native_rate(void);

/* The game's thread, at each VBlank. `lists`: the game's 3D frames so far; `missed`: VBlanks whose picture could
 * not be drawn so far. */
void khr_power_vblank(unsigned int lists, unsigned int missed);
/* The drawing, at each frame done: how long it took from its VBlank. */
void khr_power_frame(unsigned int us);
/* The GPU's time for a picture, measured on a few of them: the drawing says when the GPU starts on it, and the host,
 * just before it swaps, asks khr_power_probe; if 1 it waits for the GPU (glFinish) and calls khr_power_gpu_done. */
void khr_power_gpu_starts(void);
int khr_power_probe(void);
void khr_power_gpu_done(void);
/* How long the swap held the drawing up: a GPU that falls behind shows there first, before a picture is missed. */
void khr_power_swap(unsigned int us);
/* The settings menu open (the game held): the lowest clocks. */
void khr_power_idle(int on);
/* The console was asleep: the clocks in force are asked for again (the system may have put its own back). */
void khr_power_awake(void);

/* The host: sets the clocks in MHz (0: it has none), and the time each of the game's cores has been idle since the
 * start, in microseconds (0: not known). */
int khr_host_set_clocks(int cpu, int bus, int gpu, int xbar);
void khr_host_get_clocks(int mhz[4]); /* the four in force */
int khr_host_core_idle(unsigned long long idle_us[3]);

/* The host's battery figures; 0: none. */
typedef struct KhrBattery {
    int percent, remaining_mah, full_mah, millivolts, on_charger;
} KhrBattery;
int khr_host_battery(KhrBattery *b);
void khr_battery_vblank(unsigned int pictures); /* the battery test (khr_battery.c) */
int khr_battery_menu(unsigned int pictures);    /* ... with the settings menu open; 1: it is to close */
unsigned int khr_power_pictures(void);          /* drawn so far */

/* For the map's lines: a 3D picture unlike the one before (KHR_TRACE_MOTION), VBlanks the game's thread came too late for. */
void khr_power_moved(void);
void khr_power_late(unsigned int vblanks);
/* The game's thread, as it goes to sleep until the next VBlank: how long it worked without a pause. A game frame has two
 * VBlanks (33 ms); one that needs more comes a VBlank late, and the game runs slow. */
void khr_power_worked(unsigned int us);
int khr_power_report(char *text, unsigned int size); /* what Auto went by, for the profile's report */

#endif
