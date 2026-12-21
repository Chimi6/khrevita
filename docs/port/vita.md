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
| Host | `host/sdl2`, `host/linux` | `host/vita`: `main.c`, `video.c`, `context_arm.c` + `context_switch.S`, `stub_vita.c`, `div_ds.c`, `compat/` (empty `execinfo.h`, `dlfcn.h`) |
| Host libraries for the link tool | `libc.so.6`, `libm.so.6`, SDL2 | `libc.a`, `libm.a`, `libvitaGL.a`, `libmathneon.a`, `libvitashark.a`, `libgcc.a` (static archives: `elf32.library_symbols`) |
| Output | `khrevita` | `khrevita` (ELF) -> `eboot.bin` (unsafe) -> `khrevita.vpk`, title id `KHRV00001`, `ATTRIBUTE2=12` (extended memory) |

Link options: `--wrap` for `__aeabi_idiv`, `__aeabi_uidiv`, `__aeabi_idivmod`, `__aeabi_uidivmod`
(the DS's division by zero, `host/vita/div_ds.c`), `--no-enum-size-warning`, `__sce_headroom=0x10000`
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
as environment variables at start: the runtime's `KHR_*` switches; `KHR_WATCHDOG=<s>` makes a
thread fault on purpose when no frame was shown for that long, so the core dump shows where the
game hangs). Nothing else on the Vita is touched (`ur0:tai/config.txt`, plugins, other apps).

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
  (`host/vita/div_ds.c`). 64-bit division (`__aeabi_ldivmod`) is not wrapped.
- **Linker aliases**: `name = image + offset;` outside SECTIONS made an absolute symbol, which
  vita-elf-create does not relocate; the executable is loaded at another base (0x81016000-0x8107b000
  seen, not 0x81000000), so every such alias pointed 0x16000-0x7a000 bytes off (first symptom: a
  call through a function table read as zeroes, a jump to 0 in `OS_Init`). `aliases.ld` now starts
  with `LD_FEATURE("SANE_EXPR")`, which keeps them relative to the image's section. The 37
  `abs_<address>` values stay absolute, as they should.

**Bit 31 of addresses.** All Vita user memory is at 0x81000000 and up (the executable from
0x81000000, the heap and thread stacks 0x81xxxxxx-0x9xxxxxxx), so every host pointer has bit 31
set. On the DS bit 31 tells a packed file id from a file name pointer (`FileLoader_LoadAlloc` and
three other file routines). Those four tests are patched (`port/patches/arm9/*: file-id-test`) to
call `khr_is_file_id` (`runtime/khr_fileid.c`): on Linux bit 31 as before; on the Vita a word with
bit 31 set that points into memory the host owns (the executable's text/rodata and data/bss, the
contexts' stacks: `khr_host_owns`) and at a printable character is a name. A packed id whose value
falls in that memory and points at a printable byte would be misread: possible, not seen; a fuller
answer is to check the id against the container table. 28 other `& 0x80000000` tests in the game's
C were not reviewed (most are flags and registers). Packed ids themselves are rebuilt relative to
the main arena (`khr_fileid_container`), which does not depend on the host address.

**Threads.** No ucontext on the Vita: `host/vita/context_arm.c` implements `khr_context.h` with a
small ARMv7 switch (`context_switch.S`: push r4-r11, lr and d8-d15, swap sp, pop). Its stacks must
be inside the calling Vita thread's own stack: with stacks from the heap the first system call on
one (`fseek` -> `fstat` in the first card read) faults in the kernel library. So the runtime runs
on a thread of its own with a 26 MiB stack, 24 MiB of which (`alloca` in a frame that never
returns) is the pool the contexts' stacks are carved from (bump allocation, freed stacks reused by
size).

**Other Vita details met.** `freopen(..., stderr)` kept only the first write in the log (now a
plain `fopen` assigned to `stderr`, unbuffered). `vglInitExtended` returns whether the resolution
fell back, not whether it worked (a false return was taken for failure, and a second init attempt
was refused as "already inited"). The Vita went off the network once during a run (asleep or
off; the app now calls `sceKernelPowerTick` every frame).

## Measurements

CPU 444 MHz, bus 222 MHz, GPU 222 MHz (`scePowerSet*ClockFrequency`, read back in the log).

Memory at start (`memory_report`, in the log at start and with each `KHR_PROF` report):

| | |
|---|---|
| Executable image (text, data, bss incl. the game's 3 MiB main arena and module images) | 20.0 MiB (text 2.3 MiB, data 0.1 MiB, bss 18.7 MiB) |
| newlib heap reserved (`_newlib_heap_size_user`) | 160 MiB (25 KiB in use before the game starts) |
| Free user memory before vitaGL | 178 MiB (+ 112 MiB CDRAM, 26 MiB phycont) |
| vitaGL's pools after init | 227 MiB free (it takes the rest of user memory but 16 MiB, all CDRAM and phycont) |

Frame costs: `KHR_PROF=1` (default on the Vita) prints every 5 s, per displayed frame, the
milliseconds spent waiting for VBlank, drawing the 3D (GL ES 2 into an FBO and read back), composing
both 2D engines in software, presenting (upload + one quad + `vglSwapBuffers`, no vsync wait), and
the rest ("logic": the game's code and the runtime). **Not measured yet**: no frame was shown
on the device before it went off the network (below).

## Status (2026-12-20)

- On the device: the app installs (`KHRV00001`), starts at 444 MHz, brings vitaGL up
  (`SGX543MP4+ / OpenGL ES 2.0 VitaGL`), fills the module images, opens the ROM and calls the
  game's `main` on a game context: `OS_Init` runs (PXI, arenas, locks, the protection-region table
  after the alias fix) into `CARD_Init`, whose first ROM read faulted because the context's stack
  came from the heap. The fix (the runtime thread and its stack pool) is built but was not run:
  after a run with an earlier attempt (contexts' stacks carved from a 40 MiB `alloca` on the main
  thread, whose stack setting may not have been honoured), the Vita dropped off the network and did
  not come back within 45 minutes (asleep, off or crashed; it needs someone at it).
- Not reached on the device: the title screen, frame times, memory in play.
- Next: wake the Vita, run `build/vita/eboot.bin` (`KHR_WATCHDOG=15` in `env.txt`), and read
  `log.txt` (`khrevita: frame N` heartbeats, `prof` lines every 5 s, memory). Then: the title
  screen; frame costs at 444 MHz; whether the 3D's read-back (`glReadPixels` per frame) needs the
  GPU composition planned for milestone 5; an armhf Linux build under qemu-user to shake out ARM
  issues in the game's code without the device.
