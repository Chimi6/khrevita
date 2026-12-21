# PS Vita build (spike)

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

Path to 60 fps (16.7 ms per displayed frame, game logic at 30 Hz), as planned before the GPU composition:
1. Compose the 2D on the GPU (milestone 5's plan): BG and OBJ layers as textures/tiles drawn with
   the DS's priority and blending in shaders, from the records `khr_gpu2d_frame_ex` already makes;
   removes the 98-115 ms and the 3D read-back (the 3D texture is composed directly). Nothing short of
   this gets near 16 ms: even a 10x faster CPU compositor (per-tile, NEON) would take ~10 ms.
2. Present without the per-frame `glTexImage2D` of 256x384 (7 ms): with 1. there is no CPU picture.
3. Then 3D at 60 Hz from the kept polygon lists (interpolation), logic at 30 Hz (~2.5-5 ms measured
   outside dumps; the 27 ms at the title is to check: it includes more than the game, e.g. the
   fast clock's catch-up).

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
- Next: the GPU cost of the 2D (fewer passes: skip layers no window or priority can show, cache layer
  pictures whose registers and pages did not change, a cheaper composition), dirty tracking of VRAM pages from
  the write paths and a double-buffered memory texture, the interpolation's CPU cost, the real-clock boot,
  `KHR_SCALE=2` for a sharper 3D once there is GPU time.
