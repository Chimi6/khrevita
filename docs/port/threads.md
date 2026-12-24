# Threads, interrupts and time

Which threads there are, what they share, what orders them on ARM, and which loops of the game wait for what. A change to any of
these is to be checked against this page. Found by the race audit of 2026-12-22 (branch `race-audit`); the tools are at the end.

ARM's memory order is weak: another core may see two stores in either order, and may read two words in either order, unless a
barrier (`__sync_synchronize`, an `__atomic` acquire or release, a lock, a semaphore's system call) lies between. `volatile` orders
nothing between cores. An `if` on the first word does not order the *read* of the second.

## The threads

| Thread | Core (Vita) | Work | Waits for |
|---|---|---|---|
| game (`khrevita`) | 0 | the game, all of its own "threads" (`khr_threads.c`: contexts switched by hand, never at the same time), interrupts, the menu's keys | the next VBlank; `sem_free`, `sem_taken`; the geometry engine |
| render | 1 | 2D, 3D, the menu's picture, the only one that uses GL | `sem_go`; the helper |
| 3D helper | 2 | the picture between two lists, both lists' vertices | `sem_ahead` |
| geometry | 0 or 1, lower priority | the DS's geometry engine | `sem_work` |
| audio | 2, highest priority | the ARM7's sound driver, the mixer | the device's buffer (5.3 ms) |
| card | any, lowest | reads 37 MiB ahead once, then ends | the card |
| mod textures, mod sounds | any, low | decode PNGs; read music as it plays | `wake`, `sound_wake` |

The Vita's semaphores here count to 1: a second post before the wait is no second wake. So every wait is followed by a look at the state
itself, never by counting wakes. On Linux only the game, the audio and (asked for) the geometry thread run, unless `KHR_TEST_THREADS`
is set (below).

## What is shared, and what orders it

**The geometry queue** (`gfx/g3d_queue.c`). One writer, one reader; `head`, `tail`, `need`, `swaps_done` by acquire and release.
Falling asleep is the usual pair: the reader sets `asleep`, full fence, looks at `need` and `head` again; the writer stores them, full
fence, looks at `asleep`. One of the two sees the other. A stale wake costs one more look. Positions run over 2^32 after about two hours
of fights: the ring's size divides 2^32 and all comparisons are of differences. Every SwapBuffers is `need`ed, so `need` never lies 2^31 behind.

**The lists.** `khr_g3dq_vblank` waits until every SwapBuffers written has run (`swaps_done`, acquire). From there to the end of the
VBlank no list can close, so `khr_g3d_vblank` and, on the render thread, `khr_g3d_take_shown` move lists while the engine goes on with
the next one's vertices. The helper reads the last two lists: `before_swap` (geometry thread) waits for its stage 2 before the engine
takes memory for another.

**A frame** (`fr`, `khr_display.c`). Owned in turn: the game owns it from taking `sem_free` to posting `sem_go`, the render thread until
it posts `sem_free`. The game waits (`sem_taken`) while the render thread copies the 2D's memory, and again, once the game has loaded its
textures, while it copies those. A frame that finds `sem_free` not posted in time is skipped and `fr` left alone.
`khr_display_loaded` gives the second hand-over; `poll` and `khr_irq_wait` call it when the game does not.

**The helper's results** (`ahead[2]`, by the list's parity). `after_swap` (geometry thread) writes a set only when `drawn_frame ==
fr.frame` or the picture being drawn uses the other. It reads `fr` safely: the game writes `fr` only inside a VBlank, when no SwapBuffers can run, and
the words that bring the next one are published after. `stage` is stored after a barrier and read before one.

