/* The geometry engine on a thread of its own (docs/port/vita.md "The geometry engine on another core"). Our own code.
 *
 * What the game sends (GXFIFO words, command port stores, GXSTAT stores) goes into a queue that one other thread runs
 * through the engine (gfx/g3d.h). What the game reads back comes at once from the shadow the game's thread keeps
 * (khr_g3d_shadow_read); only RAM_COUNT waits for the engine to have run everything. At a VBlank the game's thread waits
 * for the lists whose SwapBuffers came before it, so each picture shows the list it would show without the thread, and
 * then no SwapBuffers can be running: the lists may be handed over (khr_g3d_vblank, khr_g3d_take_shown).
 *
 * KHR_GEOMETRY_THREAD=0: off (everything runs at once, as before), 1: on (the Vita's default), check: on, and every
 * register read is compared with the engine's own (slow; it waits each time). Without a thread from the host, off. */
#ifndef KHR_GFX_G3D_QUEUE_H
#define KHR_GFX_G3D_QUEUE_H

#include <stdint.h>

/* Once, after khr_g3d_reset; returns whether the engine now has its own thread. */
int khr_g3dq_start(void);

/* As their namesakes in gfx/g3d.h, for the game's thread, with or without the engine's thread. */
void khr_g3dq_words(const uint32_t *words, uint32_t count);
void khr_g3dq_port(uint32_t offset, uint32_t value);
void khr_g3dq_status_written(uint32_t value);
uint32_t khr_g3dq_read(uint32_t offset);
int khr_g3dq_vblank(void);

/* Waits until the engine has run all that was sent (before anything else touches its state). */
void khr_g3dq_finish(void);

/* The reads compared so far with KHR_GEOMETRY_THREAD=check, and those that differed. */
extern unsigned long khr_g3dq_checked, khr_g3dq_differed;

#endif
