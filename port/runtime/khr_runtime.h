/* The runtime's services to the HAL and the host: interrupts, time, threads,
 * the shared work area. */
#ifndef KHR_RUNTIME_H
#define KHR_RUNTIME_H

/* --- interrupts and time (khr_irq.c) --------------------------------------- */
/* Starts the VBlank clock: 59.83 Hz on the host clock (a host thread counts
 * ticks; nothing game-side runs on it). */
void khr_time_start(void);
/* A delivery point: brings the ARM7 side and the interrupt flags up to date
 * (VBlank ticks that fell due raise IF bit 0, the vblank counter advances) and
 * takes the IRQ if IME, IE and the CPSR allow it. Called where the DS would let
 * an interrupt in: unmasking (OS_EnableInterrupts, OS_RestoreInterrupts), halt,
 * BIOS waits. */
void khr_irq_poll(void);
/* OS_Halt and the BIOS waits: blocks until the next VBlank tick (or returns at
 * once if one is pending), then polls. */
void khr_irq_wait(void);
/* Where the DS would take a due interrupt by itself (a loop that waits for one, a read of the OS tick): on
 * the host clock a delivery point when one is due; nothing on the fast clock (khr_irq.c). */
void khr_irq_async(void);
void khr_movie_step(const void *timer); /* khr_movie_watch.c */
int khr_movie_shown(void); /* 1: a film plays */
unsigned int khr_movie_pictures(void); /* film pictures decoded since the start */
/* khr_shared.c: the DS owner's nickname and message, which the avatar's card carries (settings player_name, player_message) */
enum { KHR_OWNER_NAME = 10, KHR_OWNER_MESSAGE = 26 };
void khr_owner_changed(void);
int khr_tag_letters(void); /* khr_shared.c: seconds a balloon letter takes in Tag Mode with nobody near, 0: the DS's odds */
int khr_overlay_there(int id); /* khr_overlay.c: the overlay is loaded */
unsigned int khr_overlay_loaded(int id); /* a number for this load of it, another each time; 0: it is not there */
int khr_overlay_newer(int a, int b); /* `a` was loaded after `b` (overlays that share a place: the game does not always unload the one before) */
void khr_alarm_report(void);
void khr_threads_report(void (*describe)(const char *what, void *address));
/* Raises interrupt request bits (IF) from the runtime (timers, PXI replies). */
void khr_irq_raise(unsigned int bits);
/* Clears IF bits (the write-one-to-clear the game's acknowledgements mean). */
void khr_irq_ack(unsigned int bits);
/* VBlank ticks since start. */
unsigned int khr_vblank_ticks(void);
/* Seconds on the host clock since khr_time_start; the same as ARM9 bus cycles (33.513982 MHz), in integers. */
double khr_seconds(void);
unsigned long long khr_bus_cycles(void);
int khr_bus_cycles_sound(unsigned long long *cycles); /* for the sound's side, its lock held; 0: the clock is not to be read now */
/* Sound alarms that fell due go to the ARM9 (khr_pxi.c); called at delivery points. */
void khr_sound_alarms(void);
void khr_alarm_poll(void); /* khr_alarm.c: OS alarms (timer 1) */
/* The fast clock (KHR_FAST, default on headless): whether it is on, and moving it
 * on by `cycles` ARM9 bus cycles (no-op on the host clock). */
int khr_fast_clock(void);
/* 1 when the game is held (the settings menu), 0 when it goes on: the time between does not count. */
void khr_clock_hold(int on);
void khr_clock_advance(unsigned long long cycles);
/* Bus cycles until the armed OS alarm is due (0 if past), -1 if none. */
long long khr_alarm_cycles_left(void);
/* Bus cycles until the next sound alarm is due (0 if past), -1 if none. */
long long khr_sound_cycles_left(void);

/* The host clock (host/sdl2/main.c, host/vita/main.c): a free-running counter, its rate
 * in counts per second, and a sleep. */
unsigned long long khr_host_counter(void);
unsigned long long khr_host_counter_hz(void);
void khr_host_sleep_ms(unsigned int ms);
void khr_host_sleep_us(unsigned int us);

/* --- VRAM banks (khr_vram.c) ----------------------------------------------- */
/* Takes up VRAMCNT changes: a bank leaving a BG/OBJ range is copied back into its own storage,
 * one entering a range is copied in. Called at the sync points (VRAMCNT uses, the HAL's copies
 * and clears, DMA, VBlank). */
void khr_vram_sync(void);

