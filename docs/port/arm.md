# armhf Linux under qemu-user (ARM checks without the Vita)

The same port built for 32-bit ARM Linux (armhf) with the Vita build's ARM flags, its context switch
and stack pool, its division wraps and, by default, its addresses (bit 31 set), run headless under
`qemu-arm` on the PC. ARM-only bugs in the game's code (layout, alignment, calling convention, division,
address bits) show up as a crash or as frames that differ from the x86 build's. Branch `vita-spike`.

## Use

    tools/arm.sh image            # once: localhost/khrevita-armhf (Debian trixie, ~1.3 GB): arm-linux-gnueabihf
                                  # GCC 14, armhf SDL2 / GLES2 / EGL (multiarch), qemu-user 10, gdb-multiarch
    tools/arm.sh build            # build/arm/khrevita (+ g3d_test, context_arm_test)
    tools/arm.sh test             # context_arm_test and g3d_test under qemu-arm
    tools/arm.sh run <rom> ...    # build/arm/khrevita under qemu-arm; KHR_* variables are passed in
    tools/arm.sh sh <cmd...>      # any command in the container (cross binutils, gdb-multiarch, qemu-arm)

Headless runs as on x86 (`docs/port/input_scripts.md`): the fast clock makes frame N the same picture
on both, so dumps compare byte for byte. Use `KHR_RENDER3D=soft` on both sides (the armhf image has
Mesa's llvmpipe and the offscreen EGL path works under qemu too, but the software rasteriser is the
reference). Speed: about 600 frames/s under qemu (awakening.txt's 34,800 frames in ~60 s; x86 ~6 s).

    KHR_RENDER3D=soft KHR_HEADLESS=1 KHR_SAVE=build/run/a.sav KHR_INPUT=@tools/input/awakening.txt \
        KHR_DUMP_DIR=build/run/arm KHR_DUMP_FRAME=34800 tools/arm.sh run <rom>

`image` uses `podman run` + `podman commit` (under `podman build` apt-get stopped without a message,
exit 100) and drops the Debian base tag afterwards (its layers stay in the image).

## The whole route beside x86

    python3 tools/playtest.py --arm [--out build/armtest] [--scripts traverse3 ...]     # tools/arm.sh build first

runs every script on x86 and then on armhf from the x86 run's save of the script before (so the scripts do not depend on each other and
one that parts does not spoil the next), both with the software 3D, and prints for each: the save, the first frame at which the state parts
(`KHR_TRACE_SYNC`: scene, room, event, Sora, camera, both random states, HP, turns) and which of the fields, the shots that differ. The gallery shows the
armhf pictures as build A. A script that parts leaves its log beside the pictures (`<script>_arm.log`). About 2 minutes for x86 and 13 for armhf
(`--jobs 4`; the longest, `islands` and `traverse9`, take 3).

To find the cause of a difference, two builds that record calls (`-DKHR_CALLTRACE=ON`, 330 MB each):

    tools/container.sh run cmake -S . -B build/calls -G Ninja -DKHR_CALLTRACE=ON                    # then ninja, both
    tools/arm.sh sh cmake -S . -B build/arm-calls -G Ninja -DCMAKE_TOOLCHAIN_FILE=tools/arm/armhf.cmake -DKHR_CALLTRACE=ON
    KHR_CALLLOG=<file>:<first>-<last>                      # in both runs: every call of those frames, in order
    python3 tools/sansweep.py part build/calls <x86 file> build/arm-calls <armhf file>     # the first call only one of them makes
    python3 tools/sansweep.py order build/calls build/arm-calls     # no run needed: calls GCC makes in another order on x86 than on ARM

## Build

`tools/arm/armhf.cmake` (toolchain file) sets the cross compilers, `qemu-arm` as the emulator and the
armhf pkg-config directory. `CMakeLists.txt` sets `KHR_ARM` for both ARM builds and `KHR_ARM_LINUX` here:

