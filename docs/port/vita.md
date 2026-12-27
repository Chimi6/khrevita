# PS Vita build

## How to play

Install `build/vita/khrevita.vpk` (or the eboot over an installed copy, below), put your own dump of the US
cartridge in `ux0:data/khrevita/` (`rom.nds`, or any name ending in `.nds`) and start khReVita from the LiveArea. No `env.txt` is needed: the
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
| right stick up, down, left, right | hot keys: swap screens, minimap on/off, full screen, next field view; with Select held: 2x speed, FPS counter, smooth or crisp, power mode (settings menu > Controls to change them, and the buttons) |
| front touch | the DS's touch screen, through the layout (the bottom screen's box or side screen, the side-by-side view) |
| rear touch, top right corner (tap) | the bottom screen's overlay box on or off |

The settings menu (docs/port/layouts.md "Settings menu"): up/down to choose, left/right to change, the console's own confirm button to select
(cross in America and Europe, circle in Japan; its last line shows it), the other to go back, Start to close. Pages: Display (layout mode Auto/Locked, field view Widescreen / 4:3 centred / 4:3 +
side screen / Stretch, the minimap, the game menus' view, swap screens, filter Crisp/Smooth), Controls (the right stick, hot keys, buttons, which button confirms, the Vita's or the DS's button icons), Extras (avatar letters, game speed, photo mode, save backups), the minimap's page (on/off,
moved with the D-pad over the live picture, reset), Sound, Performance (power mode, 60 fps interpolation, fps counter:
"Power modes" below) and Quit game
(asks again). Choices are kept in `ux0:data/khrevita/settings.txt`; the default is Auto, Widescreen, the overlay on.
The right stick has the port's shortcuts (docs/port/layouts.md "Shortcuts"), or turns the camera (settings menu > Controls > Right stick: Camera; off by default): the game has no free camera
on its buttons (L is the shortcut modifier, R puts the camera behind Sora).

Start reaches the game at once. Select reaches it 15 VBlanks (a quarter of a second) late, so that Start joining it makes the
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

    tools/vita.sh build                             # build/vita/khrevita.vpk and eboot.bin; the first time fetches the image (1.46 GB; GCC 15.2.0, vitaGL)
    tools/vita.sh run <cmd...>                      # anything else in the container

`tools/vita.sh` mounts the repository's parent directory (a worktree's `.git` and the submodule's
object alternates live there) with SELinux labels left alone (`--security-opt label=disable`; do
not use `:Z` on a shared directory). The compile survey (`build/gen/compile_survey.json`) is
taken from `tools/gen/known_survey.json` where there is none (the units that need flags of their own at the submodule's revision; made anew by
`tools/container.sh run python3 -m tools.gen survey`). A full build takes about two minutes; the build tree is under `build/vita/`.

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
222 MHz, GPU 222 MHz; `KHR_VITA_CLOCKS` in `env.txt` sets them ("Power modes" below). `KHR_PROF=1` (default on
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
2D memory sync and the 3D textures (`khr_gl3d_prepare`), ~1 ms. (Since branch `arm-route` in two parts: the textures once the game
has loaded them, `render.md` "When a picture is drawn".) A VBlank that finds the thread still drawing (after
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

### True 60, cheaper frames, power modes (2026-12-22, branch `vita-eff`)

**Until now the 3D moved at 30.** The profile's `between 0` and `lists 300` in 5 s were a fault, not the game finishing a
list every VBlank: once the render thread had taken a list, the engine's "shown" list was an older one, and its serial
differing from the last made every VBlank look like a new list, so none was ever two VBlanks after another and no
picture between two was drawn (each list was drawn twice). The fps figures above count such repeats. Fixed
(`gpu_vblank`: a new list has a higher serial); `KHR_TRACE_MOTION=1` counts the 3D pictures whose vertices differ from
the picture before (`moved`): 298-300 of 300 while walking, where it can have been at most 150. Real in-between pictures cost
the render thread 10 ms each at first: the field then took 21 ms in every second frame.

What was done, field walk (`t5_field` then left and right for ever), 444 MHz, Widescreen, minimap, ms:

| Part | before (with the fix) | after |
|---|---|---|
| render thread, a frame (average) | 15.9 | 5.3 |
| - the in-between picture | 5.0 (10.0 each) | 0 (made by the helper) |
| - the 3D's vertices | 5.3 | 0 (the helper) |
| - the 3D's GL calls | 4.3 | 2.8 |
| game's thread, a VBlank | 9.9 | 8.8 |
| - geometry engine, a list (`KHR_G3D_BENCH`) | 9.3 | 7.8 |
| helper thread (core 2), a VBlank | - | 7.4 |
| sound thread, of core 2 (battle) | 25 % | 15 % |
| GPU, a frame: the 2D with its waits (`KHR_PROF_GPU`) | 9.2 | 3.8 |
| GPU, a frame: the 3D with its CPU part | 9.0 | 6.0 |
| cores busy (0 / 1 / 2) | not recorded | 55 / 29 / 54 % |

- **A helper thread on the third core** (`render/khr_display.c`, "The 3D made ready ahead") starts on a list as the game
  closes it: the in-between picture, then both pictures' vertices, straight into memory the GPU draws from. The game's
  SwapBuffers store used to be seen only at the next VBlank (the register hook), which left the helper no lead;
  `khr_irq_wait` now closes the list as the game starts to wait. `KHR_3D_AHEAD=0`, `KHR_3D_STREAM=0` turn the parts off.
- **Geometry engine**: NEON matrix products and vertex transforms; packed commands run from where they lie; strips and
  polygons not copied; polygons wholly off one side dropped before clipping (1.1 -> 0.3 ms); the A9 waits ~20 cycles for each
  floating-point comparison, so signs and orders are taken from integers. The lists are the same bit for bit:
  `tools/arm.sh test` replays recorded streams (`KHR_G3D_RECORD=<file>:<frame>:<vblanks>` on Linux; they hold game data and stay in
  `build/g3d/`) through the C and the NEON paths, and the recording's own lists' hash is checked too.
- **In-between picture**: placed between and finished polygon by polygon, the older list's polygon looked for where the last
  one was; 10.0 -> 4.9 ms, the same pictures (hashes).
- **GPU**: opaque batches (no translucent texel, full alpha) use programs without `discard`, so the GPU drops hidden pixels
  before shading: 5.8 -> 3.0 ms in the field. The 2D's composition has short programs for what fields show (a HUD over an
  opaque 3D: three blends; the minimap's screen): 3.2 and 5.8 -> 1.3 a pass; a BG layer is redrawn only when the tiles,
  map entries and palettes it shows changed, not whenever its memory did. `KHR_RENDER2D=check`: 0 of 25,998 and 0 of 8,998
  engine frames differ from the software reference.
- **Batches**: merging draw calls across others they do not touch would save 51 of 263 in the field and 11 of 117 in the battle; not done.
- A 3D list shown again is not drawn again, and a frame in which nothing changed is not presented again (`kept`).
- **The ~20 ms frame every ~10 s** was the `frame N` log line: an unbuffered write to the card from the game's thread every 600
  frames. It is written only on the fast clock now.
- **Spins**: the wait for the VBlank spun through its last millisecond, and a movie's loop spun between its frames (core 0 at 94 %);
  both sleep now.
- One difference by choice: where an edge ends at a row, the Vita takes the vertex itself; the Linux build keeps computing it
  along the edge (a unit in the last place), so its frames stay the same (`KHR_BAND_EXACT`).

**A crash found on the way, fixed**: `khr_is_file_id` could take a packed file id for a file name when the id, as an address, happened
to point at a letter and a NUL in the program's own memory, which changes with every build and start (address layout): a field's
load then read a NULL model. Ids are now recognised by the container they unpack to.

**The drawing fixes on the Vita** (`KHR_3D_DS`, `render.md` "Like the DS"; build with the geometry engine's thread, 6.5 s a step, helper and submit in ms a VBlank over the steps' first two):

| Scene | `KHR_3D_DS` | cores 0 / 1 / 2 at 444 | at 333 | helper | submit | batches | missed at 444 / 222, 333 / 222, 333 / 111, 333 / 83 |
|---|---|---|---|---|---|---|---|
| First District, walking | 31 (default) | 31 / 54 / 69 | 45 / 67 / 84 | 8.5-10.9 | 3.0-3.6 | 266 | 0, 0, 0, 8 |
| | 30 (no second draws) | 31 / 54 / 68 | 44 / 67 / 83 | 8.5-11.0 | 3.0-3.5 | 263 | 0, 0, 2, 5 |
| | 0 (as before) | 31 / 53 / 65 | 43 / 72 / 77 | 7.8-10.1 | 3.0-3.5 | 263 | 0, 0, 0, 6 |
| system sector, first floor | 31 | 27 / 42 / 55 | 33 / 57 / 68 | 6.5-7.1 | 1.6 | 134 | 0, 0, 0, 0 |
| | 30 | 27 / 42 / 55 | 33 / 57 / 68 | 6.5-7.2 | 1.6 | 130 | 0, 0, 0, 0 |
| | 0 | 27 / 42 / 53 | 34 / 55 / 68 | 6.2-6.8 | 1.6 | 129 | 0, 0, 0, 0 |

The GPU's time does not tell them apart (within 1 ms either way). The cost is the helper's (0.3 to 0.8 ms a VBlank, from the bands of twisted quads and the rows), 4 to 7 % of core 2 in the field; the second draws are 3 to 5 calls here. 60 holds
at 333 with all of them, and Auto settles where it did. **Proposal: 31 in every mode** (it is so): turning bits off would save nothing the clocks could use. The scenes with 40 more draw calls (sectors with many
translucent textures) were not reached.

**The wait for the textures** (branch `arm-route`: the render thread sleeps from the VBlank until the game has made its VRAM loads), measured with the geometry engine's
thread: no picture skipped for it (field, system sector battle, Guard Armor at 444 / 222, 333 / 222 and 333 / 111: 0 of 390 each); the game's handoff in the field 1.4 to 1.8 ms, as before
(1.4 to 1.6).

### Power modes

**Checked against x86**: `traverse5.txt` whole on the Vita (fast clock, 20,500 frames: a system sector, its results screen, a save) leaves the
same save, byte for byte, as the Linux build.

Settings menu > Performance > Power (`power` in `settings.txt`; `KHR_POWER` for a run; `render/khr_power.c`):

| Mode | Clocks (CPU / bus / GPU / xbar) | Pictures a second |
|---|---|---|
| Auto (default) | follows the work: CPU 333 or 444, GPU 55 to 222 | 60 |
| Performance | 444 / 222 / 222 / 166 | 60 |
| Balanced | 333 / 222 / 166 / 166 | 60 |
| Battery saver | as Auto, with twice the time for a picture | 30: the game's own frames, none in between |

The GPU is part of each mode. Nothing of the default look changes with the mode but the in-between pictures (Battery saver),
which the menu names.

**What the system grants** (`KHR_CLOCK_PROBE=1`: values read back, a timed loop to confirm): the CPU runs at 333 for any request from 41 to 333 and
at 444 for 366 or 444; the bus stays at 222 whatever is asked; the GPU takes 41, 55, 83, 111, 166 and 222; its crossbar 111 or
166. The calls succeed (0) all the same. Asking the GPU, crossbar and bus down
first changes nothing. `scePowerSetConfigurationMode`'s values are not documented in VitaSDK, so it was not tried. PSVshell is installed without profiles
and its source has CPU steps down to 41 through the kernel's own calls: going below 333 would take its per-app profile (the owner's
decision: it forces a clock whatever the game needs) or a kernel module of our own.

**Map** (`KHR_VITA_CLOCKS=<cpu>,<bus>,<gpu>,<xbar>[/...]` steps through sets of clocks, 8 s each, and prints a `map` line for each):

| Scene | Clocks (CPU / GPU) | Pictures a second (missed in 6.5 s) | Cores 0 / 1 / 2 busy | Longest frame (CPU), ms | GPU, ms a picture |
|---|---|---|---|---|---|
| field, standing | 444 / 222 | 59.8 (0) | 53 / 29 / 54 % | 14.4 | 10.1 |
| | 333 / 222 | 59.8 (0) | 69 / 38 / 72 % | 15.6 | 5.9 |
| | 333 / 111 | 59.8 (0) | 69 / 38 / 72 % | 21.1 | 11.2 |
| | **333 / 83** | 59.8 (0) | 69 / 38 / 72 % | 24.1 | 14.3 |
| field, walking and turning | 444 / 222 | 59.8 (0) | 55 / 30 / 54 % | 17.1 | 10.4 |
| | 333 / 222 | 59.8 (0) | 71 / 38 / 72 % | 15.3 | 5.9 |
| | 333 / 166 | 59.8 (0) | 71 / 38 / 72 % | 18.6 | 12.9 |
| | **333 / 111** | 59.8 (0) | 72 / 39 / 72 % | 17.5 | 11.2 |
| | 333 / 83 | 59.1 (5) | 71 / 38 / 71 % | 38.3 | 19.6 |
| | 333 / 55 (before the last two GPU steps) | 43.3 (109) | 61 / 31 / 57 % | 59.8 | |
| system sector battle (Shadows) | 444 / 222 | 59.8 (0) | 52 / 20 / 46 % | 12.5 | 9.7 |
| | 333 / 222 | 59.8 (0) | 63 / 26 / 60 % | 8.4 | 5.2 |
| | 333 / 111 | 59.8 (0) | 63 / 25 / 61 % | 14.4 | 9.7 |
| | **333 / 83** | 59.8 (0) | 63 / 25 / 61 % | 22.2 | 18.5 |
| | 333 / 55 (as above) | 43.6 (107) | 58 / 21 / 55 % | 49.9 | |
| title | 444 / 222 | 59.8 (0) | 33 / 4 / 5 % | 5.0 | 4.4 |
| | **333 / 222** | 59.8 (0) | 42 / 5 / 6 % | 14.5 | 5.2 |
| | 333 / 111 | 59.5 (2) | 42 / 5 / 6 % | 27.8 | 11.6 |
| opening movie | 444 / 222 | 56.4 (0) | 30 / 8 / 5 % | 9.7 | 5.9 |
| | **333 / 222** | 54.1 (0) | 49 / 8 / 6 % | 9.3 | 5.8 |
| | 333 / 111 | 53.3 (1) | 47 / 9 / 7 % | 27.1 | 13.6 |
| game's main menu, Auto | 333 / 83 | 59.6 | 26 / 14 / 36 % | | |
| settings menu | 333 / 55 | only when it changes | 1 / 1 / 2 % | | |
| Battery saver, field walking | 333 / 222 | 29.9 (0) | 69 / 20 / 37 % | 14.3 | 6.3 |
| | 333 / 111 | 29.9 (0) | 69 / 21 / 37 % | 17.2 | 11.2 |
| | 333 / 83 | 29.9 (0) | 68 / 20 / 37 % | 26.4 | 14.9 |
| | **333 / 55** | 29.9 (0) | 68 / 21 / 37 % | 39.2 | 24.8 |

Bold: the lowest set that held. The bus was 222 and the crossbar 166 (111 with a GPU of 111 or less) throughout. The GPU's time is from the 3D's last call to a
`glFinish`, on a picture every 32 VBlanks (at 444 / 222, always the first step, it came out higher than at 333 / 222; not explained). The
movie's pictures fall short of 60 because decoding a film frame takes longer than a VBlank at any of these clocks; the film's own rate holds.
A busier field than the First District, and a boss, were not measured. Auto walking in the field: 59.6-59.9, settling at 333 / 111 after two tries of 83, with at most
one missed picture in 5 s; in the battle 333 / 83.

GPU work that could change by mode, field, ms at 222 MHz, and what the player would see (none is done; the 3D is already drawn at the DS's own resolution):

| Cost | ms a picture | Saving | Seen as |
|---|---|---|---|
| the 3D's shading | ~3.0 | ~0.5 with the fog left out | distance haze gone |
| the minimap's screen (every 4th frame) | ~2.3 | ~1.1 at every 8th | the map moves at 7.5 steps a second |
| the upper screen's composition | ~1.3 (with its wait) | none left without changing the picture | |
| the present pass (960x544) | under 1 | none (one texel read already) | |
| the FPS counter | 0.3 | off by default | |

Fit of the game's thread (field, ms a VBlank): 8.8 at 444 and 11.4 at 333, so 1.0 + 3,460 / MHz: nine tenths follow the clock. At 222 that
is 16.6 of 16.7 ms: core 0 full, so neither 60 nor 30 (both need the same game work) would hold at 222 today.

(Before the geometry engine had its own thread; the figures since are in "The geometry engine on another core" below.) What a lower target would take, by what it saves on the core that is full (core 0, a game frame at 444: 17.6 ms):
1. The geometry engine on another core (its words queued by the game's thread): ~8 ms. Core 0 at 222 would then be ~58 % busy, and
   Battery saver's other cores have the room. This alone makes 30 at 222 possible, if 222 can be had.
2. The game's own code (~7 ms): `-O3` or profile-guided for the hot units; the actor and collision code was not profiled.
3. The register hook and the 2D memory compare (~1 ms).
For 60 at 333 everywhere (what holds now holds at 62-72 % of a core): the helper's 14.8 ms a game frame next (in-between 4.9, vertices 2 x 3.5, sound 2.5);
its vertices could go to core 1, which is at 38 %.

**45 fps** is not offered. On a 60 Hz panel 45 pictures a second are shown for 1, 1 and 2 VBlanks in turn: every third stays twice as
long, 15 times a second, which shows as judder however the motion is computed; and the longest work for one picture must still fit one
VBlank, so the clocks would be those of 60.

**How Auto works**: every quarter of a second it looks at the busiest core (the kernel's idle clocks) and the average frame. With room
for two seconds, a step down: the CPU if the work, longer by the clocks' ratio, still fits; the GPU after waiting for it once to time a
picture. A swap that is held up twice in a row (the GPU falling behind, seen before a picture is missed) is one GPU step up at once; two missed
pictures put both back to the top. A step that failed is tried again after 6 s, then 12, up to 4 minutes. `KHR_TRACE_POWER=1` logs it.

**When nobody plays**: the settings menu runs at the lowest clocks and presents only when it changes. The system's idle timers are held
off until five minutes after the last button, stick or touch (movies and long scenes are watched with hands off); after that the console dims and sleeps by
its own settings. Scripted runs never let it sleep. Not tried on the device yet: that it dims and sleeps after five idle minutes, and that the
game goes on well after waking.

**FPS counter** (Performance > FPS counter): off or in a corner (top right first); where the minimap's box is in the way it goes just below it (above, in
the bottom corners; beside it when there is no room). A 200x28 picture redrawn once a second: 0.3 ms
of the render thread, 0.6 of the GPU at 111 MHz.

### The geometry engine on another core (2026-12-22, branch `geometry-core`)

**Before it** (main c612965): fields, bosses and battles that had not been measured, by `KHR_GOTO` from the save of `traverse16.txt` (it works on the Vita).
Two of them did not hold 60 at a CPU of 333: core 0 was at 86 % in the Lotus Forest fight (300:4, five enemies) and the game itself fell to 28 frames
a second.

- **The queue** (`gfx/g3d_queue.c`): the game's thread puts the command words, port stores and GXSTAT stores in a ring; the engine's thread runs them. At a VBlank the
  game waits for the lists whose SwapBuffers came before it, so every picture shows the list it showed without the thread, and no list can be
  closing while lists are handed over.
- **What the game reads back**: some 45 times a game frame the clip matrix and the vector matrix (`G3X_GetClipMtx`, `G3X_GetVectorMtx`), the stack levels, the
  busy bit. Waiting for the engine at each would undo the gain. So the game's thread keeps a **shadow**: it follows the same words, runs the matrix commands and the tests
  only and steps over the rest four commands at a time, and answers from that, the same bits. Only RAM_COUNT waits for the engine (the game never reads it).
- `KHR_GEOMETRY_THREAD=0|1|check` (1 on the Vita, 0 on Linux by default): `check` compares every read with the engine's own and ends the run with status 3 at a
  difference. Checked: the full play test with `check` and with 0, `g3d_test`'s made-up stream (every command, words cut anywhere) on x86 and ARM, and the same under
  clang's thread sanitizer.
- **Where it runs**: cores 0 and 1, whichever is idle, below the priority of the game and the drawing (`KHR_GEOMETRY_CORE`). On core 1 at the drawing's priority 13
  pictures in 6.5 s were missed; there below it, a drawing that fell behind starved it, and the game with it (37 missed at a GPU of 111); on any core it could land beside the helper and
  the sound and left core 2 at 84-92 % in the field (the table's "now" is from that build; with cores 0 and 1 the field is at 59 / 57 / 79, drawing fixes included).
- **The game's own code** was sampled (`KHR_SAMPLE`, `tools/sample.py`, Linux): it is flat, no function of the game above 2 % of its thread (on x86), so no unit is worth `-O3`. The runtime's hooks were not:
  the divider computed its 64-bit quotient at each look at its registers (three or more a division, and the Cortex-A9 has no integer division), and a pointer to GXFIFO taken
  for a block send made the hook look at all 128 port words. Both fixed: core 0 at 333 71 -> 60 % in the field, 86 -> 69 % in the forest, before the queue.

Cores 0 / 1 / 2 busy at 333 / 222 (first step of each map), and what held:

| Scene | before | now | now at 444 | lowest clocks for 60 | lowest for 30 (Battery saver) |
|---|---|---|---|---|---|
| First District, walking | 71 / 42 / 72 | 42 / 69 / 75 | 31 / 51 / 63 | 333 / 111 | 333 / 55 |
| Lotus Forest fight (300:4) | 86 / 32 / 55, the game at 28.2 | 49 / 63 / 71, 29.6 | 35 / 48 / 54 | 333 / 222 (at 166: 2 missed) | 333 / 111 |
| turn battle, three fighters (400:22) | 79 / 30 / 72 | 47 / 64 / 77 | 35 / 49 / 62 | 333 / 222 (at 166: 3 missed) | 333 / 111 |
| Guard Armor (200:34) | 68 / 24 / 57 | 37 / 51 / 61 | 26 / 38 / 46 | 333 / 111 (at 83: 0 and 8 missed in two runs) | 333 / 55 |
| system sector battle | 64 / 28 / 60 | 35 / 55 / 65 | 26 / 41 / 52 | 333 / 83 | 333 / 55 |
| turn battle, Behemoth (400:25) | 50 / 19 / 45 | not measured | | 333 / 166 (before) | |
| shooter stage (300:30) | 52 / 22 / 52 | 32 / 42 / 57 | 26 / 34 / 42 | 333 / 111 (83 before: 1 missed) | |
| game's main menu | 26 / 15 / 37 | 20 / 23 / 41 | 16 / 18 / 31 | 333 / 222 (111: 2 missed; 166 held before) | |

The last build (cores 0 and 1 for the engine, the drawing fixes, the wait for the textures) at 333 / 222: field 48 / 68 / 79, system sector battle 34 / 59 / 66, Guard Armor 32 / 53 / 62; at 444: 31 / 61 / 60,
27 / 46 / 51, 24 / 40 / 47. "Held" is no picture missed in 6.5 s at 59.8 (29.9) a second. Scenes move on while the clocks step, so a map compares clocks only roughly. In the forest five game frames in 6.5 s still take three VBlanks or
more at 333: single stops of 60 to 100 ms (a room's load: 1 s), at 444 too in some runs; the card's reads are the likely cause, not looked into.
With the CPU freed the GPU is what decides: the forest and the turn battle take 9-11 ms a picture at 222 MHz and some 50 at 111.

**Auto** now also looks at the game's own frames: two that take more than their two VBlanks in a quarter of a second, or one in three looks of four, put the CPU up (the average load of a core
does not show them). The CPU's step down reckons with loads as they really grow (75 % at 333 for 63 at 444) and with the three cores together. It settles at 333 / 111 in the field
(trying 83 now and then); the forest fight 333 / 111 to 166, the turn battle with three fighters 333 / 166 to 222, the Guard Armor 333 / 111, the system sector's battle 333 / 83

A movie is left out of that: its frames take longer than two VBlanks on the clock while the cores are 33 % (444) to 42 % (333) busy (it waits, probably for
the card), and Auto stayed at 444 through the whole opening. Slow game frames now count only when a core is busy at least 55 % (as at 333): the opening settles at
333 / 55 again; field, battle and forest under Auto still show 300 distinct pictures in 5 s at 333 / 83 to 111. The profile's report has an `Auto:` line with what it went by.

**Mods** (the four of `examples/mods`): ready in 227 to 233 ms; the field and the system sector's battle keep their frame time, 59.8 pictures and no sound underrun, as without.

**The battery test** (`tools/battery_test.py`): `start` launches, the script walks, the test waits for the charger to be unplugged (it was on the charger: nothing is measured), `end` puts the normal `env.txt` back.

**Longer runs**: 16 minutes on the real clock in the Hedge Maze and the Lotus Forest (300:4) under Auto: no crash, no sound underrun, the pictures all distinct but in room changes and scenes. `traverse5.txt` whole (fast clock) leaves the Linux build's save, byte for byte.

### Stalls in fights (2026-12-22, branch `fight-stalls`)

Measured with the checking build `-DKHR_STALLS=ON` (`port/host/vita/stalls.c`): the linker's `--wrap` times every card read, write, upload, shader,
slow allocation and wait of every thread, kept in memory and written to `ux0:data/khrevita/stalls.txt` at the end (`KHR_STALLS_FROM=<frame>`).

- **The cause**: files loaded from the card in the game's thread (a voice or sound, an event's picture, a model), in reads of 512 bytes to 1 KiB. Of one 81 ms
  stop, 39 were the card (a first read of a place 3 to 9 ms, then 0.3 per KiB, and the same files anew each time) and some 40 were ours: the thread switch read 80 KiB of
  stack guards, 0.4 ms, two or more times for each read (the SDK reads in a thread of its own). No upload, shader, log write or allocation was in a long frame.
- **The fix**: `khr_card.c` keeps what was read in 32 KiB blocks (16 MiB, `KHR_CARD_CACHE=<MiB>`), and a thread below all others reads the folders fights use once, 4 s after
  the start (38 MiB, `KHR_CARD_AHEAD=0`: not), then ends. A stack's guard is read whole at its first switch since the VBlank and at the VBlank after, at other switches only the 1 KiB an overrun reaches first.
- A sound used for the first time still comes from the card (the 41 MiB of `sd` are not read ahead).

90 s of game at 444 (`KHR_POWER=performance`), the game's frames that worked more than 33 ms / the longest:

| Scene | before | after |
|---|---|---|
| Lotus Forest fight (300:4) | 10 / 2125 ms (81 to 105 in the fight, the others loading a battle) | 6 / 454 ms, all six loading a battle |
| system sector battle | 0 / 15.8 ms | 0 / 10.4 ms |
| Guard Armor (200:34) | 0 / 26.0 ms | 0 / 25.8 ms |

**222 MHz (PREDICTED, not measured; the system does not grant it to an app).** Load at 222 = load at 333 + 2 x (load at 333 - load at 444), cores 0 / 1 / 2, in %:

| Scene | 60 pictures | 30 (Battery saver) |
|---|---|---|
| First District (last build) | 82 / 82 / 117 | 49 / 76 / 59 |
| Lotus Forest fight | 77 / 93 / 105 | 60 / 71 / 59 |
| turn battle | 71 / 94 / 107 | 59 / 70 / 67 |
| Guard Armor (last build) | 48 / 79 / 92 | 49 / 60 / 53 |
| system sector battle | 53 / 83 / 91 | 45 / 55 / 56 |

So 30 should hold at 222 with a quarter of each core to spare; 60 should not in fields and large fights (the drawing's helper and the geometry engine together need more than two cores have). At 166
Battery saver's busiest core would be at 85 to 95 % in the fights: too close to count on. Memory and the GPU do not follow the CPU's clock, and what a lower clock saves in watts is not known.

**222 MHz is dropped (the owner, 2026-12-23).** A PSVshell profile for KHRV00001 with the CPU at 222 (written as a file) took the whole console down at the game's start, 2 of 2; without it
the game starts. Whether 222 itself or the profile did it is not known, and 222 was never measured. Do not write such a profile again. What it could have won is small: the screen and
the system alone take 0.80 W of Battery Saver's 1.00 ("Battery" below).

**What going below 333 would have taken:**
1. *A PSVshell profile* for KHRV00001 with the CPU at 222: PSVshell is on the console already, nothing new runs in the kernel, and it is undone in its menu. But it holds one clock for everything: loads, movies
   (which fall short at 333 already) and the 60 modes too, and the port's Auto could no longer raise the CPU. It suits a player who always uses Battery saver.
2. *A small kernel module of our own*, through which the port asks for 222 in Battery saver only and for more when a load or a fight needs it. The better result for a mode of the menu, but it is code in the kernel: it
   must be written, tested with the risk of a console that has to be restarted by hand, installed by every player, and kept from fighting PSVshell over the clocks.
3. *Neither*: 333 stays the floor, and the GPU's clock (55 to 222) is what the modes save with.
A sensible order: run the battery test first; then try 1 by hand for one evening with Battery saver, and look at the profile's "cores busy" line and the battery; and only then decide on 2.

### Sharper 3D (2026-12-22, branch `upscale`)

`render.md` "Sharper 3D" says how it is drawn. GPU time of a picture in ms, average (longest), at the CPU / GPU clocks; bold: pictures missed in 6.5 s; no bold: 59.8 a second, all
distinct (`KHR_TRACE_MOTION=1`). Widescreen, minimap on, the render, helper and geometry threads. `KHR_VITA_CLOCKS=<cpu>,<bus>,<gpu>,<xbar>,<sharpness>/...` steps through both.

| Scene | 3D | 444 / 222 | 333 / 222 | 333 / 166 | 333 / 111 | 333 / 83 | cores at 333 |
|---|---|---|---|---|---|---|---|
| First District, walking | Original | 5.3 (5.6) | 5.6 (8.4) | 6.8 (7.3) | 10.4 (15.7) | 14.3 (17.5) | 39 / 63 / 74 |
|  | Sharp | 8.5 (9.2) | 5.8 (6.3) | 7.3 (8.0) | 13.4 (18.1) **-1** | 14.0 (15.3) | 38 / 62 / 73 |
|  | Sharpest | 8.2 (8.9) | 8.3 (9.3) | 10.6 (11.6) | 19.5 (35.9) **-5** |  | 39 / 62 / 73 |
| system sector, floor 1 | Original | 6.2 (6.7) | 6.1 (6.3) | 8.3 (10.5) | 11.8 (12.0) | 15.6 (17.1) | 20 / 34 / 46 |
|  | Sharp | 8.5 (13.8) | 8.3 (8.7) | 9.3 (9.8) | 13.7 (14.3) | 29.0 (36.8) **-11** | 21 / 36 / 47 |
|  | Sharpest | 13.9 (17.9) | 12.8 (13.7) | 14.8 (15.5) | 54.6 (60.1) **-74** |  | 22 / 38 / 49 |
| Lotus Forest fight | Original | 6.4 (12.2) **-1** | 6.5 (9.0) | 9.0 (11.3) | 11.1 (12.9) | 14.9 (19.5) | 28 / 51 / 60 |
|  | Sharp | 6.7 (8.1) | 8.4 (9.9) | 8.4 (9.2) | 15.8 (19.3) | 17.5 (22.7) **-2** | 29 / 53 / 65 |
|  | Sharpest | 10.1 (11.4) | 9.8 (11.2) | 12.7 (15.4) | 45.9 (52.1) **-27** |  | 29 / 53 / 65 |
| Guard Armor | Original | 10.0 (14.8) | 7.0 (7.3) | 8.9 (9.2) | 13.7 (14.5) | 19.6 (29.2) **-3** | 24 / 48 / 57 |
|  | Sharp | 9.6 (11.6) | 8.9 (9.9) | 12.5 (16.3) | 17.2 (20.1) | 55.0 (61.5) **-74** | 25 / 51 / 64 |
|  | Sharpest | 13.6 (14.7) | 13.8 (16.2) | 21.4 (45.7) **-4** | 69.8 (80.4) **-138** |  | 25 / 50 / 63 |
| turn battle, three fighters | Original | 11.2 (11.6) | 11.0 (11.4) | 14.2 (14.6) | 53.6 (81.0) **-71** | 70.4 (78.2) **-145** | 37 / 63 / 77 |
|  | Sharp | 9.9 (11.6) | 7.3 (7.7) | 10.3 (20.4) **-1** | 13.5 (13.8) | 30.5 (91.6) **-25** | 36 / 62 / 76 |
|  | Sharpest | 11.9 (13.0) | 11.0 (11.8) | 17.0 (20.7) **-2** | 52.2 (62.3) **-53** |  | 36 / 62 / 76 |
| game's main menu | Original | 6.6 (6.7) | 6.6 (6.6) | 8.4 (8.7) | 12.9 (19.2) | 25.8 (36.8) **-7** | 14 / 23 / 41 |
|  | Sharp | 4.2 (18.4) | 6.0 (18.4) | 7.1 (24.2) **-2** | 6.7 (23.1) **-1** | 12.5 (35.9) **-2** | 15 / 21 / 41 |
|  | Sharpest | 5.5 (18.7) | 3.1 (4.0) | 5.9 (24.2) **-1** | 8.2 (23.5) **-1** |  | 14 / 22 / 41 |

- **Sharp costs what Original does, or little more**, four times the pixels notwithstanding: its programs are short, and its 2D is composed only when it changes. Where the 2D blends over the
  3D (the turn battles' panels) it is much cheaper: 13.5 ms for 53.6 at 111 MHz. The CPU's load is the same at every sharpness.
- **Sharpest holds 60 in all six at a GPU of 222**, at a CPU of 444 and of 333 (one missed in one of two turn battle runs at 333); at 166 a few are missed in the fights, at 111 many.
- Scenes move on while the clocks step, so columns compare roughly. The Guard Armor and the turn battle were mapped twice; the second runs are shown (333 / 83 from the first).
  The sector's Shadows are beaten early on in its map.
- As a player has them, 70 to 90 s each, distinct pictures in each 5 s: Performance (444 / 222, Sharpest) 300 of 300 throughout in the field, the sector, the forest and the Guard Armor.
  Auto (Sharp) 293 to 300, settling at 333 / 83 in the field, 333 / 111 in the sector, the forest and the main menu, 333 / 111 to 166 in the turn battle, 333 / 166 to 222 at the Guard Armor.
  Battery saver (30) 148 to 150 of 150, at 333 / 55 in the field, the sector and most of the forest, 333 / 55 to 83 in the turn battle and at the Guard Armor.
- Pictures taken on the device (the settings menu over the field, the sharpness changed there) show the same as Linux's; the change is seen at once.

30 pictures a second (Battery saver), CPU 333:

| Scene | 3D | 333 / 111 | 333 / 83 | 333 / 55 |
|---|---|---|---|---|
| First District | Original | 10.0 (10.5) | 20.3 (26.8) | 19.8 (30.5) |
| First District | Original, the cheaper way | 6.8 (7.3) | 15.6 (16.6) | 24.1 (36.9) |
| First District | Sharp | 10.8 (11.5) | 20.8 (22.1) | 20.2 (21.8) |
| system sector | Original | 12.6 (17.8) | 16.1 (20.5) | 25.9 (31.0) |
| system sector | Original, the cheaper way | 8.5 (15.6) | 12.3 (20.5) | 16.0 (22.1) |
| system sector | Sharp | 17.3 (23.5) | 21.4 (26.2) | 29.8 (33.8) |
| Guard Armor | Original | 14.0 (18.5) | 20.6 (34.3) | 27.6 (38.8) **-1** |
| Guard Armor | Sharp | 20.7 (22.5) | 21.6 (22.5) | 34.4 (38.1) **-1** |
| turn battle | Original | 21.2 (22.3) | 27.8 (29.7) | 104.6 (129.8) **-37** |
| turn battle | Original, the cheaper way | 8.1 (9.0) | 14.1 (40.3) **-1** | 17.0 (38.3) **-1** |
| turn battle | Sharp | 19.2 (39.0) **-1** | 20.9 (46.3) **-1** | 32.6 (79.5) **-2** |

"The cheaper way" is the DS's own size drawn with the short programs and the 2D laid over it: the same picture but for the last step of a colour (3 to 4 of 255 on average). Battery saver
draws so: 30 then holds at a GPU of 55 in the turn battle too, which it did not (one picture missed, before 37).

**Multisampling** (`KHR_VITA_MSAA=4`, all targets): 0.4 to 3 ms more at 222 MHz. Sharp with it held 60 at 333 / 166 in the sector, the Guard Armor and the turn battle; Sharpest at 444 / 222 in all five scenes tried, with little room
at the Guard Armor (16.8, longest 21.9, one missed). To choose it in the menu it would need a vitaGL of our own build (`HAVE_ACCURATE_MSAA=1`), so it is not offered.

**The modes** (chosen by load and clocks; what each does for the battery is **not measured**):

| Mode | Clocks (CPU / GPU) | Pictures | 3D (sharpness Auto) | Why |
|---|---|---|---|---|
| Auto | follows the work, 333 / 83 to 222 in these scenes | 60 | Sharp | no more GPU time than Original in most scenes |
| Performance | 444 / 222 | 60 | Sharpest | holds with room everywhere measured |
| Balanced | 333 / 166 | 60 | Sharp | holds (one picture missed in one run) |
| Battery saver | follows the work, down to 333 / 55 | 30 | Original | the least GPU time |

The first start made 13 programs more; the package now carries them all ("The first start" below).

### More fights and rooms, as a player has them (2026-12-22, branch `polish`)

90 to 110 s each on the real clock, Widescreen, sharpness Auto (Sharp in Auto, Sharpest in Performance), reached with `KHR_GOTO`, `KHR_SETBITS` and warps from
test saves. Distinct pictures of 300 in each 5 s (`KHR_TRACE_MOTION=1`), once the scene is loaded; the cores (0 / 1 / 2) busy in %.

| Scene | Auto | its clocks | cores | Performance (444 / 222) | cores |
|---|---|---|---|---|---|
| Behemoth with Hercules (400:25) | 294 to 300 | 333 / 83 to 111 | 26 / 39 / 48 | 300 | 19 / 31 / 36 |
| Jafar as a genie (500:30) | 292 to 300 | 333 / 111 to 166 | 32 / 61 / 69 | 297 to 300 | 23 / 45 / 49 |
| Great Crest with Donald and Goofy (600:13) | 288 to 300 | 333 to 444 / 111 to 166 | 50 / 58 / 77 | 297 to 300 | 33 / 53 / 59 |
| the Dragon (700:24, from the side) | 291 to 300 | 333 / 83 | 31 / 53 / 69 | 298 to 300 | 23 / 40 / 46 |
| Castle Oblivion, Traverse Town (800:2) | 290 to 300 | 333 / 111 to 222 | 41 / 57 / 71 | 296 to 300 | 29 / 42 / 50 |
| Agrabah's Plaza, time stopped (green) | 291 to 298 | 333 / 111 to 166 | 46 / 70 / 55 | 296 to 298 | 29 / 61 / 43 |
| Avatar Sector, floor 10 (30 Soldiers) | 290 to 300 | 333 / 111 | 22 / 39 / 50 | 298 to 300 | 20 / 30 / 36 |
| Trickmaster, shooter stage (300:30) | 293 to 300 | 333 / 111 to 222 | 31 / 50 / 65 | 293 to 300 | 24 / 39 / 49 |

- All hold 60 but for single pictures (the first 5 s after a load left out). Most of those, two or three every 5 to 10 s, are lost by the measurement itself: the warps need `KHR_TRACE_PLAYER`, and each line of it waits 22 to 35 ms
  for the card (seen with the checking build; at 10 frames a line the green room fell to 230 of 300). The Great Crest under Auto loses up to 12 in 5 s, more than that explains.
- No scene is short of the GPU at the clocks Auto finds, or of a core. In the Great Crest Auto goes up to 444 now and then for single slow game frames; it was left so.

### Loading a battle (2026-12-22, branch `polish`)

What stops the picture as the Lotus Forest's fight (300:4) loads, by the checking build (`-DKHR_STALLS=ON`), at 444, the long game frames in turn:

| | before | after |
|---|---|---|
| the files of the fight | 108 + 38 ms | 77 + under 33 ms |
| more files, 534 KiB in 638 reads | 226 ms | 162 ms |
| the first picture's textures | 90 ms | 44 ms |
| Sora's part of it, 200 frames on | 133 ms | 89 ms |

- **The card is no longer it** (17 of 226 ms, `khr_card.c`'s blocks). The game reads files 512 bytes at a time, each read handed to the SDK's card thread and back: 240 us
  a read, 7 of them the data. In each read the SDK lifts its interrupt mask 44 times, and every time is a delivery point (`runtime/khr_irq.c`) that worked out the clock, the
  VBlank due and the alarms due, with system calls and 64-bit divisions. On the host clock the clock is now read at every eighth and the rest done at most every 0.1 ms;
  the places that wait look every time, and a raised interrupt is taken at once as before. The fast clock (scripted runs) is untouched. `getenv` takes 5.7 us there: two debugging switches were looked up
  at each thread switch and one at each read. Now 175 us a read (some 25 of them the checking build's own).
- **Textures**: a loaded room's come in one picture, and the game waits while they are decoded (it may write to VRAM). `khr_tex_decode` looked up the format, the pages and
  the palette for each texel; now once for each texture (`tex_test`: 3,072 textures of all formats and sizes, the same texels).
- What is left is the game's own way of reading, the unpacking (single gaps of 2 to 9 ms) and the 32 ms of textures. To hand a file over in one piece would change the SDK's calls; not tried.

### The story on the console (2026-12-22, branch `vita-route`)

**Play tests on the console**: `python3 tools/vita_playtest.py run [scripts]` plays the scripts of `tools/playtest.py`'s chain on the Vita, on the fast clock, each from Linux's save of the script before it
(`tools/playtest.py --keep-saves build/vpt/linux` first), and compares each save with Linux's byte for byte. It uses a save, a settings file and scripts of its own (`ux0:data/khrevita/playtest/`), notes hangs, crash
dumps and time, and stops cleanly at any moment (Ctrl-C, SIGTERM): the app is closed and the normal `env.txt` put back (`restore` does only that). The game runs at 70 to 260 frames a second; the whole chain
takes about four hours. The fast clock puts no sound out, so underruns can only be counted on the real clock.

**All 89 scripts leave Linux's save, byte for byte** (1.6 million frames: New Game to the clear save, the Avatar Sector's `avatar1` to `avatar6`, the side content, the rooms reached by jumps), without a crash, a hang or a crash dump.
START > Skip in a field's talk works there too (`shop1`). The builds changed a little as the faults below were fixed; `traverse49`, `matrix1` and nineteen others ran on the last one, `menus1` on the one before it.

- A new game's save differed at first by the DS owner's name ("Sora" where a player plays, none in headless runs): the tool now sets it as headless runs have it. Not a fault.
- `env.txt` lines were cut at 512 bytes, so the longer lists of warps would have been wrong: now 16 KB.
- `menus1` (the game's own soft reset): the console starts the program again as it should, but took the script's first input again and reset for ever; it now goes on with `KHR_RESET_INPUT`, as on Linux.

**On the real clock**, distinct pictures in each 5 s (`KHR_TRACE_MOTION=1`), scripted, Widescreen, sharpness Auto; the reports of loads are in the figures:

| Run | Mode | Minutes | Distinct of 300: median, 10th and 5th percentile | VBlanks without a new frame | Underruns | Heap in use, start and end, KiB |
|---|---|---|---|---|---|---|
| Avatar Sector, floor 70 (99 Shadows, one long fight) | Auto | 6.7 | 300, 297, 296 | 16 of 24,000 | 0 | 6354, 6357 |
| | Performance, before | 6.7 | 295, 274, 266 | 695 of 24,000 | 0 | 5802, 6021 |
| | Performance, now | 6.7 | 300, 298, 294 | 49 of 24,000 | 0 | 5802, 6037 |
| "Riku's data" from `traverse35.txt`'s save | Auto | 16.2 | 300, 297, 277 | 34 of 58,200 | 0 | 6359, 6366 |
| | Performance | 16.0 | 300, 299, 278 | 0 of 57,600 | 0 | 6359, 6366 |
| the ending: talk, two movies, all the credits | Auto | 15.8 | (2D and film) | 251 of 57,000, in movies at a CPU of 333 | 0 | 6113, 6114 |
| | Performance | 12.7 | (2D and film) | 43 of 45,600 | 0 | 6112, 6113 |

No leak: the heap stands still over 16 minutes (its one step in floor 70 is one block, kept), and free memory never moves.

- **Performance missed pictures on floor 70** (99 Shadows, up to 12 at a time): 695 of 24,000, up to 46 in 5 s, the GPU being behind with the Sharpest 3D at its top clock. Now, where that happens and
  the sharpness is Auto, Sharp takes over for a while (`ease_sharpness`, `render/khr_power.c`; tried again after 10 s, then 20, up to 2 minutes): 49 of 24,000. A sharpness chosen by hand is kept.
- **A movie played inside the story kept the game's core at 96 %**: its loop (`RunMoviePlaybackState_020a7414`) looks at the clock until the film's next frame. The title's movies had their sleep already,
  these had none. Now it sleeps 0.2 ms at a time when it only waits (`khr_movie_wait`): 24 % at 444 MHz (Linux: 100 to 1 %).
- Scripts are timed by frames, and on the real clock loads take more of them, so such a run can leave its route: in "Riku's data" Sora goes through the first room and scenes, then fights and walks about in the
  First District for the rest.

**The load again, and 222 MHz (a PREDICTION, by the rule above: load at 333 + 2 x (load at 333 - load at 444); nothing below 333 was run).** Cores 0 / 1 / 2 in %, averages of steps of 6.5 s at a GPU of 222:

| Scene | 3D | 60: at 444 | at 333 | 222 predicted | 30: at 444 | at 333 | 222 predicted |
|---|---|---|---|---|---|---|---|
| First District, walking | Original | 26 / 52 / 56 | 38 / 62 / 74 | 64 / 82 / **110** | 23 / 39 / 28 | 30 / 52 / 38 | 46 / 76 / 56 |
| | Sharp | 26 / 52 / 56 | 38 / 61 / 73 | 63 / 81 / **108** | 24 / 40 / 28 | 30 / 52 / 37 | 42 / 76 / 55 |
| Lotus Forest fight | Original | 22 / 42 / 50 | 28 / 53 / 62 | 38 / 75 / 86 | 20 / 32 / 27 | 24 / 40 / 34 | 32 / 58 / 46 |
| | Sharp | 20 / 38 / 47 | 27 / 52 / 64 | 42 / 79 / 98 | 18 / 30 / 26 | 24 / 39 / 35 | 35 / 58 / 53 |
| turn battle, three fighters | Original | 27 / 50 / 58 | 36 / 63 / 76 | 52 / 89 / **112** | 25 / 38 / 31 | 32 / 49 / 41 | 44 / 71 / 61 |
| | Sharp | 27 / 48 / 57 | 35 / 61 / 76 | 50 / 88 / **113** | 25 / 37 / 30 | 31 / 48 / 41 | 44 / 71 / 62 |
| Hollow Bastion, Entrance Hall, a fight with Donald and Goofy | Original | 34 / 58 / 62 | 45 / 58 / 70 | 67 / 60 / 84 | 29 / 43 / 30 | 36 / 55 / 38 | 50 / 79 / 52 |
| | Sharp | 32 / 53 / 58 | 48 / 61 / 76 | 80 / 76 / **114** | 30 / 44 / 30 | 36 / 56 / 39 | 48 / 79 / 56 |

- **30 should hold at 222** in all four, with a fifth of the busiest core to spare or more; **60 should not**, the third core (the drawing's helper, the sound) being the one that is short. The sharpness does not
  matter to the CPU. The verdict is the older table's. The scenes move while the clocks step (the Hall's fight most: core 2 at 63 to 86 % at 333), so a figure is good to some 10 points.
- At 333 no picture was missed at 30, and at 60 only in the Hall (up to 2 in 6.5 s) and one in the field; at 444 none after the scene had loaded.

### A lighter frame (2026-12-22, branch `lean`)

**Measured on the console** (2026-12-23; steps of 6.5 s at a GPU of 222, 3D at the DS's size; pictures missed: 0 or 1 in both builds):

| Scene | busiest core at 333, before > after | at 444 | 222 predicted (load at 333 + 2 x the rise from 444) |
|---|---|---|---|
| First District, walking | 75 > 68 % | 57 > 52 | 109 > 100 |
| Lotus Forest fight | 64 > 57 | 49 > 44 | 95 > 84 |
| turn battle, three fighters | 77 > 69 | 58 > 52 | 115 > 104 |
| Hollow Bastion, Entrance Hall | 64 > 56 | 35 > 30 | 121 > 108 |

So 60 at 222 is still not to be expected (a prediction; nothing below 333 has been run).

Aim: 60 pictures at a CPU of 222, for which the busiest core must fall from 50 to 62 % at 444 to about 42. The older logs say where the third core's time goes (Lotus Forest at 444): the sound
160 ms a second (16 % of the core, 135 of it reading and decoding channels), the helper 6.9 ms a VBlank (41 %). The second core: the drawing about 4 ms a VBlank, the geometry engine up to 3.9 more.

What was changed, with instructions counted under qemu (they leave out what the changes save in waiting for floats and memory, so the console's gain is still to be seen):

| Step | before | after | the same? |
|---|---|---|---|
| a sound channel (`khr_sound_hw_render_linear`): decoded in one go, read between without branches; ADPCM at 0.7 samples an output sample | 74 an output sample | 44 | samples and states of 6,000 sounds the same |
| the 3D's vertices, both pictures (field / forest / turn battle / Hall), M a list | 2.17 / 1.41 / 2.20 / 1.65 | 1.82 / 1.18 / 1.82 / 1.41 | vertices the same, bit for bit |
| geometry engine, with the in-between picture's finish | 4.39 / 2.78 / 3.35 / 3.18 | 4.15 / 2.66 / 3.18 / 3.09 | lists the same, NEON and C, 4:3 and widescreen |

- **The in-between picture is built as it is made** (`khr_gl3d_build_between`), polygon by polygon: its list is no longer written to memory and read back.
- **Restored matrices stay in the stack** (`Places`, `g3d_geometry.c`), each with its clip matrix: a list restores 450 to 1,450 times, mostly one of a handful. The game's thread's shadow gains by it too.
- **Quads**: the ends of the rows are found from the corners, not by a search of all edges for each row. **Clipping**: widescreen had only the 64-bit C test, for each polygon; now NEON, one look for all planes.
- **Floats told apart as integers** in the vertices' work (the A9 waits some 20 cycles for a comparison).
- **The 2D's memory compare**: NEON, asked for ahead.
- `KHR_TRACE_MOTION=1` now hashes the places as the vertices are built; `KHR_G3D_BENCH` also times and compares the in-between picture made both ways.

**The first build missed pictures** (two rounds on the console, 333 / 222, sharpness 0, the base missing 0 or 1): the busiest core fell (field 75 to 68 %, forest 64 to 57, turn battle 77 to 70, Hall 64 to 55),
but the forest missed 139 and 150, the turn battle 8 and 8, the Hall 413 and 572. A fault, not lateness by design: the memory lent for the vertices starts small and is enlarged as a picture is drawn from it. Where
the in-between picture did not fit, the new code gave no picture to draw, so the memory was never enlarged, and from then on the thread that draws made each such picture again by itself (`3d vertices` and `interp`,
0 before, up to 3.7 and 7.2 ms a frame in the Hall). The loads above belong to that build. Repaired: what does not fit is given as a list, drawn, and larger memory lent (`g3d_test`, "lent memory"). Found beside it: vertices
built for another size or view, just changed in the menu, were rebuilt from a list without its polygons; now looked at first (`khr_gl3d_built_fits`).

The pictures' order is as before, the in-between one first. Instructions from SwapBuffers' hand-over to each, M a list (field, turn battle and Hall in widescreen, forest 4:3):

| | field | forest | turn battle | Hall |
|---|---|---|---|---|
| first picture, before / now | 2.82 / 2.51 | 1.80 / 1.59 | 2.31 / 2.06 | 2.01 / 1.81 |
| the second after it | 1.37 / 1.18 | 0.90 / 0.77 | 1.39 / 1.17 | 1.07 / 0.93 |

To measure: cores and missed pictures before and after in the four scenes, 444 and 333; then `KHR_GEOMETRY_CORE=-1` (the engine on any core), as the third core should now have room.

### A film that stood still (2026-12-22, branch `movie-freeze`)

Seen once on the console: the ending's first film stopped on one picture and never went on, while the game ran on and waited for its end.

- **The cause** is in the DS's own code (the ROM's instructions checked). An alarm (`movie_frame_alarm_callback_020a7f3c`) uses up one decoded film frame each time one
  is due; after a stop it does so one after another until it is back with the clock. With the queue of ten empty it went on counting when a picture had just been shown, so "used" passed
  "decoded". The player's step (`runMovieSlotState_020a8730`) takes the difference as unsigned (`bhs`), finds the queue full, and never decodes again. No alarm is lost and no flag
  is stuck. It takes a stop of the game and then decoding slower than the pictures are used up (up to 60 a second): the dumps stopped that run for seconds, and without a render thread the
  drawing took the decoder's time. On Linux decoding is too fast, so stops alone never showed it.
- **The fix** (`port/patches/ov022/movie_frame_alarm_callback_020a7f3c.patch`): while the film has frames to come, an empty queue waits for the decoder. The one case that changes is the one that froze.
- **Two more that came to light with it.** Films' scripts (subtitles, what follows) wait for a number of pictures *shown*. Pictures dropped to catch up were not counted, so the subtitles stayed behind to the end; now they
  count. And after each caption a script waits until the film's VBlank has drawn it: with captions left at the film's end that VBlank was gone, and the ending stood on "And so ended our journey ..." for ever. Now nothing is
  waited for once the film is over (`IsMoviePlaybackIdle_020a78fc.patch`, and `MovieScene_IsFlag8b9Clear_02064724.patch` for the films with credits).
- **Sleep**: more than two seconds in which neither the game's thread nor the sound's looked at the clock are no time of the game's (`host_now`, docs/port/threads.md; `runtime/khr_irq.c`); else a film would drop every picture of the time
  slept. Tried on Linux as a stopped process (`KHR_SLEEP`), not on the console.
- **The report**: a film without a new picture for 5 s writes `film stands still` with the player's fields, the alarm queue, the interrupt registers and the threads (`runtime/khr_movie_watch.c`); each film's start and
  end are logged too. The test switches are in `docs/port/input_scripts.md` ("A slow or stopped machine").

| Checked | before | after |
|---|---|---|
| Linux, one film, stops of 0.7 to 5 s, slow decoding and jitter, 80 runs | 44 stand still | 0 |
| Linux, each of the 15 films with a stop of 3 s every 1,100 frames | 15 stand still | all 15 play to their end |
| Linux, the ending with stops of 4 to 5 s and slow decoding, to the credits | 4 of 4 stand on a caption after the film | 0 of 4 |
| Console, the frozen run's settings (dumps, no render thread) with stops of 4 s every 1,500 frames | stands still: 199 decoded, 322 used | |
| Console, the same with stops of 4 s every 4,000 frames, to the end | | battle report, clear save, title, the save loaded again |
| Console, the frozen run itself | stood still (once) | to the title |

The clear save on the real clock is Linux's (`traverse49.sav`) but for its digest, the play time and the date. As a player has it (Auto, no dumps, no stops) the ending shows every picture. Loading the
Lotus Forest's fight takes what it did (longest stops 162 / 88 / 76 ms before, 164 / 89 / 77 after).

START twice (the skip) before, in and after a stop, the settings menu opened in the film, and a sleep of 30 and 60 s: the film goes on, or the game does.

### The first start

The 39 shader programs took 19.4 s to compile with a black screen. The package carries them compiled (`app0:shaders`, 78 KiB) if they are in `port/host/vita/shaders` when it is
built; they are not in the repository. None is then compiled on a first start. `tools/vita_shaders.py make` renews them after a change to a shader (their names are the hashes of the sources, so an old one is never taken for
another program), and `put` sends them to an installed copy: replacing `eboot.bin` alone does not. A program that is missing is compiled and kept in `ux0:data/khrevita/shaders`
as before, now with "Preparing the graphics" and a bar on the screen (drawn by the CPU and given to the display directly). The picture was looked at on Linux; on the device the
display took it without an error, but nobody has seen it there yet.

### Four modes (2026-12-22, branch `modes`), three since 2026-12-23

**The menu has Sharp Auto, Auto, Battery Saver (`sharp-saver` below) and, for heavy mods, Max Performance (`performance`: 444 / 222 locked, 960x544).** The old Battery Saver (`saver`, the DS's own size) won 0.1 h a charge in the field and 0.4 h in a fight for a far coarser
picture, so the owner dropped it; `power=saver` in a settings file is Battery Saver, and measuring runs still know both.

The owner's choice: two modes at 60 pictures a second and two at 30, each with a 3D sharpness of its own; no separate sharpness setting. They take the place
of Auto, Performance, Balanced and Battery saver of the sections above (`power=performance` in an old settings file is Sharp Auto now, `balanced` Auto).

| Mode (`power=`) | Pictures | 3D | Clocks (CPU / GPU) |
|---|---|---|---|
| Sharp Auto (`sharp`) | 60 | the screen's size, 960x544 | follow the work: 333, 444 when needed / up to 222 |
| Auto (`auto`, the default) | 60 | twice the DS's | the same |
| Sharp Battery Saver (`sharp-saver`) | 30 | twice the DS's | the same |
| Battery Saver (`saver`) | 30 | the DS's own | the same |

Why Performance went: the screen's size held 60 at 333 / 222 in all six scenes mapped ("Sharper 3D"), so a CPU locked at 444 bought room and no picture. Sharp Auto draws
twice the DS's size for a while only when the GPU is behind at its top. The clocks locked at 444 / 222 are still there for measuring (`KHR_POWER=performance`, a step of the battery test).

### Battery

**Measured (night of 2026-12-23, build 5f9739d):** the scripted walk in the First District, brightness about 75 % set by hand, each mode 15 minutes on the way up and 15 on the way back, from 89 to 52 %:

| Mode | 3D | Pictures a second | Watts (up, back) | Hours a charge |
|---|---|---|---|---|
| 444 / 222 locked, the old Performance (to compare) | 960x544 | 59.8 | 1.36 (1.33, 1.39) | 6.4 |
| Sharp Auto | 960x544 | 59.8 | 1.26 (1.24, 1.27) | 6.9 |
| Auto | 676x384 | 59.8 | 1.14 (1.13, 1.14) | 7.7 |
| Sharp Battery Saver | 676x384 | 29.9 | 1.02 (1.01, 1.02) | 8.6 |
| Battery Saver | 338x192 | 29.9 | 1.00 (1.00, 1.00) | 8.7 |
| the settings menu, still (10 minutes, once) | | | 0.80 | 10.9 |

Hours are worked out from the drain and the battery's full charge, not from running it flat: good to about 5 % (the menu 16 %). The two savers are the same within that.

**In a fight (2026-12-23, build bfabd03):** 99 Shadows on the Avatar Sector's floor 70 (`--scene fight`), each mode 10 minutes on the way up and 10 on the way back, from 88 to 67 %, brightness as before:

| Mode | Pictures a second | Watts (up, back) | Hours a charge |
|---|---|---|---|
| Sharp Auto | 59.7 | 1.63 (1.61, 1.65) | 5.4 |
| Auto | 59.8 | 1.34 (1.33, 1.35) | 6.6 |
| Sharp Battery Saver | 29.9 | 1.16 (1.17, 1.15) | 7.6 |
| Battery Saver | 29.9 | 1.10 (1.11, 1.08) | 8.0 |

A single step is good to 9 to 14 % only, but both ways agree to 3 % in watts.

**A package without compiled shaders (2026-12-23):** installed afresh on the console, the first start made its 39 programs in 18.4 s and went on at 60.

The profile's report (every 5 s) has a line of the cores' load, the clocks and the battery: percent, mAh left and full, millivolts,
temperature, charger. The system gives no current; it is the fall of the mAh over the time.

**Battery test (off the charger, 24 to 84 minutes).** The same scripted walk runs under each of the four modes, and a table
comes out. Charge to 80 % or more, set the brightness you play at and leave it, then on the PC:

    python3 tools/battery_test.py start

When Sora walks to and fro, unplug the charger and leave the Vita alone; it measures only off the charger, does not sleep, and closes the app when done.
Then, with the Vita on:

    python3 tools/battery_test.py table     # mAh, mA, watts and hours a charge for each mode
    python3 tools/battery_test.py end       # back to a normal start

The table is written after each step, so a test cut short keeps what it had. It never touches your save (it plays `test.sav`).

*How long*: a step ends when its figure is good to 5 %, after 6 minutes at the earliest and 21 at the latest. The gauge gives whole mAh; how far it moves at a time could
not be seen on the charger (it stays at one value there). At 400 mA, 5 % take 3 minutes with moves of 1 mAh, 15 with 5, 30 with 10. The table's `+-` is one move against
what was counted, and its last line says what a step would have needed. A step's use is counted from the gauge's first move in it to its last one, over the time between.
The voltage at each step's start and end is beside it, and all readings (every 10 s) are in `battery.txt.csv`.

*Other steps*: `start --steps performance,auto,saver,333/111/60,333/55/30,444/222/60/2x,menu/6m --minutes 8`: a mode or fixed clocks (CPU/GPU), then 60 or 30 pictures, the 3D's
sharpness (1x, 2x, max) and minutes of its own (`6m`). `menu` is the settings menu, still: what the screen and the system take by themselves. `battery_test` (`ctest`) runs the
logic on a made-up battery; on the device it was seen to start, to wait for the charger to be unplugged and to end cleanly.

**A second scene**, a fight: `start --scene fight --save <save>`. The Avatar Sector's floor 70 with its 99 Shadows after Sora, who walks among them and strikes every ten seconds (god mode); on Linux 33
of the 99 were left after an hour. The save: `tools/savedit.py edit <the save of awakening.txt> <new> --avatar-letters 90 --avatar-reached 69`.

**A name to be read with care**: "Lotus Forest fight" in the tables above is the room 300:4 entered by a jump, with A pressed all the time. The first minute or so is a Card Soldier's talk and walks in the Hedge
Maze beside it, and in many of those runs Sora never got to the forest's enemies. Comparisons between builds and clocks stand, as each played the same; the scene is lighter than its name says.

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
- Since (branch `vita-eff`): real in-between pictures at 60 (they were never drawn before), a third of the render thread's work, 60 at a
  333 MHz CPU, power modes, the battery test ("True 60, cheaper frames, power modes" above).
- Since (branch `geometry-core`): the geometry engine on a thread of its own, the game's core at half its load, and 60 at 333 in the fights that did not hold it
  ("The geometry engine on another core" above).
- Earlier next, for margin: the 2D composition's GPU cost (one program per state, as the 3D's variants: no windows, no
  blending, no master brightness; or composing straight from VRAM without the layer passes), the 3D's vertex
  CPU (5 ms) and fragment cost, and the render thread's VBlank-locked hand-off (idle 2-3 ms a frame). Sound.
- Earlier plan, for 60 fps with interpolation in fields (real clock, 54 fps without it then): the CPU's 3D vertex work
  (4-4.5 ms, mostly the ~400 quads a frame of a system-sector-like field), the in-between list (5.5 ms: 3.2 its
  finish, which clips the whole list again; matching only moved polygons, or the GPU, would help), the GPU's
  remaining 3D cost (a cheaper fog, fewer state changes), and moving rendering to a second core (the game's work
  is ~2 ms a frame with the real clock). Interpolation only engages at a steady 60 (lists two VBlanks apart).

### The heaviest views (2026-12-24)

The most polygons in the play tests' pictures: Castle Oblivion's Wonderland room (`oblivion1.txt`, 1,761), then `traverse44.txt`, `quest10.txt`, `shop1.txt`. On the console, Sharp Auto, widescreen, real clock (pictures of 300 in 5 s; cores 0 / 1 / 2 busy):

| Scene | polygons | before | now |
|---|---|---|---|
| Destiny Islands' beach, High Poly Models | 1,500 to 1,900 | 128 to 141; 47 / 42 / 99 % | 298 to 300 (at 1,523); 55 / 82 / 52 % |
| Castle Oblivion, no mods | 1,520 to 1,770 | not measured | 299 to 300; 58 / 82 / 56 % |
| Castle Oblivion, High Poly Models | 1,850 to 2,320 | not measured | 186 to 244, the game at its full 30; 85 / 74 / 81 % |
| the same, the pictures between resting | 1,170 to 1,310 | | an even 30 of the game's (298 to 300 shown); 57 / 85 / 25 % or less |

Where a third of the second pictures are missed for two seconds, the pictures between rest till the view is a seventh smaller, or 20 s (`rest_count`, `render/khr_display.c`; `KHR_3D_REST=0`: never).
Without mods it never began there.

What did it: the stood-still look-up in a small table, the newer list's vertices and half of the picture between on threads of their own (docs/port/threads.md). `KHR_GRAB=<frame>:<count>` keeps what the display shows (`host/vita/video.c`).

## One picture a refresh (2026-12-24)

The owner saw tearing near the bottom and a flickering background in a System Sector as the camera turned, on the console only, and not with 60 fps
interpolation off. The pictures themselves were right (grabbed on the console, compared on the PC). vitaGL's wait for the VBlank had been off since the
first Vita build: the game's VBlanks (59.83 Hz) slide along the display's (59.94), and for a while in every nine seconds two pictures were handed over
in one refresh. vitaGL has three buffers, so the next picture was then drawn into the one still being shown. With interpolation off only 30 pictures a
second are handed over, and none meet. Now vitaGL's display thread waits for each refresh (`KHR_VITA_VSYNC=0`: as before); the drawing does not wait.
The traverse5 sector's floor 3 with the camera turning, per 5 s: 0 to 28 pictures in the same refresh as the one before, now 0; 300 of 300 drawn and the
cores as before. The log has it every 5 s (`display: ...`).

## No GPL code in the package (2026-12-25)

VitaSDK's vitaGL and vitaShaRK are LGPL, but they bring two GPL parts along: SceShaccCgExt 1.0.1 (Sony's Cg extensions; LGPL only since its
commit d3c83ef, and with a header of Sony's in it) and the GLSL preprocessor inside vitaGL. Our shaders need neither, so the link takes
`port/host/vita/shacccg_ext.c` (two empty functions, and a helper of vitaGL's that needs an extension blanked from each shader) and `port/render/khr_glslpp.c` (a small preprocessor of our own, `glslpp_test`) in their place.
The image is named by its digest in `tools/vita.sh`; after a change of it, look at the link map again (`-Wl,-Map`) and at `THIRD_PARTY.md`.

## The camera known between two lists: to measure (2026-12-24)

The pictures between two lists now go by the game's own cameras (docs/port/render.md, "the game's own cameras"). Not yet run on the console. To look at: a system sector and the Second District in
Performance and Auto, running about and pressing R again and again: walls, floors and blox should stay whole as the camera swings. To measure (`KHR_PROF=1`, the helper's `ahead`), with
`KHR_INTERP_CAMERA=0` for the old way: counted in instructions a picture costs a quarter less to 4 % less as the camera moves, and 2 % more while it swings; the matrices' double-precision work, some
inversions for each camera of a list, is what the counts say least about.

### Tag Mode over Wi-Fi (branch `tagwifi`)

A console and a Linux copy on one network (2026-12-24, `tag2.txt` on both): they met many times in four minutes, each saved the other's letter with name and message, 59.8 fps on the
letter's screen. A first run that ended before its save showed the same meeting. Not tried: two consoles, sleep, flight mode, a second visit in one session. To try these, with a second copy on the same network (Linux, a window: `build/linux/khrevita <rom>`; the PC's
firewall must let UDP 27259 in), both in Tag Mode:

- the log: `Tag Mode: on the local network` as Tag Mode starts, then `came` or `found, joined` (a minute at most), `off the local network` on leaving. `network: sceNetInit 0x...`
  means that 256 KiB are not enough for it or that the system had started it (`NET_MEMORY`); `no local network` with the Wi-Fi on, that `sceNetCtlInetGetState` does not say "connected";
- a balloon on both, each with the other's avatar, name and message;
- the frame time in Tag Mode with the fps counter, `tag_wifi` 1 against 0 (a scan asks the system for the address five times a second; expected: not to be seen);
- flight mode turned on in Tag Mode, the console put to sleep and woken in it: it goes on, and finds the other again; leaving Tag Mode still works;
- a second visit of Tag Mode in the same session.

### To try: Tag Mode over the internet (branch `tagserver`)

Nothing of it has run on the console. Server: `python3 server/khrevita_tag_server.py` on a PC in the same network (its firewall must let UDP 27260 in; the password is in the `.ini` it makes), a second player
from Linux (`build/linux/khrevita`, `KHR_SET_TAG_ONLINE=1`, `KHR_SET_TAG_SERVER=127.0.0.1`, `KHR_SET_TAG_PASSWORD=...`, another name and avatar) that leaves a card first.

- **The keyboard** (Extras > Tag Mode online > Server, Password): it opens over the menu, takes text, Cancel leaves the old one, and the picture goes on after it; again ten times. The dialog is started, watched and ended by the thread that swaps
  (`line_step`, `host/vita/video.c`), which hands `vglSwapBuffers(GL_TRUE)` over while it is open. If it does not open the log has `keyboard: sceImeDialogInit 0x...` and the menu says to use `settings.txt`; if the console hangs there, take the two items' `type(item)` out.
- the log in Tag Mode: `Tag Mode online: asking the server`, `connected` some seconds later (five of them the password's key), `met through the server`, `closed` on leaving; a balloon with the other's avatar, name and message; a save has the letter;
- **a name** as the address (`<pc>.local` will not do; a dynamic DNS name, or any real name, which then says "did not answer"): the resolver's thread (`sceNetResolverStartNtoa`), and that the picture does not stop meanwhile;
- the frame time with the fps counter in the first ten seconds of Tag Mode: the key is 64 rounds a VBlank, two SHA-256 blocks each (expected about 1 ms at 333 MHz); if it shows, lower `ROUNDS_A_STEP` (`runtime/khr_post.c`);
- `tag_wifi` on as well, with both players in the room: one balloon each, not two;
- flight mode on and off, sleep and wake in Tag Mode: `No network.`, then `connected` again; the server stopped and started;
- Delete my card: the log says `the server has deleted the card`, `list` on the server no longer has it.

### The steadier camera, measured

`KHR_INTERP_CAMERA` 1 against 0 on the console, R pressed again and again: a system sector 59.8 pictures a second with motion either way (no VBlank missed), the First District 59.4 at 444 MHz and 59.1 at 333 either
way (two missed). The helper's `ahead` in the sector went from 4.5 to 3.7 ms at 444 and from 4.6 to 3.4 at 333; in the field it is the same (2.9 and 3.0; 4.1 and 4.1).

## Heavy texture packs: to measure (branch `modspeed`)

Mods' large textures are now compressed, with smaller sizes for far things, in the GPU's own order, and kept on the card (docs/port/mods.md "Light textures"). Built for the console.

**On the console** (2026-12-24, the noise pack, Castle Oblivion's Wonderland room, Max Performance): colours, order, repeated and cut-out surfaces as on Linux. `light`: all 72 textures shown in 20 MiB, 58.6 to
59.9 pictures a second with 7 to 12 ms of each VBlank to spare, as with no mods (58.8 to 59.8, 10 to 13). `plain`: 34 of them shown (24 MiB is full), 54.4 to 59.9 with 2 to 7 ms to spare. Making one of
1024 x 1024 takes 2.4 to 3.8 s the first time (plain: 1.1 s at each load), reading it from the card at most 0.55 s; the originals show meanwhile. Not measured: lower clocks, `smooth`, trilinear.

The pack: on Linux play the scene with `KHR_TEX_DUMP=build/seen` (or run `oblivion1.txt` so), then `python3 tools/texpack.py build/seen "build/Test pack"`, and copy the folder to
`ux0:data/khrevita/mods/`. `--kind scaled` looks like the game (its pictures: for the own console only); `noise` is the harder one to pack, with a bright line at two edges that shows wrong wrapping.

**First, by eye** (nothing of this has been seen on the console): colours right (red and blue not swapped), no shuffled 4 x 4 blocks or squares (the GPU's order), nothing wrong only far away (the smaller sizes),
walls that repeat or mirror go on doing so (vitaGL's "arbitrary" order with those modes), see-through parts and no dark lines round them. If any is wrong, `mod_textures=plain` in `settings.txt` is the old way.

**Then** Castle Oblivion's Wonderland room and the First District, Sharp Auto, widescreen, real clock, `KHR_PROF=1 KHR_TRACE_MODS=1`, standing still for 20 s and running about, each with `KHR_MOD_TEXTURES=plain`, `smooth` and `light`:

| Look at | Where |
|---|---|
| pictures in 5 s, and whether the pictures between rest | the log's 5-second lines |
| the GPU: `swap`, and with `KHR_PROF_GPU=1` the 3D's time | `KHR_PROF` |
| clocks the power mode settles at | `Auto:` line |
| `made in` ms the first time, `read in` ms the second (start the game again) | `KHR_TRACE_MODS` lines |
| the longest frame on entering the room, first and second time; textures' `3d textures` time | `KHR_PROF`, `-DKHR_STALLS=ON` |
| textures in the GPU's memory, how many made smaller | `mods: N textures in the GPU's memory` |
| `KHR_MOD_TRILINEAR=1` against 0 | the GPU's time, and steps in the floor as one walks |

Also: a pack whose scene is left while it is still being made ready, twice; the sound underruns meanwhile; no mods at all against the release (nothing should differ).
The High Poly Models' 30 (the table above) is the CPU's work on polygons, not textures': this changes it only as far as the GPU was behind.

## Many polygons: to measure (branch `hipoly`)

Models with many more polygons hold the game at 30 pictures a second because of the CPU's work for each polygon and vertex. That work is a fifth to a quarter less now, and no picture changes:

- **Smaller lists**: a vertex takes 24 bytes instead of 40, a polygon 28 instead of 36 (docs/port/render.md).
- **Geometry engine**: groups of packed commands run from where they lie; the strip's vertices are not copied from polygon to polygon; the clip matrix, colour and texture coordinate are kept as the
  list wants them; a polygon inside the view is recorded and finished in one go.
- **Picture between**: where the older list's partner begins is looked up once, not in each step; corners that cannot touch a lone polygon are told by their distance alone.
- **Vertices for the GPU**: what follows from a material is worked out once for a run of polygons; a quad that begins or ends in one point has one vertex there, not two, and no empty triangle.

**Counted, not measured**: million cycles a list on a model of the A9 (instructions under qemu, with its two caches). The scenes are recorded; "cut in four" has every polygon of the characters
(the hall: of everything) divided into four, with a script:

| Scene | polygons | before | now |
|---|---|---|---|
| Forest | 582 | 7.0 | 5.5 |
| Hall | 732 | 8.4 | 6.7 |
| Field | 864 | 11.8 | 8.9 |
| Camera turning | 984 | 9.6 | 7.4 |
| Castle Oblivion, Wonderland | 1,759 | 15.5 | 11.9 |
| Field, characters cut in four | 1,441 | 20.1 | 15.2 |
| Hall, everything cut in four | 2,363 | 29.1 | 21.1 |
| Castle Oblivion, characters cut in four | 3,105 | 28.3 | 21.2 |

All threads' work together. By stage in the last scene: geometry engine 9.0 to 5.6, its commands followed on the game's thread 1.4 to 0.9, plan of the picture between 3.7 to 2.5, that picture 9.3 to 7.6, newer list's vertices 5.0 to 4.6.
Tried and dropped: keeping a strip's shared corners through the viewport and between the lists. It cost more than it saved, also with everything in strips.

**On the console**: the same place, settings and mods with the build before and with this one, real clock, widescreen, Sharp Auto, `KHR_PROF=1 KHR_TRACE_MOTION=1`, 20 s standing and 20 s turning:

| Scene | Before (the heaviest views, above) | Look at |
|---|---|---|
| Castle Oblivion's Wonderland room, High Poly Models | 186 to 244 of 300; cores 85 / 74 / 81 % | pictures in 5 s, cores 0 / 1 / 2, the helper's `ahead` |
| the same with `KHR_3D_REST=0` | | the same: without the pictures between resting, so the two builds do the same work |
| Destiny Islands' beach, High Poly Models | 298 to 300; 55 / 82 / 52 % | cores, and whether 333 MHz (`KHR_VITA_CLOCKS`) holds it now |
| both without mods | 299 to 300; 58 / 82 / 56 % (Castle Oblivion) | cores no higher, the pictures the same by eye |

`KHR_G3D_BENCH=<recording>` times the geometry engine and the vertices alone, free of the game.