**The sound driver** (`khr_sound.c`): all of it, and the audio side of the mods' sounds, under `lock_driver`, a spin lock. Its holder never
sleeps and never reads a file. `ring_write` is stored after the samples and a barrier; the reader has a barrier after reading it (missing until
this audit: the game's thread makes samples too, in `khr_sound_sync`). `held` is set and cleared under the lock.
The audio thread also reads the game's NitroSystem player tables (`archive_players`, `mods_gains`) without a lock: pointers are checked,
and a value read half way through a change is wrong for one step of 2.5 ms (a volume).

**The clock** (`khr_irq.c`). `start_count` is 64 bits, two words for ARM: only the game's thread writes it, and only while the
sound is held or under the driver's lock (`khr_sound_lock`). The audio thread reads the clock only through `khr_bus_cycles_sound`, with the lock.
`khr_sound_lock` must not be taken by code that holds it: nothing below the driver may call `khr_bus_cycles`.

**The card** (`khr_card.c`). `block_at[]`: a pointer stored after its bytes and a barrier; the readers have one after reading it. The game's cache puts
in and takes out by compare-and-swap, as the reading ahead may have put its own there. Reads: `pread`, no shared position.
A failed read is tried again for ten seconds and never kept in the cache (below).

**The mods.** Textures: `state` of a picture changes hands by compare-and-swap (`khr_mods_tex.c`); the queue's entry is read after a barrier
that follows `asked`. Sounds: `want` (audio) and `have` (thread), each stored after what it announces and read before it; while they differ the ring is the
thread's alone. Lists that grow are replaced and the old ones never freed. An index goes over by compare-and-swap. `mods_list` and `mods_count` are written in that order, so a
reader that takes the count first and the list after has an entry for each number *if* the two reads stay in order, which nothing says; it can only
happen in the nanoseconds in which the menu finds a new folder. Left.

**The settings menu.** The game's thread changes it while the render thread may be drawing it: a picture can be half of each. The version it
drew (`khr_menu_look`) was taken before, so the next look draws it again.

## Interrupts and the game's waits

There is no interrupt that comes by itself: IF bits are raised and handlers run at delivery points (`khr_irq_poll`, `_async`, `_wait`; `OS_RestoreInterrupts`, `OS_GetTick`,
the reads of the VBlank count `func_01ff80d4`, `OS_Halt`). A bit stays set until its handler runs, so nothing is lost with interrupts off: alarm,
VBlank and PXI that fall due together are taken one after the other, lowest bit first, as on the DS (up to 32 a poll, the rest at the next). Several VBlanks at once are one interrupt; the ARM7's
counter at 0x027ffc3c gets all of them.

The game's loops were listed twice: from the source (short loops that change nothing they test) and from the compiled code (loops without a
count or a step: 223 without calls, 436 whose direct calls reach no delivery point; most walk lists). Every one that reads a register, a flag of an
interrupt or another thread's state was read; the rest went by name and shape. No loop was compiled into one without an exit. Those that wait:

| Loop | Waits for | How it ends here |
|---|---|---|
| `OS_WaitIrq`, `OS_SleepThread`, `OS_WaitEventEx`, message queues, mutexes, `FS_WaitAsync`, `FS_SuspendArchive`, `CARDi_*` (thread waits) | an interrupt or another game thread | the idle thread's `OS_Halt` is `khr_irq_wait` |
| `main` (frame target), `MovieScene_Run`, movie state `020a7414` | the VBlank count, the film's alarm | delivery points (`func_01ff80d4`, `OS_WaitVBlankIntr`, `khr_movie_wait`); see the movie's own notes |
| `func_0200eec0`, `func_0200f21c`, `audio_flush_reserved_commands`, `SND_WaitForCommandProc` | the ARM7's finished tag | the list runs inside the send |
| `TP_WaitBusy`, `PMi_SendPxiCommandArraySync`, `func_0200950c`, `OSi_SendToPxi`, `CTRDGi_*`, `PMi_SendPxiData` | a PXI reply, or room in the FIFO | the reply is queued inside the send, and taken when it restores interrupts; sends always succeed |
| `*_Init` with `PXI_IsCallbackReady` | the ARM7's boot | set from the start |
| `FSi_WaitForCardThread_01ff8140`, `func_01ffa204`, `_01ffa37c`, `_01ffcedc` (`data_027e00ac`), `MI_SendGXCommandAsync*` (`data_02056ee8`) | the end of a DMA to the geometry engine | DMA is done at once and its interrupt taken as the start restores interrupts. With interrupts off they would never end, on the DS either |
| `MI_*Dma*`, `WaitDmaChannel`, `CARDi_SetRomOp`, `func_02009b*`, `func_01ff84e0` | a busy bit of DMA or card | never set when read |
| `FX_Get*`, `VEC_*`, `NNSi_G3dAnmBlendJnt`, `Lerp*`, `TweenValue` and others | the divider's busy bit | the same |
| `G3X_*`, `NNSi_G3dFuncSbc_*`, `reset_geometry_matrix_stack` | the geometry engine's busy bits | the shadow answers: never busy |
| `AllocLoaderRequest_0202b810` | the loader's thread | sleeps |
| `StopMoviePlayback_020a8674`, `IsMovieStreamReady` loops | their own work | finite |
| `PM_GoSleepMode`, `PMi_WaitVBlank_02010220`, `PMi_PreSleepDma` | the lid | never called: the port reports it open. `PMi_WaitVBlank` has **no** delivery point |

