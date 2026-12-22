/* Power modes (render/khr_power.c; settings menu > Performance): the clocks the Vita runs at, fixed or following
 * the work. Hosts without clocks to set (Linux) take the settings and do nothing. Our own code. */
#ifndef KHR_POWER_H
#define KHR_POWER_H

enum { KHR_POWER_AUTO, KHR_POWER_PERFORMANCE, KHR_POWER_BALANCED, KHR_POWER_SAVER, KHR_POWER_COUNT };

int khr_power_mode(void); /* the `power` setting */
void khr_power_set_mode(int mode);
const char *khr_power_title(int mode);

/* 1: no pictures between the game's own, and only its own are shown (Battery saver). */
int khr_power_native_rate(void);

/* The game's thread, at each VBlank. `lists`: the game's 3D frames so far; `missed`: VBlanks whose picture could
 * not be drawn so far. */
void khr_power_vblank(unsigned int lists, unsigned int missed);
/* The drawing, at each frame done: how long it took from its VBlank. */
void khr_power_frame(unsigned int us);
/* After a picture is sent: 1 when the time the GPU was done with it, since its VBlank, is asked for this once. */
int khr_power_probe(void);
void khr_power_gpu(unsigned int us);
/* The settings menu open (the game held): the lowest clocks. */
void khr_power_idle(int on);

/* The host: sets the clocks in MHz (0: it has none), and the time each of the game's cores has been idle since the
 * start, in microseconds (0: not known). */
int khr_host_set_clocks(int cpu, int bus, int gpu, int xbar);
/* 1 once the GPU has finished the picture sent last (the host may not know: 1). Asked again until it has. */
int khr_host_picture_done(void);
void khr_host_get_clocks(int mhz[4]); /* the four in force */
int khr_host_core_idle(unsigned long long idle_us[3]);

#endif