| | x86 Linux | armhf Linux | Vita |
|---|---|---|---|
| Game flags | `-m32 -msse2 -mfpmath=sse` | `-fno-short-enums -fpcc-struct-return -march=armv7-a+simd -mfpu=neon -mfloat-abi=hard -mthumb -mtune=cortex-a9` (the Vita GCC's defaults) | `-fno-short-enums -fpcc-struct-return` |
| Contexts | ucontext, mmap'd stacks | `host/arm/context_arm.c` + `context_switch.S` on a 24 MiB pool (`host/arm/linux_arm.c`) | the same, pool from the runtime thread's stack |
| Division | SIGFPE fix-up (`host/linux/div_fixup.c`) | `--wrap` of `__aeabi_{i,ui}div{,mod}` and `__aeabi_{,u}ldivmod` (`host/arm/div_ds.c`, `ldiv_ds.S`) | the same |
| Addresses | image 0x08048000 | `KHR_ARM_HIGH=ON` (default): image at 0x81000000, pool at 0x90000000, `KHR_HOST_HIGH_POINTERS`; `OFF`: image at 0x08100000, pool at 0x40000000 | image at 0x81000000+, everything above 0x80000000 |

The link tool reads armhf `libc.so.6`, `libm.so.6`, SDL2 and libgcc as host libraries.
`-DKHR_ARM_HIGH=OFF` in another build directory gives the low-address build: comparing the two tells
an address-bit problem from any other ARM problem (that is how the shared-record bug below was found).

Switches added for ARM work: `KHR_TRACE_DIV0=1` (each division by zero's caller, once),
`KHR_STACK_REPORT=1` (the context stacks' use at exit). The crash handler prints pc, lr and the
stack's return addresses on ARM too. `KHR_WATCH` (perf watchpoints) does not work under qemu; gdb:
`qemu-arm -g 1234 ...` and `gdb-multiarch` in the image (breakpoints work; qemu-user has no
watchpoints).

## Results (2026-12-21, on main bae137f)

`awakening.txt` (34,800 frames) and `islands.txt` from its save (to Traverse Town, ~89,500 on x86) run
to their ends under qemu without a fault; both saves are byte-identical to the x86 build's. Frames
dumped every 2,000 (awakening) all match the x86 build's except a 2D cursor at 34,800 (since fixed, "Closed" below);
`islands.txt` matches to frame 33,000 and parts at 34,166, in Tidus's battle (since fixed, "Closed" below): from there
the armhf run fights on longer, and at 89,500 it is still on Destiny Islands ("Track down the
stranger!") while x86 is in Traverse Town. The fixes below came first.

Found and fixed, in the order they appeared (each a commit on this branch):

1. **Crash at ~12,000, a jump to 0x2 in `NewtonSolveFloat_0204c0e0`** (Sora's collision against a rim:
   `SweepSphereAgainstRim` -> `SolveQuartic` -> `SolveMonicCubic` -> `NthRootFloat`). Float calling
   convention: `NthRootFloat` passes `(float guess, int n, float value, callbacks)`, the solver declares
   `(float, float, float, ...)` and calls its callbacks as float functions, and the two callbacks are
   written on the DS's soft-float words (`u32` arguments, no return value: the result is left in r0).
   On the DS every float is a core-register word, so they agree. ARM hard-float passes floats in VFP
   registers: the callback pointer arrived as n = 3. On x86 the arguments agree (all on the stack) but
   float returns come in st(0), which the callbacks never set (NaN). Patches make the three units agree
   (float arguments and returns, int n; the soft-float helpers kept for the arithmetic). A scan of every
   declaration against its definition over the 61 units that use float or double found no other float
   mismatch (calls through pointers are not covered by it).
2. **The movie, then everything, a few frames late from frame 1,831 on.** The port's `struct OSAlarm`
   (`runtime/khr_alarm.c`) has `OSTick fire` after three words: mwcc and i386 put it at +0x0c, the ARM
   EABI at +0x10, so the port read the wrong words as the due tick, the alarm fired at once, the SDK
   re-armed it, ~8,750 times a frame (17,505 `OS_GetTick` reads a frame against ~300 on x86): every
   OS alarm (the movie's frame timer) ran on the wrong schedule. On the Vita too. `khr_u64_a4` and a
   static assertion. The game's own structs were already right (the redirect pass); this was the port's
   only copy of a game struct with a 64-bit member.
3. **Sora's animation out of phase from 7,163 on** (positions equal; the low-address build had no such
   difference). Bit 31: the shared-record cache (`AcquireSharedRecord_0202c764`,
   `RetainOrInitializeSharedRecord_0202c80c`, `FindSharedRecordSlot_0202c6cc`) and ov027's file load
   requests (`QueueFileLoadRequest_020ba114`, `DestroyFileLoadRequest_020ba1e0`) test bit 31 to tell a
   packed id from a name. With Vita addresses a name pointer was stored as an id, so a name never
   matched its record and resources were loaded again into other heap blocks (the arena layout parted
   at 7,147). On the Vita too. The five tests now call `khr_is_file_id`, which takes a word as a name
   only when it points into host memory at a whole NUL-terminated printable string (was: one printable
   byte). The decomp's remaining `& 0x80000000` and `>> 31` tests were reviewed: flags, signs and
   packed-id builders, none on a pointer.
4. **The Stat Matrix's dial drawn sheared at 45 degrees on x86** (frames from 26,932): in
   `DrawRotatedImageQuad_020cdbc0` the sine index is assigned inside one argument and read in the next
   (`f(&rot, t[v = a >> 4], t[(0x400 - v) & 0xfff])`). GCC on x86 evaluated the cosine first, with `v`
   unset (it used 0: cos 1.0 for every angle); ARM, like mwcc, went left to right. An x86 bug found by
   the comparison. `-Wsequence-point` over all game units reports no other real case (the rest are
   `NNS_G2D_UNPACK_OFFSET_PTR`'s harmless double store).
5. **One-pixel differences in 3D frames** (and the fast clock's double arithmetic): x87 extended
   precision. The x86 build now uses SSE (`-msse2 -mfpmath=sse`), whose single and double results are
   the IEEE ones the DS's soft-float and the ARM VFP give; the OS tick and the sound alarms are kept in
   integer bus cycles (`khr_bus_cycles`), not seconds in a double.
6. **64-bit division by zero**: libgcc's `__aeabi_ldivmod`/`__aeabi_uldivmod` give a saturated
   quotient; mwcc's `_ll_div`/`_ll_udiv` give the dividend back (quotient and remainder). Wrapped
   (`host/arm/ldiv_ds.S`). None happened in these runs (`KHR_TRACE_DIV0`: only 32-bit divisions by zero,
   in the field HUD's gauges and the menu cycle, handled the same on both).

Checked and not a problem: uninitialised locals (a `-ftrivial-auto-var-init=zero` pair of builds gave
the same differences), the OS tick count per frame (equal on both once the alarm was fixed),
`char` signedness (`-fsigned-char`), enum size, bit-fields and struct returns (the Vita's earlier DWARF
comparison), unaligned `ldrd`/`ldm` (qemu enforces their alignment; none faulted).

Closed on branch `sanitize` (`docs/port/sanitize.md`): both of the differences listed here until then were 64-bit arguments
that one unit declares as words. The ARM EABI starts a 64-bit argument at an even register or an 8-aligned stack slot,
CodeWarrior does not:
- the text window's "next" cursor (from frame 34,767 of `awakening.txt`): a message tag's frame time (`func_ov027_020b7828`);
- Tidus's battle (`islands.txt`, from 34,165): the random seed set after the system sector's results screen
  (`CloseResultsSession_020bae34`), so every random number after it.
Now `awakening.txt`, `islands.txt` (to its save, 92,800 frames), `traverse.txt` and `traverse2.txt` give the same saves on armhf as on
x86, and the same frames but for up to 33 pixels (276 in one title card, `awakening.txt` 31,900: 3D rounding was not followed up).
`tools/sansweep.py prototypes` looks for such declarations.

Stack use measured under qemu (`KHR_STACK_REPORT`): 8 context stacks, 5,184 KiB of the 24 MiB pool,
the deepest at about 9 KiB of its 1 MiB.

## The whole route (2026-12-22, branch `arm-route`)

All 51 scripts, 737 shots, armhf from the x86 saves. First run: 50 saves the same, 47 scripts with the same state on every frame, 712 shots the
same. After the fixes below: 51 saves the same, 50 scripts with the same state on every frame (the other is
`olympus1`, see the end), 737 shots the same, pixel for pixel.

| Script | First run: save, state, shots that differ | Cause | Now |
|---|---|---|---|
| `traverse16` | save differs (70 bytes), state parts at 21,905 (random seed), 14 of 29 | `FindNearestCommandEntry_02096a04`, an unset local (1) | same |
| `traverse3` | save same, state parts at 10,628 to 10,743 (Sora's place), 0 of 24 | a contact's order from stack leftovers (2) | same |
| `olympus1` | save same, 4 of 10 (up to 134 pixels: orbs and HP); 8,096 to 8,099 the camera's target | random numbers in another order (3); an unset camera target, below | shots same |
| `traverse17` | save and state same, 2 of 17 (21 pixels: an orb) | the same (3) | same |
| `menus1` | ended at the soft reset | qemu-user cannot start an ARM program from itself (`KHR_EMULATOR` now names it); not a game fault | same |
| the other 46 | save, state and all shots the same | | same |

No shot differs by rounding any more: the 3D differences noted above (up to 276 pixels) are gone in the software 3D.

1. **Enemies that wander never found their nearest companion.** `best` is compared before it is set. In the ROM it is the caller's r5,
   the actor's address (0x02......), larger than any distance, so the first entry is always taken; on a host with addresses above
   0x80000000 the leftover is negative and nothing is ever nearer. **On the Vita too**: enemies of that kind walked at random only, and every
   random number after such a choice was another one. Patch: the ROM's values (0 for the distances, 0x18ed2 in the script's search).
2. **A contact's rank from the stack** (`ResolveCollisionTreeContacts_01ffb4f8`): where Sora touches a moving target, the static shape tests leave
   `time` in the contact as it was, in the ROM as well, and `ResolvePlaneContacts_020322f0` takes the contacts in its order. Logged at the ROM's call
   (0x01ffc128) over `traverse8` (to 11,266) and `traverse12`: 0x101 twenty times, addresses and small numbers, all positive, five times
   -1. An address on the Vita is negative, so another contact came first and Sora slid another way (up to 0.08 units here). Patch: 0x101. A fixed value
   is not right every time, as with the ground mover's byte (`oracle.md`).
3. **The turn battles' orbs flew another way on x86, not on ARM** (`SetStageOrbPhase_020cdfe4`): two random numbers in one argument list. The ROM
   draws the yaw first, as GCC does on ARM; on x86 the pitch came first. They reach another fighter or another frame, so HP differed. Patch: yaw first.
   `sansweep.py order` compared every unit: 64 functions make calls in another order on the two; going by the callees
   (names; the unclear dozen read), only this one's have effects on each other: the rest are getters and vector arithmetic. Loads against calls
   (`f(x->a, g(x))`) are not compared by it.

Left: in `olympus1` 8,096 to 8,099 the camera's target x holds an address, before the room's script places the camera (whatever the heap held): another
address on every host, and no effect seen.