## Time

- **The settings menu** holds the clock: `start_count` moves on by the time held. The sound stops first and goes on last.
- **The console asleep** (or the program suspended). Whether the Vita's process time goes on in sleep is not known; the port does not depend on it. Both the game's thread and the audio thread note when they looked
  at the clock; when neither has for two seconds, that time is not counted, as in the menu (`host_now`), and the clocks are set again (`khr_power_awake`). A long load is not
  taken for it, as the audio thread goes on looking. Without a sound output any stop of two seconds is.
- **A stall shorter than that** counts: VBlanks are made up in one interrupt; sound alarms are all delivered, four of each per delivery point, or left out in rounds of 240. The game
  counts a stream's alarms to know which quarter of the ring to refill, so none may be lost by itself.
- **Long play.** Bus cycles, OS ticks and the sound's time are 64 bits. 32 bits and running over: queue positions (~2 h), the sound rings' positions
  (24.8 h at 48 kHz), `seen` (49 days), frame numbers and list serials (828 days). All but the last two are compared by difference. The game itself keeps ticks in 64 bits
  wherever it takes them.
- **Card and files after sleep.** A handle may be dead or the card not ready. ROM reads open the file again and try for 10 s (a failed read used to read as 0xff, and the cache kept
  it); mods' files for 1 s; a save's write for 2 s. A save that cannot be written after that is only logged: **the game says it saved**.

## Trying it

- `clock_test` (ctest): the clock and the sound's alarms on a made-up counter: menu, a load of 10 s, 8 h of sleep, sleep in the menu, starts after 1, 5, 12 and 48 h and
  beside the overflow of `seen`, two days at a stroke, streams after 201 lengths of stall.
- `KHR_TEST_THREADS=<seed>` (Linux, in a window; `SDL_VIDEODRIVER=offscreen` needs no screen): all the Vita's threads, semaphores that count to 1, and random delays at every
  post and wait (no picture dumps then): up to 3 ms one time in eight, up to a second one time in 4,000. With `KHR_FAST=1` the game itself stays deterministic: the save at the
  end must be the one of a run without threads.
- `KHR_CARD_FAIL=<n>[,<m>]`: the ROM's reads from the n-th on fail, m of them, or (0) until the file is opened again.
- Clang's thread sanitizer exists only for 64-bit programs: `mods_test` and `g3d_test` build and run under it, the game does not. It takes
  neither `volatile` nor bare barriers into account as ARM does: no substitute for the reasoning above. x86 does not reorder stores or reads either, so the ordering faults cannot show on the PC.

## The newer list's vertices apart (2026-12-24)

The helper made the picture between two lists and then the newer list's vertices, one after the other on the third core. With a high-poly Sora on Destiny Islands' beach (1,900 polygons a picture) that
took 39 ms a list of the 33 there are: 27 to 30 pictures a second, the third core at 99 %, the others at 41 to 47. The vertices have a thread of their own now ("khr 3d newer"), on any core, below every other thread. Both read the
two lists and write their own results; `Ahead.stage` says the picture between is there, `Ahead.newer_there` the vertices; the geometry engine waits for both before a list is used again (`before_swap`). `KHR_3D_APART=0`: as before.

The picture between is made in halves since: the helper plans it (which polygon goes how), offers the first half of the list to a third thread ("khr 3d half"), does the second, takes the first itself if no core had time (`half_taken`,
compare and swap), and adds the translucent polygons of both. Each half has vertices of its own, drawn one after the other (`KhrGl3dBuilt.before`). `KHR_3D_HALVES=0`: whole; `KHR_TEST_HALVES=1` draws it so without threads: 122 of 122 pictures the same.