/* Where VRAM was written, for the renderers (they send to the GPU only what changed). The storage
 * (khr_hw_vram) in granules of 1 KiB, each with the write number (khr_vram_writes) of the last write
 * known to touch it; 0 for never. The write paths mark: the HAL's copies, clears and decompressors,
 * DMA and the banks' moves (khr_vram_sync). Stores the game's C makes through VRAM pointers of its own
 * are not seen: the renderers also look over everything now and then (render/khr_gl2d.c). */
#define KHR_VRAM_GRAIN_SHIFT 10
#define KHR_VRAM_GRAINS ((0x80000 + 0x20000 + 0x40000 + 0x20000 + 0xa4000) >> KHR_VRAM_GRAIN_SHIFT)
extern unsigned int khr_vram_grain_write[KHR_VRAM_GRAINS];
extern unsigned int khr_vram_writes;
/* `size` bytes from `dst` were written (nothing when dst is not VRAM storage). */
void khr_vram_written(const volatile void *dst, unsigned long size);

/* --- threads (khr_threads.c) ------------------------------------------------ */
/* OS_InitContext: give the OSContext a fresh host context that will call
 * its pc with r0 and then its lr when first switched to. */
void khr_thread_init(void *os_context);
/* OS_SaveContext: the running host context belongs to this OSContext. */
void khr_thread_adopt(void *os_context);
/* OS_LoadContext: run the OSContext's host context (returns when the calling
 * one is switched back to; never if the caller's context was replaced). */
void khr_thread_switch(void *os_context);

/* --- shared work area and boot state (khr_shared.c) ------------------------- */
/* Fills the shared work area as the boot ROM and ARM7 leave it; the cartridge
 * header comes from the ROM at `rom_path` (may be NULL: zeroes). Returns 0 on
 * success. */
int khr_shared_init(const char *rom_path);
/* Resets the I/O register model to its power-on values (khr_hw.c). */
void khr_io_init(void);

/* --- PXI, the ARM7's services (khr_pxi.c) ------------------------------------ */
/* A message from the ARM9 (PXI_SendWordByFifo, patched). Returns 0 (sent). */
int khr_pxi_send(unsigned int tag, unsigned int data, unsigned int err);
/* The next reply for the ARM9; -4 (PXI_FIFO_FAIL_RECV_EMPTY) when none. */
int khr_pxi_recv(unsigned int *tag, unsigned int *data, unsigned int *err);
/* Queues a reply to the ARM9 and raises the IPC-receive interrupt. */
void khr_pxi_reply(unsigned int tag, unsigned int data, unsigned int err);
/* Backup memory requests (tag 11, khr_backup.c). */
void khr_backup_request(unsigned int data, unsigned int err);
void khr_wm_request(void *request); /* khr_wm.c: the wireless manager (PXI tag 10) ... */
void khr_wm_vblank(void);           /* ... whose answers go out at VBlank */
void khr_wm_overlay(int id, int loaded); /* an overlay was loaded or goes: Tag Mode's has a MAC address */
int khr_wm_from_server(const unsigned char station[6]); /* a card's station: a server handed it over */
int khr_note_wanted(const void *card, unsigned int today); /* khr_note.c: a friend's new note in Tag Mode (patches in port/patches/ov015) */
int khr_note_keep(const void *card);
void khr_note_open(void);
int khr_note_reading(void);
int khr_note_step(void);
void khr_note_reset(void); /* Tag Mode begins or ends */
int khr_tag_wifi(void);             /* the setting tag_wifi: Tag Mode finds other copies on the local network */
void khr_rtc_request(unsigned int data); /* khr_rtc.c: the real-time clock (PXI tag 5) */

/* --- sound (khr_sound.c, docs/port/sound.md) ---------------------------------- */
/* A word on the sound tag for the ARM7's sound driver; 0 when the driver is off (the stub answers). */
int khr_sound_word(unsigned int data);
/* The driver brought up to now (before a sound alarm reaches the game). */
void khr_sound_sync(void);
/* A delivery point: the driver brought up to now when nothing else keeps it up (fast clock, no output). */
void khr_sound_poll(void);
/* The game held (the settings menu): the sound stops advancing. */
void khr_sound_hold(int on);
/* The driver's lock (a short spin): what the sound's thread reads of the clock changes under it. */
void khr_sound_lock(void);
void khr_sound_unlock(void);
/* The host's audio thread asks for `frames` stereo 16-bit frames. */
void khr_sound_fill(short *out, unsigned int frames);
/* The volume settings (volume, volume_music, volume_sfx, 0-100) read again. */
void khr_sound_volumes(void);
/* Everything silent, whatever the volumes. */
void khr_sound_mute(int on);
int khr_sound_muted(void);
int khr_sound_active(void);
/* One line of counts: buffers, underruns, the mixer's cost. */
void khr_sound_stats(char *line, unsigned int size);
/* The host: opens the audio device at `rate` Hz, stereo 16-bit, and starts a thread of its own that calls
 * khr_sound_fill for each buffer. 0 when there is no output. */
