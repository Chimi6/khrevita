# PS Vita build

## How to play

Install `build/vita/khrevita.vpk` (or the eboot over an installed copy, below), put your own dump of the US
cartridge at `ux0:data/khrevita/rom.nds` and start khReVita from the LiveArea. No `env.txt` is needed: the
default start goes straight to the game, on the real clock, with the render thread, widescreen fields and 60 fps
interpolation where the frame rate allows, and sound (music, effects, voices, movie audio; docs/port/sound.md;
volumes in the settings menu's Sound page). The save is `ux0:data/khrevita/recoded.sav`
(written whole through a temporary file, so quitting at any time keeps the last save the game made).

| Vita | DS / action |
|---|---|
| Circle, Cross, Triangle, Square | A, B, X, Y (by position, as the DS has them) |
| L, R | L (the command deck's shortcut modifier), R (the camera behind Sora) |
| D-pad or left stick | the D-pad (the stick in eight directions with a dead zone; the game has no analog movement) |
| Start, Select | Start (the main menu, skipping movies), Select (the map zoom) |
| Select + Start (hold Select, press Start; or both at once) | the port's settings menu (the game is paused while it is open) |
| front touch | the DS's touch screen, through the layout (the bottom screen's box or side screen, the side-by-side view) |
| rear touch, top right corner (tap) | the bottom screen's overlay box on or off |

The settings menu (docs/port/layouts.md "Settings menu"): up/down to choose, left/right to change, circle to select,
cross to go back, Start to close. Pages: Display (layout mode Auto/Locked, field view Widescreen / 4:3 centred / 4:3 +
side screen / Stretch, bottom screen Overlay/Hidden, filter Sharp/Smooth, swap screens), Overlays (the minimap on/off,
moved with the D-pad over the live picture, reset), Performance (60 fps interpolation, fps counter) and Quit game
(asks again). Choices are kept in `ux0:data/khrevita/settings.txt`; the default is Auto, Widescreen, the overlay on.
The right stick does nothing yet: the game has no free camera on its buttons (L is the shortcut modifier, R puts the
camera behind Sora).

Start reaches the game at once. Select reaches it three VBlanks (50 ms) late, so that Start joining it makes the
menu's chord (a short Select press keeps its length); Start pressed first and Select then also opens the menu, but
the game has had that Start (its own pause or main menu is open behind). The buttons held as the menu closes reach
the game only after they are released.

**Start used to freeze the game (fixed 2026-12-21).** Skipping a movie with Start froze the game on the real clock
(the device; headless runs use the fast clock, where it never showed). Natively interrupts come only at delivery
points (`runtime/khr_irq.c`). Once Start asks to skip, the movie loop (`RunMoviePlaybackState_020a7414`, ov022)
waits for the fade-out that the VBlank moves on, but no longer samples the pad (its delivery point while the movie
plays), and with the decoder's queue full it reads no file either: nothing delivered the VBlank, so the fade never
ended. The loop now calls `khr_irq_async()` (a patch, `port/patches/ov022/`), and so does every read of the OS tick:
on the host clock it delivers a VBlank or alarm that is due when interrupts are enabled; on the fast clock it does
nothing, so scripted runs keep their frames. Checked on Linux (real clock, headless: the opening and Disney Castle
movies skipped, the game's pause in a cutscene) and on the device (a scripted run of the player's buttons,
`KHR_HOST_INPUT`: New Game, every movie skipped by Start, the field by frame ~2,570, Start in the field opening the
game's menu, the settings menu opened and closed; no freeze to the end).


A first Vita build of the same code as the Linux build, to measure real costs early. Branch
`vita-spike`. Status and measurements at the end.

## Build

VitaSDK's official container image, run with podman (no sudo, nothing installed on the host):

    podman pull docker.io/vitasdk/vitasdk:latest    # 1.46 GB; GCC 15.2.0 (arm-vita-eabi), vitaGL, SDL2
    tools/vita.sh build                             # build/vita/khrevita.vpk and eboot.bin
    tools/vita.sh run <cmd...>                      # anything else in the container

`tools/vita.sh` mounts the repository's parent directory (a worktree's `.git` and the submodule's
object alternates live there) with SELinux labels left alone (`--security-opt label=disable`; do
not use `:Z` on a shared directory). The compile survey (`build/gen/compile_survey.json`) must
exist, as for Linux. A full build takes about a minute; the build tree is under `build/vita/`.

CMake: the same `CMakeLists.txt`, with `VITA` (set by VitaSDK's toolchain file) choosing:

| | Linux | Vita |
|---|---|---|
| Game flags | `-m32 ... -fno-pie` | `-fno-short-enums -fpcc-struct-return ...` (below) |
| Host | `host/sdl2`, `host/linux` | `host/vita`: `main.c`, `video.c`, `stub_vita.c`, `compat/` (empty `execinfo.h`, `dlfcn.h`); `host/arm` (shared with the armhf build, `docs/port/arm.md`): `context_arm.c` + `context_switch.S`, `div_ds.c`, `ldiv_ds.S` |
| Host libraries for the link tool | `libc.so.6`, `libm.so.6`, SDL2 | `libc.a`, `libm.a`, `libvitaGL.a`, `libmathneon.a`, `libvitashark.a`, `libgcc.a` (static archives: `elf32.library_symbols`) |
| Output | `khrevita` | `khrevita` (ELF) -> `eboot.bin` (unsafe) -> `khrevita.vpk`, title id `KHRV00001`, `ATTRIBUTE2=12` (extended memory) |

Link options: `--wrap` for `__aeabi_idiv`, `__aeabi_uidiv`, `__aeabi_idivmod`, `__aeabi_uidivmod`,
`__aeabi_ldivmod`, `__aeabi_uldivmod` (the DS's division by zero, `host/arm/div_ds.c`, `ldiv_ds.S`), `--no-enum-size-warning`, `__sce_headroom=0x10000`
(vita-elf-create needs room after the text segment: without it, "Cannot allocate ... SCE data at
end of segment 0; segment 1 overlaps" and a crash).

## Device

The owner's Vita runs vitacompanion: FTP on 1337, commands on 1338. `tools/vita_deploy.py`:

    python3 tools/vita_deploy.py rom <rom.nds>                 # once: ux0:data/khrevita/rom.nds (256 MiB, ~2.5 MB/s: 106 s)
    python3 tools/vita_deploy.py install build/vita/khrevita.vpk   # first install: extract, upload, promote
    python3 tools/vita_deploy.py put build/vita/eboot.bin ux0:app/KHRV00001/eboot.bin   # updates
    python3 tools/vita_deploy.py launch | quit
    python3 tools/vita_deploy.py log                           # ux0:data/khrevita/log.txt

`promote` of a title that is already installed fails (0x80101114): updates replace `eboot.bin` in
`ux0:app/KHRV00001/` directly. Files on the Vita: `ux0:data/khrevita/` holds `rom.nds` (the
owner's dump), `recoded.sav`, `log.txt` (stderr) and an optional `env.txt` (`KEY=VALUE` lines set
as environment variables at start: the runtime's `KHR_*` switches; `KHR_WATCHDOG=<s>` (default 30, 0
off) ends the app when no frame was shown for that long (not counting shader compiles), with `KHR_WATCHDOG_CORE=1` by a fault on
purpose, so the core dump shows where the game hangs). Nothing else on the Vita is touched (`ur0:tai/config.txt`, plugins, other apps).

**Staged device runs** (each hang of the Vita costs the owner a forced restart, so every new kind of
run goes stage by stage). `ux0:data/khrevita/stage.txt` holds one number; the start-up stops after
that stage, logs and exits cleanly: 1 `main` and the log, 2 + the runtime thread (25 MiB stack),
3 + vitaGL and 120 test frames through the present path (and `KHR_SHADER_CHECK`, below), 4 + the ROM,
the placed data, the stack pool and the context-stack probe, 5 (or no file) + the game. Every step
also appends a line to `ux0:data/khrevita/crumbs.txt` with `sceIo` (open, write, `sceIoSyncByFd`,
close, with the process time in ms), so a run that takes the system down still says how far it got:
`log.txt` goes through newlib and is not synced. `tools/vita_probe/` is a tiny eboot (sceIo only,
the same heap size) to put over `eboot.bin` when even `main` is in doubt; the installed app's
`param.sfo` (and so its memory mode) stays. Before each run: `vita_deploy.py alive` (and a ping);
`launch` now quits the title first, since a crashed run stays open behind its error dialog, ignores
the next launch and keeps `eboot.bin` locked (FTP 550). `vita_deploy.py get <remote>` fetches any file.

Crash dumps: the system writes `ux0:data/psp2core-*.psp2dmp` (gzip of an ELF core with notes
`THREAD_INFO`, `THREAD_REG_INFO`, memory segments). No parser is in the image; a 40-line Python
reading `THREAD_REG_INFO` (per thread: size, tid, r0-r15, cpsr) and scanning the stack for
return addresses was enough. The executable is relocated at load: subtract (thread entry from
`THREAD_INFO` - ELF entry) before `arm-vita-eabi-addr2line`.

## ARM issues (checked)

**Struct layout: the same as the Linux build's for all game structs.** DWARF member offsets of the
two linked executables compared (`readelf -wi`): 13,386 struct and union types in both, members,
offsets and bit-field positions identical; the only differences are the port's own
(`khr_host_context`) and newlib's types. What it took:

- **64-bit members** (`u64`, `s64`, `OSTick`, `long long`, `double`): mwcc (ATPCS) and i386 align
  them to 4, the ARM EABI to 8. There is no GCC option for it on ARM (`-mabi=apcs-gnu` would change
  the calling convention and cannot link with VitaSDK). The redirect pass gives every `typedef` of
  `long long`/`double` `__attribute__((aligned(4)))` (a typedef may lower alignment; `u64` in
  `nitro/types.h`, and through it `OSTick`, `vu64`) and turns `long long`/`double` written in a
  struct body into `khr_s64_a4`/`khr_u64_a4`/`khr_f64_a4` (`port/include/khr_hw.h`): 8 units plus
  `types.h`. Since GCC 9 such typedefs do not change how arguments are passed.
- **Enums**: arm-vita-eabi makes them as small as their values (1 byte for most); mwcc and i386
  use 4. Game and port code build with `-fno-short-enums`; `host/vita` does not (it shares no enum
  with the game; the linker's enum-size warning is off).
- **Bit-fields**: GCC on ARM packs a member after `u32 a : 7; u32 b : 1;` into the same word, as
  on i386 (offset 1, mwcc 4); the existing zero-width bit-field rule fixes both. `u32 :0` on ARM
  aligns the next member to 4, as wanted.
- **char**: unsigned by default on ARM; `-fsigned-char` was already in the flags.
- **Struct returns**: the EABI returns structs of up to 4 bytes in r0, mwcc and i386 through
  memory; the decomp spells some routines both ways (`T f()` / `void f(T *out)`).
  `-fpcc-struct-return` returns every struct through memory, as on Linux.
  (`callee_pop_aggregate_return` is an i386 attribute; GCC ignores it on ARM, where the caller
  never pops anyway.)
- **Division**: GCC calls libgcc's `__aeabi_*div*` (no divide instruction on the Cortex-A9), which
  return 0 for a zero divisor; the DS returns the dividend. Wrapped at link time
  (`host/arm/div_ds.c`); the 64-bit routines too (`ldiv_ds.S`: mwcc gives the dividend back).
- **Found later with the armhf build under qemu** (`docs/port/arm.md`), all affecting the Vita: the
  port's own `struct OSAlarm` had a plain u64 (+0x10 on ARM, +0x0c in the game: every OS alarm fired
  at once and re-armed thousands of times a frame); a float calling-convention mismatch in the Newton
  solver (`NthRootFloat`: a jump to 0x2 in Sora's rim collision); five more bit-31 tests (the shared
  records and ov027's file loads) that stored name pointers as ids. Fixed on this branch.
- **Linker aliases**: `name = image + offset;` outside SECTIONS made an absolute symbol, which
  vita-elf-create does not relocate; the executable is loaded at another base (0x81016000-0x8107b000
  seen, not 0x81000000), so every such alias pointed 0x16000-0x7a000 bytes off (first symptom: a
  call through a function table read as zeroes, a jump to 0 in `OS_Init`). `aliases.ld` now starts
  with `LD_FEATURE("SANE_EXPR")`, which keeps them relative to the image's section. The 37
  `abs_<address>` values stay absolute, as they should.

**Bit 31 of addresses.** All Vita user memory is at 0x81000000 and up (the executable from
0x81000000, the heap and thread stacks 0x81xxxxxx-0x9xxxxxxx), so every host pointer has bit 31
set. On the DS bit 31 tells a packed file id from a file name pointer (`FileLoader_LoadAlloc` and
three other file routines). Those four tests, and five more found under qemu (the shared records and ov027's
file load requests), are patched (`port/patches/*: file-id-test`) to call `khr_is_file_id`
(`runtime/khr_fileid.c`): on Linux bit 31 as before; on the Vita a word with bit 31 set that points
into memory the host owns (the executable's text/rodata and data/bss, the contexts' stacks:
`khr_host_owns`) and at a whole NUL-terminated printable string is a name. A packed id that points at
such a string would be misread: possible, not seen; a fuller answer is to check the id against the
container table. The game's other `& 0x80000000` and `>> 31` tests were reviewed under qemu: flags,
signs and id builders, none on a pointer. Packed ids themselves are rebuilt relative to
the main arena (`khr_fileid_container`), which does not depend on the host address.

**Threads and stacks.** No ucontext on the Vita: `host/arm/context_arm.c` implements `khr_context.h`
with a small ARMv7 switch (`context_switch.S`: push r4-r11, lr and d8-d15, swap sp, pop). Its stacks
must be inside the calling Vita thread's own stack: with stacks from the heap the first system call
on one (`fseek` -> `fstat` in the first card read) faulted in the kernel library. The last device
run carved them from a 40 MiB `alloca` on the main thread, whose stack is far smaller unless the
kernel honours a size setting: it wrote past the main thread's stack, and the Vita went off the
network. The design now (tested under qemu, and on the device since 2026-12-21: the probe and the game run on context stacks carved from the runtime thread's stack):

- Everything runs on a runtime thread made with a 25 MiB stack (`RUNTIME_STACK`); `main` checks with
  `sceKernelGetThreadInfo` that the kernel gave that size, else logs and exits.
- The pool is taken last, just before the game starts, from that thread's real bounds
  (`sceKernelGetThreadInfo`: base and size) and its current sp: from the base to 64 KiB below sp. No
  `alloca`, no assumed size; if the bounds do not hold sp, or less than 16 MiB is left, it logs and
  exits. The runtime thread's frame never returns while the game runs.
- `context_arm.c` (shared with the armhf build and tested there: `tools/arm.sh test`): a 64 KiB guard
  at the bottom of the pool; every stack filled with a pattern when made, its lowest 16 KiB a red zone;
  every context switch checks the context it leaves (sp inside its stack and above the red zone, the
  red zone and the guard intact) and the one it enters (saved sp inside its stack); every VBlank checks
  the running one (`khr_host_context_check`). A stack the pool has no room for, or a failed check,
  calls `khr_host_fatal`: log and `sceKernelExitProcess`, never a fault, never running on. The Vita
  has no MMU guard for user stacks, so an overrun is caught after the fact; it stays inside the
  runtime thread's own stack as long as it goes no further than a red zone plus the stack (or guard)
  below it.
- Before the game, a 64 KiB probe context makes one system call (`stat` of `ux0:data/khrevita`) and
  logs "system call on a context stack: ok"; if the kernel still faults there, the log says where.
- The watchdog is on by default (30 s without a frame: log and exit; `KHR_WATCHDOG=0` turns it off,
  `KHR_WATCHDOG_CORE=1` faults for a core dump as before), so a hang never keeps the Vita busy.
- The memory report (at start, and every 5 s with `KHR_PROF`) includes the stacks' use: count, pool
  use, deepest use (from the fill). Under qemu: 8 stacks, 5.1 MiB of the pool, the deepest ~9 KiB.

**Memory (the cause of the system going down, 2026-12-21).** The earlier builds called
`vglInitExtended(..., ram_threshold 16 MiB, ...)`, which gives vitaGL every byte of CDRAM (112 MiB)
and phycont (26 MiB) and all user memory but 16 MiB, on top of a 160 MiB newlib heap: 15 MiB of user
memory and nothing else was left to the process. Those runs (and the one with the stack pool on the
main thread, which wrote below its 1 MiB stack into neighbouring blocks) took the whole Vita off the
network with a dark screen and no crash dump, the last one before writing its first log line to the
card. The same code with an explicit budget has not done so in 20-odd runs, crashes included: each
fault since gave a normal crash dump and an error dialog. Not proven which part brought the system
down; the budget is the change that stopped it. Now: newlib heap 96 MiB (3.2 MiB used at the title),
`vglInitWithCustomSizes` with RAM 32 MiB, CDRAM 64 MiB, phycont 8 MiB, no common-dialog pool
(`host/vita/video.c`); free after init: user 180 MiB, CDRAM 32 MiB, phycont 18 MiB. The image is
20 MiB; the runtime thread's stack 25 MiB (7 context stacks at the title, 4.6 MiB of the pool, the
deepest 42 KiB of 512 KiB).

**vitaGL's boot splash** runs on a thread of its own (priority 64, all cores) from init until the
first scene begins; a process exit while it ran faulted in it. `khr_host_video_init` now clears and
swaps once right after init (about 1 s, its fade-out).

**Shader compiler.** vitaGL compiles GLSL at `glLinkProgram` (its default semantic mode) and its
VitaSDK build does not check a failed compile: the 3D program's fragment shader made SceShaccCg stop
with "fatal internal error", and the link then faulted in SceGxm (an app crash at the first 3D frame,
r0 = 0). Found by bisecting on the device (`KHR_SHADER_CHECK=file` compiles
`ux0:data/khrevita/check.vert`/`check.frag`, one pair per run: after one internal error every later
compile fails, and restarting the compiler faults): any `if` on a uniform that assigns both a texture-
derived `vec3` and `float` breaks it. The shader is now written without branches on uniforms (every
case computed, picked with `a * (1 - k) + b * k`, exact for 0/1); x86 frames and saves of
`awakening.txt` are unchanged (31 frames compared). The host also installs vitaShaRK's log callback
(messages in `log.txt`) and sets `VGL_MODE_SHADER_PAIR`, so shaders compile at `glCompileShader`, the
compile status is real and a failed shader is reported by the renderer instead of faulting. Still
reported: "scalar texture coordinates will be written to the p-buffer as two coefficient vectors"
(the `v_depth` varying; packing it with `v_st` would save varying bandwidth).

**newlib has no `%zu`** on the Vita: a `%zu` before a `%s` took the size for the string pointer
(a fault in `strlen` as soon as a save existed). Use `%lu` with a cast.

**Other Vita details met.** `freopen(..., stderr)` kept only the first write in the log (now a
plain `fopen` assigned to `stderr`, unbuffered). `vglInitExtended` returns whether the resolution
fell back, not whether it worked (a false return was taken for failure, and a second init attempt
was refused as "already inited"). The Vita went off the network once during a run (asleep or
off; the app now calls `sceKernelPowerTick` every frame).

## Measurements

CPU 444 MHz (the most `scePowerSetArmClockFrequency` gives; 222 was asked for and 333 was set), bus
222 MHz, GPU 222 MHz; `KHR_VITA_CPU=<MHz>` in `env.txt` sets the CPU clock. `KHR_PROF=1` (default on
the Vita) prints every 5 s, per displayed frame: waiting for VBlank, the 3D (GL ES 2 into an FBO and
read back with `glReadPixels`), composing both 2D engines in software, presenting (texture upload,
one quad, `vglSwapBuffers` without vsync), and the rest ("logic": the game and the runtime).

At the title screen (2026-12-21, fast clock so that frame numbers match the Linux build's; ms per
displayed frame):

| CPU | fps | wall | 3D incl. read-back | 2D (software) | present | logic |
|---|---|---|---|---|---|---|
| 444 MHz, title | 6.5 | 154 | 5.0 | 115 | 7.0 | 27 |
| 444 MHz, boot logos | 8.9 | 112 | 4.5 | 98 | 6.6 | 2.5 |
| 333 MHz, boot logos | 6.1 | 164 | 4.8 | 147 | 7.4 | 4.5 |

(Windows with a frame dump add ~30 ms of logic: the PPM write.) The 2D composition is the whole
problem: ~0.6 µs per pixel for two 256x192 screens, 4 BGs, objects, windows and blending per pixel in
C. Frame dumps (`KHR_DUMP_FRAME`, `KHR_DUMP_DIR=ux0:data/khrevita/dumps`) in fast mode are the Linux
build's pixel for pixel at frames 60 and 300 (boot logos); at the title (1450) 237 pixels differ
(that run had a save, the Linux one none).

### GPU composition (2026-12-21, later)

With the 2D on the GPU (`docs/port/render.md` "2D on the GPU"), the one-screen layouts and 60 fps
interpolation; 444 MHz, fast clock, scale 1, ms per displayed frame (`KHR_PROF`; "2d" holds the upload and
sprites given in brackets; `KHR_PROF_GPU=1` waits for the GPU after the 3D and the 2D to show its share):

| Scene | fps | wall | 3D | 2D (upload, sprites) | interp | present | logic |
|---|---|---|---|---|---|---|---|
| boot logos (was 8.9 fps) | 37-40 | 25-27 | 0.1 | 23-25 (6.8, 1.1) | 0 | 0.3 | 1.9 |
| title (was 6.5 fps) | 27-30 | 34-37 | 0.2-0.7 | 9-10 (7.6, 1.0) | 0 | 0.3 | 24-27 |
| First District field, wide, portal effect (`traverse5.txt`, with main's banded 3D quads) | 18 | 55 | 13 | 20.5 (17.8, 1.0) | 7.0 | 0.3 | 13 |
| Destiny Islands field, wide (`continue_awakening.txt`, before the banding) | 18.5 | 54 | 5.6 | 23 | 9 | 0.3 | 15.7 |
| with `KHR_PROF_GPU=1`: logos / title / menu | 30 / 17 / 14 | | | 28 / 30 / 43 | | | |

Read: the GPU's work for the 2D (the layer passes and the composition of two screens) is 20-35 ms a frame,
the largest single cost; the upload (comparing ~0.7 MiB of VRAM pages a frame and sending the changed
ones) 7-18 ms, high where pages change every frame (glTexSubImage2D on a texture the GPU still reads may
wait for it); the in-between 3D picture 6-9 ms (a whole list finished again on the CPU); the 3D 6-13 ms in
fields (main's banded quads raise vertex counts ~4x in system sectors; not isolated on the device). The
title's 25 ms of "logic" is the game's thread in the fast clock (it is 2 ms at the logos; the fast clock
spins where the game waits, `runtime/khr_irq.c`), to compare with the real clock. Startup: the first start
compiles the 9 programs (~6 s each, ~50 s with a black screen; the watchdog waits), later starts load them
from `ux0:data/khrevita/shaders` in well under a second.

Widescreen changes how the game runs (its view tests follow the projection): with a layout's `wide` the
device's scripted runs leave the Linux route (`traverse5.txt` stayed in the First District instead of the
system sector). For scripted device runs set `KHR_WIDE=0`.

**Watchdog (2026-12-21).** A hand-launched run stopped after ~25 s with no exit line: not the watchdog
(which logs and leaves a crumb first) but most likely the system closing or suspending the app when the
screen went off (only `SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND` was sent). The app now sends
`SCE_KERNEL_POWER_TICK_DEFAULT` every frame and every second from the watchdog thread (every idle timer, as a
button press), the watchdog checks every second, ignores time the shader compiler runs, writes `alive: frame
N` to crumbs.txt every 30 s and a last line `khrevita: exit (watchdog|buttons)` before every exit of its own.
A later run did fire it at frame 1736 while a new shader variant compiled for over 30 s: the variants are
gone (a fixed set of programs, cached) and compiling no longer counts.

### Cheaper 2D, 3D and upload (2026-12-21, later)

`KHR_PROF` now also gives the 2D compare, 3D textures and vertices, the in-between list's finish, and per frame
the KiB sent and compared, 3D vertices, polygons interpolated as quads, unannounced 2D writes, 2D passes and
compositions; `KHR_PROF_GPU=1` waits for the GPU after the 3D and the 2D (it serialises CPU and GPU, so its fps
are far lower: the ~12 fps logs are such runs); `KHR_EXIT_FRAME=N` ends a timed run; `KHR_BAND`, `KHR_2D_CACHE`
and `KHR_3D_SIMPLE` switch parts off to measure them. Scripted runs: `traverse5.txt` from the `traverse4.txt` save,
`KHR_WIDE=0`, 444 MHz; ms per displayed frame (field = the First District, frames ~2,400-3,380):

| Run | fps | wall | 3D (vertices, textures) | 2D (upload/compare) | interp (finish) | present | logic |
|---|---|---|---|---|---|---|---|
| fast clock, field, before | 18 | 55 | 13.5 (8.9, 2.5) | 19.3 (17.7: compare 10.9, texture copy 6.8) | 6.9 | 0.3 | 13 |
| fast clock, field, after | 36 | 27.5 | 7.2 (4.1, 0.5) | 1.5 (0.7) | 5.5 (3.2) | 0.3 | 12.3 |
| fast clock, title, before / after | 29 / 50 | 34 / 20 | 0.2 / 0.2 | 9.1 / 0.5 | 0 | 0.3 | 24.5 / 19 |
| real clock, title, after | 58 (VBlank) | 17.1 | 0.2 | 0.5 | 0 | 0.3 | 2-12 (+ wait for VBlank 2-15) |
| real clock, field, after (before the shader variants) | 54 (34) | 18.6 (29.4) | 9.3 (9.6) | 0.4 | 0 | 7.3 (17.8) | 1.6 |

What did it, in order: the write marks and in-place ring took the 2D upload from 17.7 to 0.2 ms (the 6.8 ms was
vitaGL copying the whole 1.1 MiB texture at each sub-image, the rest comparing ~1 MiB of pages a frame, most of
them unmapped); hashing a texture only after a marked write cut 3D textures from 2.5-3.5 to 0.5 ms; the
exact quad shader replaced the bands (bands cost 8.7 ms of CPU and 4x the vertices: KHR_BAND=0 gave 3D 5 ms);
layer and screen caching cut the 2D's GPU time from ~32 to ~15 ms (`KHR_PROF_GPU`) and the passes to ~0.5 a
frame in the field; the fragment shader in variants (modulate or general, fog or not) took the field's GPU-bound
present wait from 18 to 7 ms with the real clock (`KHR_3D_SIMPLE=1`, a trivial shader, gave 57 fps: the full
shader was the GPU's largest cost). Why the earlier GPU-composition build looked faster in parts: its 2D CPU
figure hid the texture copies, and with the bands the 3D CPU time grew; the CPU then blocked on the GPU inside
whichever call came first, so 2D and 3D times moved between parts from run to run.

The title's ~25 ms of "logic" is the fast clock: time moves only when the game waits, and the title's waits are
spins on the clock (the tick and the VBlank counter), so the spin runs at the CPU's speed; with the real clock
the title holds 58 fps with 2-12 ms of game work and the rest waiting for VBlank. The field's 12 ms of fast-clock
logic is likewise mostly spin: 1.6 ms a frame with the real clock.

Path to 60 fps (16.7 ms per displayed frame, game logic at 30 Hz), as planned before the GPU composition:
1. Compose the 2D on the GPU (milestone 5's plan): BG and OBJ layers as textures/tiles drawn with
   the DS's priority and blending in shaders, from the records `khr_gpu2d_frame_ex` already makes;
   removes the 98-115 ms and the 3D read-back (the 3D texture is composed directly). Nothing short of
   this gets near 16 ms: even a 10x faster CPU compositor (per-tile, NEON) would take ~10 ms.
2. Present without the per-frame `glTexImage2D` of 256x384 (7 ms): with 1. there is no CPU picture.
3. Then 3D at 60 Hz from the kept polygon lists (interpolation), logic at 30 Hz (~2.5-5 ms measured
   outside dumps; the 27 ms at the title is to check: it includes more than the game, e.g. the
   fast clock's catch-up).

### Render thread, and the game's real speed (2026-12-21, branch `vita-play`)

`KHR_PROF` now also counts the 3D lists the game finished (`lists`, its own frames), the interrupt delivery points
it reached (`polls`), VBlanks not drawn (`skipped`) and frames drawn from an in-between list (`between`). The first
count showed what the earlier fps figures hid: with the drawing on the game's thread the field ran at 56 fps on the
screen but the game finished **11 lists in 5 s** (about 2 frames a second: it needs ~10 ms of each VBlank on the
Vita's CPU, and drawing left it ~1 ms). The "~2 ms a frame" of game logic measured before was the game starved.

Now (`render/khr_display.c`): the drawing, the in-between list and presenting run on a thread of their own on the
second core (`khr_host_render_thread`; the game's runtime thread is pinned to the first). At each VBlank the game
copies the registers, palettes and OAM (20 KiB) and the VRAM page table into the frame, hands over the 3D list
(no copy: `khr_g3d_take_shown`), and waits only while the render thread takes what reads the game's memory: the
2D memory sync and the 3D textures (`khr_gl3d_prepare`), ~1 ms. A VBlank that finds the thread still drawing (after
waiting up to 8 ms, `KHR_RENDER_WAIT`) is not drawn; the game never waits longer. `KHR_RENDER_THREAD=0` draws on
the game's thread as before; `KHR_RENDER_SYNC=1` hands over but waits for the whole frame (measuring). Other cuts:
polygons inside the view volume skip clipping (the game's lists and the in-between ones: the play tests run ~35 %
faster headless; frames unchanged), the shown list is handed to the previous one without a copy, a screen with no
3D is drawn at most every other frame (`KHR_2D_HALF=0` turns it off), and only the part of a screen the layout shows
is drawn (scissored; a screen not shown at all is not drawn).

Real clock, 444 MHz, render thread, ms per drawn frame on the render thread (3D includes its vertices; present
includes waiting for the GPU); "game" is the game thread's own work per VBlank; scripted to the scene on the fast
clock (`KHR_FAST_UNTIL`), then standing still:

| Scene | drawn fps | game fps (lists/s) | 3D (vertices) | interp | inputs | 2D | present | game/VBlank |
|---|---|---|---|---|---|---|---|---|
| title | 57.5 | (35, 2D) | 0.1 | 0 | 0.2 | 0.3 | 0.3 | 11.6 |
| First District, Widescreen | 36.7 | ~47 | 9.5 (5.1) | 2.3-2.4 | 1.05 | 0.8 | 9.9 | 10.0 |
| First District, Original 4:3 | 39.3 | ~47 | 9.5 (5.1) | 2.7-2.8 | 1.0 | 0.8 | 7.4-7.8 | 10.0 |
| system sector floor 1, Shadows (battle, 4:3) | 39.4-40.2 | ~49 | 5.9-6.2 (3.6) | 1.8-2.0 | 0.9 | 0.8 | 11-11.7 | 9.5-10 |
| before (game's thread), First District | 56.3 | **2.2** | 8.8 (4.6) | 0 | - | 0.3 | 5.9 | (starved) |

Interpolation engages (40-55 in-between frames per 5 s in fields) but the drawing does not reach 60: each drawn
frame costs ~25 ms on the render thread, about half of it waiting for the GPU. Where the GPU goes (glFinish after
each pass, `KHR_TMP` timing not kept): a 2D composition ~7.4 ms per screen, a text BG pass ~3.3 ms, an affine BG
pass ~2.6, an OBJ pass ~2 (each with a scene of its own); the lower screen's map changes every frame, so engine B
was redrawn (2.8 passes and a composition) every frame; not drawing it at all gave 54 fps with interpolation. The
3D fragment shader costs ~5 ms (`KHR_3D_SIMPLE=1`: 32 -> 39 fps before the 2D cuts). Widescreen costs ~2.6 fps
against 4:3 in the field (a 338-column 3D target and composition).

### Toward 60 in fields (2026-12-21, branch `vita-ux`)

Real clock, 444 MHz, render thread, 60 fps interpolation on; scripted to the scene on the fast clock
(`KHR_FAST_UNTIL`) from the `traverse4.txt` save (`test.sav` on the card), then standing still: the First District
field in Widescreen with the minimap overlay on (`t5_field.txt`, to frame 4,400), and the backdoor sector's first
Shadow fight (`t5_battle.txt`, frames 4,300-5,300, `KHR_WIDE=0`: widescreen changes the game's view tests and so
the scripted fight). Drawn fps over 5 s, ms per drawn frame on the render thread:

| Step | Field, Widescreen | Battle (4:3) | Field: 3D (vertices) / present |
|---|---|---|---|
| before (this branch's start) | 36.5 | 43.5 | 9.5 (5.1) / 9.7 |
| bottom screen hidden (for scale; not a step) | 48.1 | | 9.4 (5.1) / 5.1 |
| a screen shown only in an overlay box drawn every 4th frame | 41.0 | | 9.6 (5.1) / 7.1 |
| the plain composition (no blending, no master brightness) | **50.8** | **57.1** (every VBlank drawn) | 9.3 (5.0) / 5.0 |

With `KHR_PROF_GPU=1` (the GPU waited for after each part, before the last step) the field's 2D took 13.4 ms of
GPU a frame and the 3D 15.3 (9.5 of it CPU): the composition of the upper screen, 338x192 every frame since the 3D
is in it, was the largest single cost. The fields and battles met so far compose with BLDCNT 0 and no master
brightness on engine A, where the full program's blending, brightness and 3D-over-a-second-target weights are all
0; the plain program (`compose_tail_plain`, `render/khr_gl2d.c`; `KHR_2D_PLAIN=0` turns it off) picks the front
layer only. `KHR_RENDER2D=check`: 0 of 1,988 (`newgame_to_field.txt`) and 0 of 2,588 (`traverse5.txt`) engine
frames differ. The 2D was already composed at the DS's resolution (256 or 338 x 192) and scaled once by the layout;
a screen not shown is not drawn. Left for 60 in the field (19.7 ms a drawn frame now): the 3D's vertex work on the
CPU (5 ms: the quad program's per-polygon plane test and rows; NEON or caching between the two lists), the GPU
wait at present (5 ms), the in-between list (0.7-2.3 ms) and the hand-off (inputs 1 ms).

### 60 in fields and battles (2026-12-21, branch `vita-60`)

The same runs (Widescreen with the minimap overlay, the battle in Widescreen too: `t5_battle.txt` still reaches its
Shadow fight with the widened view), real clock, 444 MHz; drawn fps over 5 s (the DS's VBlank is 59.83 Hz, so 59.8 is
every VBlank drawn):

| Step | Field | Battle | What it showed |
|---|---|---|---|
| before (main 5cfb454) | 50.0 | 51.4 | swap (present) 5.1-7.5 ms: the CPU waiting for the GPU |
| present without colour keys (`layout plain` program) | 56.6 | 56.5 | swap 0.13 ms: the GPU no longer limits |
| the frame report written by a thread of its own; GX FIFO blocks in runs | **59.8** | **59.8** | 0 VBlanks skipped in the battle, 0-1 per 5 s in the field |

What each step found. `KHR_PROF` now also gives `3d submit` (the GL calls of the 3D), `swap` (`vglSwapBuffers`),
`polys` and `batches` (draw calls). Triple buffering (`vglUseTripleBuffering`) changed nothing: the wait at present
was the GPU's whole frame taking ~20 ms. Switching parts off one at a time (the 3D's fragment shader, the
composition, the present) each gave 56.7 fps, and a glFinish between parts showed the present at ~6 ms of GPU: the
layout program's four colour-key comparisons ran for each of the 960x544 screen's pixels although the field shapes
use no key. The keyless program reads one texel; the pictures are the same (the key term is 0 without keys). Then,
with the render thread idle 5-9 ms a frame, 13-16 VBlanks in 5 s still went undrawn: a per-frame log found one
frame of ~380 ms every 5 s, the profile's report (unbuffered writes to the card and the memory report's heap and
stack walks) on the render thread. It is now written by a low-priority thread (`report_thread`, host/vita/main.c);
the periodic memory line leaves out vitaGL's free memory (vitaGL is not called beside the render thread). The game
thread's geometry engine (the game's GX commands: transforms, lighting, clipping, the lists) is ~5 ms of its ~10 ms
a VBlank; 8,300 of its ~9,400 words a VBlank come as block copies, now handed over in runs (~0.4 ms less).

Left, for margin in busier scenes: the render thread's 3D (field: vertices 5.0 ms, GL submission 4.4 ms for 263 draw
calls), the game thread's geometry engine (~5 ms), and one slow frame (~20 ms) about every 10 s (not found yet; it
falls near the game's `frame N` log lines). Interpolation rarely engages in these scenes: the game finishes a list
every VBlank there (~58 lists a second), so there is no in-between frame to make.

## Status (2026-12-21)

- On the device: the staged runs pass all five stages; the game boots through the logos to the title
  screen (fast clock: frames match the Linux build's), at 6.5 fps at 444 MHz (Measurements). The Vita
  has stayed up through every run since the memory budget, including the app crashes found on the way
  (the shader compiler, `%zu`, the splash thread at exit).
- Open: with the real clock (no `KHR_FAST`) the screens stayed white for 800 displayed frames (~110
  s) in one run, where the fast clock shows the logos; at 6-9 fps the runtime delivers ~7 VBlanks per
  displayed frame, which the boot does not seem to take. Not looked into yet. The memory report's
  "image" figure varies between runs (`__executable_start` is not relocated with the image).
- Done since: GPU composition of the 2D, one-screen layouts, 60 fps interpolation, program cache, scripted
  input and frame dumps on the device (`KHR_INPUT=@ux0:data/khrevita/<script>.txt`, `KHR_SAVE` to a test
  save, `KHR_DUMP_DIR`), `tools/vita_gallery.py` (a self-contained gallery of the device's dumps, one-screen
  views included).
- Done since: VRAM write marks and the in-place memory ring, layer and screen caches, the exact quad shader,
  texture hashing on marked writes, shader variants (above). The real-clock boot now works (title at 58 fps).
- Since (branch `vita-play`): playable by hand (controls above, touch to the game, settings menu, display modes),
  the render thread (the game now runs at full speed: ~47 game frames a second in the field, where it ran at ~2),
  fields and battles at 37-40 drawn fps with interpolation engaging, the title at 57.
- Since (branch `vita-ux`): Start no longer freezes the game (above, "How to play"); the designed settings menu and
  one field layout in four field views (docs/port/layouts.md); the field at 50.8 drawn fps in Widescreen with the
  minimap (was 36.5), the battle at 57 (was 43.5).
- Since (branch `vita-60`): the field and the battle at 59.8 drawn fps in Widescreen (every VBlank; were 50.0 and
  51.4): a keyless present program and the profile's report off the render thread ("60 in fields and battles").
- Next, for margin: the 2D composition's GPU cost (one program per state, as the 3D's variants: no windows, no
  blending, no master brightness; or composing straight from VRAM without the layer passes), the 3D's vertex
  CPU (5 ms) and fragment cost, and the render thread's VBlank-locked hand-off (idle 2-3 ms a frame). Sound.
- Earlier plan, for 60 fps with interpolation in fields (real clock, 54 fps without it then): the CPU's 3D vertex work
  (4-4.5 ms, mostly the ~400 quads a frame of a system-sector-like field), the in-between list (5.5 ms: 3.2 its
  finish, which clips the whole list again; matching only moved polygons, or the GPU, would help), the GPU's
  remaining 3D cost (a cheaper fog, fewer state changes), and moving rendering to a second core (the game's work
  is ~2 ms a frame with the real clock). Interpolation only engages at a steady 60 (lists two VBlanks apart).