int khr_host_audio_open(unsigned int rate);

/* --- DMA (khr_dma.c) --------------------------------------------------------- */
/* A channel's control word was written (MIi_DmaSetParameters, patched). */
void khr_dma_start(unsigned int channel);
/* VBlank-timed transfers, run from the VBlank tick. */
void khr_dma_vblank(void);

/* --- the game card (khr_card.c) --------------------------------------------- */
/* Opens the user's ROM for card reads. Returns 0 on success. */
int khr_card_open(const char *path);
/* Fills overlay `id`'s data stubs from its ROM image (khr_romfill.c). */
void khr_romfill_overlay(unsigned int id);
/* Reads `length` bytes at ROM `offset`; past the end reads 0xff. */
unsigned int khr_card_read(void *dst, unsigned int offset, unsigned int length);
/* The host's part of the card's cache: memory kept to the end (NULL: none), and a thread of the lowest priority that runs
 * `fn` once and ends (0: the host has none; `fn` NULL only asks). */
void *khr_host_card_memory(unsigned int bytes);
int khr_host_card_thread(void (*fn)(void));
/* The card's chip id (the value the boot ROM also leaves in the shared area). */
unsigned int khr_card_chip_id(void);

/* --- the geometry engine's registers (render/khr_gx.c) ----------------------- */
/* The pending command port or GXFIFO store goes to the geometry engine. */
void khr_gx_flush(void);
/* Whether `p` (a host pointer or a DS address) is a GXFIFO or command port address; its offset
 * from 0x04000000 in *offset. */
int khr_gx_target(const volatile void *p, unsigned int *offset);
/* `words` 32-bit words from `src` to the GX address `dst`, all to the same one (`fixed`) or walking
 * through the ports. Returns 0 (and does nothing) when `dst` is not a GX address. */
int khr_gx_block(const volatile void *dst, const void *src, unsigned int words, int fixed);
/* VBlank: the pending store delivered, the oldest closed polygon list shown. */
void khr_gx_vblank(void);
/* Reports and clears GX port words that were stored to and never delivered; returns how many. */
int khr_gx_check(void);
/* KHR_DUMP_GX: gx_<frame>.bin in dir, the commands of the 3D lists behind a dumped frame (khr_gxdump.c). */
void khr_gxdump_write(const char *dir, unsigned long frame);

/* --- display and input (render/khr_display.c, host/sdl2/video.c) ------------ */
/* DS buttons as host input reports them (KEYINPUT bits, then X and Y). */
#define KHR_KEY_A 0x001u
#define KHR_KEY_B 0x002u
#define KHR_KEY_SELECT 0x004u
#define KHR_KEY_START 0x008u
#define KHR_KEY_RIGHT 0x010u
#define KHR_KEY_LEFT 0x020u
#define KHR_KEY_UP 0x040u
#define KHR_KEY_DOWN 0x080u
#define KHR_KEY_R 0x100u
#define KHR_KEY_L 0x200u
#define KHR_KEY_X 0x400u
#define KHR_KEY_Y 0x800u
/* The right stick, which the DS has not: the port's shortcuts (render/khr_shortcuts.h); never handed to the game. */
#define KHR_KEY_RS_UP 0x1000u
#define KHR_KEY_RS_DOWN 0x2000u
#define KHR_KEY_RS_LEFT 0x4000u
#define KHR_KEY_RS_RIGHT 0x8000u
#define KHR_KEYS_RS 0xf000u
/* Both sticks as the host last read them, -128 to 127, y down (the left one is also the D-pad's keys, the right one the KHR_KEY_RS_* ones). */
typedef struct {
    int lx, ly, rx, ry;
} KhrSticks;
extern KhrSticks khr_sticks;
/* At each VBlank: input in, both screens rendered, presented and/or dumped. */
void khr_display_vblank(void);
/* The game has loaded what it loads in this VBlank: the 3D of the VBlank's picture is drawn, with the textures and palettes
 * of now (render/khr_display.c). Does nothing when it has been. */
void khr_display_loaded(void);
/* KHR_HEADLESS=1: no window. */
int khr_headless(void);
/* VBlanks (frames) so far. */
unsigned long khr_frame_number(void);
/* khr_live.c: a session played from stdin (KHR_LIVE=1, tools/floorbot.py) */
int khr_live_on(void);
unsigned int khr_live_keys(unsigned long frame);
void khr_display_dump_now(void);
void khr_trace_now(int mesh); /* the state KHR_TRACE_ACTORS prints, now; mesh: every collision face as well */
void khr_trace_teleport(const char *warp); /* one more warp, as KHR_TELEPORT writes it */
void khr_trace_warp(const double to[3]); /* the field's player to that place (world units) */
void khr_trace_probe(double x0, double x1, double z0, double z1, double y, double step);
void khr_trace_sync(void); /* KHR_TRACE_SYNC=<file>: the oracle's state line (khr_synctrace.c) */
void khr_trace_player(void); /* KHR_TRACE_PLAYER=N: the field player's position every N frames */
void khr_goto_vblank(void); /* KHR_GOTO, KHR_SETBITS: another area, session bits (khr_goto.c) */
void khr_trace_triggers(void); /* KHR_TRACE_TRIGGERS=1: the field event triggers when they change */
/* The host: opens the window (0 on success). */
int khr_host_video_init(void);
/* Set by the host when the player asks for the settings menu (Start and Select together on the Vita, F2 on
 * Linux): the next VBlank opens it (render/khr_display.c). */
extern int khr_menu_request;
/* The host: ends the process cleanly (the settings menu's "Quit game"). */
void khr_host_quit(void);
/* The game's soft reset: start the program again with that boot parameter (runtime/khr_reset.c). */
void khr_host_restart(int param);
/* How many times as fast as the DS the game runs (1; 2 while the player speeds it up; runtime/khr_irq.c). From the game's thread. */
int khr_speed(void);
void khr_speed_set(int times);
/* The game wrote to its save within the last half second: more of the same save may follow (runtime/khr_backup.c). */
int khr_backup_busy(void);
/* What it wrote put in the file: each VBlank once the writes are through; now, before the program ends. */
void khr_backup_vblank(void);
void khr_backup_flush(void);
void khr_reset_init(void);
/* The host: handles pending events; returns the DS buttons held (KHR_KEY_*). */
unsigned int khr_host_poll(void);
/* The host: shows a w x h picture of 0x00RRGGBB pixels. */
void khr_host_present(const unsigned int *pixels, int w, int h);
/* The DS's touch panel as the host last saw it, in lower-screen dots (a touch on the one-screen picture
 * mapped through the active layout, render/khr_layout.h), handed to the game by khr_pxi_touch_vblank. */
typedef struct {
    int x, y, down;
} KhrTouch;
extern KhrTouch khr_touch;
/* Once a VBlank with a window: the touch panel as the ARM7's auto sampling gives it to the game
 * (runtime/khr_pxi.c), while the game has it running; (x, y) in lower-screen dots. */
void khr_pxi_touch_vblank(int down, int x, int y);

/* The port's settings (runtime/khr_settings.c, docs/port/layouts.md): KEY=VALUE in a file the host loads
 * (khr_settings_load; without it $KHR_SETTINGS, else nothing is kept); a change is written at once. */
void khr_settings_load(const char *file);
const char *khr_setting(const char *key, const char *otherwise);
int khr_setting_int(const char *key, int otherwise);
void khr_setting_set(const char *key, const char *value);
void khr_setting_set_int(const char *key, int value);

/* The player's cheats (runtime/khr_cheat.c; the settings menu's Cheats page, in this order): no damage, strong attacks, the clock gauge, SP, EXP,
 * munny */
#define KHR_CHEATS 6
int khr_cheat_on(int i);
void khr_cheat_toggle(int i);

/* The host: a thread of its own for the display (render/khr_display.c: drawing, the in-between 3D and
 * presenting on a second core while the game runs on), running `fn`, which never returns; 0 when the host
 * has none (then everything runs on the game's thread). The GL context must work from that thread, and
 * only it issues GL calls from then on. Semaphores to hand frames over: `khr_host_sem_wait` returns 0
 * when taken, -1 when `timeout_us` (0: forever) went by. */
int khr_host_render_thread(void (*fn)(void));
/* A second one for work ahead of the drawing (no GL), below the sound's priority. 0: none. */
int khr_host_helper_thread(void (*fn)(void), int second); /* `second` 1, 2: others beside it, on any core, below the rest */
/* One for the geometry engine (gfx/g3d_queue.h). 0: none. */
int khr_host_geometry_thread(void (*fn)(void));
void *khr_host_sem(int initial);
void khr_host_sem_post(void *sem);
int khr_host_sem_wait(void *sem, unsigned int timeout_us);

/* The host: shows the frame through the one-screen layout with GL (render/khr_layout.h) from the GPU
 * compositor's screen textures; `pixels` (both screens stacked, the upper first) when the frame was
 * made in software. 0 when the host has no GL presentation (then khr_host_present is used). */
int khr_host_present_gl(int upper_engine, const unsigned int *pixels);

#endif
